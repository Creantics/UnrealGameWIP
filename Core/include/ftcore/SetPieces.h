#pragma once

// A story step played as a set piece (Data/Field/set_pieces.json): the swim, the van drive, the skiff, the rail bike
// race. Each row names its step (scene, beat, step) and its kind, and lays a straight course from the step's start:
// the goal stands `distance` m ahead along the start's facing and is reached within `radius` m of it while in the
// piece's own mode (swimming; seated in the vehicle). A race has a clock (`seconds`): run out and the piece starts
// again from its start, its tries counted. A vehicle row names its tuning (Data/Vehicles/<vehicle>.json); a `guide`
// row lays a guide line along the course (the skiff's channel, the rail bike's rail) for the vehicle to latch to.
// A `water` row lays a body over the course, a box from kSetPieceWaterMargin behind the start to as far past the goal,
// 2 * halfWidth wide, its surface at the start's height and its bed `depth` under it (a swim needs at least
// kWaterSwimDepth). Its optional `level` raises the surface `rise` m once the story has reached `fromScene` (the level
// toggle by story state: the host says whether that scene is reached; the bed stays put).
//
// Ids and numbers only, no text. The host's frame throughout: metres, x and y on the ground, the yaw in radians turning
// from +x toward +y (Unreal's), so a course drawn on any map works unchanged.
//
//   ftcore::SetPieceTable table;
//   if (!ftcore::importSetPieceTable(text, table, &error)) ...;          // allocates: at load
//   const ftcore::SetPieceRow* row = table.find(scene, beat, step);     // no allocation from here on
//   const ftcore::SetPieceCourse course = ftcore::setPieceCourse(*row, {x, y}, z, yaw);
//   ftcore::SetPieceRun run; run.begin(*row, course);
//   each frame: switch (run.tick({{x, y}, inMode}, dt)) { Reached: the step's goal; TimedOut: back to the start }
//   const ftcore::VehicleGuide g = ftcore::setPieceGuide(course, {x, y});        // offset in cm, for VehicleDrive
//   const ftcore::WaterBody w = ftcore::setPieceWater(*row, course, reached);   // the swim body, the level by state
//   const ftcore::SetPiecePilot p = ftcore::setPiecePilot(*row, course, {x, y}, heading, speed);  // unattended runs
//
// set_pieces.json:
//   { "version": 1,
//     "pieces": [ { "scene": "214", "beat": 5, "step": 0, "kind": "swim", "distance": 40, "radius": 3,
//                   "water": { "halfWidth": 12, "depth": 8, "level": { "rise": 1.5, "fromScene": "401" } } },
//                 { "scene": "112", "beat": 38, "step": 0, "kind": "railbike", "distance": 300, "radius": 6,
//                   "seconds": 45, "vehicle": "railbike", "guide": true } ] }
//   kind: swim, drive, skiff or railbike. A swim needs water and no vehicle; the others need a vehicle (a file name
//   without .json: a-z, 0-9, _). distance 5..2000 m, radius 1..20 m (under the distance), seconds 0 (no clock) or
//   10..900, water.halfWidth 2..200 m, water.depth 0.5..50 m, level.rise 0.1..20 m. A duplicate (scene, beat, step),
//   a missing key, a wrong type, a value out of range or an unknown key is refused with its path.

#include "ftcore/Api.h"
#include "ftcore/Explore.h"
#include "ftcore/VehicleDrive.h"
#include "ftcore/WaterBodies.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

enum class SetPieceKind : std::uint8_t { Swim, Drive, Skiff, RailBike };
inline constexpr int kSetPieceKinds = 4;
FTCORE_API const char* setPieceKindName(SetPieceKind kind);
// Whether the kind is played seated in a vehicle (every kind but the swim).
constexpr bool setPieceRides(SetPieceKind kind) { return kind != SetPieceKind::Swim; }

inline constexpr float kSetPieceWaterMargin = 10.f; // m of water behind the start and past the goal
inline constexpr float kSetPieceGuideMargin = 20.f; // m of guide line before the start and past the goal
inline constexpr float kSetPiecePilotEase = 25.f;   // m from the goal where the pilot eases off the throttle

struct SetPieceLevel {
    float rise = 0.f;      // m the surface stands higher once fromScene is reached
    std::string fromScene; // empty: no toggle
};

struct SetPieceWaterSpec {
    float halfWidth = 0.f; // m either side of the course
    float depth = 0.f;     // m of water: a swim's over the course floor; a ride's under its surface (see setPieceWater)
    SetPieceLevel level;
};

