#pragma once

// The water a body can stand, wade or swim in, and a camera can dip under: a world's canals, pools and its sea as a
// fixed set of bodies, each a footprint with a surface level, a bed, a flow and a kind.
//
//   ftcore::WaterBodies water;
//   for (const RoadWater& canal : build.waters) water.add(waterBodyFromCanal(canal));   // the road net's canal rows
//   water.add(waterSea(seaEdgeX, 0.f, -33.f, kWaterBuoyLine));                          // the sea past x = edge
//   const WaterState s = waterState(water, {{x, y}, feetZ, 1.8f, groundZ, true, wasSwimming}, t);
//   const WaterCamera c = water.camera({x, y}, eyeZ, t);
//
// The rules, in one place (WorldTerrain::kWadeDepth is this file's kWaterWadeDepth):
//   - The water column at a point is the surface minus the ground under it (the body's bed where no ground is given).
//   - A body whose feet are under the surface is in the water: it wades in a column up to kWaterWadeDepth (0.7 m,
//     the threshold itself still a wade), wades deep up to kWaterSwimDepth (1.2 m, itself still a deep wade), and swims
//     on the surface over more. A swimmer keeps swimming until the column is under kWaterSwimExit, so the mode doesn't
//     flicker on the line.
//   - Wading slows the walk with depth: 1 at the edge down to kWaterWadeFactor at 0.7 m, on down to kWaterDeepFactor
//     at 1.2 m. A swimmer moves at kWaterSwimSpeed and the flow carries it.
//   - Where two bodies overlap, the one with the higher surface is the water there; with equal surfaces the deeper,
//     then the first added.
//   - A sea is a half-plane. Past its buoy line (metres out from its edge) a current runs back toward the shore,
//     growing with the distance past the line until no swimmer makes way against it.
//   - A canal's bed has a section (waterSectionDepth): a shallow shelf along each long wall, a slope down from it and
//     a deep middle, so a step in at the wall is a wade and the middle is a swim. The channel's builder
//     (roadCanalBuild) lays its floor by the same function.
//   - The ways out of a canal (WaterExit: a ladder or a flight of steps on a wall, from the road net's canal rows) are
//     kept with the bodies; nearestExit finds the one to make for or to climb.
//   - A body may be dived in (swimDeep) inside its dive area; dive() gives the free swim (ftcore::Swim) whether a dive
//     is allowed and the outer edge that pushes a swimmer back under water.
//
// One frame throughout (the caller's: plan or engine), metres and seconds. waterBodyToEngine takes a body from the plan
// frame to the engine's (y turned over). Nothing here allocates.

#include "ftcore/Api.h"
#include "ftcore/Explore.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace ftcore {

struct MassingBox;    // ftcore/MassingPlan.h
struct RoadWater;     // ftcore/Roads.h
struct RoadWaterExit; // ftcore/Roads.h
struct SeaWaves;  // ftcore/SeaWaves.h

