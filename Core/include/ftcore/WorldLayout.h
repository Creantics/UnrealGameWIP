#pragma once

// The three big worlds' blockout layouts (Data/Field/worlds.json, WorldTable) and the map each one
// generates (WorldLayout), shared by the Unreal map builder and the field screen at run time.
//
//   ftcore::WorldTable table;
//   if (!ftcore::importWorldTable(text, table, &error)) ...;               // allocates: at load
//   ftcore::WorldLayout layout;
//   if (!ftcore::generateWorldLayout(table.worlds[0], layout, &error)) ...; // deterministic per seed
//   const ftcore::Vec2 at = layout.toWorld(district, goal);                // no allocation
//
// A world is a square of `side` metres centred on the origin. It holds districts (a clear plaza
// ringed by blockout buildings, with a tall landmark; the climax site's ring stays open over the
// half that faces the world's centre, so its plaza looks out over the world), straight roads
// between district centres that join every district, and scattered trees and rocks on the open
// ground between them. Nothing on the map stands on a road or in a plaza, so a walk along roads, or
// anywhere inside a plaza, is straight and clear.
//
// Each district has its own frame, the frame of Data/Field/goals.json: the origin is the spawn,
// +x is the way the spawn faces (toward the world's centre) and +y is to its left. Every goal and
// waypoint of goals.json (x -12..30, y -26..26) lies inside the plaza, so a story field step plays
// the same in any district as on the Explore map.
//
// A map built from a world's own plan rather than from the generator places its districts itself
// (pinDistricts): each district's frame moves to the map's centre and spawn, and the rest of the
// generated layout stays as it was, unbuilt on that map.
//
// worlds.json (ids and numbers only, no story text):
//   { "version": 1,
//     "worlds": [ { "id": "solhaven", "map": "World_Solhaven", "style": "solhaven", "kind": "town",
//                   "side": 1000, "seed": 3, "districts": 16,
//                   "story": ["Solhaven"],
//                   "sites": [ { "district": 0, "tier": "entry" }, { "district": 14, "tier": "climax" } ] } ],
//     "scenes": [ { "scene": "SC-X", "world": "solhaven", "district": 2, "style": "inksolhaven" } ],
//     "overworld": { "map": "Overworld", "side": 480, "seed": 7 } }
//   `kind` is town, towers or ruins (the buildings' shape). `combat` is retired and ignored with a
//   warning: each fight names its own system in Data/Battle/encounters.json (ftcore/Encounter.h,
//   docs/COMBAT_SYSTEMS.md). `story` lists the script's scene
//   world names the world plays (checked by a test against the script). A scene's field steps play
//   in its district; `style` optionally overrides the world's style for that scene. A scene not
//   listed plays on the Explore map. `overworld` (optional) is the small map that joins the worlds
//   (ftcore/Overworld.h); without it the story goes straight from one world to the next. `sites`
//   (optional) marks the districts the ground is shaped around (ftcore/Terrain.h): the `entry`
//   (where the world starts), the `climax` and any number of `major` sites, each district at most
//   once; when present it has exactly one entry and one climax. Unknown keys are warnings; anything
//   else wrong is an error.
//   `grey` (optional, a world's) names the world's grey map; mapFor(true) opens it in place of `map`. A
//   scene's `start` (optional: {"x", "y", "z", "yaw"}, the world's plan frame, see SceneStart.h) is where the
//   party stands when the scene plays: its steps begin there, with no walk from the scene before.
//     "scenes": [ { "scene": "p03", "world": "town_a", "district": 0, "start": {"x": -32.2, "y": 551.5, "z": 140, "yaw": 19.9} } ]

#include "ftcore/Api.h"
#include "ftcore/Explore.h"
#include "ftcore/SceneStart.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

enum class WorldKind : std::uint8_t {
    Town,   // houses with pitched roofs
    Towers, // tall flat-topped blocks
    Ruins,  // low broken walls and stubs, sparse
};

// How much the ground makes of a district (ftcore/Terrain.h). An ordinary district has no site.
enum class SiteTier : std::uint8_t {
    Entry,  // where the world starts: kept at the base height, gentle
    Major,  // a raised or sunken site at its kind's height
    Climax, // the world's highest (or deepest) site
};

struct WorldSite {
    std::uint32_t district = 0;
    SiteTier tier = SiteTier::Major;
};

struct WorldSpec {
    static constexpr float kMinSide = 600.f;
    static constexpr float kMaxSide = 4000.f;

    std::string id;    // "solhaven": lower-case letters, digits and '_'
    std::string map;   // the Unreal map under /Game/Maps
    std::string style; // the style controller's spec ("solhaven")
    WorldKind kind = WorldKind::Town;
    float side = 1000.f;
    std::uint32_t seed = 1;
    std::uint32_t districts = 8;
    std::vector<std::string> story; // the script's world names this world plays
    std::vector<WorldSite> sites;   // empty, or one entry, one climax and any majors
    std::string grey;               // the world's grey map; empty: none
    float greySide = 0.f;           // the plan square its grey map was built on (m); 0: `side`

