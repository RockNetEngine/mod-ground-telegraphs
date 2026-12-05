/*
 * mod-ground-telegraphs - Copyright (c) 2026 RockNetEngine. MIT License, see LICENSE.
 * The mark API (ground_telegraph.h) and the .telegraph GM command.
 */
#include "ground_telegraph.h"

#include "Chat.h"
#include "CommandScript.h"
#include "Creature.h"
#include "DatabaseEnv.h"
#include "GameObject.h"
#include "Log.h"
#include "Map.h"
#include "ObjectAccessor.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "ScriptedCreature.h"
#include "MoveSpline.h"
#include "MoveSplineInit.h"
#include "TemporarySummon.h"

#include <cmath>
#include <unordered_map>
#include <vector>

using namespace Acore::ChatCommands;

void GroundTelegraphLoadBosses();   // ground_telegraph_boss.cpp

namespace
{
    struct MarkVariant
    {
        uint32 entry = 0;
        uint8 shape = 0;
        float ratio = 0.0f;
        bool friendly = false;
        uint32 durationMs = 0;
    };

    std::vector<MarkVariant> sVariants;
    bool sLoaded = false;
    // 1.2: how a mark is fitted to the ground (.groundmark tilt): 1 = tilted to the floor around the origin, 0 = flat
    uint8 sTiltMode = 1;
    bool sDebug = false;                     // .groundmark debug 1: one log line per mark
    constexpr float SAMPLE_TOLERANCE = 1.5f; // a ground sample further than this from the origin's floor is ignored

    void Load()
    {
        sVariants.clear();
        sLoaded = true;
        if (QueryResult r = WorldDatabase.Query("SELECT entry, shape, ratio, friendly, duration_ms FROM ground_telegraph_variant"))
        {
            do
            {
                Field* f = r->Fetch();
                MarkVariant v;
                v.entry = f[0].Get<uint32>();
                v.shape = f[1].Get<uint8>();
                v.ratio = f[2].Get<float>();
                v.friendly = f[3].Get<uint8>() != 0;
                v.durationMs = f[4].Get<uint32>();
                sVariants.push_back(v);
            } while (r->NextRow());
        }
        LOG_INFO("module", "mod-ground-telegraphs: {} mark variants.", sVariants.size());
    }

    // the ratio a shape's model is built for: line length / width, cone angle, donut inner / outer, nova 0
    float WantedRatio(GroundTelegraph::Mark const& m)
    {
        switch (m.shape)
        {
            case GroundTelegraph::SHAPE_LINE:  return m.param > 0.0f ? m.size / m.param : 20.0f;
            case GroundTelegraph::SHAPE_CONE:  return m.param;
            case GroundTelegraph::SHAPE_DONUT: return m.size > 0.0f ? m.param / m.size : 0.5f;
            default:                           return 0.0f;
        }
    }

    // nearest ratio first (log distance, so 15 vs 30 degrees counts like 30 vs 60), then the nearest duration
    MarkVariant const* Pick(GroundTelegraph::Mark const& m)
    {
        if (!sLoaded)
            Load();
        float want = WantedRatio(m);
        MarkVariant const* best = nullptr;
        float bestRatio = 0.0f, bestDur = 0.0f;
        for (MarkVariant const& v : sVariants)
        {
            if (v.shape != m.shape || v.friendly != m.friendly)
                continue;
            float rd = (want > 0.0f && v.ratio > 0.0f) ? std::fabs(std::log(v.ratio / want)) : std::fabs(v.ratio - want);
            float dd = std::fabs(float(v.durationMs) - float(m.durationMs));
            if (!best || rd < bestRatio - 1e-4f || (std::fabs(rd - bestRatio) <= 1e-4f && dd < bestDur))
            {
                best = &v;
                bestRatio = rd;
                bestDur = dd;
            }
        }
        if (best && bestRatio > 0.05f)
            LOG_DEBUG("module", "mod-ground-telegraphs: shape {} wants ratio {:.3f}, nearest model {:.3f} (add it to the generator grid).",
                uint32(m.shape), want, best->ratio);
        return best;
    }