inline constexpr float kWaterWadeDepth = 0.7f;   // m: a column up to this is a wade
inline constexpr float kWaterSwimDepth = 1.2f;   // m: a column over this is a swim
inline constexpr float kWaterSwimExit = 1.1f;    // m: a swimmer wades again under this
inline constexpr float kWaterWadeFactor = 0.55f; // the walk's speed share at kWaterWadeDepth
inline constexpr float kWaterDeepFactor = 0.35f; // ... at kWaterSwimDepth, the slowest
inline constexpr float kWaterSwimSpeed = 1.5f;   // m/s on the surface
inline constexpr float kWaterSwimDraft = 1.28f;  // m: a swimmer's feet hang this far under the surface
inline constexpr float kWaterBobHeight = 0.04f;  // m: the swimmer rides up and down by this
inline constexpr float kWaterBobPeriod = 2.6f;   // s
// A canal shelf's lip (RoadCanal::lip): the bed drops sheer at the shelf's outer edge to at least kWaterLipDepth, the
// draft, the bob and kWaterLipClear more, so no bed past the shelf lies between kWaterSwimExit and it (a swimmer there
// would rest its feet on the bed). The face over a swimmer's feet is kWaterLipDepth - draft shallower: a step up.
inline constexpr float kWaterLipClear = 0.16f;   // m of water kept under a swimmer's lowest feet past a lip
inline constexpr float kWaterLipDepth = kWaterSwimDraft + kWaterBobHeight + kWaterLipClear; // m: 1.48
inline constexpr float kWaterBankSlack = 0.3f;   // a flow's share left at a channel's walls (1 mid-channel)
inline constexpr float kWaterBuoyLine = 60.f;    // m out from a sea's edge
inline constexpr float kWaterBuoyPull = 0.6f;    // m/s of current back for each metre past the line...
inline constexpr float kWaterBuoyPullMax = 4.f;  // ...up to this
// The set's fixed arrays: about 512 x 120 B + 2048 x 36 B, so a set is held by a long-lived owner or as a static, not
// made on the stack per call. A world past either cap stops its build with its count.
inline constexpr std::size_t kWaterMaxBodies = 512;
inline constexpr std::size_t kWaterMaxExits = 2048; // the canals' ways out, the sea's ladders and the water file's ladders
inline constexpr float kWaterLadderReach = 0.9f; // m: a body this near a ladder's foot, pushing at the wall, climbs it
inline constexpr float kWaterStepsWidth = 0.9f;  // m: a flight of steps stands this far off its wall's face
inline constexpr float kWaterStepsFootIn = 0.3f; // m: a flight's foot (WaterExit::foot) lies this far in from the wall's face
inline constexpr std::size_t kWaterMaxPoints = 8;

enum class WaterKind : std::uint8_t { Canal, Pool, Lake, Sea };
enum class WaterShape : std::uint8_t {
    Box,       // centre, half sizes along its own axes, turned by (cosYaw, sinYaw)
    Polygon,   // points[0 .. pointCount), any winding, need not be convex
    HalfPlane, // every p with (p - centre) . (cosYaw, sinYaw) >= 0: a sea out from its edge
};
enum class WaterMode : std::uint8_t { Dry, Wade, DeepWade, Swim };

// The water over a channel's bed `fromWall` m in from a long wall: `depth` on the shelf (the first `shelf` m), then
// deeper in a straight line over the next `batter` m down to `deep`, which the middle holds. A flat bed (batter 0 or
// deep no more than depth): `depth` everywhere. A `lip` (m, 0: none) drops the bed sheer at the shelf's outer edge to
// depth + lip (no deeper than `deep`), and the slope runs on from there.
constexpr float waterSectionDepth(float fromWall, float depth, float shelf, float batter, float deep, float lip = 0.f) {
    if (!(batter > 0.f) || !(deep > depth) || fromWall <= shelf) return depth;
    if (fromWall >= shelf + batter) return deep;
    const float top = lip > 0.f ? (depth + lip < deep ? depth + lip : deep) : depth;
    return top + (deep - top) * ((fromWall - shelf) / batter);
}

FTCORE_API const char* waterKindName(WaterKind kind);
FTCORE_API const char* waterModeName(WaterMode mode);