    // The map the world opens on: its grey map when `greyMaps` and it has one, else `map`. No allocation.
    std::string_view mapFor(bool greyMaps) const { return greyMaps && !grey.empty() ? std::string_view(grey) : std::string_view(map); }
    // The plan side a scene start converts with (SceneStart.h): starts are points of the grey map, which may have
    // been built on a larger square than the world's own. No allocation.
    double startSide() const { return greySide > 0.f ? greySide : side; }
};

struct WorldScene {
    std::string scene;
    std::uint32_t world = 0;    // index into WorldTable::worlds
    std::uint32_t district = 0; // < that world's districts
    std::string style;          // empty: the world's own
    bool hasStart = false;      // the row gives a `start`
    PlanStart start;            // where the party stands when the scene plays (plan frame)
};

// Where a field step plays: a world and, when known, a start in its plan frame.
struct StepPlace {
    int world = -1;             // index into WorldTable::worlds
    std::uint32_t district = 0; // the scene's district (0 for a step's own world)
    bool hasStart = false;
    PlanStart start;
};

struct OverworldSpec {
    static constexpr float kMinSide = 300.f;
    static constexpr float kMaxSide = 1200.f;

    bool present = false;
    std::string map; // the Unreal map under /Game/Maps
    float side = 480.f;
    std::uint32_t seed = 1;
};

struct WorldTable {
    std::vector<WorldSpec> worlds;
    std::vector<WorldScene> scenes;
    OverworldSpec overworld;

    // No allocation. Null when the scene plays on the Explore map.
    FTCORE_API const WorldScene* findScene(std::string_view scene) const;
    // The world with this id, map name or grey map name, or -1.
    FTCORE_API int findWorld(std::string_view idOrMap) const;
};

// A local setting "<world id>=<map>" (a git-ignored config line) names a world's grey map, over the table's own
// `grey`: so a private map name never has to enter the shared worlds.json. False, with *why, when the line does not
// read, names no world, or names a map that is a world's already.
FTCORE_API bool setGreyMap(WorldTable& table, std::string_view entry, std::string* why = nullptr);

// The plan side a director spawned at run time carries (a grey map built with no director of its own). A grey map is
// built in the plan frame on its world's startSide() (engine = (x - side/2, side/2 - y)), so a director spawned on it
// reads plan points (-WorldStartAt, -StillCam, the minimap) with that side; on any other map, or with no world row,
// side 0 (engine metres). `source` says where the side came from, for the spawn's line. No allocation.
struct SpawnedPlanSide {
    double side = 0.0;
    const char* source = "no world row: engine metres";
};
FTCORE_API SpawnedPlanSide spawnedDirectorPlanSide(const WorldTable& table, int world, std::string_view mapName);

// The place a field step of `scene` plays (the beta rule: a scene with a start begins there). A step may name its
// own world (`stepWorld`, a world id) and start (`stepStart`, "x,y,z,yaw"), for a scene that plays in two worlds;
// each one it names wins over the scene's row. A step's own world takes the scene's start only when it is the
// scene's world. False, with *why, when the step names a world or start that does not read, or when neither the
// step nor the scene names a world (the step plays on the Explore map). No allocation but *why.
FTCORE_API bool stepPlace(const WorldTable& table, std::string_view scene, std::string_view stepWorld,
                          std::string_view stepStart, StepPlace& out, std::string* why = nullptr);

// On failure `out` is empty and *error lists each problem with its path, one per line.
FTCORE_API bool importWorldTable(std::string_view json, WorldTable& out, std::string* error = nullptr,
                                 std::vector<std::string>* warnings = nullptr);

// The long package name the engine opens a map by: kMapFolder and the map's name ("World_Solhaven" opens
// "/Game/Maps/World_Solhaven"). Data and the screens name their maps short, and the loader takes only short
// names (letters, digits and _), but the engine resolves a short name to whichever package of that name
// it finds first anywhere under /Game, so a stray local copy can stand in for the real map. Every map is
// opened by this long name. A name that is already long (it starts with '/') comes back as it is, and an
// empty one stays empty.
inline constexpr std::string_view kMapFolder = "/Game/Maps/";
FTCORE_API std::string mapPackage(std::string_view map);

struct WorldDistrict {
    Vec2 centre;    // the plaza's centre
    Vec2 origin;    // the spawn (goals.json's origin)
    Vec2 forward;   // unit: the spawn's facing (local +x)
    Vec2 landmark;  // base of the landmark, in the building ring
    float landmarkHeight = 0.f;
    std::uint8_t landmarkShape = 0; // 0 a pillar, 1 a pillar with a ring, 2 a stepped spire
};

struct WorldRoad {
    std::uint8_t a = 0, b = 0; // district indices
};

struct WorldBlock {
    Vec2 pos;
    float yaw = 0.f; // radians
    float width = 0.f, depth = 0.f, height = 0.f;
    std::uint8_t district = 0;
    bool roof = false;
};

struct WorldProp {
    Vec2 pos;
    float scale = 1.f;
    std::uint8_t kind = 0; // 0 a tree, 1 a rock
};

