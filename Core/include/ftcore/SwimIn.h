#pragma once

// The swim-in judge, a world check that only prints: for each wall door a room opens out of over the water, whether a
// swim reaches its face from the shore the entry walks to, and whether the lead climbs its sill there by the game's own
// climb (FTExploreCharacter TryWaterClimb, read through the kWaterClimb figures in WaterBodies.h).
//
// The swim runs on a grid, one cell per ground sample (the height field's own spacing):
// - water: a cell whose point a water body covers (WaterBody::covers) with the ground there under that body's level (the
//   highest such level when bodies overlap); that level is the cell's;
// - blocked: a water cell whose square (the cell's spacing a side) overlaps a solid's turned footprint, strictly, where
//   the solid crosses the swimmer's band at that level (from the feet, kWaterSwimDraft under it, up the capsule's
//   height): a deck over the water or a slab under the feet does not block;
// - shore: a cell whose point lies in a navmesh poly of the entry's island (swimGridShore).
// swimGridReach walks it from every open water cell that is shore or has a shore cell among its eight neighbours (the
// lead walks or drops into the water there), through open water cells only: eight ways, a diagonal only where both
// cells beside it are open, a step's length its run (the spacing, or the spacing times root 2). Each cell's dist is the
// shortest swim to it, metres.
//
// A door (swimInJudgeDoor): its front is the open water cells within kSwimInFrontReach out from its face and within
// half its width (at least half a cell) of its middle. The one with the shortest dist plus its way in to the face is the
// swim's end, its level the water's there. Then the climb at that level, the swimmer's feet kWaterSwimDraft under it:
// - the sill by the step-out rule (waterExitClassOf, the lead's kSwimInStep): a step-out passes; a sill under the feet
//   or too high for the climb fails;
// - a climb-out needs the wall trace to meet the sill's face: the sill over the trace's height (the chest, or
//   kWaterClimbFaceOverSurfaceCm over the surface when that is higher);
// - then the game's top traces, at the capsule's radius plus each kWaterClimbOntoPastCm past the face, nearest first:
//   one inside the passage (within its depth) reads the sill and the door's head, one past it the room's floor and
//   ceiling. A trace taken: it starts under the head (kWaterClimbTopMostCm over the feet), its top lies over the
//   surface and from kWaterClimbTopLeastCm to kWaterClimbTopMostCm over the feet, the standing capsule
//   (kWaterClimbStandLiftCm over the top) fits under the head, and in the passage the door is at least the capsule's
//   width. The first taken is the climb.
// The played proof's start stands kSwimInStartOut out from the face along its normal, the feet at the swim's draft:
// open when its cell is open water the swim reaches and the straight line from it to the face's end point (a cell's
// spacing, at least a metre, out from the door's middle) crosses only open water cells (SwimInStartKind::Straight).
// Where that point is not open (in a row of rooms along a front it can stand on the next pier, or the swim comes up a
// channel along the face), the farthest such point on the door's normal, a cell's spacing in each time (Normal); else, of every
// cell of open water the swim reaches, out past the end point and within kSwimInStartOut of the door, whose straight
// line to the end point is clear and whose bearing to it lies within swimInClimbAngleMost of the door's inward normal,
// the one with the longest straight swim (Clear). Each facing the end point, with a straight swim of at least
// kSwimInStartLeast (the proof swims before it climbs). Else None, with startMiss saying why.
//
// The climb's angle (swimInClimbAngleMost): the game's climb (FTExploreCharacter::TryWaterClimb) takes no wall facing.
// It traces once along the lead's own forward, kWaterClimbReachCm from the chest, and stands the capsule at the hit
// plus the forward times (the radius plus a kWaterClimbOntoPastCm). A lead swimming at an angle a off the door's
// inward normal, on the line through the end point endOut out from the door's middle, meets the face endOut tan a to
// the side, and its standing capsule lands onto sin a farther: inside the door while endOut tan a + onto sin a +
// radius <= the door's half width. And its trace meets the face before its capsule touches it only while radius <
// reach cos a. The angle is the most a that meets both.
//
// Plan frame, metres. Allocates: build time only (the grid and the walk), never on a tick.

#include "ftcore/Api.h"
#include "ftcore/WaterBodies.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ftcore {

struct MassingBox;    // ftcore/MassingPlan.h
struct MassingGround; // ftcore/MassingDress.h
struct MassingVec;    // ftcore/MassingPlan.h
struct NavPolyRef;    // ftcore/WorldChecks.h
struct GreyDoorOut;   // ftcore/GreyRoom.h

inline constexpr double kSwimInFrontReach = 2.0; // m out from a door's face: the water its climb is made from
inline constexpr double kSwimInStartOut = 20.0;  // m out from the face along its normal: the played proof's start
inline constexpr double kSwimInStartLeast = 3.0; // m: the least straight swim from a start to the face's end point
inline constexpr float kSwimInStep = 0.45f;      // m: the lead's step (the movement's default; the swim-out print's)

inline constexpr std::uint8_t kSwimCellWater = 1;
inline constexpr std::uint8_t kSwimCellBlocked = 2;
inline constexpr std::uint8_t kSwimCellShore = 4;

// The lead's capsule, m.
struct SwimCapsule {
    double radius = 0.34;
    double half = 0.88;
};

struct SwimGrid {
    std::size_t nx = 0, ny = 0;
    double x0 = 0.0, y0 = 0.0, step = 1.0; // cell (i, j) stands at (x0 + i step, y0 + j step)
    std::vector<std::uint8_t> flags;       // kSwimCell bits, j * nx + i
    std::vector<float> level;              // a water cell's level (0 elsewhere)
    std::vector<float> dist;               // after swimGridReach: the shortest swim to the cell, m (infinity: none)
    std::size_t waterCells = 0, blockedCells = 0, shoreCells = 0, seeds = 0, reached = 0;