struct WaterBody {
    WaterKind kind = WaterKind::Canal;
    WaterShape shape = WaterShape::Box;
    bool waves = false;  // a sea whose surface rides the set's sea waves (WaterBodies::setWaves); else flat at level
    float level = 0.f;   // m: the surface at rest
    float bed = 0.f;     // m: the floor at its deepest (a canal's mid-channel, a sea's far out)
    // A box's section across its shorter side (waterSectionDepth): the bed along each long wall is shelfBed for the
    // first `shelf` m and falls to `bed` over the next `batter` m. batter 0: flat at `bed`. `lip`: the sheer drop at
    // the shelf's outer edge before the slope (0: none).
    float shelfBed = 0.f;
    float shelf = 0.f;
    float batter = 0.f;
    float lip = 0.f;
    Vec2 flow{};         // m/s mid-channel
    Vec2 centre{};       // a box's centre; a half-plane's point on its edge
    Vec2 half{};         // a box's half sizes
    float cosYaw = 1.f, sinYaw = 0.f; // a box's x axis; a half-plane's way out
    float buoyLine = 0.f; // m out from a half-plane's edge where the current back begins; 0: none
    std::uint8_t pointCount = 0;
    std::array<Vec2, kWaterMaxPoints> points{};
    // Free swim under water (ftcore::Swim): a dive is allowed where swimDeep is set and p lies in the dive area, a box
    // along the frame's axes (diveMin..diveMax, its edge included; hasDiveArea false: the whole body). The column a
    // dive needs (kSwimDeepMin) is Swim's to check, not the body's.
    bool swimDeep = false;
    bool hasDiveArea = false;
    Vec2 diveMin{}, diveMax{};

    // Whether p lies in the footprint (its edge included).
    FTCORE_API bool covers(Vec2 p) const;
    // How far p is out from a half-plane's edge (negative on the land side); 0 for the other shapes.
    FTCORE_API float out(Vec2 p) const;
    // The bed under p (its section; `bed` for the other shapes and outside the footprint).
    FTCORE_API float bedAt(Vec2 p) const;
    // Whether a dive is allowed at p: swimDeep, p in the footprint and in the dive area (the whole body without one).
    FTCORE_API bool divesAt(Vec2 p) const;
};

inline constexpr float kWaterDiveSideProbe = 1.f; // m past a dive area's side where open water makes it an outer edge

// The free swim's view of the water at p (WaterBodies::dive): whether a dive is allowed, and the outer edge under
// water that pushes a swimmer back (Swim's edgeDistance and edgeInward).
struct WaterDive {
    int body = -1;               // the body that is the water at p, -1: none
    bool allowed = false;        // that body's divesAt(p)
    float edgeDistance = 1.0e9f; // m inside the outer edge (0 or less: at or past it); 1e9: no edge
    Vec2 edgeInward{};           // unit, horizontal, back into the basin; zero: no edge
};

enum class WaterExitKind : std::uint8_t { Ladder, Steps };
// A way out of the water on a wall: a ladder is climbed (a body at its foot is set on `top`), steps are walked.
struct WaterExit {
    WaterExitKind kind = WaterExitKind::Ladder;
    Vec2 foot{};      // in the water, at it
    Vec2 top{};       // on the bank
    float topZ = 0.f; // m: the bank's top there
    Vec2 out{};       // unit: from the water to the bank
};
// A canal row's exit in the plan frame, and an exit taken to the engine's frame (as waterBodyToEngine).
FTCORE_API WaterExit waterExitFromRoad(const RoadWaterExit& exit);
FTCORE_API WaterExit waterExitToEngine(const WaterExit& planExit, float side);

// A canal's water (the road net's row) as a body in the plan frame.
FTCORE_API WaterBody waterBodyFromCanal(const RoadWater& canal);

// A grey table row of kind "water" as a body in the plan frame: a pool, a box over the row's footprint
// at its rotation, its level the row's top (z1) and its bed, flat, at `bed` (no deeper than given; the caller reads it
// from the ground under the row: a water row is a thin slab drawn with no collision, so its own base is not the bed);
// no flow.
FTCORE_API WaterBody waterBodyFromRow(const MassingBox& row, float bed);

