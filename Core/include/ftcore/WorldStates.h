#pragma once
// WorldStates: the worlds' story states (row 2.7): a world looks one way before a story turn and another after it.
// Examples are a city before and after a catastrophe, a stadium whole and then ruined, and rooms in two states. Each
// state is a set of grey boxes on a map, each kept while its condition holds:
//   add   a box that stands on the map while the condition holds (rubble, a barrier, a changed room's walls);
//   hide  a volume whose map pieces (each built piece whose centre lies inside it) are hidden while it holds (the
//         intact stands, a room's first dressing).
// A row's condition reads the story through callbacks, so this file knows no story. It is either a flag (`flag`,
// held while the flag is set; `!flag`, held while it is not) or a scene (`@scene`, held from that scene on;
// `!@scene`, held before it). When the story can't say (no story loaded, an unknown flag or scene), no row holds,
// and the map stays as it was built.
//
// One CSV table, kept beside the story with the links (it names maps and places, so it stays out of the shared data):
//   world_states:  state,when,map,kind,x,y,z,sx,sy,sz,yaw
//           state: the state's id (letters, digits, '_'); a state has rows on one or more maps.
//           when:  flag | !flag | @scene | !@scene (a flag id is letters, digits, '_' and '.'; a scene id letters,
//                  digits, '_' and '-'). Every row of one state names the same condition, or its negation (a state's
//                  "before" rows).
//           map:   the map the box is on; kind: add | hide.
//           x,y,z: the box's centre (m, the map's plan frame, as the links' points); sx,sy,sz its full size (m, 0.1
//                  to 2000); yaw its turn (degrees counter-clockwise from east, plan frame).
// A header line exactly as above, then rows; '#' lines and blank lines skipped; no quoting.
//
//   ftcore::WorldStateTable t;
//   if (!ftcore::importWorldStates(csv, t, &error)) ...;               // allocates: at load
//   for each row r on this map: ftcore::worldStateHolds(r.when, read)  // no allocation
//   ftcore::worldStateBoxCovers(centreCm, yawDeg, r.size, pointCm)     // engine frame (planStartToEngine)
//
// Pure, header-only.

#include "ftcore/MapLinks.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr double kWorldStateMinSize = 0.1, kWorldStateMaxSize = 2000.0;
inline constexpr std::size_t kWorldStateMaxRows = 4096;

enum class WorldStateBoxKind : std::uint8_t { Add, Hide };

inline const char* worldStateBoxKindName(WorldStateBoxKind k) { return k == WorldStateBoxKind::Add ? "add" : "hide"; }

// A row's condition: a flag or a scene, held as written or negated.
struct WorldStateWhen {
    std::string flag;  // a flag id, or empty
    std::string scene; // a scene id, or empty (exactly one of the two is set)
    bool negate = false;
};

struct WorldStateBox {
    std::string state;
    WorldStateWhen when;
    std::string map;
    WorldStateBoxKind kind = WorldStateBoxKind::Add;
    double at[3] = {0.0, 0.0, 0.0};   // plan frame, m
    double size[3] = {1.0, 1.0, 1.0}; // full sizes, m
    double yaw = 0.0;                 // degrees counter-clockwise from east
};

struct WorldStateTable {
    std::vector<WorldStateBox> boxes;
    bool empty() const { return boxes.empty(); }
};

// How the story is read: its flags (as the links read them) and whether a scene has been reached (Set from that
// scene on, Unset before it, Unknown when the story can't say).
struct WorldStateRead {
    MapFlagRead flags;
    MapFlagState (*sceneReached)(const void* ctx, std::string_view scene) = nullptr;
    const void* sceneCtx = nullptr;
};

