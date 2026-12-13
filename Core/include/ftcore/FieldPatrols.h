#pragma once
// FieldPatrols: an open-world guard patrol on a story field step (row 2.8). A row names its step (scene, beat,
// step), its world, and the line-up the guard fights with (arena kinds). When the step's field walk begins, the patrol
// walks across the lead's way, `ahead` m out along the start's facing, between two waypoints `width` m either side of
// that line, and it holds the way: the step's goal doesn't count while the guard stands. Contact opens an arena fight
// in place with the row's line-up; won, the guard is gone and the walk goes on; lost, the guard goes back to its route.
//
// Data/Field/patrols.json:
//   { "version": 1, "patrols": [ { "world": "w", "scene": "s", "beat": 3, "step": 0, "enemies": ["brute", "spitter"],
//                                  "ahead": 8, "width": 4 } ] }
//   world: a world id; enemies: 1..5 arena kinds (letters, digits, '_'), checked against the arena table by the
//   caller; ahead: 4..40 m (default 8); width: 2..20 m (default 5). One row per step.
//
//   ftcore::FieldPatrolTable t;
//   if (!ftcore::importFieldPatrols(json, t, &error)) ...;                     // allocates: at load
//   const ftcore::FieldPatrolRow* row = t.find(scene, beat, step);             // no allocation from here on
//   const ftcore::GuardSpec spec = ftcore::fieldPatrolGuard(*row, start, facing);
//   ftcore::fieldPatrolLineup(*row, buffer)                                    // "brute,spitter", as lineupIds writes

#include "ftcore/Api.h"
#include "ftcore/Guard.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr std::size_t kFieldPatrolMaxEnemies = 5;
inline constexpr float kFieldPatrolAhead = 8.f;
inline constexpr float kFieldPatrolWidth = 5.f;

struct FieldPatrolRow {
    std::string world;
    std::string scene;
    std::uint32_t beat = 0;
    std::uint32_t step = 0;
    std::vector<std::string> enemies;
    float ahead = kFieldPatrolAhead; // m out along the start's facing
    float width = kFieldPatrolWidth; // m either side of the line
};

struct FieldPatrolTable {
    std::vector<FieldPatrolRow> rows;
    FTCORE_API const FieldPatrolRow* find(std::string_view scene, std::uint32_t beat, std::uint32_t step) const;
};

// Reads the table; false, with *error (every fault, one per line), on anything wrong (`out` is then empty).
FTCORE_API bool importFieldPatrols(std::string_view json, FieldPatrolTable& out, std::string* error);

// The guard: a two-point route across the start's facing (a unit direction; m, engine frame), `ahead` m out, starting
// on one side and facing the other. A facing of no length gives a sentry at the start. No allocation.
FTCORE_API GuardSpec fieldPatrolGuard(const FieldPatrolRow& row, Vec2 start, Vec2 facing);

// The guard on the way the lead will walk: `path` (n points, m, engine frame; path[0] the lead's start) is the navmesh's
// path toward the step's marker. The guard's middle is `ahead` m along it, and it paces along the path, `width` m each
// way (route[0] the far end, route[1] the near end, never nearer the start than half `ahead`), facing the lead's way
// back: on the path, never across it into whatever lines the way. A path shorter than `ahead`: its middle at the
// path's end. No path (fewer than two points, or no length): today's facing rule (fieldPatrolGuard), and *onPath false
// so the host warns. No allocation.
FTCORE_API GuardSpec fieldPatrolGuardOnPath(const FieldPatrolRow& row, const Vec2* path, std::size_t n, Vec2 facing, bool* onPath = nullptr);

// The point `arc` m along a polyline (clamped to its ends) and the unit direction of the segment it falls on. False
// for no path (fewer than two points, or no length). No allocation.
FTCORE_API bool pathPointAt(const Vec2* path, std::size_t n, float arc, Vec2& at, Vec2& dir);

// The row's line-up as the arena reads a step's ("brute,spitter"), into `out` (cleared first; it keeps its capacity,
// so a reserved string doesn't allocate).
FTCORE_API void fieldPatrolLineup(const FieldPatrolRow& row, std::string& out);

} // namespace ftcore
