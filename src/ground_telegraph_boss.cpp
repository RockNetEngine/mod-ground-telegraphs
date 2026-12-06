/*
 * mod-ground-telegraphs - Copyright (c) 2026 RockNetEngine. MIT License, see LICENSE.
 *
 * npc_ground_telegraph_boss: a data-driven boss whose attacks are telegraphed on the ground.
 *   ground_telegraph_boss    one row per creature entry (optional): melee or not, chase distance, yield, death summon ...
 *   ground_telegraph_attack  the attacks: shape, size, timing, what a hit does, visual, text.
 * Shapes: 1 line, 2 cone (from the boss's edge toward its target), 3 nova, 4 donut (around the boss), 5 erupt (small
 * novas on and around the target), 6 dance (rings around the boss: bands "0-10,20-40"), 7 cast (a real, interruptible
 * cast of hit_spell at the target, no mark). Players standing in a mark when it ends are hit once each.
 * Timing: the mark fills, stays full for GroundTelegraph::FULL_HOLD_MS, is removed, and CLEAR_BEFORE_HIT_MS later the hit
 * and the visual land.
 * Visual (visual_kit): a SpellVisualKit played once on invisible casters (visual_caster, default 9530999) placed when the
 * mark goes down, so the client knows them before the kit packet. visual_mode 0 = by shape (cone wave, nova single,
 * erupt single per mark, donut / dance ring), 1 wave (rows sweeping out over `visual_pace` ms), 2 scatter (points over the
 * area at random moments within the pace), 3 single (the centre of each mark; nova: visual_scale is for a 10 yd radius),
 * 4 ring (points on the ring), 5 spokes (default for donut / dance rings: radial lines of bursts across the ring, a few
 * seed spokes first, then a wave both ways to the next seed, all within the pace), 6 art (1.2: one kit at the cone's apex,
 * turned along the cone and scaled by visual_scale: cone art such as the shockwave sweeps); nova_kit = the discs of a dance. beam_spell = a beam along a line, or a missile
 * from the boss onto each erupt mark, landing on the hit. Bosses send no attack text (it spammed long fights).
 * 1.3: ground_telegraph_gossip = options of the boss's gossip menu (the menu, its texts and conditions stay in the core
 * tables): action 1 fight (turns `faction` and attacks the player; the template faction comes back on evade), action 2
 * talk (kill credit, a line, optional despawn). summon_path = a SmartAI `waypoints` path walked when the boss is summoned.
 * A line (yield_say, gossip say) with %s is sent as an emote.
 */

#include "ground_telegraph_boss.h"

namespace GroundTelegraphBoss
{

    std::unordered_map<uint32, std::vector<Attack>> sAttacks;
    std::unordered_map<uint32, Boss> sBosses;
    bool sLoaded = false;

    std::unordered_map<uint32, std::vector<GossipRow>> sGossip;

    std::vector<std::pair<float, float>> ParseBands(std::string const& s)
    {
        std::vector<std::pair<float, float>> out;
        size_t pos = 0;
        while (pos < s.size())
        {
            size_t end = s.find(',', pos);
            std::string part = s.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            size_t dash = part.find('-');
            if (dash != std::string::npos)
            {
                float lo = std::strtof(part.substr(0, dash).c_str(), nullptr);
                float hi = std::strtof(part.substr(dash + 1).c_str(), nullptr);
                if (hi > lo && lo >= 0.0f)
                    out.emplace_back(lo, hi);
            }
            if (end == std::string::npos)
                break;
            pos = end + 1;
        }
        return out;
    }