// A grey water row cut cell by cell (in place of the footprint's highest ground as its bed): the row has
// one level (its top, z1), and each cell under it holds water, its bed the ground in that cell. The row's footprint, in
// its own frame, is cut into cells `cell` m square from its south-west corner (the last in each direction takes what is
// left); a cell's ground is the highest of its four corners, its middle (massingGroundAt) and the field's own samples
// inside it, and the cell is a swim cell when that lies more than `swimDepth` under the level, so a cell with a wade at
// any of those points keeps its walk mesh (on a turned row the ground along a cell's edge between samples is not read). Swim
// cells side by side along the row's own x, in one line of cells, join into one run. A run is the box a walk-mesh null
// takes, from under its lowest ground up to swimDepth under the level.
struct WaterCellRun {
    float u0 = 0.f, u1 = 0.f; // m along the row's own x, from its centre
    float w0 = 0.f, w1 = 0.f; // m along its own y
    float groundLow = 0.f;    // the lowest ground read in the run's cells
    float groundHigh = 0.f;   // the highest cell ground in the run (each more than swimDepth under the level)
};
struct WaterCellStats {
    std::size_t cells = 0;       // every cell of the footprint
    std::size_t swimCells = 0;   // cells more than swimDepth deep
    std::size_t runs = 0;        // runs found, written or not
    std::size_t runsDropped = 0; // runs past `cap`, not written
    float groundMin = 0.f, groundMax = 0.f; // every point read
};
// Writes at most `cap` runs to `out` (in order: lines of cells south to north, runs west to east in each) and returns
// how many it wrote; `stats` gets the counts. Nothing written and 0 cells for a row with no area, a cell that isn't
// positive, or no ground (an empty grid or a spacing that isn't positive). No allocation.
struct MassingGround; // ftcore/MassingDress.h
FTCORE_API std::size_t waterCellRuns(const MassingBox& row, const MassingGround& ground, float swimDepth, float cell,
                                     WaterCellRun* out, std::size_t cap, WaterCellStats& stats);

// The swim strip of a box body: the part of its footprint whose bed (bedAt) lies more
// than `swimDepth` under its level, so a walk path there would run under swim water. It is the body's whole length
// and, across the shorter side, everything more than `fromWall` m in from each long wall: a box in the body's own
// frame, |across| < halfAcross and |along| <= halfAlong. Keyed on the body's one level (the director's, as the game's
// water is today) and on the bed's height, never on a volume down from the surface, so a shelf or a tread within
// swimDepth of the surface stays out of it. false: no such strip (a bed no deeper anywhere, or not a box: a sea's ground
// is the height field, not the body's bed).
struct WaterSwimStrip {
    float fromWall = 0.f;   // m in from each long wall where the strip begins (0: the whole width)
    float halfAcross = 0.f; // m: the strip's half width across the shorter side
    float halfAlong = 0.f;  // m: its half length (the body's)
    bool acrossIsY = true;  // the shorter side runs along the body's own y (else its x)
};
FTCORE_API bool waterSwimStrip(const WaterBody& body, float swimDepth, WaterSwimStrip& out);

// The swim-out rule (a print): a swimmer's feet hang kWaterSwimDraft under the surface
// and it steps up at most `step` m (the lead's own step), so a top it can step out onto lies between the feet and the
// feet plus the step: with the draft 1.28 and the step 0.45, from 1.28 to 0.83 m under the surface. Under: below the
// feet (it swims over it); High: over the reach (it is held at its face).
// Item 3 of the look compile: the feet stand on the floor under the flight where it lies over the draft
// (a canal's shelf: WaterBody::shelfBed, filled by waterBodyFromCanal as the canal's z - depth), as the played swimmer's
// do: a flight under the surface is the movement's own step up from the capsule's real feet (FTExploreCharacter's
// TryWaterClimb is for a top over the surface; the step-out print judges tops under it). The compare is made on whole
// centimetres (waterCm), so what prints to two places is what was judged. The three-argument form is the floor at minus
// infinity: the draft's feet, as before, on the same centimetre compare.
enum class WaterStepOut : std::uint8_t { Under, StepOut, High };
inline long waterCm(float m) { return std::lround(static_cast<double>(m) * 100.0); }
inline float waterStepOutFeet(float level, float floorUnder) {
    const float hang = level - kWaterSwimDraft;
    return floorUnder > hang ? floorUnder : hang;
}
inline WaterStepOut waterStepOutOf(float level, float top, float step, float floorUnder) {
    const float feet = waterStepOutFeet(level, floorUnder);
    if (waterCm(top) < waterCm(feet)) return WaterStepOut::Under;
    return waterCm(top) <= waterCm(feet + step) ? WaterStepOut::StepOut : WaterStepOut::High;
}
inline WaterStepOut waterStepOutOf(float level, float top, float step) {
    return waterStepOutOf(level, top, step, -std::numeric_limits<float>::infinity());
}
FTCORE_API const char* waterStepOutName(WaterStepOut s);

