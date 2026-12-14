#pragma once
// OptionalFight: the fights no story step plays (the optional bosses' own arenas), and the arena each one plays in.
//
// Two tables:
//   fights  Data/Battle/optional_fights.json, shared:
//             { "version": 1, "fights": [ { "id": "opt_01", "world": "solhaven", "boss": "opt_boss_01",
//                                           "enemies": ["kite_boss", "skirmisher"] } ] }
//           id: lower-case letters, digits and _; world: a worlds.json id; boss: the fight's one boss, its script
//           Data/Battle/boss_script/<boss>.json (BossScript.h, ArenaBoss.h importBossScript; an id of a-z, 0-9 and _,
//           up to 15 characters, no two fights the same); enemies: 1..kMaxOptionalFoes arena kinds (arena.json
//           `enemies` ids), the first the boss's stand-in (the script plays on slot 0), then at most two grunts.
//           Every fight here is optional: no story step names it, none waits on it, and it moves no story count (it
//           is not a row of encounters.json).
//   arenas  CSV beside the map links (-Links=<folder>/optional_arenas.csv); it names maps and places, so it stays out
//           of the shared data, as they do:
//             arena,fight,map,x,y,z,yaw,ring
//           arena: the arena's id (letters, digits, _ and -); fight: a fight of the fights table: each fight plays in
//           one arena, each arena holds one fight; map: a map MapLinks.h's mapInfo knows (a world's own map or a row
//           of the maps table), of the fight's world; x, y, z: the middle of the arena's floor in that map's plan
//           frame (m), where the fight's ring is centred and its figures stand; yaw: the way the lead faces there
//           (plan degrees, counter-clockwise from east); ring: the ring's radius (m), sized to the arena's walls or
//           edge (kOptionalRingMin..kOptionalRingMax; 0: sized by the fight's foes).
//           A header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
//   ftcore::OptionalFightTable fights;
//   if (!ftcore::importOptionalFights(json, arena.enemyIds, worlds, fights, &error)) ...;    // allocates: at load
//   if (!ftcore::importOptionalArenas(csv, fights, links, worlds, arenas, &error)) ...;     // allocates: at load
//   ftcore::optionalArenasOn(arenas, "World_Grey_X", order);                                // this map's, in order
//
// Header-only. All or nothing: a refused row leaves the output empty and *error names the table, the row and why.

#include "ftcore/Json.h"
#include "ftcore/MapLinks.h"
#include "ftcore/SceneStart.h"
#include "ftcore/WorldLayout.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ftcore {

inline constexpr std::size_t kMaxOptionalFoes = 3; // the boss and at most two grunts
inline constexpr double kOptionalRingMin = 6.0;
inline constexpr double kOptionalRingMax = 80.0;

struct OptionalFight {
    std::string id;
    std::string world;
    int worldIndex = -1;                // into the WorldTable
    std::string boss;                   // its boss script's id
    std::vector<std::string> enemies;   // arena kinds, in line-up order; the first is the boss's stand-in
    std::string lineup;                 // the same, comma-separated (what the arena host reads)
};

struct OptionalFightTable {
    std::vector<OptionalFight> fights;

    int find(std::string_view id) const {
        for (std::size_t i = 0; i < fights.size(); ++i)
            if (fights[i].id == id) return static_cast<int>(i);
        return -1;
    }
};

struct OptionalArena {
    std::string arena;
    std::string fight;
    int fightIndex = -1;  // into OptionalFightTable::fights
    std::string map;
    PlanStart at;         // the floor's middle and the lead's facing, plan frame
    double side = 0.0;    // the map's plan side (mapInfo), for planStartToEngine
    double ring = 0.0;    // m; 0: sized by the foes
    int line = 0;         // its line in the table
};

