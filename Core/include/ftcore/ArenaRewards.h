#pragma once

// What an arena win pays: the party's xp and gold (Progression.h), and, for a fight in the Lattice, the Lattice lead's
// licence xp (LicenceRating.h).
//
//   const ftcore::Reward r = ftcore::arenaWinReward(roster, *row);           // a won story arena fight
//   ftcore::award(progress, r);
//   ftcore::LicenceFight f;
//   if (ftcore::licenceFightFor(encounters, worlds, row->fight, f)) ftcore::awardLicence(licence, f);
//
// * A story arena fight pays its row's line-up exactly as a Turns win pays it (encounterReward: the line-up at the
//   row's tier). Its later waves pay nothing more: the level curve is set, and tested, on one line-up a fight.
// * A field patrol pays one of each of its kinds at tier 0, xp and gold only (no drops: drops come from story fights).
// * The licence pays on the Lattice's arena fights (worlds.json puts the fight's scene in kLicenceWorld): the fight's
//   pacing target runs from Rating 1 at the world's first arena fight to kMaxRating at its last, in table order (the
//   story's order), and its kind is Boss for a boss script, Elite for a special fight's rule, else Standard.
// Nothing here allocates.

#include "ftcore/Api.h"
#include "ftcore/LicenceRating.h"
#include "ftcore/Progression.h"

#include <string_view>

namespace ftcore {

struct EnemyRoster;
struct EncounterEntry;
struct EncounterTable;
struct FieldPatrolRow;
struct WorldTable;

// The world whose arena fights pay licence xp.
inline constexpr std::string_view kLicenceWorld = "lattice";

// A won story arena fight's pay: encounterReward of the row's line-up.
FTCORE_API Reward arenaWinReward(const EnemyRoster& roster, const EncounterEntry& row);
// A won field patrol's pay: the sum of its kinds' xp and gold in the roster (a kind the roster lacks pays nothing).
FTCORE_API Reward patrolWinReward(const EnemyRoster& roster, const FieldPatrolRow& row);

struct LicenceFight {
    int target = 1;                            // the fight's pacing Rating, 1..kMaxRating
    FightXpKind kind = FightXpKind::Standard;  // by the row: Boss, Elite (a rule) or Standard
    int index = 0;                             // its place among the world's arena fights, from 0
    int count = 0;                             // the world's arena fights
};

// True, with `out` set, when `fight` names an arena row (with a fight id) in a kLicenceWorld scene; false otherwise
// (`out` untouched).
FTCORE_API bool licenceFightFor(const EncounterTable& table, const WorldTable& worlds, std::string_view fight,
                                LicenceFight& out);

struct LicenceGain {
    int xp = 0; // gained (0 once capped)
    int ratingBefore = 1;
    int ratingAfter = 1;
};

// Pays `fight` into `licence` (fightXp at the licence's Rating going in).
FTCORE_API LicenceGain awardLicence(LicenceRating& licence, const LicenceFight& fight);

} // namespace ftcore