// The played swimmer's climb out: FTExploreCharacter::TryWaterClimb takes a wall within kWaterClimbReachCm
// of the body, ahead, whose dry, walkable top lies over the surface and no more than kWaterClimbTopMostCm over the
// capsule's feet, its top trace stopping kWaterClimbTopLeastCm over them (the floor of the climb). ONE pair with its
// floor, read by the game's climb and by the build's swim-out print.
inline constexpr double kWaterClimbReachCm = 90.0;
inline constexpr double kWaterClimbTopMostCm = 330.0;
inline constexpr double kWaterClimbTopLeastCm = 20.0;
// TryWaterClimb's other figures: its wall trace runs this far over the surface (at the chest when that is higher); its
// top traces stand at the capsule's radius plus each of these past the wall's face, nearest first; and the standing
// capsule it tests stands this far over the top found. Read by the game's climb and by the swim-in judge (SwimIn.h).
inline constexpr double kWaterClimbFaceOverSurfaceCm = 10.0;
inline constexpr double kWaterClimbOntoPastCm[3] = {12.0, 55.0, 95.0};
inline constexpr double kWaterClimbStandLiftCm = 2.0;
// The swim-out print's way out of a body for a top: the step-out rule first (Under, StepOut); a top it calls High
// that lies over the surface and from kWaterClimbTopLeastCm to kWaterClimbTopMostCm over the feet is a climb-out; the
// rest stay High. The compare is on whole centimetres, as the step-out rule's.
enum class WaterExitClass : std::uint8_t { Under, StepOut, High, ClimbOut };
inline WaterExitClass waterExitClassOf(float level, float top, float step, float floorUnder) {
    const WaterStepOut s = waterStepOutOf(level, top, step, floorUnder);
    if (s == WaterStepOut::Under) return WaterExitClass::Under;
    if (s == WaterStepOut::StepOut) return WaterExitClass::StepOut;
    const long feetCm = waterCm(waterStepOutFeet(level, floorUnder));
    const long topCm = waterCm(top);
    if (topCm > waterCm(level) && topCm >= feetCm + std::lround(kWaterClimbTopLeastCm) &&
        topCm <= feetCm + std::lround(kWaterClimbTopMostCm))
        return WaterExitClass::ClimbOut;
    return WaterExitClass::High;
}
FTCORE_API const char* waterExitClassName(WaterExitClass w);
// Whether this build carries water to write (item 1 of the look compile): any built row of kind "water" that is not an added
// wall, or a sea, or a canal row. True: the build writes its water, with or without a world entry.
FTCORE_API bool massingHasWater(const MassingBox* rows, std::size_t n, bool sea, bool canals);
// Whether a table row stands at a body's water: some point of its footprint grown by `reach` m (its edge and centre,
// sampled every 0.25 m at most) lies in the body's footprint. Plan frame; no allocation.
FTCORE_API bool waterRowTouches(const WaterBody& body, const MassingBox& box, float reach);
// A sea over x >= edgeX (the plan frame's east), flat at `level`.
FTCORE_API WaterBody waterSea(float edgeX, float level, float bed, float buoyLine = kWaterBuoyLine);
// The same sea with its swimming water starting at swimEdgeX instead (the quay's face, say, where the sea's edge runs
// on under the quay): over x >= max(edgeX, swimEdgeX), its buoy line still `buoyLine` out from edgeX (at least 0 out
// from the new edge), so the swim's land side is the open quay, not the ground under the buildings behind it.
FTCORE_API WaterBody waterSeaSwimEdge(float edgeX, float swimEdgeX, float level, float bed, float buoyLine = kWaterBuoyLine);
// The body in the engine's frame for a square `side` metres across (massingEnginePoint: x - side/2, side/2 - y).
FTCORE_API WaterBody waterBodyToEngine(const WaterBody& planBody, float side);