    struct Quat { float x, y, z, w; };

    Quat Mul(Quat const& a, Quat const& b)
    {
        return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                 a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                 a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                 a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
    }
}

namespace GroundTelegraph
{
    bool Available()
    {
        if (!sLoaded)
            Load();
        return !sVariants.empty();
    }

    uint32 Reload()
    {
        Load();
        GroundTelegraphLoadBosses();
        return uint32(sVariants.size());
    }

    ObjectGuid Draw(WorldObject* owner, Mark const& m)
    {
        if (!owner || !owner->IsInWorld() || m.size <= 0.0f)
            return ObjectGuid::Empty;
        MarkVariant const* v = Pick(m);
        if (!v)
            return ObjectGuid::Empty;

        // scale = the model's 1 yd unit: nova / donut outer radius, cone length; a line keeps its length exact
        // (scale = length / the model's length-to-width ratio), so its width is exact when the ratio is in the grid
        float scale = m.shape == SHAPE_LINE ? m.size / std::max(0.01f, v->ratio) : m.size;

        // 1.2 (play test 4, 2026-11-29): the mark is anchored at the origin's floor (the boss's feet) and the shape runs out
        // from there. Before, a plane through 4 samples around the shape's middle set both the tilt and the height: a wall,
        // a step or a crate out there tilted or buried the whole mark (nothing drawn). Now the slope comes from the floor
        // right around the origin, a sample more than SAMPLE_TOLERANCE off the origin's floor is ignored, and the plane
        // always passes through the origin (the model's origin is the apex of a line / cone, the centre of a nova / donut).
        float ox = m.x, oy = m.y, oz = m.z + 1.5f;
        owner->UpdateGroundPositionZ(ox, oy, oz);
        Map* map = owner->GetMap();
        float top = oz + 3.0f;   // just above the origin's floor: a ceiling must not count
        float const d = 3.0f;
        auto ground = [&](float x, float y, float& h)
        {
            h = map->GetHeight(owner->GetPhaseMask(), x, y, top, true, 6.0f);
            return h > INVALID_HEIGHT + 1.0f && std::fabs(h - oz) <= SAMPLE_TOLERANCE;
        };
        // one axis: both sides when both are good, one side against the origin, else flat
        auto slope = [&](float x1, float y1, float x2, float y2)
        {
            float h1 = oz, h2 = oz;
            bool g1 = ground(x1, y1, h1), g2 = ground(x2, y2, h2);
            if (g1 && g2)
                return (h1 - h2) / (2.0f * d);
            if (g1)
                return (h1 - oz) / d;
            if (g2)
                return (oz - h2) / d;
            return 0.0f;
        };
        float gx = 0.0f, gy = 0.0f;
        if (sTiltMode == 1)
        {
            gx = slope(ox + d, oy, ox - d, oy);
            gy = slope(ox, oy + d, ox, oy - d);
        }
        Quat q = { 0.0f, 0.0f, std::sin(m.facing / 2.0f), std::cos(m.facing / 2.0f) };   // yaw
        if (std::fabs(gx) < 0.84f && std::fabs(gy) < 0.84f && (std::fabs(gx) > 0.02f || std::fabs(gy) > 0.02f))   // < ~40 degrees
        {
            float nx = -gx, ny = -gy, nz = 1.0f;
            float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            nx /= len; ny /= len; nz /= len;
            float ax = -ny, ay = nx;                         // up x n
            float al = std::sqrt(ax * ax + ay * ay);
            float half = std::acos(std::max(-1.0f, std::min(1.0f, nz))) / 2.0f;
            Quat t = { ax / al * std::sin(half), ay / al * std::sin(half), 0.0f, std::cos(half) };
            q = Mul(t, q);                                   // yaw first, then tilt to the ground
        }
        float z = oz + 0.12f;
        if (sDebug)
            LOG_INFO("module", "mod-ground-telegraphs: mark shape {} size {:.1f} at {:.2f} {:.2f} asked z {:.2f} floor {:.2f} slope {:.3f} {:.3f} tilt mode {}",
                uint32(m.shape), m.size, ox, oy, m.z, oz, gx, gy, sTiltMode);

        // Same steps as WorldObject::SummonGameObject (timed despawn), but the scale is set before AddToMap so it is in
        // the create packet: a scale change after the object reached the client did not always show.
        uint32 secs = (m.durationMs + 999) / 1000 + 2;
        GameObject* go = new GameObject();
        if (!go->Create(map->GenerateLowGuid<HighGuid::GameObject>(), v->entry, map, owner->GetPhaseMask(), ox, oy, z, m.facing,
            G3D::Quat(q.x, q.y, q.z, q.w), 100, GO_STATE_READY))
        {
            delete go;
            return ObjectGuid::Empty;
        }
        go->SetObjectScale(scale);
        go->SetRespawnTime(secs);
        go->SetSpellId(1);
        if (Player* pl = owner->ToPlayer())
            pl->AddGameObject(go);
        else
            go->SetSpawnedByDefault(false);
        map->AddToMap(go, false);
        return go->GetGUID();
    }

