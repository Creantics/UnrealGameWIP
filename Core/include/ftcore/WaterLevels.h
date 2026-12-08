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
//                    "circle": [x, y, r], "wayOutException": "reason", "states": ["s1", ...] } ] }
//   A volume's own exit [x, y] is a ladder or a flight of steps down to its bed: it meets every level. [x, y, topZ] is
//   an edge stepped out over: it meets a level only when level - kWaterSwimExit <= topZ <= level + kWaterLowWallM
//   (deeper, a swimmer keeps swimming over it).
//   A volume's "states" (optional; one or more of the file's states, none twice) are the states it is live in: in any
//   other it is not checked, lays no ladders, reads as dry to waterWayOut, waterSwimReach and waterDiveAir, and marks
//   no row swimDeep. Without the key a volume is live in every state.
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
//   - the volume checks below run only in the states the volume is live in;
//   - every swim and dive has a way out within kWaterWayOutM of every point by open water (waterWayOut), except a volume with a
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

// The ladder rule, a ladder's top. A ladder at foot P (in the water at the wall),
// facing out along n where known:
//   - rows first: built solids whose footprint lies within kWaterLadderReachM of P, nearest first (those within
//     kWaterLadderTieM of each other read together). For a row (the wall), the top point T is its nearest footprint
//     point to P pushed kWaterLadderPushM on (along n when P is within 0.05 m of the row, else from P towards that
//     point). The column at T gives the top: the highest solid top there from level - kWaterLadderUnderM up to the
//     wall's top at T + kWaterLadderOverWallM, and never over level + the world's cap, on a solid that may hold a
//     top, with kWaterLadderStandM clear over it (no other solid in the column with its top over it and its bottom
//     under it + kWaterLadderStandM: a laid ladder stands the player at T);
//   - first, a ladder facing out along n moves out of the water's edge (against n) from under an overhang. Each move,
//     at most kWaterLadderMovesMax: if a solid more than kWaterLadderInsideM inside whose plan P stands has its bottom
//     over the level (an overhang), P moves to that solid's edge plus kWaterLadderOutM; else if such a solid stands
//     through the surface (its bottom at or under the level and its top at or over it: a face), P steps out of it the
//     same way; else the moves end. P ends at its last overhang move: a face step that no overhang move follows is not
//     kept. A foot still under an overhang or in a face after the last move is at the limit. An own exit is not moved.
//     Given the ladder's own water (a laid ladder: its volume's), a move whose end is outside it is not taken, nor any
//     after it: P stays at the last overhang move taken, or as given;
//   - the climb is clear: no solid, the wall's own row too, stands over the water at the foot (read kWaterLadderFootNearM and
//     kWaterLadderFootFarM back from P, against the push) with its bottom over the level and under the top +
//     kWaterLadderStandM (the standing capsule's height: room to climb onto the top). A read
//     more than kWaterLadderInsideM inside a face is not over water: nothing refuses there;
//   - the climb lands: of the game climb's top points kWaterLadderLandM past the face (the row's nearest point, or the
//     ground's point), along the push, at least one has kWaterLadderStandM clear over the top: no solid but the top's
//     own row covering it with its top over the top and its bottom under the top + kWaterLadderStandM;
//   - of the rows read together, the lowest qualifying top;
//   - no row serves: the ground, out from P every kWaterLadderGroundStepM to kWaterLadderReachM, at every angle: a
//     point under no solid or cover with its ground in [level - kWaterLadderUnderM, level + the cap], its T
//     (pushed kWaterLadderPushM on along the angle) the same, with a clear climb that lands. None: no top, and no
//     ladder there.
inline constexpr double kWaterLadderReachM = 5.0;
inline constexpr double kWaterLadderTieM = 0.01;
inline constexpr double kWaterLadderPushM = 0.53;    // m: the capsule's radius 0.34 and a 0.19 m step on
inline constexpr double kWaterLadderUnderM = 0.7;
inline constexpr double kWaterLadderOverWallM = 0.3;
inline constexpr double kWaterLadderCapM = 9.5;      // m: the climb's cap over the level, unless the world sets one
inline constexpr double kWaterLadderFootNearM = 0.05;
inline constexpr double kWaterLadderFootFarM = 0.34;
inline constexpr double kWaterLadderGroundStepM = 0.25;
inline constexpr double kWaterLadderInsideM = 0.01;  // m: a point this far inside a plan stands under it
inline constexpr double kWaterLadderOutM = 0.05;     // m: a moved foot stands this far past the edge
inline constexpr int kWaterLadderMovesMax = 4;
inline constexpr double kWaterLadderStandM = 1.76;   // m: the standing capsule's height (half height 0.88)
// m past the face: the game climb's top points (the capsule's radius 0.34, and 0.12, 0.55 and 0.95 on)
inline constexpr std::array<double, 3> kWaterLadderLandM = {0.46, 0.89, 1.29};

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
    std::uint8_t live = 0xFF;       // bit s: live in state s (the "states" key; all without it)

    bool liveIn(int state) const { return state >= 0 && state < static_cast<int>(kWaterFileStatesMax) && ((live >> state) & 1u) != 0; }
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