struct SetPieceRow {
    std::string scene;
    std::uint32_t beat = 0, step = 0;
    SetPieceKind kind = SetPieceKind::Swim;
    float distance = 0.f; // m from the start to the goal along the start's facing
    float radius = 0.f;   // m: the goal is reached this close to it
    float seconds = 0.f;  // the race's clock; 0: none
    std::string vehicle;  // Data/Vehicles/<vehicle>.json; empty for a swim
    bool guide = false;   // a guide line along the course
    bool hasWater = false;
    SetPieceWaterSpec water;
};

struct SetPieceTable {
    std::vector<SetPieceRow> rows;
    // The row for a step, or null. No allocation.
    FTCORE_API const SetPieceRow* find(std::string_view scene, std::uint32_t beat, std::uint32_t step) const;
};

// Reads set_pieces.json into `out` (cleared first; left empty on failure, `error` naming each fault by its path).
FTCORE_API bool importSetPieceTable(std::string_view json, SetPieceTable& out, std::string* error = nullptr);

// The course laid from a start: the start, the facing (unit), the goal, the start's height (the water's surface).
struct SetPieceCourse {
    Vec2 start{};
    Vec2 dir{1.f, 0.f};
    Vec2 goal{};
    float z = 0.f;
    float distance = 0.f;
    float radius = 0.f;
};
FTCORE_API SetPieceCourse setPieceCourse(const SetPieceRow& row, Vec2 start, float z, float yaw);
// How far p is along the course from the start (m; negative behind it), and its distance from the course's line (m,
// + on the side 90 degrees toward +y of the facing).
FTCORE_API float setPieceAlong(const SetPieceCourse& course, Vec2 p);
FTCORE_API float setPieceAside(const SetPieceCourse& course, Vec2 p);

// The guide line along the course as VehicleDrive's guide (its offset in cm): present from kSetPieceGuideMargin
// before the start to as far past the goal. Absent for a row with no guide.
FTCORE_API VehicleGuide setPieceGuide(const SetPieceRow& row, const SetPieceCourse& course, Vec2 p);

// The water over the course (a lake box turned to the facing; flat bed, no flow), its surface `rise` higher when
// `levelReached`. The course's z is its floor (the grey ground the lead stands on; the lead's water column is read
// from the real floor under it, not the body's bed). A swim's water stands `depth` over that floor, so the lead swims
// from its first stroke on flat ground; its bed is the floor. A ride's surface is the floor (the vehicle rides on it)
// and its bed `depth` under that, so the lead stays dry at the low level; a ride lays its water once the lead is
// seated. A row with no water gives a body with zero half sizes (covers nothing).
FTCORE_API WaterBody setPieceWater(const SetPieceRow& row, const SetPieceCourse& course, bool levelReached);

// The unattended run's hands: a vehicle steers for the goal (ignored by the drive while latched) at full throttle,
// easing off inside kSetPiecePilotEase and braking inside the radius; a swimmer heads for the goal.
struct SetPiecePilot {
    float throttle = 0.f, brake = 0.f, steer = 0.f; // VehicleInput's
    Vec2 swim{};                                     // unit: the way to swim (zero at the goal)
};
// heading in radians (the vehicle's, as VehicleState); speed in m/s.
FTCORE_API SetPiecePilot setPiecePilot(const SetPieceRow& row, const SetPieceCourse& course, Vec2 p, float heading,
                                       float speed);

enum class SetPieceEvent : std::uint8_t { None, Reached, TimedOut };

struct SetPieceSample {
    Vec2 at{};
    bool inMode = false; // swimming (a swim); seated in the vehicle (the others)
};

// One play of a set piece. Allocation-free.
class SetPieceRun {
public:
    FTCORE_API void begin(const SetPieceRow& row, const SetPieceCourse& course);
    // Steps the clock and the counts. Reached once (then None on every later tick); TimedOut when a race's clock runs
    // out, after which the run starts again (the host puts the player back at the start and calls restart()).
    FTCORE_API SetPieceEvent tick(const SetPieceSample& sample, float dt);
    // Starts the try again: the clock and the metres back to zero, the tries kept.
    FTCORE_API void restart();

    bool done() const { return done_; }
    float time() const { return time_; }         // s in this try
    float modeMetres() const { return mode_; }   // m moved in the piece's mode this try
    float otherMetres() const { return other_; } // m moved out of it this try
    float bestAlong() const { return best_; }    // m: the farthest along the course this try
    int tries() const { return tries_; }         // 1 on the first
    const SetPieceCourse& course() const { return course_; }

private:
    SetPieceCourse course_{};
    float seconds_ = 0.f;
    float time_ = 0.f, mode_ = 0.f, other_ = 0.f, best_ = 0.f;
    Vec2 last_{};
    bool hasLast_ = false;
    bool done_ = false;
    bool begun_ = false;
    int tries_ = 0;
};

} // namespace ftcore
