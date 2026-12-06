#pragma once

// A world's water by rule: its bodies (rows of exact kind "water" in the world's boxes table), each split into
// reaches at weirs or gates, a surface level for each reach in each story state, and the swim and dive volumes. A
// world sends one water file (strict JSON, private to its build, passed to -run=FTBuildMassingWorld by path).
//
//   ftcore::WaterFile file;
//   if (!ftcore::parseWaterFile(text, file, &error)) ...;                       // allocates: at load
//   std::vector<std::string> faults;
//   if (!ftcore::checkWaterFile(file, boxes, faults)) ...;                      // build time
//   const double z = ftcore::waterLevel(file, reach, state);                      // no allocation
//   ftcore::WaterBodies set;
//   ftcore::waterFileBodies(file, boxes, state, set, &error);                     // the director's rows
//
// The water file:
//   { "world": "name", "states": ["s1", ...],
//     "bodies":  [ { "id": "b", "kind": "still|flowing|sea", "rows": ["row id", ...] } ],
//     "reaches": [ { "id": "r", "body": "b", "rows": [...], "bedZ": -3, "wallTopZ": 1.5,
//                    "levels": { "s1": 0, ... }, "downstream": "r2" } ],
//     "volumes": [ { "id": "v", "kind": "swim|dive", "rows": [...], "deepAllowed": false,
//                    "startPost": [x, y, z], "onlyEntry": "row id", "exits": [[x, y], [x, y, topZ], ...],
//                    "circle": [x, y, r], "wayOutException": "reason" } ] }
//   A volume's own exit [x, y] is a ladder or a flight of steps down to its bed: it meets every level. [x, y, topZ] is
//   an edge stepped out over: it meets a level only when topZ <= level + kWaterLowWallM.
//   Keys starting with '_' are notes; an unknown key, a value of the wrong type or out of range, a name used twice
//   and a reference to a name that isn't there are refused by the reader with their path.
//
// checkWaterFile, against the boxes table (each fault names its path):
//   - every row named is in the table and of exact kind "water", and no list names a row twice;
//   - each body has a reach; each of a body's rows lies in exactly one of its reaches, and a reach names only its
//     body's rows;
//   - each reach has a level in every state, with bedZ < level <= wallTopZ, or null: dry in that state (no plane,
//     and the state's other checks skip it);
//   - a reach's downstream reach is of the same body and never higher than it, in any state both are wet; no loop;
//   - each volume's rows lie in one body; a dive has a startPost inside one of its rows, at or above that row's reach
//     level; a swim has none;
//   - onlyEntry is a row of the table that touches the volume: the volume's water is entered only from that row.
//     Other water rows may touch the volume (it is not sealed by this check);
//   - a dive's circle (centre and radius, m) lies inside its rows' bounds, and its startPost inside the circle;
//   - every swim and dive has a way out within kWaterWayOutM of every point (waterWayOut), except a volume with a
//     wayOutException: its ways out are exactly its own exits (no ladders are laid on its walls, and its walls are no
//     way out), it has at least one, each meets the level in every state it is wet, and every point of its water
//     reaches one by open water (waterSwimReach: no pocket cut off, every exit within kWaterExitSnapM of open water);
//     an excepted dive instead reaches open air from every point (waterDiveAir), and its surface is its swim's.
//
// The footprints: a row is its box (centre, sizes, turned by rot). The way-out check reads each row's axis-aligned
// bounds, which are exact for a row turned by a multiple of 90 degrees; a row turned otherwise is refused there. A
// volume's own exits (pontoons, stairs) are ways out too.

#include "ftcore/Api.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

struct MassingBox;
class WaterBodies;

inline constexpr std::size_t kWaterFileStatesMax = 8;
inline constexpr double kWaterWayOutM = 25.0;    // m: the farthest a swimmer may be from a way out
inline constexpr double kWaterLowWallM = 0.5;    // m: a wall top no higher than level + this is climbed out of
inline constexpr double kWaterLadderEveryM = 30.0;
inline constexpr double kWaterTouchM = 0.05;     // m: rows this near each other touch
inline constexpr double kWaterExitSnapM = 5.0;   // m: a way out seeds the swim from open water this near it

enum class WaterFileKind : std::uint8_t { Still, Flowing, Sea };

struct WaterFileBody {
    std::string id;
    WaterFileKind kind = WaterFileKind::Still;
    std::vector<std::string> rows;
};

struct WaterReach {
    std::string id;
    int body = -1;
    std::vector<std::string> rows;
    double bedZ = 0.0, wallTopZ = 0.0;
    std::array<double, kWaterFileStatesMax> level{};
    std::uint8_t dry = 0; // bit s: no water in state s (a null level)
    int downstream = -1; // a reach index, or -1
};