// A built row as the build stands it, for the ladder rule: its footprint (centre, half sizes along its own u and w, turned
// by rot), and its bottom and top at the corners (-u,-w), (+u,-w), (+u,+w), (-u,+w), read in between by the
// footprint's bilinear blend (clamped to it). solid false: it only covers the ground (a moored skiff): never a wall,
// a top or an overhang. holdsTop false: never a top (the build's rule: by kind or by width), still a wall and an
// overhang.
struct WaterSolid {
    double cx = 0.0, cy = 0.0, halfU = 0.0, halfW = 0.0, cosR = 1.0, sinR = 0.0;
    std::array<double, 4> bottom{}, top{};
    bool solid = true;
    bool holdsTop = true;
};
// What the ladder rule reads: the world's built rows (every one the player meets, water excepted) and its ground height
// (NaN where it has none). ground may be null: then no ground top.
struct WaterLadderWorld {
    const std::vector<WaterSolid>* solids = nullptr;
    double (*ground)(const void* context, double x, double y) = nullptr;
    const void* context = nullptr;
    double cap = kWaterLadderCapM; // m over the level: no top higher (infinity: no cap)
    // The ladder's own water: true where (x, y) is in it. Null: none known, no move is refused for leaving it. The
    // wall layer sets it to the volume's own water test for each ladder it lays.
    bool (*water)(const void* context, double x, double y) = nullptr;
    const void* waterContext = nullptr;
};
// The solids the ladder rule reads, from a boxes table as the build stands it: every row the player sees
// (massingVisible) but those of kind water; a row of kind skiff only covers the ground (solid false). Each stands
// at massingCorners with its top nudge (nudges: one a row, as the build sets them; empty: none). holdsTop is left
// true: the build's own rule sets it. Allocates (build time).
FTCORE_API void waterSolidsFromBoxes(const std::vector<MassingBox>& boxes, const std::vector<double>& nudges,
                                     std::vector<WaterSolid>& out);

struct WaterLadderTop {
    double x = 0.0, y = 0.0, z = 0.0; // T and its top
    int row = -1;                     // the solid the top is on (an index into solids), or -1: the ground
    double footX = 0.0, footY = 0.0;  // the foot the rule read: moved out from under an overhang, or as given
    int moves = 0;                    // the moves kept
    bool atMoveLimit = false;         // still under an overhang or in a face after kWaterLadderMovesMax moves
    bool guarded = false;             // a move whose end was outside the ladder's own water was not taken
};
// The ladder rule for a ladder at (footX, footY) in water at `level`, facing out along (outX, outY) (zero: not known; an own
// exit). True with the top; false: none. Either way out's foot, moves, atMoveLimit and guarded are set. Allocates (build
// time).
FTCORE_API bool waterLadderTop(const WaterLadderWorld& world, double level, double footX, double footY, double outX,
                               double outY, WaterLadderTop& out);
