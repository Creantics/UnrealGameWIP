#pragma once

// Which enemies a story fight puts up: Data/Battle/enemies.json (the enemy roster: ids, stats,
// skills) and Data/Battle/encounters.json (scene id + gameplay beat index + plan step index -> a
// line-up of enemy ids, with a default line-up for every fight not listed).
//
//   ftcore::EnemyRoster roster;
//   ftcore::EncounterTable table;
//   std::string error;
//   if (!ftcore::importEnemyRoster(enemiesText, roster, &error)) ...;
//   if (!ftcore::importEncounterTable(encountersText, roster, table, &error)) ...;
//   const ftcore::EncounterLineup& lineup = table.find(sceneId, beat, step); // the default when not listed
//   std::vector<ftcore::Combatant> enemies;
//   ftcore::makeEnemies(roster, lineup, enemies);                             // allocates: at battle set-up
//
// Both files carry ids and numbers only: no story text. Loading allocates; find() does not.
//
// enemies.json:
//   { "version": 1, "enemies": [
//       { "id": "brute", "name": "Brute", "stats": { "maxHp": 260, "attack": 18, "defense": 6, "speed": 8, "technique": 8 },
//         "skills": [ { "id": "slam", "name": "Slam", "power": 1.3, "notes": 3, "difficulty": 1.0 } ] } ] }
//   Skill keys: id, name, apCost, apGain (default 0), targeting ("single" default, "all", "back":
//   an enemy move at the last living party member, or "front": at the first, see Targeting), power, notes, difficulty, hits,
//   torn and tellId (Battle.h, ReadCards.h). Stats keys default to the Stats defaults. `name`
//   defaults to the id. `child` (optional, default false) marks a roster entry that is a child
//   (Combatant::child): fighting on the party's side, no one Intercepts a hit aimed at it.
//   `reward` (optional, each part 0..100000, default 0) is what beating the enemy pays:
//     "reward": { "xp": 20, "gold": 12, "items": [ { "id": "bandage_roll", "count": 1 } ] }
//   `items` (optional) are the item drops: at most kMaxEnemyDrops entries, each an `id` (see
//   validItemId; a test checks that Data/Battle/items.json has it) and a `count` (1..kMaxItemStack,
//   default 1), and an id may be listed once.
//   `hits` is the attack timeline the defender answers on an enemy turn (see DefenceTimeline.h):
//     "hits": [ { "at": 0.9, "tell": 0.4 }, { "at": 1.5, "tell": 0.4, "weight": 2, "jumpable": true } ]
//   1..8 hits, `at` seconds after the banner (0 < at <= 30, strictly increasing, required); `tell`
//   (0..2, default 0.4) and `telegraph` (0..10, default 0) seconds before impact, neither longer
//   than `at`; `weight` (> 0, default 1) is the hit's share of the skill's damage; `jumpable`
//   (default false). A skill without `hits` gets one default hit 1.2 s after its banner.
//   `phases` (optional, 1..kMaxEnemyPhases) are the stages of the enemy's fight and the skill
//   pattern of each (see EnemyPhase in CombatTypes.h); without it the enemy cycles its skills:
//     "phases": [ { "pattern": ["hammer", "decree"] },
//                 { "below": 0.6, "label": "Overdrive", "pattern": ["rally", "hammer"], "attack": 10 },
//                 { "below": 0.25, "label": "Last Stand", "pattern": ["verdict", "rally", "hammer"], "loop": 1,
//                   "heal": 10 } ]
//   `pattern` is 1..kMaxPatternSteps skill ids (required); `loop` (0..length-1, default 0) is where
//   the pattern starts again after its last step. `below` (a fraction of max HP, 0 < below < 1) is
//   required on every phase but the first, which has none, and falls from phase to phase. `label`
//   (up to kPhaseLabelCapacity - 1 bytes, default empty) is the banner when the phase begins.
//   `attack` (0..kMaxPhaseAttackPercent) is the percent added to the enemy's battle-start attack
//   while the phase holds; `heal` (0..100) the percent of max HP it heals on entering. Both default 0.
// encounters.json:
//   { "version": 1, "default": { "enemies": ["brute", "shade"] },
//     "encounters": [ { "scene": "SC-X", "beat": 4, "step": 0, "enemies": ["shade"] } ] }
//   `step` defaults to 0. `combat` (optional: "rhythm", "arena" or "beat", see CombatKind.h) is the
//   system the fight plays; without it the fight is a Turns fight (CombatKind::Rhythm). The "default" block
//   may name a `combat` and, with "arena", a `stage`: every fight with no row of its own then wants that system
//   (combatFor), the stage being the fallback stage of an arena fight with no world (FightRoute.h); without them
//   it is a Turns fight, as before. `tier` (0..9, default 0; "default" takes one too) toughens the line-up:
//   each tier adds kTierHpPercent of the base max HP and kTierAttackPercent of the base attack to
//   every enemy in it (see
//   makeEnemies). An unknown enemy id, a duplicate (scene, beat, step), an empty line-up or one of
//   more than kMaxLineupEnemies is an error; unknown keys are warnings.
//   `stage` (optional, only with "combat": "arena") names an arena stage in Data/Battle/arenas.json
//   (lower-case letters, digits and _): the fight plays on that stage (the Demo_Arena map) with the
//   line-up's enemy ids as arena enemy kinds, instead of in the scene's district of its world.
//   `demos` (optional) are line-ups no story step plays, for the demo maps, each with an `id` (lower-case
//   letters, digits and _, unique), `enemies` and `tier`:
//     "demos": [ { "id": "turns", "enemies": ["brute", "shade"] } ]
//   `fight` (optional) keys a row by the fight's own id (lower-case letters, digits and _, unique), as a gameplay
//   beat's `fight` param names it, in place of (scene, beat, step): such a row takes no `beat` and no `step`, so
//   rows stay matched when a scene's beats shift:
//     { "scene": "p03", "fight": "p03_f1", "combat": "arena", "enemies": ["brute"] }