    void Remove(WorldObject* owner, ObjectGuid const& guid)
    {
        if (!owner || !guid)
            return;
        if (GameObject* go = ObjectAccessor::GetGameObject(*owner, guid))
        {
            // DespawnOrUnsummon plays the fade-out, and the client keeps the mark on the ground during it: destroy it for
            // the players who see it and take it off the map instead. The client still fades a destroyed object (a scale
            // change before the destroy did not show either), so since 1.2 the model itself goes clear the moment its fill
            // ends (tools/telegraph_assets.py): what fades here is already invisible.
            go->DestroyForVisiblePlayers();
            go->AddObjectToRemoveList();
        }
    }

    uint32 FillMs(Mark const& m)
    {
        MarkVariant const* v = Pick(m);
        return v ? v->durationMs : m.durationMs;
    }

    uint32 RemoveMs(Mark const& m)
    {
        return FillMs(m) + FULL_HOLD_MS;
    }

    uint32 HitMs(Mark const& m)
    {
        return RemoveMs(m) + CLEAR_BEFORE_HIT_MS;
    }

    bool Contains(Mark const& m, float px, float py)
    {
        float dx = px - m.x, dy = py - m.y;
        float dist = std::sqrt(dx * dx + dy * dy);
        switch (m.shape)
        {
            case SHAPE_NOVA:
                return dist <= m.size;
            case SHAPE_DONUT:
                return dist <= m.size && dist >= m.param;
            case SHAPE_LINE:
            {
                float along = dx * std::cos(m.facing) + dy * std::sin(m.facing);
                float side = std::fabs(-dx * std::sin(m.facing) + dy * std::cos(m.facing));
                return along >= 0.0f && along <= m.size && side <= m.param / 2.0f;
            }
            case SHAPE_CONE:
            {
                if (dist > m.size)
                    return false;
                if (dist < 0.01f)
                    return true;
                float a = std::atan2(dy, dx) - m.facing;
                while (a > float(M_PI)) a -= 2.0f * float(M_PI);
                while (a < -float(M_PI)) a += 2.0f * float(M_PI);
                return std::fabs(a) <= m.param * float(M_PI) / 360.0f;
            }
        }
        return false;
    }
}

// ---------------------------------------------------------------- detection ring (1.2)
namespace
{
    std::unordered_map<ObjectGuid, ObjectGuid> sRings;     // watcher -> ring
    GroundTelegraph::SpotHandler sSpotHandler;
    constexpr uint32 RING_TICK_MS = 100;
    constexpr uint32 RING_SPOT_COOLDOWN_MS = 5000;
    constexpr float RING_HEIGHT_WINDOW = 8.0f;
    constexpr float RING_LEASH = 30.0f;                    // farther than this from the watcher: jump back to it
}

