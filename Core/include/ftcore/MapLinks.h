#pragma once
// MapLinks: the door feature. One table of one-way links between maps serves room doors, station stairs, fast-travel
// stops and the scenes that play in two worlds. A link is an interact point on one map (plan frame, m) and a place on
// another (a map and a start in that map's plan frame, SceneStart.h). Use near the point opens the target map at the
// start. A link may be closed by a story flag, and it names its way back.
//
// Three CSV tables, kept beside the story (they name maps and places, so they stay out of the shared data):
//   links:  link,kind,from_map,at_x,at_y,at_z,at_r,host,to_map,to_x,to_y,to_z,to_yaw,open,back
//           kind door | stair | platform (a fast-travel stop: `at` is its interact spot, `to` where a rider arrives,
//           on its own map); at_r the reach in m (empty: kMapLinkReach); host a trace only (a box or room id);
//           open: empty (always), `flag` (open while the flag is set) or `!flag` (open while it is not set);
//           back: the link id of the way back (empty: none). It must point back: its from and to are this row's
//           to and from.
//   maps:   map,world,side,station
//           a map that is not a world's own map (worlds.json `map` or `grey`): its parent world's id, the plan side
//           (m) a start on it converts with, and the station id when it is a station's lower map.
//   places: scene,beat,step,map,x,y,z,yaw  or  scene,beat,step,map,x,y,z,yaw,ring
//           where a scene (beat and step empty), one gameplay beat of it (beat = the beat's index in the scene, step
//           empty) or one step of that beat (step = its 0-based index in the beat's plan) starts, in any map; it wins
//           over worlds.json's start. A step needs its beat. ring (the header names it only when the table has it):
//           the fight ring in m a room's fit gave the row (kMapPlaceRingMin..kMapPlaceRingMax), empty for a row with
//           none; a fight placed at a row with a ring plays that ring, centred on the row's point, on the row's floor.
// Each table: a header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
//   ftcore::MapLinkTable t;
//   if (!ftcore::importMapLinks(links, maps, places, worlds, t, &error)) ...;   // allocates: at load
//   const int i = ftcore::mapLinkAt(t, "World_Grey_X", x, y, z);              // no allocation
//   if (i >= 0 && ftcore::mapLinkOpen(t.links[i], flags)) open(t.links[i].to);
//
// Pure, header-only. Flags are read through a callback (MapFlagRead), so this file knows no story.

#include "ftcore/SceneStart.h"
#include "ftcore/WorldLayout.h"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace ftcore {

inline constexpr double kMapLinkReach = 1.5;     // m: the reach when a row gives none
inline constexpr double kMapLinkMaxReach = 10.0; // m: a larger reach is refused
inline constexpr double kMapLinkRise = 2.5;      // m: a walker this far above or below the point is not at it
inline constexpr double kMapMinSide = 10.0, kMapMaxSide = 4000.0;
inline constexpr int kMapPlaceMaxStep = 63;
// The largest beat index a place row may name.
inline constexpr int kMapPlaceMaxBeat = 4095;

enum class MapLinkKind : std::uint8_t { Door, Stair, Platform };

inline const char* mapLinkKindName(MapLinkKind k) {
    return k == MapLinkKind::Door ? "door" : k == MapLinkKind::Stair ? "stair" : "platform";
}

// A flag as the story has it now.
enum class MapFlagState : std::uint8_t { Unknown, Unset, Set };

struct MapFlagRead {
    MapFlagState (*at)(const void* ctx, std::string_view flag) = nullptr;
    const void* ctx = nullptr;
};

// A map and a start in its plan frame.
struct MapPlace {
    std::string map;
    PlanStart at;
};

struct MapLink {
    std::string id;
    MapLinkKind kind = MapLinkKind::Door;
    std::string fromMap;
    double at[3] = {0.0, 0.0, 0.0}; // plan x, y, z on fromMap, m
    double reach = kMapLinkReach;
    std::string host;
    MapPlace to;
    std::string openFlag; // empty: always open
    bool openWhenSet = true;
    std::string back;  // empty: no way back
    int backIndex = -1; // index of `back` in the table, or -1
    int line = 0;       // its line in the links table
};

