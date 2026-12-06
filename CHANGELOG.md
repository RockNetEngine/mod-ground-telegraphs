# Changelog

## 1.3.0 (2026-12-06)

Tested in game on an AzerothCore Playerbots server (class chain bosses, 2026-12-06).
- The boss AI is public: `ground_telegraph_boss.h` declares `GroundTelegraphBossAI`. Other modules derive from it and call
  `UpdateAttacks(diff)` from their own `UpdateAI` (also `AttacksBusy()`, `CancelAttacks()`), so a scripted boss gets the
  telegraphed attacks of its `ground_telegraph_attack` rows without giving up its own logic. Behaviour of
  `npc_ground_telegraph_boss` itself is unchanged.
- `ground_telegraph_gossip` (new, optional): gossip options of a boss: fight (turn a faction and attack; the template faction
  comes back on evade) or talk (kill credit, a line, despawn). For sparring partners that start the fight from a menu.
- `ground_telegraph_boss.summon_path`: a SmartAI `waypoints` path walked when the boss is summoned.
- A `yield_say` with `%s` is sent as an emote.
- `ground_telegraph_00_base.sql` now creates `yield_home` and `summon_path` too (a fresh install ran the dated ALTER files before
  the base table existed).

## 1.2.0 (2026-12-05)

Tested in game on an AzerothCore Playerbots server (rogue and warlock class chains, 2026-11-29 to 2026-12-05).
- Detection ring: a player is spotted only in the watcher's line of sight (no spotting through floors or walls).
- Marks under a ceiling (basements, ship decks, tower floors) lie on the floor of the origin, not on the floor above.
- A mark is anchored at its origin's floor (the caster's feet) and tilted only to the floor right around it (samples 3 yd out, any sample more than 1.5 yd off ignored). Before, a wall, step or crate near the shape's middle tilted or buried the whole mark. `.groundmark tilt 0|1` (flat / tilted) and `.groundmark debug 0|1` (a log line per mark) for testing.
- Marks go clear the moment their fill ends, on the client's own clock (a texture-weight step baked into the models; the sequence holds 10 s so the fill never loops). The client fades every destroyed object, so a server-side removal always showed the mark fading under the attack visual. Regenerate the models (`tools/telegraph_assets.py`) and rebuild the client patch.
- A melee boss's cone and line start under the boss, not at its edge (where its target stands).
- A melee or chasing boss stands still while its marks are down (the mark had stayed behind while it chased).
- `ground_telegraph_boss.yield_home`: a sparring boss walks home after yielding (template faction and npc flags back) instead of leaving.
- Boss attack `visual_mode` 6 (art): one kit at the cone's apex, turned along the cone, scaled by `visual_scale` (cone art such as the shockwave sweeps).
- Detection ring: `GroundTelegraph::AttachRing` / `DetachRing` / `SetSpotHandler`, ring creature 9530997 (display 99000, a blue static rim made by `tools/telegraph_assets.py --creature-base`), `.groundmark watch [radius] [detect]` / `.groundmark unwatch`. Spots stealthed players inside the ring; hidden while the watcher is stunned, confused, fleeing, in combat or dead.

## 1.1.1 (2026-11-28)

### Fixed
- The mark still showed under the first bursts of an attack visual (it was removed in the same server update as the
  hit). It is now removed `CLEAR_BEFORE_HIT_MS` (150 ms) before the hit and the visual. New API
  `GroundTelegraph::RemoveMs`; `HitMs` = `RemoveMs` + 150.

## 1.1.0 (2026-11-28)

Attack visuals and timing. Tested in game on an AzerothCore Playerbots server; compile-checked (`-fsyntax-only`, no PCH)
against azerothcore-wotlk master 65e5a98 (2026-11-28).

### Added
- **Attack visuals**: when an attack lands, a SpellVisualKit plays once on a set of invisible casters placed when the mark
  goes down. New `ground_telegraph_attack` columns `visual_kit`, `visual_mode` (0 by shape, 1 wave, 2 scatter,
  3 single, 4 ring, 5 spokes), `visual_scale`, `visual_spacing`, `visual_pace`, `visual_zoff`.
- **Spokes** (`visual_mode` 5, the default on donut and dance rings): radial lines of bursts across a ring, seed spokes
  first, then a wave both ways to the next seed.
- **`beam_spell`**: a no-damage visual spell cast when the attack lands: a beam to a caster at the far end of a line, or a
  missile onto each erupt mark, launched so it arrives on the hit.
- **`nova_kit`, `nova_scale`, `nova_zoff`**: one nova kit in the centre of each disc band of a dance or donut.
- API: `GroundTelegraph::FillMs`, `GroundTelegraph::HitMs` (the fill really drawn, from the grid) and `GroundTelegraph::Remove`
  (removes a mark at once, without the despawn fade).

### Changed
- Timing: the mark fills, disappears the moment the fill ends, and then the hit and its visual land. The boss lands each
  attack at `HitMs` of its first mark (1.0 used `delay_ms`, but the fill is the nearest duration in the grid, so a short
  delay drew a longer fill).
- The visual caster 9530999 flies (`creature_template_movement`, as the stock Invisible Stalker), so a kit below the
  ground (negative `visual_zoff`) still shows.
- GM command `.telegraph` renamed to **`.groundmark`** (it clashed with `.tele`).
- Bosses send no attack text (it spammed long fights).

### Removed
- Columns `visual_spell`, `say`, `text_type`, `interrupt_say`, `advice` (attack) and `advisor_entry` (boss). The
  migrations drop them; move a visual to `visual_kit` or `beam_spell`.

### Upgrading from 1.0
Pull, rebuild the worldserver, start it: the DB updater applies `2026_11_27_2330_ground_telegraph_kit_visuals.sql` and
`2026_11_27_2352_ground_telegraph_beams.sql` (conditional ALTERs, safe to run on a 1.0 database) and the updated base SQL.
The client patch is unchanged (kits are client data you add yourself; see "Attack visuals" in [docs/USAGE.md](docs/USAGE.md)).

## 1.0.0 (2026-11-24)

First release: projected ground marks (line, cone, nova, donut) that follow terrain and building floors, a growing fill,
the C++ API, the `.telegraph` GM command and the SQL-driven boss AI (`npc_ground_telegraph_boss`). The client art ships
as `patch-G.MPQ`; `GameObjectDisplayInfo.dbc` is built by each server from its own copy.