struct npc_ground_telegraph_ring : public ScriptedAI
{
    npc_ground_telegraph_ring(Creature* c) : ScriptedAI(c) { }

    ObjectGuid _watcher;
    float _radius = 8.0f;
    bool _detect = true;
    bool _shown = true;
    uint32 _tick = 0;
    std::unordered_map<ObjectGuid, uint32> _cooldown;     // player -> ms left

    void Setup(Creature* watcher, float radius, bool detect)
    {
        _watcher = watcher->GetGUID();
        _radius = radius;
        _detect = detect;
        me->SetObjectScale(radius);                        // the model is 1 yd: scale = radius
        me->SetReactState(REACT_PASSIVE);
        me->GetMotionMaster()->Clear();
    }

    // Mirror the watcher's movement instead of following it (a follower keeps a distance, scaled by the ring's size):
    // whenever the watcher has a spline, the ring goes to the same final point at a speed that makes both arrive
    // together; when the watcher stands still, the ring slides onto it.
    G3D::Vector3 _lastDest;
    bool _mirroring = false;

    void SyncMove(Creature* w)
    {
        if (!w->movespline->Finalized())
        {
            G3D::Vector3 dest = w->movespline->FinalDestination();
            if (_mirroring && (dest - _lastDest).length() < 0.1f && !me->movespline->Finalized())
                return;
            float wLeft = std::max(0.1f, w->GetExactDist(dest.x, dest.y, dest.z));
            float rLeft = me->GetExactDist(dest.x, dest.y, dest.z);
            float v = w->movespline->Velocity() * std::min(3.0f, std::max(0.2f, rLeft / wLeft));
            Movement::MoveSplineInit init(me);
            init.MoveTo(dest.x, dest.y, dest.z, true);
            init.SetWalk(w->IsWalking());
            init.SetVelocity(std::max(0.5f, v));
            init.Launch();
            _lastDest = dest;
            _mirroring = true;
            return;
        }
        _mirroring = false;
        if (!me->movespline->Finalized())
            return;
        if (me->GetExactDist2d(w) > 0.3f)
        {
            Movement::MoveSplineInit init(me);
            init.MoveTo(w->GetPositionX(), w->GetPositionY(), w->GetPositionZ(), true);
            init.SetVelocity(std::max(2.5f, w->GetSpeed(MOVE_RUN)));
            init.Launch();
        }
    }

    void AttackStart(Unit* /*who*/) override { }
    void MoveInLineOfSight(Unit* /*who*/) override { }
    void EnterEvadeMode(EvadeReason /*why*/) override { }

    static bool Blind(Creature* w)
    {
        return !w->IsAlive() || w->IsInCombat()
            || w->HasUnitState(UNIT_STATE_STUNNED | UNIT_STATE_CONFUSED | UNIT_STATE_FLEEING);
    }