struct WaterCapsule {
    Vec2 p{};
    float feetZ = 0.f;
    float height = 1.8f;
    float groundZ = 0.f;     // the ground under p, when hasGround
    bool hasGround = false;  // else the body's bed is the ground
    bool swimming = false;   // it swam the step before
};

struct WaterState {
    WaterMode mode = WaterMode::Dry;
    int body = -1;           // the body it is in, -1 dry
    float surface = 0.f;     // m: the surface over p
    float column = 0.f;      // m: surface minus ground
    float immersion = 0.f;   // m: surface minus feet, 0 or more
    float submerged = 0.f;   // 0..1 of the capsule's height under the surface
    float speedFactor = 1.f; // the walk's speed share (wading); kWaterDeepFactor swimming
    Vec2 flow{};             // m/s: the push on it there (the flow, and a sea's current back)
};

struct WaterCamera {
    bool under = false;
    int body = -1;
    float depth = 0.f;   // m under the surface (0 when not under)
    float surface = 0.f; // m: the surface over the eye
};

class WaterBodies {
public:
    // False (and nothing added) when the set is full or the body has no footprint.
    FTCORE_API bool add(const WaterBody& body);
    // clear() resets the bodies only; clearExits() the ways out. A state switch refills both.
    void clear() { count_ = 0; }
    // Takes the last body added away (a story set piece's water once it ends); false when there is none.
    bool popBody() {
        if (count_ == 0) return false;
        --count_;
        return true;
    }
    void clearExits() { exitCount_ = 0; }
    // Empty again: no bodies, no ways out, no waves. A long-lived set (a static, the subsystem's) is reset, not
    // replaced by a temporary.
    void reset() {
        count_ = 0;
        exitCount_ = 0;
        waves_ = nullptr;
    }
    std::size_t count() const { return count_; }
    const WaterBody& body(std::size_t i) const { return bodies_[i]; }
    // The waves a body with `waves` rides (not owned; null: flat). SeaWaves works in centimetres from this set's
    // origin; the heights come back in metres over the body's level.
    void setWaves(const SeaWaves* waves) { waves_ = waves; }

    // The body that is the water at p (the overlap rule above), -1 where none is.
    FTCORE_API int bodyAt(Vec2 p) const;
    // The surface over p at time t; false where no body is.
    FTCORE_API bool surfaceHeight(Vec2 p, float t, float& out) const;
    // Body i's surface over p at t (its level, or its waves').
    FTCORE_API float surfaceOf(std::size_t i, Vec2 p, float t) const;
    // The column over the body's own bed at p (at rest; a canal's by its section), 0 where no body is.
    FTCORE_API float depth(Vec2 p) const;
    // The ways out. addExit is false (and nothing added) when the set is full or the exit's way out is no direction.
    FTCORE_API bool addExit(const WaterExit& exit);
    std::size_t exitCount() const { return exitCount_; }
    const WaterExit& exit(std::size_t i) const { return exits_[i]; }
    // The exit whose foot is nearest p, no further than `within` m (any distance when within < 0); -1: none.
    FTCORE_API int nearestExit(Vec2 p, float within = -1.f) const;
    // The push at p, m/s: the body's flow (slack toward a box's walls along the flow) and a sea's current back past
    // its buoy line. Zero where no body is.
    FTCORE_API Vec2 flowAt(Vec2 p) const;
    // Whether ground at groundZ under p is water's: a body covers p and stands over it by more than -margin.
    FTCORE_API bool overWater(Vec2 p, float groundZ, float margin = 0.f) const;
    // Whether ground at groundZ under p is a tread of a flight of steps down a wall, wet or dry: p lies on a Steps
    // exit's run along the wall (from its top's place to its foot's, `margin` m more at each end and to each side of
    // the flight's kWaterStepsWidth) and the ground is more than `slack` m under the bank's top there. The bank's top
    // at the flight's head is not, nor is a ladder.
    FTCORE_API bool onSteps(Vec2 p, float groundZ, float slack = 0.1f, float margin = 0.3f) const;
    // An eye at (p, z): under when a body covers p, z is below its surface plus `margin` and not under its bed. Of
    // several, the one it is deepest in.
    FTCORE_API WaterCamera camera(Vec2 p, float z, float t, float margin = 0.f) const;
    // The free swim at p in the body that is the water there (bodyAt). Only a swimDeep body has an outer edge: its dive
    // area's sides with open water past them (kWaterDiveSideProbe m out still in the body; a side on a wall or a bank
    // pushes nothing, the wall stops the swimmer), the nearest of them; for a half-plane with no dive area, its buoy
    // line. Past a side (left the area under water) the distance is negative and the push full: Swim never ejects.
    FTCORE_API WaterDive dive(Vec2 p) const;

private:
    std::size_t count_ = 0;
    std::size_t exitCount_ = 0;
    std::array<WaterBody, kWaterMaxBodies> bodies_{};
    std::array<WaterExit, kWaterMaxExits> exits_{};
    const SeaWaves* waves_ = nullptr;
};