    // The cell nearest (x, y); false off the grid.
    FTCORE_API bool cellAt(double x, double y, std::size_t& out) const;
    bool open(std::size_t c) const { return (flags[c] & (kSwimCellWater | kSwimCellBlocked)) == kSwimCellWater; }
};

// The cells and their water, one per sample of the ground (none for an empty ground grid). Clears everything else.
FTCORE_API void swimGridInit(SwimGrid& g, const MassingGround& ground, const WaterBody* bodies, std::size_t bodyCount);
// Marks the water cells the solids block for a swimmer of this capsule.
FTCORE_API void swimGridBlock(SwimGrid& g, const MassingBox* solids, std::size_t solidCount, const SwimCapsule& capsule);
// Marks the cells inside the polys of island `home` (islandOf[k], one per poly) as shore. Corners in the plan frame.
FTCORE_API void swimGridShore(SwimGrid& g, const MassingVec* corners, std::size_t cornerCount, const NavPolyRef* polys,
                              const std::uint32_t* islandOf, std::size_t polyCount, std::uint32_t home);
// The walk: dist for every cell (see above).
FTCORE_API void swimGridReach(SwimGrid& g);

enum class SwimInFail : std::uint8_t { None, OffGrid, FrontDry, NotReached, SillUnder, SillHigh, NoWall, NoStand };
// "none", "off the ground's grid", "no water in front of the door", "no swim reaches it", "the sill is under the
// swimmer's feet", "the sill is too high to climb out", "the sill's face is under the climb's wall trace", "no clear
// dry top to climb onto".
FTCORE_API const char* swimInFailName(SwimInFail f);

enum class SwimInStartKind : std::uint8_t { None, Straight, Normal, Clear };
// "none", "straight", "on the door's normal", "the clearest within 20 m inside the climb's angle".
FTCORE_API const char* swimInStartKindName(SwimInStartKind k);

// Why no start was taken. "none", "no clear straight swim to the door within 20 m", "the longest clear straight swim
// within 20 m is under the least", "the longest clear straight swim within 20 m is off the door's normal past the
// climb's angle".
enum class SwimInStartMiss : std::uint8_t { None, NoClear, Short, Slant };
FTCORE_API const char* swimInStartMissName(SwimInStartMiss m);

// The most angle (degrees) off a door's inward normal a swim may come in at, aimed at the point endOut out from the
// door's middle, for the game's climb to stand the lead inside the door (see above). halfWidth, endOut, onto (the
// capsule's radius plus the climb trace's past), radius and reach in metres. 0 when the capsule is not narrower than the
// door or the reach.
FTCORE_API double swimInClimbAngleMost(double halfWidth, double endOut, double onto, double radius, double reach);

struct SwimInVerdict {
    bool pass = false;   // reached and climbed
    SwimInFail fail = SwimInFail::None;
    bool reached = false;
    double length = 0.0; // m: the swim from the shore to the face
    double frontX = 0.0, frontY = 0.0;
    double level = 0.0, feet = 0.0;
    WaterExitClass way = WaterExitClass::High; // the sill by the step-out rule
    double sillOverFeet = 0.0;
    double climbTop = 0.0, climbPast = 0.0; // the top the climb stands on, and its trace's distance past the face (m)
    double headroom = 0.0;                  // m over the standing capsule's top, under the head over it
    bool startOpen = false;
    double startX = 0.0, startY = 0.0, startFeet = 0.0;
    double startYaw = 0.0; // degrees counter-clockwise from +x (plan): facing the door
    const char* startWhy = ""; // why the straight start is not open (kept when another start is taken)
    SwimInStartKind startKind = SwimInStartKind::None;
    double startSwim = 0.0;      // m: the straight swim from the start to the face's end point
    double startAngle = 0.0;     // degrees: its bearing to the end point off the door's inward normal
    double startAngleMost = 0.0; // degrees: swimInClimbAngleMost for this door and climb
    SwimInStartMiss startMiss = SwimInStartMiss::None;
    double startBest = 0.0, startBestAngle = 0.0; // Short, Slant: the longest clear straight swim found and its angle
};

// One door of a room whose floor and ceiling are given (m).
FTCORE_API SwimInVerdict swimInJudgeDoor(const SwimGrid& g, const GreyDoorOut& door, double roomFloor, double roomTop,
                                         const SwimCapsule& capsule);

// The swim pilot's goal (-ExploreSwimGoal=<x>,<y>, in -WorldStartAt's units: a test start's door). `on` is false when
// the text is not two finite numbers.
struct SwimGoal {
    bool on = false;
    double x = 0.0;
    double y = 0.0;
};
FTCORE_API SwimGoal parseSwimGoal(std::string_view text);
// How far `at` stands past the goal's line (through the goal, square to the heading `ahead`, any length but 0), along
// the heading and in at's units: 0 or more is at or past it. A zero or non-finite heading is never past. No allocation.
FTCORE_API double swimGoalPast(double atX, double atY, double goalX, double goalY, double aheadX, double aheadY);
// Whether the swimmer is at its goal: its middle within its body's radius plus kSwimGoalSlackCm short of the goal's line,
// or past it (`past` from swimGoalPast, cm; `bodyRadiusCm` the capsule's). A goal at a wall's face (a door's sill) is
// met as the body touches it, where the middle stops a radius short; the climb's reach (kWaterClimbReachCm) still
// takes that wall from there. No allocation.
inline constexpr double kSwimGoalSlackCm = 10.0;
FTCORE_API bool swimGoalReached(double pastCm, double bodyRadiusCm);

} // namespace ftcore