    void UpdateAI(uint32 diff) override
    {
        for (auto it = _cooldown.begin(); it != _cooldown.end();)
        {
            if (it->second <= diff)
                it = _cooldown.erase(it);
            else
            {
                it->second -= diff;
                ++it;
            }
        }
        _tick += diff;
        if (_tick < RING_TICK_MS)
            return;
        _tick = 0;

        Creature* w = _watcher ? ObjectAccessor::GetCreature(*me, _watcher) : nullptr;
        if (!w || !w->IsInWorld() || w->IsDuringRemoveFromWorld() || !w->IsAlive())
        {
            me->DespawnOrUnsummon();
            return;
        }
        if (me->GetExactDist2d(w) > RING_LEASH)
            me->NearTeleportTo(w->GetPositionX(), w->GetPositionY(), w->GetPositionZ(), w->GetOrientation());
        else
            SyncMove(w);

        bool show = !Blind(w);
        if (show != _shown)
        {
            _shown = show;
            me->SetVisible(show);
        }
        if (!show || !_detect)
            return;

        Map::PlayerList const& players = w->GetMap()->GetPlayers();
        for (auto const& ref : players)
        {
            Player* p = ref.GetSource();
            if (!p || !p->IsAlive() || p->IsGameMaster() || !p->HasStealthAura() || !p->IsInWorld())
                continue;
            if (!(p->GetPhaseMask() & w->GetPhaseMask()))
                continue;
            if (std::fabs(p->GetPositionZ() - w->GetPositionZ()) > RING_HEIGHT_WINDOW || w->GetExactDist2d(p) > _radius)
                continue;
            if (!w->IsWithinLOSInMap(p))
                continue;   // 1.2 (play test 2026-11-29): no spotting through floors or walls
            if (_cooldown.count(p->GetGUID()))
                continue;
            _cooldown[p->GetGUID()] = RING_SPOT_COOLDOWN_MS;
            if (sSpotHandler)
                sSpotHandler(w, p);
            else
                GroundTelegraph::DefaultSpot(w, p);
        }
    }
};

namespace GroundTelegraph
{
    void DefaultSpot(Creature* watcher, Player* player)
    {
        watcher->SetFacingToObject(player);
        watcher->TextEmote("%s spots you!", player);
        player->RemoveAurasByType(SPELL_AURA_MOD_STEALTH);
    }

    void SetSpotHandler(SpotHandler handler)
    {
        sSpotHandler = std::move(handler);
    }

    void DetachRing(Creature* watcher)
    {
        auto it = sRings.find(watcher->GetGUID());
        if (it == sRings.end())
            return;
        if (Creature* ring = ObjectAccessor::GetCreature(*watcher, it->second))
            ring->DespawnOrUnsummon();
        sRings.erase(it);
    }

    ObjectGuid AttachRing(Creature* watcher, float radius, bool detect)
    {
        if (!watcher || !watcher->IsInWorld())
            return ObjectGuid::Empty;
        DetachRing(watcher);
        TempSummon* ring = watcher->SummonCreature(RING_ENTRY, watcher->GetPositionX(), watcher->GetPositionY(),
            watcher->GetPositionZ(), watcher->GetOrientation(), TEMPSUMMON_MANUAL_DESPAWN);
        if (!ring)
        {
            LOG_ERROR("module", "mod-ground-telegraphs: ring creature {} missing (run the module SQL).", RING_ENTRY);
            return ObjectGuid::Empty;
        }
        if (auto* ai = dynamic_cast<npc_ground_telegraph_ring*>(ring->AI()))
            ai->Setup(watcher, std::max(1.0f, std::min(60.0f, radius)), detect);
        sRings[watcher->GetGUID()] = ring->GetGUID();
        return ring->GetGUID();
    }
}

// .groundmark line|cone|nova|donut [size] [param] [ms] [friendly 0/1]   and   .groundmark reload
// .groundmark watch [radius=8] [detect 0/1 = 1]   /   .groundmark unwatch    (on the selected creature; 1.2)
// .groundmark tilt 0|1 (flat / tilted to the floor at the origin)   .groundmark debug 0|1 (a log line per mark)   (1.2 tests)
// (was .telegraph until 1.1: it clashed with .teleport when typing .tele)
// Draws one mark at your feet facing where you face. Defaults: line 40 x 2, cone 40 yd 60 deg, nova 10, donut 40 / 20; 3000 ms.
class ground_telegraph_commands : public CommandScript
{
public:
    ground_telegraph_commands() : CommandScript("ground_telegraph_commands") { }

    ChatCommandTable GetCommands() const override
    {
        static ChatCommandTable root = { { "groundmark", HandleTelegraph, SEC_GAMEMASTER, Console::No } };
        return root;
    }