struct MapLinkMap {
    std::string map;
    std::string world; // the parent world's id
    int worldIndex = -1;
    double side = 0.0;
    std::string station; // empty: not a station's map
};

inline constexpr double kMapPlaceRingMin = 6.0;  // m, the least ring a pinned fight plays
inline constexpr double kMapPlaceRingMax = 80.0; // m, the most

struct MapScenePlace {
    std::string scene;
    int beat = -1; // -1: the scene's start
    int step = -1; // -1: the beat's (or, with no beat, the scene's) start
    MapPlace place;
    double ring = 0.0; // m, the ring its room holds (the places table's ring column); 0: none
};

struct MapLinkTable {
    std::vector<MapLink> links;
    std::vector<MapLinkMap> maps;
    std::vector<MapScenePlace> places;

    int findLink(std::string_view id) const {
        for (std::size_t i = 0; i < links.size(); ++i)
            if (links[i].id == id) return static_cast<int>(i);
        return -1;
    }
    int findMap(std::string_view map) const {
        for (std::size_t i = 0; i < maps.size(); ++i)
            if (maps[i].map == map) return static_cast<int>(i);
        return -1;
    }
    bool empty() const { return links.empty() && maps.empty() && places.empty(); }
};

// What a map is: its world and the plan side its points convert with.
struct MapInfo {
    int world = -1;
    double side = 0.0;
    int station = -1; // index into MapLinkTable::maps when the map is a station's, else -1
};

namespace maplinks_detail {

inline std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

inline void split(std::string_view s, std::vector<std::string_view>& out) {
    out.clear();
    std::size_t from = 0;
    for (;;) {
        const std::size_t comma = s.find(',', from);
        out.push_back(trim(s.substr(from, comma == std::string_view::npos ? std::string_view::npos : comma - from)));
        if (comma == std::string_view::npos) return;
        from = comma + 1;
    }
}

inline bool number(std::string_view s, double& out) {
    if (s.empty()) return false;
    if (s.front() == '+') s.remove_prefix(1);
    double v = 0.0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc() || r.ptr != s.data() + s.size() || !std::isfinite(v)) return false;
    out = v;
    return true;
}

