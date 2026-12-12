#pragma once

// Where a story fight plays, decided in one pure function, so no fight ever falls silently to the old Turns
// screen.
//
//   const ftcore::FightWant want = ftcore::fightWant(encounters, fightId, scene, beat, step);
//   const ftcore::FightRoute route = ftcore::routeFight(want, hasStage, placed, arenaMapBuilt, beatMapBuilt, lineupOk);
//   switch (route.where) { case FightWhere::Stage: ... case FightWhere::Refuse: log fightWhyText(route.why) ... }
//
// The rule:
//   - a fight with no row of its own and no `combat` in the table's default block is refused (NoRow): it never
//     plays Turns by default;
//   - Turns (BattleDemo) only when the fight's row, or the default block, says "rhythm";
//   - Beat on the Beat map, refused when that map isn't built;
//   - Arena: refused when its line-up does not resolve; on its row's stage when it names one; else in the
//     scene's world when the scene is placed in a built world; else on the default stage (the default block's
//     `stage`, else the arena zones' default), the two reasons (no world for the scene, the world's map not
//     built) kept apart; refused when the arena map it needs isn't built.
// No allocation.

#include "ftcore/Api.h"
#include "ftcore/CombatKind.h"
#include "ftcore/Encounter.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace ftcore {

// What a fight's data asks for.
struct FightWant {
    CombatKind combat = CombatKind::Rhythm;
    bool known = false;                    // a row of its own, or a default block that names a `combat`
    const EncounterEntry* entry = nullptr; // its row; nullptr when the default block stands in

    // The row names a stage (routeFight's `hasStage`). The default block's stage is only the fallback stage.
    bool hasStage() const { return entry && !entry->stage.empty(); }
};

// The fight id's row, else the (scene, beat, step) row, else the default block when it names a combat.
FTCORE_API FightWant fightWant(const EncounterTable& table, std::string_view fight, std::string_view scene,
                               std::uint32_t beat, std::uint32_t step);

// The scene's placement for an in-world fight.
enum class FightPlaced : std::uint8_t {
    NoWorld,  // the scene has no world row
    NotBuilt, // its world's map isn't built
    Placed,   // its world's map is built: the fight plays there
};

enum class FightWhere : std::uint8_t {
    Stage,      // the arena map, on a stage (the row's, else the default one)
    InWorld,    // the arena system in the scene's world
    BeatMap,    // the Beat map
    BattleDemo, // the old Turns screen: only for a fight whose data says "rhythm"
    Refuse,     // nothing plays; the step returns to the story with one log line
};

enum class FightWhy : std::uint8_t {
    None,
    RowSaysRhythm,     // BattleDemo: the data says "rhythm"
    NoRow,             // Refuse: no row and no default combat
    LineupRefused,     // Refuse: the line-up does not resolve to arena kinds
    NoArenaMap,        // Refuse: the arena map isn't built
    NoBeatMap,         // Refuse: the Beat map isn't built
    NoWorldStage,      // Stage: the scene has no world, so the default stage
    NotBuiltStage,     // Stage: the scene's world map isn't built, so the default stage
};

struct FightRoute {
    CombatKind combat = CombatKind::Rhythm;
    FightWhere where = FightWhere::Refuse;
    FightWhy why = FightWhy::None;
};

FTCORE_API FightRoute routeFight(const FightWant& wanted, bool hasStage, FightPlaced placed, bool arenaMapBuilt,
                                 bool beatMapBuilt, bool lineupOk);

// A fight in stages: a row with `then` plays its own combat (the arena stage), then the `then` combat (the Beat
// stage on the Beat map). The stage index lives outside the step's carry, so a lost later stage reopens itself and
// never the stage already won: the win is a checkpoint. No allocation.
//
//   const FightWant at = fightWantAtStage(want, stage);          // route this one with routeFight
//   if (fightStageAfter(fight, won, stage, fightStageCount(want)) == FightStageNext::NextStage) ++stage; // same step
//
// The stages of a fight: 2 when its row names a `then`, else 1.
inline std::uint8_t fightStageCount(const FightWant& wanted) { return wanted.entry && wanted.entry->hasThen ? 2 : 1; }

// The want for one stage: stage 0 is the row's own combat, stage 1 its `then`. A stage past the last plays the last.
inline FightWant fightWantAtStage(FightWant wanted, std::uint8_t stage) {
    if (stage > 0 && wanted.entry && wanted.entry->hasThen) wanted.combat = wanted.entry->thenCombat;
    return wanted;
}

enum class FightStageNext : std::uint8_t {
    Finish,    // the step ends as a one-stage fight does (judgeStep decides: advance, retry, branch)
    NextStage, // the same step opens again on its next stage; the stage just won is kept
};

// After one stage of a fight step comes back done: a won stage with another after it opens that one; anything else
// (a loss, the last stage, a step that is no fight) finishes as before, so a lost stage retries only itself.
inline FightStageNext fightStageAfter(bool fight, bool won, std::uint8_t stage, std::uint8_t count) {
    return fight && won && static_cast<unsigned>(stage) + 1u < count ? FightStageNext::NextStage : FightStageNext::Finish;
}

// "stage", "in world", "beat map", "battle demo", "refuse".
FTCORE_API std::string_view fightWhereName(FightWhere where);
// A short reason for a log line ("" for None).
FTCORE_API std::string_view fightWhyText(FightWhy why);

class StoryDatabase;
struct WorldTable;

// The whole story's fights, checked before play: every battle step of every gameplay beat names a fight id (its
// beat's `fight` param, fightIdAt), that id has a row, the row's combat is arena or beat, and an arena row with no
// stage is in a scene that `worlds` places; a beat with more fight ids than battle steps is a problem too. One line
// per problem, ids only, is appended to `report`. Returns true when there is none. It does not catch an extra row
// no step names, or two rows in the wrong order (the roster reconciliation does). Allocates.
FTCORE_API bool checkStoryFights(const StoryDatabase& db, const EncounterTable& encounters, const WorldTable& worlds,
                                 std::string& report);

struct FactRegistry;

// The story folder's own registry (story_facts.csv and story_tuning.json beside story.json) against its scenes: the
// story state opens only scenes the registry lists, and a fight in a scene it cannot open plays unbound (its result
// neither retries nor sets a flag). Every scene of `db` must be in the registry's scene list; an empty registry (none
// in the folder) fails for every scene. One line per problem, ids only, is appended to `report`. Allocates.
FTCORE_API bool checkStoryRegistry(const StoryDatabase& db, const FactRegistry& registry, std::string& report);

} // namespace ftcore
