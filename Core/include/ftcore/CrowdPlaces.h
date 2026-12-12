#pragma once
// CrowdPlaces: crowd stand-ins on the grey worlds (row 2.12): people standing about until the real crowd is dressed.
// Each row is one stand-in at one spot on one map, facing one way. A row may name a world state (WorldStates.h) after
// which it is gone: the people of a city before its catastrophe, say. The stand-ins are laid when a field step begins on
// a map, as the world states are.
//
// One CSV table, kept beside the story with the links (it names maps and places, so it stays out of the shared data):
//   crowd_places:  world,map,x,y,z,yaw,until
//           world: a world's id (worlds.json).
//           map:   the map the stand-in is on.
//           x,y,z: the spot its feet are on (m, the map's plan frame, as the links' points); yaw the way it faces
//                  (degrees counter-clockwise from east, plan frame).
//           until: '-' (always there), or a state's id in world_states: gone once that state has come about.
// A header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
// A state comes about when its own condition holds: its rows' test as written without the '!' (a state's "before"
// rows negate it). When the story can't say, the stand-in stays, as the map stays as built.
//
//   ftcore::CrowdPlaceTable t;
//   if (!ftcore::importCrowdPlaces(csv, worlds, t, &error)) ...;          // allocates: at load
//   if (!ftcore::checkCrowdUntil(t, states, &error)) ...;                 // allocates only the message
//   for each row p on this map: ftcore::crowdPlaceGone(p, states, read)  // no allocation
//
// Pure, header-only.

#include "ftcore/MapLinks.h"
#include "ftcore/WorldLayout.h"
#include "ftcore/WorldStates.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr std::size_t kCrowdPlaceMaxRows = 4096;

struct CrowdPlace {
    std::string world;
    std::string map;
    double at[3] = {0.0, 0.0, 0.0}; // plan frame, m: the feet
    double yaw = 0.0;               // degrees counter-clockwise from east
    std::string until;              // a world state's id, or empty (always there)
};

struct CrowdPlaceTable {
    std::vector<CrowdPlace> places;
    bool empty() const { return places.empty(); }
};

// Reads the table; false, with *why, on a bad header or row or an unknown world (`out` is then empty). An empty text is
// an empty table.
inline bool importCrowdPlaces(std::string_view csv, const WorldTable& worlds, CrowdPlaceTable& out, std::string* why) {
    out = CrowdPlaceTable{};
    CrowdPlaceTable t;
    const bool ok = maplinks_detail::eachRow(
        csv, "crowd_places", "world,map,x,y,z,yaw,until",
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 7) return "expected 7 fields, got " + std::to_string(f.size());
            if (t.places.size() >= kCrowdPlaceMaxRows) return "more than " + std::to_string(kCrowdPlaceMaxRows) + " rows";
            CrowdPlace p;
            if (!maplinks_detail::lowerId(f[0])) return "world: expected a world id";
            const int w = worlds.findWorld(f[0]);
            if (w < 0 || worlds.worlds[static_cast<std::size_t>(w)].id != f[0]) return "world " + std::string(f[0]) + " is not in worlds.json";
            p.world = std::string(f[0]);
            if (!maplinks_detail::word(f[1])) return "map: expected a map name";
            p.map = std::string(f[1]);
            for (int i = 0; i < 3; ++i) {
                double v = 0.0;
                if (!maplinks_detail::number(f[static_cast<std::size_t>(2 + i)], v) || v < -1e6 || v > 1e6) return "x, y, z: expected numbers";
                p.at[i] = v;
            }
            if (!maplinks_detail::number(f[5], p.yaw) || p.yaw < -360.0 || p.yaw > 360.0) return "yaw: expected degrees in -360..360";
            if (f[6] != "-") {
                if (!worldstates_detail::stateId(f[6])) return "until: expected - or a state's id";
                p.until = std::string(f[6]);
            }
            t.places.push_back(std::move(p));
            return std::string();
        },
        why);
    if (!ok) return false;
    out = std::move(t);
    return true;
}

// The first world state row of `state`, or null. No allocation.
inline const WorldStateBox* crowdUntilRow(const WorldStateTable& states, std::string_view state) {
    for (const WorldStateBox& b : states.boxes)
        if (b.state == state) return &b;
    return nullptr;
}

// Every row's until names a state in `states`; false, with *why naming the first that doesn't.
inline bool checkCrowdUntil(const CrowdPlaceTable& t, const WorldStateTable& states, std::string* why) {
    for (const CrowdPlace& p : t.places) {
        if (p.until.empty() || crowdUntilRow(states, p.until)) continue;
        if (why) *why = "until " + p.until + " (" + p.map + ") is not a state in world_states";
        return false;
    }
    return true;
}

// Whether the state `until` names has come about: Set (it has: the stand-in is gone), Unset (not yet), Unknown (the
// story can't say, or no such state: the stand-in stays). An empty until is Unset. No allocation.
inline MapFlagState crowdPlaceGone(const CrowdPlace& p, const WorldStateTable& states, const WorldStateRead& read) {
    if (p.until.empty()) return MapFlagState::Unset;
    const WorldStateBox* row = crowdUntilRow(states, p.until);
    if (!row) return MapFlagState::Unknown;
    const MapFlagState s = worldStateHolds(row->when, read);
    if (s == MapFlagState::Unknown || !row->when.negate) return s;
    return s == MapFlagState::Set ? MapFlagState::Unset : MapFlagState::Set; // a "before" row: the state is its negation
}

// How many rows stand on `map` (gone or not). No allocation.
inline int crowdPlacesOnMap(const CrowdPlaceTable& t, std::string_view map) {
    int n = 0;
    for (const CrowdPlace& p : t.places) n += p.map == map ? 1 : 0;
    return n;
}

} // namespace ftcore
