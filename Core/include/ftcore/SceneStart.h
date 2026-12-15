#pragma once

// Where a scene, or one field step of it, starts the party: a point and a facing in a world's plan frame, and
// the one conversion of that frame to the engine's.
//
//   ftcore::PlanStart at{-32.2, 551.5, 140.0, 19.9};          // metres, x east, y north; yaw from east, ccw
//   const ftcore::EngineStart e = ftcore::planStartToEngine(at, 1000.0);
//   // e: X -53220 cm, Y -5150 cm, Z 14000 cm, yaw -19.9 (Unreal: X east, Y south, yaw clockwise)
//
// The plan frame is the massing tables' (ftcore::massingEnginePoint, MassingPlan.h): a square `side` metres across,
// its south-west corner at (0, 0). The engine frame is centred on the square, Y points south, and a yaw turns
// clockwise seen from above, so a plan facing becomes its negative. No allocation.

#include "ftcore/Api.h"

#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

struct PlanStart {
    double x = 0.0, y = 0.0, z = 0.0; // metres, plan frame
    double yaw = 0.0;                 // degrees counter-clockwise from east
};

struct EngineStart {
    double x = 0.0, y = 0.0, z = 0.0; // centimetres, engine frame
    double yaw = 0.0;                 // the engine's yaw, degrees, in (-180, 180]
};

FTCORE_API EngineStart planStartToEngine(const PlanStart& start, double side);

// Setting the party down at a scene start: a trace straight down from kStartFloorAbove over the start's z to
// kStartFloorBelow under it, its first hit the floor. A start a little over its floor, or a little under it, lands on
// it rather than dropping or standing in it. Metres.
inline constexpr double kStartFloorAbove = 0.5;
inline constexpr double kStartFloorBelow = 1.5;

struct StartFloor {
    bool found = false; // a floor within the trace's reach
    double feet = 0.0;  // where the feet go: the floor found, else the start's z
    double gap = 0.0;   // the start's z over the floor (negative: the start under it); 0 when none is found
};

// The pick from the trace's result: `hit` and its height `hitZ` (both in the start's frame). A hit outside the reach
// counts as none. No allocation.
inline StartFloor startFloorPick(double startZ, bool hit, double hitZ) {
    StartFloor f;
    f.feet = startZ;
    if (hit && hitZ <= startZ + kStartFloorAbove && hitZ >= startZ - kStartFloorBelow) {
        f.found = true;
        f.feet = hitZ;
        f.gap = startZ - hitZ;
    }
    return f;
}

// A field patrol's catch: where the lead stood when the patrol's fight opened. The fight itself stands on the ground
// found under its zone; after it the lead goes back to the catch point, on the floor the set-down's trace finds under
// its feet there (from kStartFloorAbove over them to kStartFloorBelow under them, the first hit), or at the feet's own
// height when no floor is in reach, so a lead caught on a deck goes back onto the deck. Metres. No allocation.
struct PatrolCatchFloor {
    bool found = false; // a floor within the trace's reach under the lead's feet
    double z = 0.0;     // where the lead's feet go back to
};

inline PatrolCatchFloor patrolCatchFloorPick(double feetZ, bool hit, double hitZ) {
    const StartFloor f = startFloorPick(feetZ, hit, hitZ);
    PatrolCatchFloor out;
    out.found = f.found;
    out.z = f.feet;
    return out;
}

// A field step that runs in place (on the map the step before it left the party on) takes the set-down at its own start
// when the lead stands away from it: more than kInPlaceReach across, or its feet outside the set-down trace's span of the
// start's height (kStartFloorAbove over it to kStartFloorBelow under it). A step with no start of its own on the map walks
// on from where the lead stands. `dx`, `dy`: the start less the lead, metres; `dz`: the lead's feet less the start's
// height, metres. No allocation.
inline constexpr double kInPlaceReach = 5.0;