#include "ftcore/FightRules.h"
#include "ftcore/Api.h"
#include "ftcore/CombatKind.h"
#include "ftcore/CombatTypes.h"
#include "ftcore/Progression.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

struct EnemyDef {
    std::string id;
    std::string name;
    Stats stats;
    std::vector<std::string> skillIds; // parallel to skills
    std::vector<Skill> skills;
    Reward reward; // what beating it pays (see Progression.h)
    EnemyPhases phases;
    bool child = false; // Combatant::child
};

struct EnemyRoster {
    std::vector<EnemyDef> enemies;
    // Index of the enemy with that id, or -1. No allocation.
    FTCORE_API int find(std::string_view id) const;
};

// Percent of an enemy's base max HP and of its base attack that each tier adds. Tiers keep pace
// with the party's levels (see Progression.h): a typical player ends a late fight with about half
// their HP, and a novice wins the fights up to tier 5.
inline constexpr int kTierHpPercent = 10;
inline constexpr int kTierAttackPercent = 11;
inline constexpr int kMaxTier = 9;
// An enemy's poise ("poise" in its stats; optional, 0 = never staggered). Not scaled by tier.
inline constexpr int kMaxPoise = 1000;
// The most enemies one line-up holds (the battle HUD and stage have room for this many).
inline constexpr std::size_t kMaxLineupEnemies = 5;
// The most waves after the first one fight holds (`"waves"`): a line-up longer than kMaxLineupEnemies plays as waves.
inline constexpr std::size_t kMaxFightWaves = 3;

struct EncounterLineup {
    std::vector<std::uint32_t> enemies; // indices into the roster, in line-up order
    int tier = 0;                       // 0..kMaxTier; later fights are a bit tougher
};

struct EncounterEntry {
    std::string scene;
    std::string fight; // the fight's id; empty: the row is keyed by (scene, beat, step)
    std::uint32_t beat = 0, step = 0;
    EncounterLineup lineup;
    CombatKind combat = CombatKind::Rhythm; // the system it plays; Turns unless tagged
    std::string stage;                      // an arena fight's stage (arenas.json zone id); empty: in-world
    // A second stage after this one (`"then": "beat"`, arena rows only): the Beat stage on the Beat map, with the
    // arena win as its checkpoint (FightRoute.h fightStageAfter). A world final or the game's final.
    bool hasThen = false;
    CombatKind thenCombat = CombatKind::Beat;
    // The boss script this arena fight plays (`"boss": "<id>"`: Data/Battle/boss_script/<id>.json, BossScript.h);
    // empty: a fight with no boss script. An id of a-z, 0-9 and _, up to 15 characters.
    std::string boss;
    // A special fight's own rule (`"rule": { "kind": "bout", "hits": 12 }`, FightRules.h): bout, hold, protect, race,
    // by_hand or siege; kind None for a plain fight. Arena rows only.
    FightRuleDef rule{};
    // The waves after the first (`"waves": [["brute", "brute"], ["maw_pup"]]`, arena rows only): each a line-up of
    // 1..kMaxLineupEnemies at the row's tier, at most kMaxFightWaves. The next comes in when the last one's foes are all
    // down; the fight is won when the last wave is. Refused on a boss fight (its script's line-up), and on a hold or a
    // bout (their foes stay up to the end). Empty: one wave, the row's enemies.
    std::vector<EncounterLineup> waves;
    // An Unwritten offer in this fight (`"hallucination": true`, arena rows only; Hallucination.h): one offer of the
    // active lead's tragedies may open while it plays. false: none.
    bool hallucination = false;
};