struct WaterLaidLadder {
    double footX = 0.0, footY = 0.0; // in the water: the ladder rule's foot (at the wall, or moved out from under an overhang)
    double outX = 0.0, outY = 0.0;   // unit, out of the water (zero: an own exit)
    WaterLadderTop top;
    bool own = false;                // a volume's own exit [x, y]
};

// On failure `out` is left empty and *error names the first problem with its path.
FTCORE_API bool parseWaterFile(std::string_view json, WaterFile& out, std::string* error = nullptr);

// The checks above. Appends one line per fault; true when there are none. Allocates (build time).
// With `ladders` (the ladder rule's world), Core's ladders are laid only where the ladder rule gives a top (waterWayOut), and an own
// exit [x, y] is a way out only where it does; one without a top is a fault. Without it, as before: every ladder slot
// is laid and every own exit counts.
FTCORE_API bool checkWaterFile(const WaterFile& file, const std::vector<MassingBox>& boxes, std::vector<std::string>& faults,
                               const WaterLadderWorld* ladders = nullptr);

// The reach's surface in the state (its index); the reach's state-0 level for a state out of range; NaN where the
// reach is dry in that state. No allocation.
FTCORE_API double waterLevel(const WaterFile& file, int reach, int state);

// Whether a plan point lies in the box (its edge included), turned by its rot.
FTCORE_API bool waterRowCovers(const MassingBox& box, double x, double y);

struct WaterWayOut {
    double worst = 0.0;      // m: the longest swim from any open water cell to its nearest way out (infinite: cut off)
    double worstX = 0.0, worstY = 0.0; // that cell, or the first cell cut off
    std::size_t ladders = 0; // ladders laid on high walls
    std::size_t laddersDropped = 0; // ladder slots where the ladder rule found no top on any sample of the slot (with `ladders`)
    std::size_t ownDropped = 0;     // own exits [x, y] with no top under the ladder rule (with `ladders`)
    std::size_t exits = 0;   // ways out counted (ladder feet, and points along low walls)
    std::size_t seeded = 0;  // of them, those with open water within kWaterExitSnapM
    std::size_t cells = 0;   // open water cells read
    std::size_t cutOff = 0;  // of them, cells no way out is reached from
    bool bodyWide = false;   // a dive: read on its whole body's open water, with the body's ways out
};

// The way-out check for one volume in a state: the volume's rows (a dive with a circle: each row cut to the circle's
// bounding square, where the swimmer comes up) read on a `cell` m grid. An edge sample is a wall when the point half a
// cell outside it lies in no row of the volume's body that is wet in the state (so water of the same body past the
// volume is no wall and gets no ladder). A wall whose reach's wallTopZ is no more than level + kWaterLowWallM is a way
// out all along it (a point every `cell` m); a higher wall gets a ladder every kWaterLadderEveryM along it (at least
// one, at its middle). The distance is the swim, as waterSwimReach measures it: by 8-neighbour steps through open
// water (less every cell under a box of another kind standing out of the water), round solids, never cutting a
// solid's corner, from each way out's nearest open cell within kWaterExitSnapM. worst is the largest; a cell that
// reaches no way out, or no way out at all, makes it infinite. False (error set) on a turned row or a missing row.
// A dive (with no wayOutException) is read on its whole body: a swimmer who surfaces is in the body's open water. The
// grid is every row of the dive's body wet in the state (whole rows, not cut to the circle); its ways out are the own
// exits of every volume of that body live in the state (each meeting the water, as above) and the walls of every such
// row that is in no excepted volume; only the dive's own cells (its rows cut to the circle's square) are judged, and
// cells, cutOff and worst count those alone. bodyWide is set. ladders, exits and seeded count the body's.
// With `ladders`: each ladder slot (a run's kWaterLadderEveryM share) takes the first of its samples, from the slot's
// middle outward every `cell`, where the ladder rule gives a top (facing out of the water); a slot with none lays none
// (laddersDropped). An own exit [x, y] counts only where the ladder rule gives it a top (ownDropped).
// Allocates (build time).
FTCORE_API bool waterWayOut(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state,
                            double cell, WaterWayOut& out, std::string* error = nullptr,
                            const WaterLadderWorld* ladders = nullptr);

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
                                WaterSwimReach& out, std::string* error = nullptr,
                                const WaterLadderWorld* ladders = nullptr);