// A district a map places itself: its plaza's centre and, when the map names one, its spawn, both in
// the world's frame (metres).
struct DistrictPin {
    Vec2 centre;
    Vec2 spawn;
    bool hasSpawn = false;
};

class WorldLayout {
public:
    static constexpr std::size_t kMaxDistricts = 16;
    static constexpr std::size_t kMaxRoads = 32;
    static constexpr std::size_t kMaxBlocks = 512;
    static constexpr std::size_t kMaxProps = 2048;

    // goals.json's box (district frame) and the plaza circle that covers it.
    static constexpr float kPlazaMinX = -12.f, kPlazaMaxX = 30.f, kPlazaMaxAbsY = 26.f;
    static constexpr float kPlazaCentreX = 9.f;  // the plaza's centre in the district frame
    static constexpr float kPlazaRadius = 36.f;  // > half the box's diagonal (33.4)
    static constexpr float kDistrictRadius = 62.f; // plaza + building ring
    static constexpr float kRoadWidth = 6.f;
    static constexpr float kEdgeMargin = 80.f;   // district centres stay this far inside the edge
    static constexpr float kMinSpacing = 150.f;  // between district centres
    static constexpr float kLandmarkRadius = 4.f;

    float side() const { return side_; }
    WorldKind kind() const { return kind_; }
    std::size_t districtCount() const { return districtCount_; }
    std::size_t roadCount() const { return roadCount_; }
    std::size_t blockCount() const { return blockCount_; }
    std::size_t propCount() const { return propCount_; }
    const WorldDistrict& district(std::size_t i) const { return districts_[i]; }
    const WorldRoad& road(std::size_t i) const { return roads_[i]; }
    const WorldBlock& block(std::size_t i) const { return blocks_[i]; }
    const WorldProp& prop(std::size_t i) const { return props_[i]; }

    // District frame <-> world (metres). No allocation.
    Vec2 toWorld(std::size_t district, Vec2 local) const;
    Vec2 toLocal(std::size_t district, Vec2 world) const;
    // The spawn's yaw in radians (atan2 of forward).
    FTCORE_API float spawnYaw(std::size_t district) const;

    // The generator's spawn for a plaza centre: kPlazaCentreX behind it, facing the world's centre
    // (facing +x from the centre itself).
    FTCORE_API static Vec2 spawnFor(Vec2 centre);
    // Moves every district to a map's own place, pins[i] for district i: its centre, and its spawn
    // (spawnFor(centre) unless the pin names one), facing from the spawn toward the centre. The roads,
    // blocks, props, landmarks and the road graph that tour() walks stay as generated: a map that places
    // its own districts builds none of them and walks between districts on its navmesh. False, with the
    // layout unchanged, when count isn't districtCount(), a centre or spawn lies outside the square, or a
    // named spawn is under 1 m from its centre. No allocation beyond the error text.
    FTCORE_API bool pinDistricts(const DistrictPin* pins, std::size_t count, std::string* error = nullptr);

    // Distance from p to the nearest road's centre line (a large number with no roads).
    FTCORE_API float roadDistance(Vec2 p) const;
    // The district whose ring contains p (the nearest centre where rings overlap, as a map's own
    // districts may), or -1.
    FTCORE_API int districtAt(Vec2 p) const;
    // Whether roads a-b exist (either way round).
    FTCORE_API bool joined(std::size_t a, std::size_t b) const;

    // A walk over the roads from district `from` that reaches every district: each consecutive pair
    // is joined by a road (a depth-first tour, walking back along roads already taken). Writes at
    // most `capacity` district indices; returns how many. No allocation.
    FTCORE_API std::size_t tour(std::size_t from, std::uint8_t* out, std::size_t capacity) const;

private:
    friend FTCORE_API bool generateWorldLayout(const WorldSpec&, WorldLayout&, std::string*);

    float side_ = 0.f;
    WorldKind kind_ = WorldKind::Town;
    std::size_t districtCount_ = 0, roadCount_ = 0, blockCount_ = 0, propCount_ = 0;
    std::array<WorldDistrict, kMaxDistricts> districts_{};
    std::array<WorldRoad, kMaxRoads> roads_{};
    std::array<WorldBlock, kMaxBlocks> blocks_{};
    std::array<WorldProp, kMaxProps> props_{};
};

inline Vec2 WorldLayout::toWorld(std::size_t district, Vec2 local) const {
    const WorldDistrict& d = districts_[district];
    return {d.origin.x + d.forward.x * local.x - d.forward.y * local.y,
            d.origin.y + d.forward.y * local.x + d.forward.x * local.y};
}

inline Vec2 WorldLayout::toLocal(std::size_t district, Vec2 world) const {
    const WorldDistrict& d = districts_[district];
    const float dx = world.x - d.origin.x;
    const float dy = world.y - d.origin.y;
    return {dx * d.forward.x + dy * d.forward.y, -dx * d.forward.y + dy * d.forward.x};
}

// Deterministic in the spec. Fails (and says why) when the districts don't fit at kMinSpacing or
// the roads can't join them all without crossing another district.
FTCORE_API bool generateWorldLayout(const WorldSpec& spec, WorldLayout& out, std::string* error = nullptr);

} // namespace ftcore