    static bool HandleTelegraph(ChatHandler* handler, std::string what, Optional<float> size, Optional<float> param, Optional<uint32> ms,
        Optional<uint32> friendly)
    {
        Player* p = handler->GetSession() ? handler->GetSession()->GetPlayer() : nullptr;
        if (!p)
            return true;
        if (what == "reload")
        {
            handler->PSendSysMessage("mod-ground-telegraphs reloaded: {} mark variants (boss tables too).", GroundTelegraph::Reload());
            return true;
        }
        if (what == "tilt" || what == "debug")   // 1.2 test switches (not saved; a restart resets them)
        {
            uint8 v = size ? uint8(std::max(0.0f, std::min(1.0f, *size))) : 1;
            if (what == "tilt")
                sTiltMode = v;
            else
                sDebug = v != 0;
            handler->PSendSysMessage("groundmark {} = {} ({}).", what, uint32(v), what == "tilt" ? "1 tilted to the floor at the origin, 0 flat" : "1 = a log line per mark");
            return true;
        }
        if (what == "watch" || what == "unwatch")
        {
            Creature* target = handler->getSelectedCreature();
            if (!target)
            {
                handler->SendSysMessage("Select a creature first.");
                return true;
            }
            if (what == "unwatch")
            {
                GroundTelegraph::DetachRing(target);
                handler->SendSysMessage("Ring removed.");
                return true;
            }
            float radius = size && *size > 0.0f ? *size : 8.0f;
            bool detect = !param || *param != 0.0f;
            if (GroundTelegraph::AttachRing(target, radius, detect))
                handler->PSendSysMessage("Ring {:.1f} yd on {}{} (GM mode on: you are never spotted).", radius, target->GetName(), detect ? "" : ", drawn only");
            else
                handler->SendSysMessage("No ring: creature 9530997 missing (run the module SQL).");
            return true;
        }
        GroundTelegraph::Mark m;
        if (what == "line")       { m.shape = GroundTelegraph::SHAPE_LINE;  m.size = 40.0f; m.param = 2.0f; }
        else if (what == "cone")  { m.shape = GroundTelegraph::SHAPE_CONE;  m.size = 40.0f; m.param = 60.0f; }
        else if (what == "nova")  { m.shape = GroundTelegraph::SHAPE_NOVA;  m.size = 10.0f; }
        else if (what == "donut") { m.shape = GroundTelegraph::SHAPE_DONUT; m.size = 40.0f; m.param = 20.0f; }
        else
        {
            handler->SendSysMessage("Usage: .groundmark line|cone|nova|donut [size] [param] [ms] [friendly 0/1]  or  .groundmark reload"
                "  or  .groundmark watch [radius] [detect 0/1]  /  .groundmark unwatch (selected creature)  or  .groundmark tilt|debug 0|1");
            return true;
        }
        if (size && *size > 0.0f)
            m.size = std::min(100.0f, *size);
        if (param)
            m.param = *param;
        m.durationMs = ms ? std::max<uint32>(500, std::min<uint32>(20000, *ms)) : 3000;
        m.friendly = friendly && *friendly;
        m.x = p->GetPositionX();
        m.y = p->GetPositionY();
        m.z = p->GetPositionZ();
        m.facing = p->GetOrientation();
        if (!GroundTelegraph::Draw(p, m))
            handler->SendSysMessage("No mark drawn: no ground_telegraph_variant rows (run the module SQL) or no variant for that shape.");
        else
            handler->PSendSysMessage("groundmark {} size {:.1f} param {:.1f}, {} ms{}.", what, m.size, m.param, m.durationMs, m.friendly ? ", friendly" : "");
        return true;
    }
};

void AddSC_ground_telegraph_commands()
{
    new ground_telegraph_commands();
    RegisterCreatureAI(npc_ground_telegraph_ring);
}