inline bool lowerId(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

// A map name, a scene id: letters, digits and '_'.
inline bool word(std::string_view s) {
    if (s.empty() || s.size() > 128) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

// A flag id: letters, digits, '_' and '.' (the registry's "sf.<id>").
inline bool flagId(std::string_view s) {
    if (s.empty() || s.size() > 128) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
    return true;
}

// Visits each data row of a table (after its exact header) with its line number; false, with *why, on a bad header
// or when `row` refuses. `row` returns an empty string for a good row, else the reason.
template <class Row>
bool eachRow(std::string_view csv, std::string_view table, std::string_view header, Row&& row, std::string* why) {
    auto fail = [&](int line, const std::string& what) {
        if (why) *why = std::string(table) + " line " + std::to_string(line) + ": " + what;
        return false;
    };
    std::vector<std::string_view> f;
    bool seenHeader = false;
    int line = 0;
    std::size_t at = csv.substr(0, 3) == "\xEF\xBB\xBF" ? 3 : 0;
    while (at < csv.size()) {
        std::size_t end = csv.find('\n', at);
        if (end == std::string_view::npos) end = csv.size();
        const std::string_view raw = trim(csv.substr(at, end - at));
        ++line;
        at = end + 1;
        if (raw.empty() || raw.front() == '#') continue;
        if (!seenHeader) {
            if (raw != header) return fail(line, "the header is not '" + std::string(header) + "'");
            seenHeader = true;
            continue;
        }
        if (raw.find('"') != std::string_view::npos) return fail(line, "quotes are not read");
        split(raw, f);
        const std::string bad = row(line, f);
        if (!bad.empty()) return fail(line, bad);
    }
    return true; // no header at all: an empty table (only comments and blanks) is fine
}

// The world whose own map (`map` or `grey`) is `map`, or -1.
inline int worldOfMap(const WorldTable& worlds, std::string_view map) {
    for (std::size_t i = 0; i < worlds.worlds.size(); ++i)
        if (worlds.worlds[i].map == map || (!worlds.worlds[i].grey.empty() && worlds.worlds[i].grey == map)) return static_cast<int>(i);
    return -1;
}

inline int worldById(const WorldTable& worlds, std::string_view id) {
    for (std::size_t i = 0; i < worlds.worlds.size(); ++i)
        if (worlds.worlds[i].id == id) return static_cast<int>(i);
    return -1;
}

} // namespace maplinks_detail

// A map's world and plan side: a world's own map (its startSide), else its row in the maps table. False when neither.
// No allocation.
inline bool mapInfo(const MapLinkTable& t, const WorldTable& worlds, std::string_view map, MapInfo& out) {
    out = MapInfo{};
    const int w = maplinks_detail::worldOfMap(worlds, map);
    if (w >= 0) {
        out.world = w;
        out.side = worlds.worlds[static_cast<std::size_t>(w)].startSide();
        return true;
    }
    const int m = t.findMap(map);
    if (m < 0) return false;
    const MapLinkMap& row = t.maps[static_cast<std::size_t>(m)];
    out.world = row.worldIndex;
    out.side = row.side;
    out.station = row.station.empty() ? -1 : m;
    return true;
}

// Where a launch reads the links folder from. The -Links=<folder> switch wins when it names one. With no switch (or an
// empty one), a plain launch reads the project's own folder (kMapLinksDefaultDir, under the project; git ignores it,
// since the places table is private) when that folder is there. Otherwise there are no links, and no world states,
// shops, crowds or scene places either.
enum class MapLinksFrom : std::uint8_t { Switch, ProjectFolder, None };
inline constexpr std::string_view kMapLinksDefaultDir = "Data/Links";
inline MapLinksFrom mapLinksFrom(bool hasSwitch, std::string_view switchValue, bool projectFolderThere) {
    if (hasSwitch && !switchValue.empty()) return MapLinksFrom::Switch;
    return projectFolderThere ? MapLinksFrom::ProjectFolder : MapLinksFrom::None;
}

// Reads the three tables (any may be empty text) into `out`, checked against `worlds` (its grey map names already
// set, setGreyMap). All or nothing: on the first refused row `out` is left empty and *error names the table, the line
// and the reason.
inline bool importMapLinks(std::string_view linksCsv, std::string_view mapsCsv, std::string_view placesCsv,
                           const WorldTable& worlds, MapLinkTable& out, std::string* error = nullptr) {
    using namespace maplinks_detail;
    out = MapLinkTable{};
    MapLinkTable t;

    // Maps first: links and places name them.
    const bool mapsOk = eachRow(mapsCsv, "maps table", "map,world,side,station",
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 4) return "want 4 columns, got " + std::to_string(f.size());
            if (!word(f[0])) return "map '" + std::string(f[0]) + "' is not a map name (letters, digits, _)";
            if (t.findMap(f[0]) >= 0) return "map " + std::string(f[0]) + " given twice";
            if (worldOfMap(worlds, f[0]) >= 0) return "map " + std::string(f[0]) + " is a world's own map; it takes that world's side";
            MapLinkMap m;
            m.map = std::string(f[0]);
            m.worldIndex = worldById(worlds, f[1]);
            if (m.worldIndex < 0) return "world '" + std::string(f[1]) + "' is not a world id in worlds.json";
            m.world = std::string(f[1]);
            if (!number(f[2], m.side) || m.side < kMapMinSide || m.side > kMapMaxSide)
                return "side '" + std::string(f[2]) + "' is not a number from 10 to 4000";
            if (!f[3].empty() && !lowerId(f[3])) return "station '" + std::string(f[3]) + "' is not an id (a-z, 0-9, _)";
            m.station = std::string(f[3]);
            t.maps.push_back(std::move(m));
            return {};
        },
        error);
    if (!mapsOk) return false;

    auto known = [&](std::string_view map) {
        MapInfo info;
        return mapInfo(t, worlds, map, info);
    };
    auto readPlace = [&](const std::vector<std::string_view>& f, std::size_t first, MapPlace& p) -> std::string {
        if (!word(f[first])) return "map '" + std::string(f[first]) + "' is not a map name";
        if (!known(f[first])) return "map " + std::string(f[first]) + " is neither a world's map nor in the maps table";
        p.map = std::string(f[first]);
        if (!number(f[first + 1], p.at.x) || !number(f[first + 2], p.at.y) || !number(f[first + 3], p.at.z))
            return "the place's x, y or z is not a number";
        if (!number(f[first + 4], p.at.yaw) || std::fabs(p.at.yaw) > 360.0) return "the place's yaw is not a number within 360";
        return {};
    };

    const bool linksOk = eachRow(linksCsv, "links table",
        "link,kind,from_map,at_x,at_y,at_z,at_r,host,to_map,to_x,to_y,to_z,to_yaw,open,back",
        [&](int line, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 15) return "want 15 columns, got " + std::to_string(f.size());
            MapLink k;
            k.line = line;
            if (!lowerId(f[0])) return "link id '" + std::string(f[0]) + "' is not an id (a-z, 0-9, _)";
            if (t.findLink(f[0]) >= 0) return "link " + std::string(f[0]) + " given twice";
            k.id = std::string(f[0]);
            if (f[1] == "door") k.kind = MapLinkKind::Door;
            else if (f[1] == "stair") k.kind = MapLinkKind::Stair;
            else if (f[1] == "platform") k.kind = MapLinkKind::Platform;
            else return "kind '" + std::string(f[1]) + "' is not door, stair or platform";
            if (!word(f[2])) return "from_map '" + std::string(f[2]) + "' is not a map name";
            if (!known(f[2])) return "from_map " + std::string(f[2]) + " is neither a world's map nor in the maps table";
            k.fromMap = std::string(f[2]);
            for (int c = 0; c < 3; ++c)
                if (!number(f[static_cast<std::size_t>(3 + c)], k.at[c])) return "at_x, at_y or at_z is not a number";
            if (!f[6].empty() && (!number(f[6], k.reach) || k.reach <= 0.0 || k.reach > kMapLinkMaxReach))
                return "at_r '" + std::string(f[6]) + "' is not a reach over 0 and at most 10";
            k.host = std::string(f[7]);
            const std::string place = readPlace(f, 8, k.to);
            if (!place.empty()) return place;
            if (k.kind == MapLinkKind::Platform && k.to.map != k.fromMap) return "a platform's to_map must be its own from_map";
            if (k.kind != MapLinkKind::Platform && k.to.map == k.fromMap) return "a door or stair must lead to another map";
            std::string_view open = f[13];
            if (!open.empty()) {
                if (open.front() == '!') {
                    k.openWhenSet = false;
                    open.remove_prefix(1);
                }
                if (!flagId(open)) return "open '" + std::string(f[13]) + "' is not a flag or !flag";
                k.openFlag = std::string(open);
            }
            if (!f[14].empty() && !lowerId(f[14])) return "back '" + std::string(f[14]) + "' is not a link id";
            if (k.kind == MapLinkKind::Platform && !f[14].empty()) return "a platform has no way back";
            k.back = std::string(f[14]);
            t.links.push_back(std::move(k));
            return {};
        },
        error);
    if (!linksOk) return false;
    // The ways back, once every id is known.
    for (MapLink& k : t.links) {
        if (k.back.empty()) continue;
        const int b = t.findLink(k.back);
        auto fail = [&](const std::string& why) {
            if (error) *error = "links table line " + std::to_string(k.line) + ": " + why;
            return false;
        };
        if (b < 0) return fail("back " + k.back + " is not a link in the table");
        const MapLink& w = t.links[static_cast<std::size_t>(b)];
        if (w.fromMap != k.to.map || w.to.map != k.fromMap)
            return fail("back " + k.back + " does not point back (it goes " + w.fromMap + " to " + w.to.map + ")");
        k.backIndex = b;
    }

    // The ring column is there only when the header names it.
    constexpr std::string_view kPlacesHead = "scene,beat,step,map,x,y,z,yaw";
    constexpr std::string_view kPlacesRingHead = "scene,beat,step,map,x,y,z,yaw,ring";
    bool withRing = false;
    {
        std::size_t at = placesCsv.substr(0, 3) == "\xEF\xBB\xBF" ? 3 : 0;
        while (at < placesCsv.size()) {
            std::size_t end = placesCsv.find('\n', at);
            if (end == std::string_view::npos) end = placesCsv.size();
            const std::string_view raw = trim(placesCsv.substr(at, end - at));
            at = end + 1;
            if (raw.empty() || raw.front() == '#') continue;
            withRing = raw == kPlacesRingHead;
            break;
        }
    }
    const std::size_t placeColumns = withRing ? 9 : 8;
    const bool placesOk = eachRow(placesCsv, "places table", withRing ? kPlacesRingHead : kPlacesHead,
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != placeColumns) return "want " + std::to_string(placeColumns) + " columns, got " + std::to_string(f.size());
            MapScenePlace p;
            if (!word(f[0])) return "scene '" + std::string(f[0]) + "' is not a scene id";
            p.scene = std::string(f[0]);
            if (!f[1].empty()) {
                double b = 0.0;
                if (!number(f[1], b) || b < 0.0 || b > kMapPlaceMaxBeat || b != std::floor(b)) return "beat '" + std::string(f[1]) + "' is not 0 to 4095";
                p.beat = static_cast<int>(b);
            }
            if (!f[2].empty()) {
                double s = 0.0;
                if (!number(f[2], s) || s < 0.0 || s > kMapPlaceMaxStep || s != std::floor(s)) return "step '" + std::string(f[2]) + "' is not 0 to 63";
                if (p.beat < 0) return "step " + std::string(f[2]) + " has no beat";
                p.step = static_cast<int>(s);
            }
            for (const MapScenePlace& o : t.places)
                if (o.scene == p.scene && o.beat == p.beat && o.step == p.step)
                    return "scene " + p.scene + (p.beat < 0 ? "" : " beat " + std::to_string(p.beat)) +
                           (p.step < 0 ? "" : " step " + std::to_string(p.step)) + " given twice";
            const std::string bad = readPlace(f, 3, p.place);
            if (!bad.empty()) return bad;
            if (withRing && !f[8].empty()) {
                if (!number(f[8], p.ring) || p.ring < kMapPlaceRingMin || p.ring > kMapPlaceRingMax)
                    return "ring '" + std::string(f[8]) + "' is not 6 to 80";
            }
            t.places.push_back(std::move(p));
            return {};
        },
        error);
    if (!placesOk) return false;
    out = std::move(t);
    return true;
}