// The walk's speed share in a column `depth` m deep (not swimming): 1 at 0, kWaterWadeFactor at kWaterWadeDepth,
// kWaterDeepFactor from kWaterSwimDepth on.
FTCORE_API float waterWadeFactor(float depth);
// The capsule's state at time t.
FTCORE_API WaterState waterState(const WaterBodies& water, const WaterCapsule& capsule, float t);
// Where a swimmer's feet ride at time t under a surface at `surface`: the draft, and a gentle bob.
FTCORE_API float waterSwimFeetZ(float surface, float t);

// --- What a body does to the water, and the water to the body ---
//
//   ftcore::WaterRipples rings;   // one per world: the surfaces' materials draw its rings
//   ftcore::WaterStir stir;       // one per body that can go in
//   ftcore::WaterWetness wet;
//   const WaterStirEvents e = stir.step(rings, state, feetZ, {x, y}, velocity, fallSpeed, dt); // splash, wake, leaving
//   rings.advance(dt);
//   wet.step(state.immersion, bodyHeight, dt);
//   for (i < kWaterRippleCount) { const WaterRing r = rings.ring(i); ... }   // amplitude 0: nothing to draw
//
// The rules:
//   - The water keeps its last kWaterRippleCount disturbances. Each is a ring that starts at `radius`, grows at its
//     own speed and fades over its own life (a quick rise, then (1 - age/life) to the power 1.5). A new one takes a
//     dead slot, else the slot whose ring is the faintest now, so a splash outlives the wake fed after it.
//   - A body that comes down into the water splashes: a fall at kWaterSplashFall m/s or more is a full splash, a step
//     in is kWaterSplashMin of one. Two rings leave the place, a fast strong one and a slower one behind it.
//   - In the water it feeds a ring every kWaterWakeEvery s while it moves (each ring growing at a third of its
//     speed, so the rings' edge is the V a hull draws), and a faint one every kWaterIdleEvery s while it stands, from
//     its sway. It is moving from kWaterWakeSpeed up and stays so until it slows under kWaterWakeStop, so a speed
//     that hovers at the line does not flicker between the two.
//   - Wetness: what was under the surface is soaked (1) up to a line measured from the feet; out of the water it dries
//     in kWaterDryTime s (times `dryScale`: over 1 in sun and wind, 0 in rain). The water's silt (waterSilt) is taken
//     on at each immersion and stays as the body dries, a stain up to the line, until the next immersion replaces it.