// A line-up no story step plays (a demo map's fight), by id.
struct DemoLineup {
    std::string id;
    EncounterLineup lineup;
};

struct EncounterTable {
    EncounterLineup fallback; // the "default" line-up
    CombatKind fallbackCombat = CombatKind::Rhythm; // the "default" block's `combat`; Turns when it names none
    bool fallbackTagged = false;                    // the "default" block names a `combat`
    std::string fallbackStage;                      // its `stage` (arena only); empty: none
    std::vector<EncounterEntry> entries;
    std::vector<DemoLineup> demos;

    // The demo line-up with that id, or nullptr. No allocation.
    FTCORE_API const EncounterLineup* findDemo(std::string_view id) const;

    // The entry for (scene, beat, step) among the rows with no fight id, or nullptr. No allocation.
    FTCORE_API const EncounterEntry* findEntry(std::string_view scene, std::uint32_t beat, std::uint32_t step) const;
    // The entry whose fight id is `fight`, or nullptr (also for an empty id). No allocation.
    FTCORE_API const EncounterEntry* findFight(std::string_view fight) const;
    // The fight id's entry when `fight` names one, else the (scene, beat, step) entry, else nullptr. No allocation.
    FTCORE_API const EncounterEntry* findFor(std::string_view fight, std::string_view scene, std::uint32_t beat,
                                             std::uint32_t step) const;
    // The line-up for (scene, beat, step): the entry's, else the default. No allocation.
    FTCORE_API const EncounterLineup& find(std::string_view scene, std::uint32_t beat, std::uint32_t step) const;
    // The system the fight at (scene, beat, step) plays: the entry's `combat`, else the default block's
    // (fallbackCombat: Rhythm, Turns, when it names none). No allocation.
    FTCORE_API CombatKind combatFor(std::string_view scene, std::uint32_t beat, std::uint32_t step) const;
    // As above, the fight id's entry first (findFor). No allocation.
    FTCORE_API CombatKind combatFor(std::string_view fight, std::string_view scene, std::uint32_t beat,
                                    std::uint32_t step) const;
};

struct ArenaZoneTable;

// Every stage the table names (the default block's and each row's) is a zone of `zones` (arenas.json). On
// failure *error lists each unknown stage with its path, one per line.
FTCORE_API bool encounterStagesKnown(const EncounterTable& table, const ArenaZoneTable& zones, std::string* error = nullptr);

// On failure `out` is empty and *error lists each problem with its path, one per line.
FTCORE_API bool importEnemyRoster(std::string_view json, EnemyRoster& out, std::string* error = nullptr,
                                  std::vector<std::string>* warnings = nullptr);
// Enemy ids are resolved against `roster`.
FTCORE_API bool importEncounterTable(std::string_view json, const EnemyRoster& roster, EncounterTable& out,
                                     std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);

// The line-up as battle combatants (Team::Enemies, full HP, the line-up's tier applied to max HP and
// attack). Replaces `out`. Allocates.
FTCORE_API void makeEnemies(const EnemyRoster& roster, const EncounterLineup& lineup, std::vector<Combatant>& out);

// A staged arena fight's line-up as the roster's enemy ids, comma-separated, in line-up order (what the arena
// screen reads). False, with out empty, when the line-up is empty or any index is outside the roster: such a
// fight must not play. Allocates: at routing.
FTCORE_API bool lineupIds(const EnemyRoster& roster, const EncounterLineup& lineup, std::string& out);

// An arena fight's later waves, each as lineupIds writes it, joined by ';' ("brute,brute;maw_pup"); empty, and true,
// for none. False, with out empty, when a wave is empty or any index is outside the roster. Allocates: at routing.
FTCORE_API bool waveIds(const EnemyRoster& roster, const std::vector<EncounterLineup>& waves, std::string& out);

// A gameplay beat's `fight` param holds its battle steps' fight ids, comma-separated, in step order
// ("p03_f1" or "p09_f1, p09_f2"). The id of its `ordinal`-th battle step (0-based), spaces trimmed; "" when the
// param has no such item. No allocation.
FTCORE_API std::string_view fightIdAt(std::string_view fightParam, std::uint32_t ordinal);

} // namespace ftcore