// The ladders one volume lays in a state under the ladder rule, as waterWayOut lays them on the volume's own rows (a
// dive: cut to its circle's square; not its body's), in the order laid, with its own exits [x, y] that get a top
// (own set). Allocates (build time).
FTCORE_API bool waterLaidLadders(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                                 const WaterLadderWorld& ladders, std::vector<WaterLaidLadder>& out, std::string* error = nullptr);

// A dive's air: from every cell of the dive (its rows, cut to its circle's square), the swim to open air. A cell is
// open air when no box of another kind stands through the surface over it (z0 under the level, z1 over it); a cell
// is passable under water unless a box of another kind stands up from within 1 m of the bed there to the level or
// over it. A box standing up from the bed that ends under the water is a raised floor: the cell stays passable over
// it. Proxy rows (never built) count for neither. The distance is the column (level less the bed's bedZ, or the top
// of the highest raised floor there) plus the swim under water to the nearest open-air cell, by 8-neighbour steps:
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
// deepAllowed, live in that state, holds the row, its dive area the volume's circle's bounding square, or the row when it has none. False
// (error set, nothing added) when a row is missing or the set would pass kWaterMaxBodies.
FTCORE_API bool waterFileBodies(const WaterFile& file, const std::vector<MassingBox>& boxes, int state, WaterBodies& out,
                                std::string* error = nullptr);

// The grid the build reads a volume's ways out on: the same 1 m that checkWaterFile reads them on.
inline constexpr double kWaterBuildCellM = 1.0;

// What waterBuildRows added: bodies (one per wet reach row), ways out (ladders on walls, and own exits [x, y] given a
// top by the ladder rule), and the laid points left out because another volume's way out already stands within
// kWaterTouchM of the same foot.
struct WaterBuildCount {
    std::size_t bodies = 0;
    std::size_t ladders = 0;
    std::size_t own = 0;
    std::size_t shared = 0;
};

// A world's water file as the build's swim water for one story state, named as the file names it: the whole file is
// checked first (checkWaterFile, every state, with the ladder rule's world when given), and any fault refuses the
// build. Then waterFileBodies' rows for the state, and, with the ladder rule's world, each volume live in the state
// lays its ways out as waterLaidLadders lays them, on the same grid as the check: a ladder faces out of the water; an own
// exit faces from its foot to the top the rule gave it. Each is a WaterExit (kind Ladder) in the plan frame, as the
// bodies are; the caller takes both to the engine's frame. Without the world, no way out is laid (bodies only).
// All or nothing: on false, `out` is as it was, and `faults` has one line per fault (the check's own, a state not in
// the file, an own exit whose top is at its foot, or the set's room for bodies or ways out). One exception: a water row
// with no footprint (its box's sx or sy not over 0). checkWaterFile reads a row's presence and kind, not its size, so
// such a row reaches waterFileBodies, which stops at it ("bodies: a water row has no footprint") with the rows before it
// already in `out`. The massing table's reader refuses such a row (sx and sy must be > 0), so only a table made some
// other way can hold one. Allocates (build time).
FTCORE_API bool waterBuildRows(const WaterFile& file, const std::vector<MassingBox>& boxes, std::string_view state,
                               const WaterLadderWorld* ladders, WaterBodies& out, std::vector<std::string>& faults,
                               WaterBuildCount* count = nullptr);

} // namespace ftcore