inline constexpr std::size_t kWaterRippleCount = 8;
inline constexpr float kWaterSplashFall = 6.f;    // m/s down: a full splash
inline constexpr float kWaterSplashMin = 0.25f;   // a step in
inline constexpr float kWaterSplashLife = 2.8f;   // s
inline constexpr float kWaterSplashSpeed = 1.1f;  // m/s the splash's ring grows
inline constexpr float kWaterWakeEvery = 0.15f;   // s between a mover's rings
inline constexpr float kWaterWakeSpeed = 0.25f;   // m/s: faster than this is moving
inline constexpr float kWaterWakeStop = 0.15f;    // m/s: a mover slower than this stands again
inline constexpr float kWaterWakeLife = 0.9f;     // s: six of them and a splash's two fit the ring
inline constexpr float kWaterIdleEvery = 1.1f;    // s between a stander's rings
inline constexpr float kWaterIdleLife = 2.2f;     // s
inline constexpr float kWaterDryTime = 90.f;      // s from soaked to dry

struct WaterRing {
    Vec2 p{};
    float radius = 0.f;    // m
    float amplitude = 0.f; // 0..1 now; 0: nothing there
};

class WaterRipples {
public:
    // A disturbance at p: `strength` 0..1, fading over `life` s, its ring growing from `radius` m at `speed` m/s.
    // Nothing is added for a strength or life of 0 or less, or a place that is not finite.
    FTCORE_API void add(Vec2 p, float strength, float life, float speed, float radius = 0.f);
    FTCORE_API void advance(float dt);
    // Slot i's ring now (i < kWaterRippleCount; amplitude 0 for an empty or spent slot).
    FTCORE_API WaterRing ring(std::size_t i) const;
    // How many rings are still to be seen.
    FTCORE_API std::size_t live() const;
    void clear() { slots_ = {}; }

private:
    struct Slot {
        Vec2 p{};
        float age = 0.f;
        float life = 0.f; // 0: empty
        float strength = 0.f;
        float speed = 0.f;
        float radius = 0.f;
    };
    static float amplitudeOf(const Slot& s);
    std::array<Slot, kWaterRippleCount> slots_{};
};

struct WaterStirEvents {
    bool entered = false;  // came into the water this step
    bool left = false;     // came out of it this step
    bool fed = false;      // a wake or idle ring was fed this step
    float splash = 0.f;    // an entry's strength, kWaterSplashMin..1 (0 when not entered)
    bool moving = false;   // in the water and moving (kWaterWakeSpeed to start, kWaterWakeStop to stop)
    float speed = 0.f;     // m/s over the ground, in the water (0 out of it)
};

class WaterStir {
public:
    // One step for a body whose water state is `state`, at p, moving at `velocity` m/s over the ground; `fallSpeed`
    // is how fast it was coming down (m/s, 0 or more) when it met the surface.
    FTCORE_API WaterStirEvents step(WaterRipples& rings, const WaterState& state, Vec2 p, Vec2 velocity, float fallSpeed, float dt);
    bool inWater() const { return in_; }

private:
    bool in_ = false;
    bool moving_ = false;
    float sinceRing_ = 0.f;
};

// An entry's strength for a fall at `fallSpeed` m/s (0 or more).
FTCORE_API float waterSplashStrength(float fallSpeed);
// How dirty a kind's water leaves what was in it, 0..1: a canal 0.6, a lake 0.35, the sea 0.15, a pool 0.
FTCORE_API float waterSilt(WaterKind kind);

struct WaterWetness {
    float wetness = 0.f; // 0..1 of the soaked part
    float line = 0.f;    // m over the feet: the highest waterline that is still wet, or that left the stain
    float silt = 0.f;    // 0..1: the stain of the water last in; it does not dry
    // One step: `immersion` m of the body under the surface now (0 out of the water), a body `height` m tall, in water
    // of that `waterSilt` (taken only while immersed).
    FTCORE_API void step(float immersion, float height, float dt, float dryScale = 1.f, float waterSilt = 0.f);
};

} // namespace ftcore