namespace optfight_detail {

inline bool arenaId(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}

inline bool bossId(std::string_view s) {
    if (s.empty() || s.size() > 15) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

inline bool listed(const std::vector<std::string>& ids, std::string_view id) {
    for (const std::string& s : ids)
        if (s == id) return true;
    return false;
}

} // namespace optfight_detail

// Reads the fights table, each kind checked against `arenaKinds` (arena.json's enemy ids) and each world against
// `worlds`. False, `out` empty, with *error naming the first refused fight.
inline bool importOptionalFights(std::string_view json, const std::vector<std::string>& arenaKinds, const WorldTable& worlds,
                                 OptionalFightTable& out, std::string* error = nullptr) {
    using namespace maplinks_detail;
    out = OptionalFightTable{};
    auto fail = [&](const std::string& why) {
        if (error) *error = "optional fights: " + why;
        return false;
    };
    JsonDocument doc;
    std::string parseError;
    if (!doc.parse(json, &parseError)) return fail(parseError);
    const JsonValue root = doc.root();
    if (!root.isObject()) return fail("expected an object");
    if (const JsonValue v = root["version"]; !(v.isInteger() && v.integer() == 1)) return fail("version: expected 1");
    const JsonValue list = root["fights"];
    if (!list.isArray()) return fail("fights: expected an array");
    OptionalFightTable t;
    for (std::uint32_t i = 0; i < list.size(); ++i) {
        const JsonValue j = list[i];
        const std::string path = "fights[" + std::to_string(i) + "]";
        if (!j.isObject()) return fail(path + ": expected an object");
        OptionalFight f;
        f.id = std::string(j["id"].string());
        if (!j["id"].isString() || !lowerId(f.id)) return fail(path + ".id: expected a fight id (lower-case letters, digits and _)");
        if (t.find(f.id) >= 0) return fail(path + ".id: fight " + f.id + " given twice");
        f.world = std::string(j["world"].string());
        f.worldIndex = worldById(worlds, f.world);
        if (!j["world"].isString() || f.worldIndex < 0) return fail(path + ".world: '" + f.world + "' is not a world of worlds.json");
        f.boss = std::string(j["boss"].string());
        if (!j["boss"].isString() || !optfight_detail::bossId(f.boss))
            return fail(path + ".boss: expected the fight's boss script id (a-z, 0-9 and _, up to 15 characters)");
        for (const OptionalFight& o : t.fights)
            if (o.boss == f.boss) return fail(path + ".boss: boss " + f.boss + " is fight " + o.id + "'s too");
        const JsonValue foes = j["enemies"];
        if (!foes.isArray() || foes.size() == 0 || foes.size() > kMaxOptionalFoes)
            return fail(path + ".enemies: expected 1.." + std::to_string(kMaxOptionalFoes) + " arena kinds (the boss's stand-in, then at most two grunts)");
        for (std::uint32_t k = 0; k < foes.size(); ++k) {
            const std::string kind(foes[k].string());
            if (!foes[k].isString() || !optfight_detail::listed(arenaKinds, kind))
                return fail(path + ".enemies[" + std::to_string(k) + "]: '" + kind + "' is not an arena kind (arena.json enemies)");
            f.lineup += (f.lineup.empty() ? "" : ",") + kind;
            f.enemies.push_back(kind);
        }
        t.fights.push_back(std::move(f));
    }
    out = std::move(t);
    return true;
}

// Reads the arenas table against `fights`, the map links (`links`, for the maps' worlds and sides) and `worlds`.
// Every fight must have its arena and every arena its fight. False, `out` empty, with *error naming the first refused
// line, or the first fight left without an arena.
inline bool importOptionalArenas(std::string_view csv, const OptionalFightTable& fights, const MapLinkTable& links,
                                 const WorldTable& worlds, std::vector<OptionalArena>& out, std::string* error = nullptr) {
    using namespace maplinks_detail;
    out.clear();
    std::vector<OptionalArena> rows;
    std::vector<int> used(fights.fights.size(), 0);
    std::string why;
    const bool ok = eachRow(csv, "optional arenas", "arena,fight,map,x,y,z,yaw,ring",
        [&](int line, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 8) return "want 8 columns, got " + std::to_string(f.size());
            OptionalArena a;
            a.line = line;
            a.arena = std::string(f[0]);
            if (!optfight_detail::arenaId(a.arena)) return "arena '" + a.arena + "' is not an arena id (letters, digits, _ and -)";
            for (const OptionalArena& r : rows)
                if (r.arena == a.arena) return "arena " + a.arena + " given twice";
            a.fight = std::string(f[1]);
            a.fightIndex = fights.find(a.fight);
            if (a.fightIndex < 0) return "fight '" + a.fight + "' is not an optional fight";
            if (used[static_cast<std::size_t>(a.fightIndex)]++ > 0) return "fight " + a.fight + " has a second arena";
            a.map = std::string(f[2]);
            MapInfo info;
            if (!word(a.map) || !mapInfo(links, worlds, a.map, info) || info.side <= 0.0)
                return "map '" + a.map + "' is not a known map with a plan side (a world's own map or a maps table row)";
            if (info.world != fights.fights[static_cast<std::size_t>(a.fightIndex)].worldIndex)
                return "map " + a.map + " is not in fight " + a.fight + "'s world " + fights.fights[static_cast<std::size_t>(a.fightIndex)].world;
            a.side = info.side;
            double v[5] = {0.0, 0.0, 0.0, 0.0, 0.0};
            const char* const names[5] = {"x", "y", "z", "yaw", "ring"};
            for (int c = 0; c < 5; ++c)
                if (!number(f[static_cast<std::size_t>(3 + c)], v[c])) return std::string(names[c]) + " is not a number";
            if (v[0] < 0.0 || v[1] < 0.0 || v[0] > a.side || v[1] > a.side) return "x, y lie outside the map's plan square";
            if (v[3] < -360.0 || v[3] > 360.0) return "yaw is not in -360..360";
            if (v[4] != 0.0 && (v[4] < kOptionalRingMin || v[4] > kOptionalRingMax)) return "ring is not 0 or 6..80 m";
            a.at = PlanStart{v[0], v[1], v[2], v[3]};
            a.ring = v[4];
            rows.push_back(std::move(a));
            return std::string();
        },
        &why);
    if (!ok) {
        if (error) *error = why;
        return false;
    }
    for (std::size_t i = 0; i < used.size(); ++i)
        if (used[i] == 0) {
            if (error) *error = "optional arenas: fight " + fights.fights[i].id + " has no arena";
            return false;
        }
    out = std::move(rows);
    return true;
}

