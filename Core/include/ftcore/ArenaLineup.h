#pragma once

// Which arena enemy kinds an arena fight puts up ("route B"): a story step's own line-up when it carries one,
// else the zone's bosses, else the host's wave.
//
//   const ftcore::ArenaLineupPick pick = ftcore::pickArenaLineup(carry.lineup, zone.bosses, kHostWave,
//                                                                 arena.enemyIds, maxEnemies);
//   if (pick.refusal != ftcore::LineupRefusal::None) refuse the step, naming pick.missing
//   for (i < pick.count) slot i fights arena.enemies[pick.kind[i]]
//
// A step line-up (`stepKinds`: the roster ids, comma-separated, as lineupIds writes them) is the line-up, in order,
// duplicates kept, and the zone's bosses are not read. Any kind not in the arena table refuses the whole line-up
// (MissingKind, `missing` names it; an empty item counts as a missing kind with an empty name), and one longer than
// `maxEnemies` (or kMaxArenaEnemies) refuses (TooMany): no part of a step's line-up ever plays.
// With no step line-up: the zone's bosses, else the host wave; a kind not in the table, and any past the cap, is
// skipped (`skipped`, `missing` the first one not found); nothing found is Empty. No allocation.

#include "ftcore/Api.h"
#include "ftcore/ArenaFight.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

enum class LineupFrom : std::uint8_t { Step, ZoneBosses, HostWave };
enum class LineupRefusal : std::uint8_t { None, MissingKind, TooMany, Empty };

struct ArenaLineupPick {
    LineupFrom from = LineupFrom::HostWave;
    LineupRefusal refusal = LineupRefusal::None;
    std::array<std::uint8_t, kMaxArenaEnemies> kind{}; // indexes into the arena table's enemyIds, in line-up order
    std::uint8_t count = 0;
    std::uint8_t skipped = 0;  // kinds left out; only when from != Step
    std::string_view missing;  // the first kind not found (points into the input)
};

FTCORE_API ArenaLineupPick pickArenaLineup(std::string_view stepKinds, const std::vector<std::string>& zoneBosses,
                                           std::span<const char* const> hostWave, const std::vector<std::string>& tableIds,
                                           std::size_t maxEnemies);

// "none", "missing kind", "too many", "empty".
FTCORE_API std::string_view lineupRefusalName(LineupRefusal refusal);

// An arena fight's later waves as carried (Encounter.h waveIds: line-ups joined by ';'): how many (0 for an empty or
// all-blank string), and the k-th (0-based) as a step line-up for pickArenaLineup, spaces trimmed; "" past the last.
// No allocation.
FTCORE_API std::size_t lineupWaveCount(std::string_view waves);
FTCORE_API std::string_view lineupWave(std::string_view waves, std::size_t k);

} // namespace ftcore