namespace worldstates_detail {

inline bool stateId(std::string_view s) {
    if (s.empty() || s.size() > 64) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

inline bool sceneId(std::string_view s) {
    if (s.empty() || s.size() > 32) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

inline bool number(std::string_view s, double lo, double hi, double& out) {
    double v = 0.0;
    if (!maplinks_detail::number(s, v) || v < lo || v > hi) return false;
    out = v;
    return true;
}

// "flag", "!flag", "@scene" or "!@scene"; false on anything else.
inline bool parseWhen(std::string_view s, WorldStateWhen& out) {
    out = WorldStateWhen{};
    if (!s.empty() && s.front() == '!') {
        out.negate = true;
        s.remove_prefix(1);
    }
    if (!s.empty() && s.front() == '@') {
        s.remove_prefix(1);
        if (!sceneId(s)) return false;
        out.scene = std::string(s);
        return true;
    }
    if (!maplinks_detail::flagId(s)) return false;
    out.flag = std::string(s);
    return true;
}

inline bool sameTest(const WorldStateWhen& a, const WorldStateWhen& b) { return a.flag == b.flag && a.scene == b.scene; }

} // namespace worldstates_detail

// Reads the table; false, with *why, on a bad header or row (`out` is then empty). An empty text is an empty table.
inline bool importWorldStates(std::string_view csv, WorldStateTable& out, std::string* why) {
    using namespace worldstates_detail;
    out = WorldStateTable{};
    WorldStateTable t;
    const bool ok = maplinks_detail::eachRow(
        csv, "world_states", "state,when,map,kind,x,y,z,sx,sy,sz,yaw",
        [&](int, const std::vector<std::string_view>& f) -> std::string {
            if (f.size() != 11) return "expected 11 fields, got " + std::to_string(f.size());
            if (t.boxes.size() >= kWorldStateMaxRows) return "more than " + std::to_string(kWorldStateMaxRows) + " rows";
            WorldStateBox b;
            if (!stateId(f[0])) return "state: expected an id (letters, digits, '_')";
            b.state = std::string(f[0]);
            if (!parseWhen(f[1], b.when)) return "when: expected flag, !flag, @scene or !@scene";
            if (!maplinks_detail::word(f[2])) return "map: expected a map name";
            b.map = std::string(f[2]);
            if (f[3] == "add") b.kind = WorldStateBoxKind::Add;
            else if (f[3] == "hide") b.kind = WorldStateBoxKind::Hide;
            else return "kind: expected add or hide";
            for (int i = 0; i < 3; ++i)
                if (!number(f[static_cast<std::size_t>(4 + i)], -1e6, 1e6, b.at[i])) return "x, y, z: expected numbers";
            for (int i = 0; i < 3; ++i)
                if (!number(f[static_cast<std::size_t>(7 + i)], kWorldStateMinSize, kWorldStateMaxSize, b.size[i]))
                    return "sx, sy, sz: expected sizes in 0.1..2000 m";
            if (!number(f[10], -360.0, 360.0, b.yaw)) return "yaw: expected degrees in -360..360";
            for (const WorldStateBox& o : t.boxes)
                if (o.state == b.state && !sameTest(o.when, b.when))
                    return "state " + b.state + ": its rows must test one flag or scene (as written or negated)";
            t.boxes.push_back(std::move(b));
            return std::string();
        },
        why);
    if (!ok) return false;
    out = std::move(t);
    return true;
}

// Whether a condition holds now: Set (held), Unset (not held) or Unknown (the story can't say). No allocation.
inline MapFlagState worldStateHolds(const WorldStateWhen& when, const WorldStateRead& read) {
    MapFlagState s = MapFlagState::Unknown;
    if (!when.flag.empty()) s = read.flags.at ? read.flags.at(read.flags.ctx, when.flag) : MapFlagState::Unknown;
    else if (!when.scene.empty()) s = read.sceneReached ? read.sceneReached(read.sceneCtx, when.scene) : MapFlagState::Unknown;
    if (s == MapFlagState::Unknown || !when.negate) return s;
    return s == MapFlagState::Set ? MapFlagState::Unset : MapFlagState::Set;
}

// Whether the box is in force: its condition holds. Unknown: no (the map as built).
inline bool worldStateBoxApplies(const WorldStateBox& box, const WorldStateRead& read) {
    return worldStateHolds(box.when, read) == MapFlagState::Set;
}

// Whether a point lies inside a box (its faces included), in the engine frame: the box's centre (cm) and yaw (the
// engine's, degrees: planStartToEngine of its centre and yaw), its full sizes in m, the point in cm. No allocation.
inline bool worldStateBoxCovers(const double centreCm[3], double yawDeg, const double sizeM[3], const double pointCm[3]) {
    constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
    const double c = std::cos(yawDeg * kDegToRad), s = std::sin(yawDeg * kDegToRad);
    const double dx = pointCm[0] - centreCm[0], dy = pointCm[1] - centreCm[1], dz = pointCm[2] - centreCm[2];
    // Into the box's own axes: its x is the yaw's facing.
    const double lx = dx * c + dy * s, ly = -dx * s + dy * c;
    const double eps = 1e-6;
    return std::abs(lx) <= sizeM[0] * 50.0 + eps && std::abs(ly) <= sizeM[1] * 50.0 + eps && std::abs(dz) <= sizeM[2] * 50.0 + eps;
}

// What a hide row does to one built piece: a placed mesh's bounds, or one instance of a cell's instanced meshes (the
// grey maps draw most boxes and room pieces as instances). Outside: its centre is not in the box. Kept: it is larger
// than the volume (its bounds' largest half-extent, cm, doubled past the volume's largest side): never the ground or a
// whole wall run. Hide: otherwise. No allocation.
// The hide's collision check on one hidden instance: a control trace down through it before the hide must meet it (its
// component and index), so that the same trace after the hide meeting no part of it says the body is gone, not that
// the trace missed it. Gone: met before, not after. Stays: met after (its collision was not dropped). Untold: not met
// before (the trace never reached it; the after-trace says nothing). No allocation.
enum class WorldStateProbeCall : std::uint8_t { Gone, Stays, Untold };
inline WorldStateProbeCall worldStateProbeCall(bool metBefore, bool metAfter) {
    if (metAfter) return WorldStateProbeCall::Stays;
    return metBefore ? WorldStateProbeCall::Gone : WorldStateProbeCall::Untold;
}

enum class WorldStatePieceCall : std::uint8_t { Outside, Kept, Hide };
inline WorldStatePieceCall worldStatePieceCall(const double centreCm[3], double yawDeg, const double sizeM[3], const double pieceCentreCm[3],
                                               double pieceHalfMaxCm) {
    if (!worldStateBoxCovers(centreCm, yawDeg, sizeM, pieceCentreCm)) return WorldStatePieceCall::Outside;
    const double largestCm = std::fmax(sizeM[0], std::fmax(sizeM[1], sizeM[2])) * 100.0;
    if (!(pieceHalfMaxCm * 2.0 <= largestCm)) return WorldStatePieceCall::Kept;
    return WorldStatePieceCall::Hide;
}

// An instance is hidden by a zero scale (its draw goes, and the engine drops its collision body with it); one already
// at (near) zero scale is hidden and is not counted again. No allocation.
inline bool worldStateInstanceHidden(const double scale[3]) {
    constexpr double kZero = 1e-4;
    return std::abs(scale[0]) <= kZero && std::abs(scale[1]) <= kZero && std::abs(scale[2]) <= kZero;
}

} // namespace ftcore