// How one optional fight ended, as the run counts it. Beaten only when the fight was built, its boss script started,
// and the fight was won: a win over a boss whose script was refused is no boss beaten. Lost may be fought again.
enum class OptionalEnd : std::uint8_t { Beaten, Lost, Refused, ScriptRefused };

inline OptionalEnd optionalFightEnd(bool built, bool scriptStarted, bool won) {
    if (!built) return OptionalEnd::Refused;
    if (!scriptStarted) return OptionalEnd::ScriptRefused;
    return won ? OptionalEnd::Beaten : OptionalEnd::Lost;
}

inline const char* optionalEndName(OptionalEnd e) {
    switch (e) {
    case OptionalEnd::Beaten: return "BEATEN";
    case OptionalEnd::Lost: return "LOST";
    case OptionalEnd::Refused: return "REFUSED (no fight could be built)";
    case OptionalEnd::ScriptRefused: return "SCRIPT REFUSED (its boss script did not load or start)";
    }
    return "LOST";
}

// The run's exit status: 0 only when the map has fights and every boss on it was beaten; else 1.
inline int optionalRunStatus(int fights, int beaten) { return fights > 0 && beaten == fights ? 0 : 1; }

// The arenas on `map`, as indices into `arenas` in table order (the order one start fights them in); `out` replaced.
// Allocates only when `out` must grow.
inline std::size_t optionalArenasOn(const std::vector<OptionalArena>& arenas, std::string_view map, std::vector<std::size_t>& out) {
    out.clear();
    for (std::size_t i = 0; i < arenas.size(); ++i)
        if (arenas[i].map == map) out.push_back(i);
    return out.size();
}