// Whether a link is open now. A link whose flag the story does not know is closed. No allocation.
inline bool mapLinkOpen(const MapLink& k, const MapFlagRead& flags) {
    if (k.openFlag.empty()) return true;
    const MapFlagState s = flags.at ? flags.at(flags.ctx, k.openFlag) : MapFlagState::Unknown;
    if (s == MapFlagState::Unknown) return false;
    return (s == MapFlagState::Set) == k.openWhenSet;
}

// An engine point (cm; X east, Y south, centred on the square) as a plan point (m) of a map `side` m across: the
// inverse of planStartToEngine's point. No allocation.
inline void mapPlanFromEngine(double xCm, double yCm, double zCm, double side, double& x, double& y, double& z) {
    x = xCm * 0.01 + side * 0.5;
    y = side * 0.5 - yCm * 0.01;
    z = zCm * 0.01;
}

// The link of `map` nearest the plan point (x, y, z) within its reach (across) and kMapLinkRise (up or down), open
// or not; -1 for none. No allocation.
inline int mapLinkAt(const MapLinkTable& t, std::string_view map, double x, double y, double z) {
    int best = -1;
    double bestD = 0.0;
    for (std::size_t i = 0; i < t.links.size(); ++i) {
        const MapLink& k = t.links[i];
        if (k.fromMap != map || std::fabs(z - k.at[2]) > kMapLinkRise) continue;
        const double d = std::hypot(x - k.at[0], y - k.at[1]);
        if (d > k.reach || (best >= 0 && d >= bestD)) continue;
        best = static_cast<int>(i);
        bestD = d;
    }
    return best;
}