    void Load()
    {
        sAttacks.clear();
        sBosses.clear();
        sGossip.clear();
        sLoaded = true;
        if (QueryResult r = WorldDatabase.Query("SELECT entry, melee, chase_dist, yield_pct, yield_say, visual_caster, death_summon, "
            "death_x, death_y, death_z, death_o, death_despawn_s, walker_entry, walker_x, walker_y, walker_z, walker_say, yield_home, summon_path FROM ground_telegraph_boss"))
        {
            do
            {
                Field* f = r->Fetch();
                Boss b;
                b.entry = f[0].Get<uint32>();
                b.melee = f[1].Get<uint8>() != 0;
                b.chaseDist = f[2].Get<float>();
                b.yieldPct = f[3].Get<uint8>();
                b.yieldSay = f[4].Get<std::string>();
                b.visualCaster = f[5].Get<uint32>();
                b.deathSummon = f[6].Get<uint32>();
                b.dx = f[7].Get<float>();
                b.dy = f[8].Get<float>();
                b.dz = f[9].Get<float>();
                b.dorient = f[10].Get<float>();
                b.deathDespawnS = f[11].Get<uint32>();
                b.walker = f[12].Get<uint32>();
                b.wx = f[13].Get<float>();
                b.wy = f[14].Get<float>();
                b.wz = f[15].Get<float>();
                b.walkerSay = f[16].Get<std::string>();
                b.yieldHome = f[17].Get<uint8>() != 0;
                b.summonPath = f[18].Get<uint32>();
                sBosses[b.entry] = b;
            } while (r->NextRow());
        }
        if (QueryResult r = WorldDatabase.Query("SELECT boss_entry, attack_id, shape, size, param, `count`, spread, bands, delay_ms, every_ms, first_ms, "
            "next_attack, hit_spell, hit_damage, friendly, visual_kit, visual_mode, visual_scale, visual_spacing, visual_pace, visual_zoff, beam_spell, nova_kit, nova_scale, nova_zoff "
            "FROM ground_telegraph_attack ORDER BY boss_entry, attack_id"))
        {
            do
            {
                Field* f = r->Fetch();
                Attack a;
                a.boss = f[0].Get<uint32>();
                a.id = f[1].Get<uint8>();
                a.shape = f[2].Get<uint8>();
                a.size = f[3].Get<float>();
                a.param = f[4].Get<float>();
                a.count = f[5].Get<uint8>();
                a.spread = f[6].Get<float>();
                a.bands = ParseBands(f[7].Get<std::string>());
                a.delayMs = f[8].Get<uint32>();
                a.everyMs = f[9].Get<uint32>();
                a.firstMs = f[10].Get<uint32>();
                a.next = f[11].Get<uint8>();
                a.hitSpell = f[12].Get<uint32>();
                a.hitDamage = f[13].Get<int32>();
                a.friendly = f[14].Get<uint8>() != 0;
                a.visualKit = f[15].Get<uint32>();
                a.visualMode = f[16].Get<uint8>();
                a.visualScale = f[17].Get<float>();
                a.visualSpacing = f[18].Get<float>();
                a.visualPace = f[19].Get<uint32>();
                a.visualZoff = f[20].Get<float>();
                a.beamSpell = f[21].Get<uint32>();
                a.novaKit = f[22].Get<uint32>();
                a.novaScale = f[23].Get<float>();
                a.novaZoff = f[24].Get<float>();
                sAttacks[a.boss].push_back(a);
            } while (r->NextRow());
        }
        if (QueryResult r = WorldDatabase.Query("SELECT entry, option_id, action, faction, credit, say, despawn_s FROM ground_telegraph_gossip"))
        {
            do
            {
                Field* f = r->Fetch();
                GossipRow g;
                g.option = f[1].Get<uint8>();
                g.action = f[2].Get<uint8>();
                g.faction = f[3].Get<uint32>();
                g.credit = f[4].Get<uint32>();
                g.say = f[5].Get<std::string>();
                g.despawnS = f[6].Get<uint32>();
                sGossip[f[0].Get<uint32>()].push_back(g);
            } while (r->NextRow());
        }
        LOG_INFO("module", "mod-ground-telegraphs: {} boss row(s), {} boss(es) with attacks, {} with gossip options.", sBosses.size(), sAttacks.size(), sGossip.size());
    }

    std::vector<Attack> const* Attacks(uint32 entry)
    {
        if (!sLoaded)
            Load();
        auto it = sAttacks.find(entry);
        return it == sAttacks.end() ? nullptr : &it->second;
    }

    Boss const* BossRow(uint32 entry)
    {
        if (!sLoaded)
            Load();
        auto it = sBosses.find(entry);
        return it == sBosses.end() ? nullptr : &it->second;
    }

    std::vector<GossipRow> const* GossipRows(uint32 entry)
    {
        if (!sLoaded)
            Load();
        auto it = sGossip.find(entry);
        return it == sGossip.end() ? nullptr : &it->second;
    }
}

void GroundTelegraphLoadBosses()
{
    GroundTelegraphBoss::Load();
}

class npc_ground_telegraph_boss : public CreatureScript
{
public:
    npc_ground_telegraph_boss() : CreatureScript("npc_ground_telegraph_boss") { }


    CreatureAI* GetAI(Creature* c) const override { return new GroundTelegraphBossAI(c); }
};

void AddSC_npc_ground_telegraph_boss()
{
    new npc_ground_telegraph_boss();
}