// ---- In play ----
// A player starts an optional fight at its mark: a point just inside the arena's ring at its edge (kOptionalMarkInsideM in,
// behind the way the arena faces, so it stands on the arena's own floor whenever the ring does), shown only while the fight
// is not beaten, used with the door feature's Interact. Walking into a ring starts nothing. Won, the fight goes on the
// beaten list (kept in the save) and its mark is gone for good; lost, the lead is set back at the mark. The story's
// autopilot never uses a mark.
inline constexpr double kOptionalMarkInsideM = 1.0; // the mark stands this far inside the ring's edge
inline constexpr double kOptionalMarkReach = 2.0;   // m across, as a door's reach
inline constexpr double kOptionalMarkRise = 3.0;    // m up or down from the arena floor's height

// The ring the mark is set by, m: the table's, else the smallest a fight is given.
inline double optionalMarkRing(const OptionalArena& a) { return a.ring > 0.0 ? a.ring : kOptionalRingMin; }

// The beaten list: fight ids joined by commas, in the order beaten (the save keeps it as text).
inline bool optionalBeaten(std::string_view list, std::string_view id) {
    if (id.empty()) return false;
    std::size_t from = 0;
    while (from <= list.size()) {
        std::size_t to = list.find(',', from);
        if (to == std::string_view::npos) to = list.size();
        if (list.substr(from, to - from) == id) return true;
        from = to + 1;
    }
    return false;
}

// Adds `id` to the list; false (the list untouched) for an id already there or one a list can't hold (empty, or with a
// comma). Allocates when the list grows: once per boss beaten.
inline bool optionalMarkBeaten(std::string& list, std::string_view id) {
    if (id.empty() || id.find(',') != std::string_view::npos || optionalBeaten(list, id)) return false;
    if (!list.empty()) list.push_back(',');
    list.append(id);
    return true;
}

// The arena's mark (engine cm; z the arena floor's height; yaw facing the floor's middle): kOptionalMarkInsideM inside its
// ring's edge, behind the way the arena faces.
inline EngineStart optionalMarkPoint(const OptionalArena& a) {
    const EngineStart c = planStartToEngine(a.at, a.side);
    const double back = (c.yaw + 180.0) * 3.14159265358979323846 / 180.0;
    const double out = (optionalMarkRing(a) - kOptionalMarkInsideM) * 100.0;
    EngineStart m;
    m.x = c.x + std::cos(back) * out;
    m.y = c.y + std::sin(back) * out;
    m.z = c.z;
    m.yaw = c.yaw;
    return m;
}

// The arena whose mark is in reach of the lead (engine cm): an index into `arenas` from `onMap` (optionalArenasOn), its
// fight not on `beaten`, within kOptionalMarkReach across and kOptionalMarkRise up or down of its mark; the nearest such,
// else -1. No allocation.
inline int optionalMarkAt(const std::vector<OptionalArena>& arenas, const std::vector<std::size_t>& onMap, std::string_view beaten,
                          double xCm, double yCm, double zCm) {
    int best = -1;
    double bestD = 0.0;
    for (const std::size_t i : onMap) {
        if (i >= arenas.size()) continue;
        const OptionalArena& a = arenas[i];
        if (optionalBeaten(beaten, a.fight)) continue;
        const EngineStart m = optionalMarkPoint(a);
        const double d = std::hypot(xCm - m.x, yCm - m.y) / 100.0;
        if (d > kOptionalMarkReach || std::fabs(zCm - m.z) / 100.0 > kOptionalMarkRise || (best >= 0 && d >= bestD)) continue;
        best = static_cast<int>(i);
        bestD = d;
    }
    return best;
}

} // namespace ftcore