inline bool inPlaceSetDown(bool hasStart, double dx, double dy, double dz) {
    if (!hasStart) return false;
    return dx * dx + dy * dy > kInPlaceReach * kInPlaceReach || dz > kStartFloorAbove || dz < -kStartFloorBelow;
}

// The set-down's after-tick check: from the set-down it waits for one movement update of the lead (counted by
// `moved`), or `wait` seconds for the fault, and is `due` at the host's first tick after either. While it waits no
// movement input is given to the lead (`holdsMoveInput`), so the update it measures is the set-down's alone: the lead
// stood where it was put, not a first step an autopilot pressed in the same frame. No allocation.
struct StartFloorCheck {
    double giveUpAt = -1.0; // time of the no-movement fault; below 0 when no check waits
    int moves = 0;          // movement updates since the set-down

    void begin(double now, double wait) noexcept {
        giveUpAt = now + (wait > 0.0 ? wait : 0.0);
        moves = 0;
    }
    void moved() noexcept {
        if (waiting()) ++moves;
    }
    bool waiting() const noexcept { return giveUpAt >= 0.0; }
    bool due(double now) const noexcept { return waiting() && (moves > 0 || now >= giveUpAt); }
    bool holdsMoveInput() const noexcept { return waiting(); }
    void end() noexcept { giveUpAt = -1.0; }
};

// "x,y,z,yaw" (four numbers, spaces allowed around each) as a plan start. False, `out` untouched, on anything else
// (a missing or extra number, a non-finite one, |yaw| over 360). No allocation.
FTCORE_API bool parsePlanStart(std::string_view text, PlanStart& out);

// Whether a map opened for a story step must get an explore director at play (a grey map built without one, so
// its field and in-world arena steps have a host): the step is carried and not done, it plays in a big world
// (`stepWorld` set), and the map holds no director of its own. A map that holds one keeps it: never a second.
FTCORE_API bool storyDirectorNeeded(bool stepCarried, bool stepDone, std::string_view stepWorld, int directorsOnMap);
// Whether a map opened bare (no live story step) must get an explore director for its world's boot switches: no step
// is live, the map is a world's (`mapWorld`, WorldTable::findWorld of the map's name, >= 0), a world boot switch was
// given (-WorldStartAt, -WorldDistrict or -WorldAutoPlay: only these read the world), and the map holds no director of
// its own. Any other bare launch (a map screen, a standalone arena, a still) stays as it is. No allocation.
FTCORE_API bool bareMapDirectorNeeded(bool stepLive, int mapWorld, bool worldSwitch, int directorsOnMap);
// The world a bare map's runtime director plays for, or -1 when it gets none. Two cases spawn one, each only with no live
// story step and no director of the map's own:
// - bareMapDirectorNeeded's: a world's map with a world boot switch (`mapWorld`);
// - an optional-fight sweep (-OptionalFights): the map's world is `mapWorld` when the map is a world's, else `linkWorld`,
//   the world its row in the links' maps table names (mapInfo; -1 when it has none), so a small arena map gets one too.
// A live step keeps its own rule (storyDirectorNeeded), so play's door route is unchanged. No allocation.
FTCORE_API int bareMapDirectorWorld(bool stepLive, int mapWorld, int linkWorld, bool worldSwitch, bool optionalFights,
                                    int directorsOnMap);

// The story's launch switches, over the game's config when given (so a launch file can point the game at a story folder
// and its grey maps without editing a settings file):
//   -StoryDir=<folder>          the story folder (quotes allowed: -StoryDir="D:/a b/story")
//   -GreyMaps                   open each world on its grey map
//   -GreyMap=<world id>=<map>   a world's grey map (repeatable; WorldLayout.h setGreyMap reads each)
// Switch names are case-insensitive; other tokens are ignored. False, with *why, on a switch given with no value.
struct LaunchStory {
    bool hasStoryDir = false;
    std::string storyDir;
    bool greyMaps = false;
    std::vector<std::string> greyMapEntries;
};
FTCORE_API bool parseLaunchStory(std::string_view commandLine, LaunchStory& out, std::string* why = nullptr);

} // namespace ftcore