// Where a scene, one gameplay beat of it or one step of that beat starts by the places table: the step's own row, else
// the beat's, else the scene's; null when the table has none (worlds.json's start, if any, then holds). The row (its
// ring too), or mapScenePlace's its place. No allocation.
inline const MapScenePlace* mapScenePlaceRow(const MapLinkTable& t, std::string_view scene, int beat, int step) {
    const MapScenePlace* beatRow = nullptr;
    const MapScenePlace* sceneRow = nullptr;
    for (const MapScenePlace& p : t.places) {
        if (p.scene != scene) continue;
        if (p.beat < 0) sceneRow = &p;
        else if (p.beat == beat && p.step < 0) beatRow = &p;
        else if (p.beat == beat && p.step == step && step >= 0) return &p;
    }
    return beatRow ? beatRow : sceneRow;
}
inline const MapPlace* mapScenePlace(const MapLinkTable& t, std::string_view scene, int beat, int step) {
    const MapScenePlace* row = mapScenePlaceRow(t, scene, beat, step);
    return row ? &row->place : nullptr;
}

// The scene's next place after a step (the where-next marker, row 2.13): of the scene's rows on `map` that come after
// (beat, step) in play order (a beat's own row, step -1, before its steps; the scene's row, beat -1, first of all), the
// earliest; null when the scene has none left on that map. No allocation.
inline const MapPlace* mapNextScenePlace(const MapLinkTable& t, std::string_view scene, int beat, int step, std::string_view map) {
    const MapScenePlace* best = nullptr;
    for (const MapScenePlace& p : t.places) {
        if (p.scene != scene || p.place.map != map) continue;
        const bool after = p.beat > beat || (p.beat == beat && p.step > step);
        if (!after) continue;
        if (!best || p.beat < best->beat || (p.beat == best->beat && p.step < best->step)) best = &p;
    }
    return best ? &best->place : nullptr;
}
// Fast travel: the platform links whose map's world is open (bit w of `worldsOpen`, Overworld.h's worldsOpen) and
// whose flag rule holds, in table order. Writes at most `capacity` link indices; returns how many. No allocation.
inline std::size_t mapTravelStops(const MapLinkTable& t, const WorldTable& worlds, std::uint32_t worldsOpen,
                                  const MapFlagRead& flags, std::uint16_t* out, std::size_t capacity) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < t.links.size() && n < capacity; ++i) {
        const MapLink& k = t.links[i];
        if (k.kind != MapLinkKind::Platform) continue;
        MapInfo info;
        if (!mapInfo(t, worlds, k.fromMap, info) || info.world < 0 || info.world >= 32) continue;
        if ((worldsOpen & (1u << static_cast<unsigned>(info.world))) == 0 || !mapLinkOpen(k, flags)) continue;
        out[n++] = static_cast<std::uint16_t>(i);
    }
    return n;
}