struct WaterVolume {
    std::string id;
    bool dive = false;
    std::vector<std::string> rows;
    bool deepAllowed = false;
    bool hasPost = false;
    std::array<double, 3> post{};
    std::string onlyEntry; // empty: none
    std::vector<std::array<double, 3>> exits; // its own ways out: x, y, and topZ (NaN: a ladder or steps)
    std::string wayOutException; // non-empty: the 25 m check is waived for this volume, for this reason
    bool hasCircle = false;
    std::array<double, 3> circle{}; // x, y, r: a dive's area within its rows
};

struct WaterFile {
    std::string world;
    std::vector<std::string> states;
    std::vector<WaterFileBody> bodies;
    std::vector<WaterReach> reaches;
    std::vector<WaterVolume> volumes;

    FTCORE_API int stateIndex(std::string_view name) const;
    FTCORE_API int reachIndex(std::string_view id) const;
    // The reach that holds this row, or -1.
    FTCORE_API int reachOfRow(std::string_view row) const;
};

// On failure `out` is left empty and *error names the first problem with its path.
FTCORE_API bool parseWaterFile(std::string_view json, WaterFile& out, std::string* error = nullptr);

// The checks above. Appends one line per fault; true when there are none. Allocates (build time).
FTCORE_API bool checkWaterFile(const WaterFile& file, const std::vector<MassingBox>& boxes, std::vector<std::string>& faults);

// The reach's surface in the state (its index); the reach's state-0 level for a state out of range; NaN where the
// reach is dry in that state. No allocation.
FTCORE_API double waterLevel(const WaterFile& file, int reach, int state);

// Whether a plan point lies in the box (its edge included), turned by its rot.
FTCORE_API bool waterRowCovers(const MassingBox& box, double x, double y);

struct WaterWayOut {
    double worst = 0.0;      // m: the farthest any water cell is from a way out
    double worstX = 0.0, worstY = 0.0;
    std::size_t ladders = 0; // ladders laid on high walls
    std::size_t exits = 0;   // ways out counted (ladder feet, and points along low walls)
};

// The way-out check for one volume in a state: the volume's rows (a dive with a circle: each row cut to the circle's
// bounding square, where the swimmer comes up) read on a `cell` m grid; its
// edges that are not shared with another of its rows are walls. A wall whose reach's wallTopZ is no more than
// level + kWaterLowWallM is a way out all along it (a point every `cell` m); a higher wall gets a ladder every
// kWaterLadderEveryM along it (at least one, at its middle). With no way out at all, worst is infinite. False (error
// set) on a turned row or a missing row.
FTCORE_API bool waterWayOut(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state,
                            double cell, WaterWayOut& out, std::string* error = nullptr);

// The surface swim over open water for one volume in a state: its rows read on a `cell` m grid, less every cell under
// a box of another kind that stands out of the water there (z1 over the level and z0 under it); each own exit and
// each wall way out (as waterWayOut lays them; an excepted volume's own exits only) seeds the nearest open cell within
// kWaterExitSnapM; the swim's distance runs by 8-neighbour steps through open water, round solids, never cutting a
// solid's corner. Allocates (build time).
struct WaterSwimReach {
    std::size_t cells = 0;       // open water cells read
    std::size_t unreachable = 0; // cells no way out is reached from (a pocket cut off)
    double farthest = 0.0;       // m: the longest swim from a reachable cell to its nearest way out
    double farX = 0.0, farY = 0.0;
    std::size_t exits = 0;  // ways out counted
    std::size_t seeded = 0; // of them, those with open water within kWaterExitSnapM
};
FTCORE_API bool waterSwimReach(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                                WaterSwimReach& out, std::string* error = nullptr);

// A dive's air: from every cell of the dive (its rows, cut to its circle's square), the swim to open air. A cell is
// open air when no box of another kind stands through the surface over it (z0 under the level, z1 over it); a cell
// is passable under water unless a box of another kind stands up from within 1 m of the bed there. The distance is
// the column (level - bedZ of its reach) plus the swim under water to the nearest open-air cell, by 8-neighbour steps:
// an upper bound of the swim from the deepest point. The time against breath is the caller's, from the swim tuning.
// Allocates (build time).
struct WaterDiveAir {
    std::size_t cells = 0;
    std::size_t noAir = 0;    // cells from which no open air is reached
    std::size_t roofed = 0;   // cells under a box standing through the surface
    double farthest = 0.0;    // m: the longest swim to open air (column included)
    double farX = 0.0, farY = 0.0;
};
FTCORE_API bool waterDiveAir(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                             WaterDiveAir& out, std::string* error = nullptr);

// The director's rows for a state: one WaterBody (a box at its reach's level over its bedZ) per reach row, the kind
// still -> Lake, flowing -> Canal, sea -> Sea, none for a reach dry in that state; dived where a dive volume with
// deepAllowed holds the row, its dive area the volume's circle's bounding square, or the row when it has none. False
// (error set, nothing added) when a row is missing or the set would pass kWaterMaxBodies.
FTCORE_API bool waterFileBodies(const WaterFile& file, const std::vector<MassingBox>& boxes, int state, WaterBodies& out,
                                std::string* error = nullptr);

} // namespace ftcore