// The stop list at a platform: opened by Interact there with the open stops (mapTravelStops), stepped by TargetPrev
// and TargetNext, ridden by Interact again; walking out of the platform's reach closes it. The rider's own stop is
// listed but cannot be ridden to. No allocation.
class MapTravelPicker {
public:
    static constexpr std::size_t kMaxStops = 16;

    // Opens at platform `here` (a link index) with `count` stops; the cursor starts on the first stop that is not
    // `here`. False (and closed) when no other stop is open.
    bool open(int here, const std::uint16_t* stops, std::size_t count) {
        open_ = false;
        count_ = count < kMaxStops ? count : kMaxStops;
        for (std::size_t i = 0; i < count_; ++i) stops_[i] = stops[i];
        here_ = here;
        cursor_ = 0;
        while (cursor_ < count_ && static_cast<int>(stops_[cursor_]) == here_) ++cursor_;
        if (cursor_ >= count_) return false;
        open_ = true;
        return true;
    }
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    std::size_t count() const { return count_; }
    std::uint16_t stop(std::size_t i) const { return stops_[i]; }
    std::size_t cursor() const { return cursor_; }
    int here() const { return here_; }
    // Steps the cursor one stop on (or back), wrapping and passing over `here`.
    void step(int dir) {
        if (!open_ || count_ == 0) return;
        for (std::size_t n = 0; n < count_; ++n) {
            cursor_ = dir < 0 ? (cursor_ + count_ - 1) % count_ : (cursor_ + 1) % count_;
            if (static_cast<int>(stops_[cursor_]) != here_) return;
        }
    }
    // The link index to ride to, and the picker closes; -1 when closed.
    int pick() {
        if (!open_) return -1;
        open_ = false;
        return static_cast<int>(stops_[cursor_]);
    }

private:
    std::uint16_t stops_[kMaxStops] = {};
    std::size_t count_ = 0, cursor_ = 0;
    int here_ = -1;
    bool open_ = false;
};

} // namespace ftcore
