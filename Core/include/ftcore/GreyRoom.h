#pragma once

// GreyRoom: rooms for the grey build (Greybox.h), one row per room in a small table, carved into the layout box that
// holds them or drawn as a shell of their own. Header-only, plain C++20, no exceptions; allocates (build time only).
//
// The rooms table: CSV, a header line, '#' lines and blank lines skipped. The header is exactly
//   room,anchor,host,w,d,h,pw,pd,ph,u,v,floor,openings,keeps,shape,scenes,build
// - room: RM-<2 to 4 digits>. The only name a room has here, in the build's log and its pieces' ids.
// - build: yes or no. A room marked no is skipped and counted, and nothing else in its row is read ('-' anywhere is
//   fine there). An opening of another room that leads to it is noted and cut through that room's own wall or slab.
// - anchor: a boxes-table id whose centre and turn place the room (the layout's own row for it), or '-'.
// - host: the built box the room is carved into, or 'none' for a shell of its own (it then needs an anchor).
//   A row with neither an anchor nor a host has no record in the layout: skipped and counted, not refused.
// - w, d, h: width (along the room's u), depth (along w), clear height, on record (m), or '-'.
// - pw, pd, ph: the proposed size, used for a dimension with no number on record, or '-'. A dimension with neither
//   refuses the room.
// - u, v: with no anchor, the room's centre from its host's centre in the host's frame (m), or '-' for centred.
// - floor: 'anchor' (the anchor's foot), 'host+<m>' (over the host's foot, z0, whether or not the row has an anchor) or
//   'street+<m>' (over the ground at the room's centre; needs a ground source). 'street-<m>' is street+ a negative m.
// - openings: '-' or a ';' list of kind:face:a:b:c:d:lead[:uses]
//     kind door, window, stair or roof. face U0, U1, W0, W1 (the room's own sides: U1 is +u), N, E, S, W (the side
//     whose outward normal is nearest that way, plan +y north), floor or ceiling; on a round room's wall, B<deg>: the
//     bearing from the room's centre, clockwise from north (plan +y), 0 to under 360, whatever the room's turn.
//     On a wall: a = the opening's middle along the wall from its left end seen from inside, b = width, c = height,
//     d = sill. a may be 'full': the opening is centred on its wall and b (the width on record) may reach past the
//     wall's clear length and its corners. On a bearing a is '-' (the bearing places it) and b, at most the room's
//     radius, is the width square to the bearing. On the floor or ceiling: a = the middle along u from the U0 side, b = the
//     middle along w from the W0 side, c = size along u, d = size along w.
//     lead: out (through the host's face, or a ceiling through to the host's top), none (the room's own wall or slab
//     only, logged as leading nowhere yet) or a room id (cut through the solid between the two only).
//     uses: a stair may name a built row that already is its run; no run is made for it.
// - keeps: '-' or a ';' list of built rows the room keeps inside its clear volume. Any other built row there refuses.
// - shape: box, round or slope:<rise>. A round room (equal width and depth) is a shell (no host) drawn as its circle: a
//   ring of turned wall pieces about kGreyRoomRoundPiece m long (at least kGreyRoomRoundMinPieces), cut at its openings
//   between sill and head, and its floor and ceiling as strips that stay within the ring's outer radius. Its wall
//   openings stand on bearings and nowhere else; a box room takes no bearing. The keeps check reads its bounding
//   square, and the check against other shells its circle. A sloped room is a shell (no host) whose floor rises <rise> m along +u from its U0 end to its U1 end, h clear
//   over the slope everywhere; no steeper than kGreyRoomStairPitchMax; wall openings on its ends only, each sill read
//   from the floor at its own end.
// - scenes: '-' or a ';' list of scene ids, carried to the log.

#include "ftcore/Interior.h"
#include "ftcore/MassingPlan.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ftcore {

inline constexpr double kGreyRoomWall = 0.2;                 // every room wall; a shell's floor and ceiling too (m)
inline constexpr double kGreyRoomSlab = kInteriorSlabMin;    // kept over a carved room's ceiling and between rooms (m)
inline constexpr double kGreyRoomMinSide = 2.0;              // m, a room's least width or depth
inline constexpr double kGreyRoomMinHeight = kInteriorCeilingMin;
inline constexpr double kGreyRoomDoorNote = kInteriorGapMin; // a narrower door is noted (no refusal: grey builds -NoNav)
inline constexpr double kGreyRoomStairPitch = 35.0;          // degrees, a stair run's pitch when the room allows
inline constexpr double kGreyRoomStairPitchMax = 40.0;       // degrees, the steepest run before refusing
inline constexpr double kGreyRoomTurnTol = 0.01;             // degrees off a quarter turn a carved room may stand
inline constexpr double kGreyRoomCompassTol = 5.0;           // degrees from a diagonal a compass face is refused
inline constexpr double kGreyRoomLongPassage = 1.0;          // m, a longer passage out is noted
inline constexpr double kGreyRoomLining = 0.02;              // m, the floor lining that wears the room's tint
inline constexpr double kGreyRoomLightDrop = 0.3;            // m, the light under the ceiling's middle
inline constexpr double kGreyRoomRoundPiece = 2.0;           // m, a round room's wall piece about this long round its circle
inline constexpr int kGreyRoomRoundMinPieces = 8;
inline constexpr double kGreyRoomEps = 1e-6;

enum class GreySizeSource : std::uint8_t { Record, Proposed, None };
enum class GreyOpeningKind : std::uint8_t { Door, Window, Stair, Roof };
enum class GreyFace : std::uint8_t { U0, U1, W0, W1, Floor, Ceiling, North, East, South, West, Bearing };
enum class GreyLead : std::uint8_t { Out, Room, None };
enum class GreyFloorRef : std::uint8_t { Anchor, Host, Street };
enum class GreyShape : std::uint8_t { Box, Round, Slope };
enum class GreyRoomFate : std::uint8_t { Carved, Shell, Refused, Skipped };
enum class GreyBurial : std::uint8_t { Open, Part, Buried };

struct GreyOpening {
    GreyOpeningKind kind = GreyOpeningKind::Door;
    GreyFace face = GreyFace::U0;
    double a = 0.0, b = 0.0, c = 0.0, d = 0.0;
    bool full = false; // a 'full': centred on its wall, b may pass the clear length
    double bearing = 0.0; // face Bearing: degrees clockwise from north (plan +y)
    GreyLead lead = GreyLead::Out;
    std::string leadRoom; // lead Room: the room id
    std::string uses;     // a stair's own run, a built row id
};

struct GreyRoomRow {
    std::string room, anchor, host; // anchor and host empty: '-' and 'none'
    double rec[3] = {0.0, 0.0, 0.0}, prop[3] = {0.0, 0.0, 0.0};
    bool hasRec[3] = {false, false, false}, hasProp[3] = {false, false, false};
    bool hasUV = false;
    double u = 0.0, v = 0.0;
    GreyFloorRef floorRef = GreyFloorRef::Anchor;
    double floorDz = 0.0;
    std::vector<GreyOpening> openings;
    std::vector<std::string> keeps; // sorted
    GreyShape shape = GreyShape::Box;
    double rise = 0.0; // a sloped room's rise along +u (m)
    std::vector<std::string> scenes;
    bool build = true; // false: marked not built
    int line = 0;      // the table's line, 1-based
};

// Where the ground stands at a plan point (m). Null `at`: none given.
struct GreyGround {
    double (*at)(const void* ctx, double x, double y) = nullptr;
    const void* ctx = nullptr;
};

// A wall door of a standing room that leads out (lead 'out'), as placed: the middle of its opening at the outer face (the
// host's face for a carved room, the wall's outside for a shell), the face's outward normal in the plan, its width, its
// sill (the opening's foot) and head (its top), and the passage's depth from the outer face in to the room's clear volume.
struct GreyDoorOut {
    GreyFace face = GreyFace::U0;
    double x = 0.0, y = 0.0;   // plan m
    double nx = 0.0, ny = 0.0; // unit, plan
    double width = 0.0, sill = 0.0, head = 0.0, depth = 0.0;
};
// One room as placed. Sizes are along the room's own u (w), w (d) and up (h).
struct GreyRoomPlan {
    GreyRoomFate fate = GreyRoomFate::Refused;
    std::string why;               // the refusals, '; ' between them; the skip's reason
    std::vector<std::string> notes; // printed, not refused
    double size[3] = {0.0, 0.0, 0.0};
    GreySizeSource source[3] = {GreySizeSource::None, GreySizeSource::None, GreySizeSource::None};
    std::size_t host = static_cast<std::size_t>(-1), anchor = static_cast<std::size_t>(-1); // into the boxes
    double cx = 0.0, cy = 0.0, rot = 0.0; // plan centre and turn
    double floor = 0.0, top = 0.0;        // the clear volume's foot and ceiling
    bool proposed = false;                // any dimension at its proposed size: the marked tint
    std::size_t pieces = 0, runs = 0, passages = 0, kept = 0;
    double longestPassage = 0.0;
    std::vector<GreyDoorOut> doorsOut; // its wall doors that lead out, in the row's order (bearing doors are not listed)
};

enum class GreyPieceKind : std::uint8_t { Solid, Lining, Run };

struct GreyPiece {
    MassingBox box;              // plan frame; a run is sloped
    GreyPieceKind kind = GreyPieceKind::Solid;
    std::size_t room = static_cast<std::size_t>(-1); // the room it belongs to; a host's solid: its first room
    std::size_t host = static_cast<std::size_t>(-1); // the host box it replaces, or none for a shell
};

struct GreyLight {
    std::size_t room = 0;
    double x = 0.0, y = 0.0, z = 0.0;
};

struct GreyRooms {
    std::vector<GreyRoomPlan> plans; // one per row, in table order
    std::vector<GreyPiece> pieces;
    std::vector<GreyLight> lights;
    std::vector<std::size_t> hosts; // the boxes carved, each once, in first-use order
    int carved = 0, shells = 0, refused = 0, skipped = 0;
};

namespace greyroom_detail {

inline std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

inline void split(std::string_view s, char sep, std::vector<std::string_view>& out) {
    out.clear();
    std::size_t at = 0;
    for (;;) {
        const std::size_t next = s.find(sep, at);
        out.push_back(trim(s.substr(at, next == std::string_view::npos ? std::string_view::npos : next - at)));
        if (next == std::string_view::npos) return;
        at = next + 1;
    }
}

inline bool number(std::string_view s, double& out) {
    s = trim(s);
    if (s.empty()) return false;
    if (s.front() == '+') s.remove_prefix(1);
    const char* end = s.data() + s.size();
    const auto r = std::from_chars(s.data(), end, out);
    return r.ec == std::errc() && r.ptr == end && std::isfinite(out);
}

inline bool roomId(std::string_view s) {
    if (s.size() < 5 || s.size() > 7 || s.substr(0, 3) != "RM-") return false;
    for (const char c : s.substr(3))
        if (c < '0' || c > '9') return false;
    return true;
}

inline std::string fmt(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", v);
    return buf;
}

inline void add(std::string& why, std::string_view text) {
    if (!why.empty()) why += "; ";
    why += text;
}

inline bool face(std::string_view s, GreyFace& out) {
    static constexpr std::string_view names[] = {"U0", "U1", "W0", "W1", "floor", "ceiling", "N", "E", "S", "W"};
    for (std::size_t i = 0; i < std::size(names); ++i)
        if (s == names[i]) {
            out = static_cast<GreyFace>(i);
            return true;
        }
    return false;
}

inline bool kind(std::string_view s, GreyOpeningKind& out) {
    if (s == "door") out = GreyOpeningKind::Door;
    else if (s == "window") out = GreyOpeningKind::Window;
    else if (s == "stair") out = GreyOpeningKind::Stair;
    else if (s == "roof") out = GreyOpeningKind::Roof;
    else return false;
    return true;
}

inline constexpr double kDeg = 3.14159265358979323846 / 180.0;

// An axis-aligned box in a local frame: [x0, x1] x [y0, y1] x [z0, z1].
struct Aabb {
    double x0 = 0.0, x1 = 0.0, y0 = 0.0, y1 = 0.0, z0 = 0.0, z1 = 0.0;
    double volume() const { return (x1 - x0) * (y1 - y0) * (z1 - z0); }
};

inline bool overlaps(const Aabb& a, const Aabb& b) {
    return a.x0 < b.x1 - kGreyRoomEps && b.x0 < a.x1 - kGreyRoomEps && a.y0 < b.y1 - kGreyRoomEps &&
           b.y0 < a.y1 - kGreyRoomEps && a.z0 < b.z1 - kGreyRoomEps && b.z0 < a.z1 - kGreyRoomEps;
}

inline bool within(const Aabb& inner, const Aabb& outer) {
    return inner.x0 >= outer.x0 - kGreyRoomEps && inner.x1 <= outer.x1 + kGreyRoomEps &&
           inner.y0 >= outer.y0 - kGreyRoomEps && inner.y1 <= outer.y1 + kGreyRoomEps &&
           inner.z0 >= outer.z0 - kGreyRoomEps && inner.z1 <= outer.z1 + kGreyRoomEps;
}

// a less b, appended to out: at most six boxes (x slabs, then y, then z). a untouched when they do not overlap. A slab
// thinner than kGreyRoomEps is left out, as overlaps() leaves out an overlap that thin: a cut whose edge differs from the
// solid's by rounding (a passage's depth read from the host's turned corners, say) would otherwise leave a sheet of
// 1e-13 m, which the build places as a solid cube across the opening.
inline void subtract(const Aabb& a, const Aabb& b, std::vector<Aabb>& out) {
    if (!overlaps(a, b)) {
        out.push_back(a);
        return;
    }
    Aabb rest = a;
    if (b.x0 > rest.x0) {
        if (b.x0 - rest.x0 >= kGreyRoomEps) out.push_back({rest.x0, b.x0, rest.y0, rest.y1, rest.z0, rest.z1});
        rest.x0 = b.x0;
    }
    if (b.x1 < rest.x1) {
        if (rest.x1 - b.x1 >= kGreyRoomEps) out.push_back({b.x1, rest.x1, rest.y0, rest.y1, rest.z0, rest.z1});
        rest.x1 = b.x1;
    }
    if (b.y0 > rest.y0) {
        if (b.y0 - rest.y0 >= kGreyRoomEps) out.push_back({rest.x0, rest.x1, rest.y0, b.y0, rest.z0, rest.z1});
        rest.y0 = b.y0;
    }
    if (b.y1 < rest.y1) {
        if (rest.y1 - b.y1 >= kGreyRoomEps) out.push_back({rest.x0, rest.x1, b.y1, rest.y1, rest.z0, rest.z1});
        rest.y1 = b.y1;
    }
    if (b.z0 > rest.z0) {
        if (b.z0 - rest.z0 >= kGreyRoomEps) out.push_back({rest.x0, rest.x1, rest.y0, rest.y1, rest.z0, b.z0});
        rest.z0 = b.z0;
    }
    if (b.z1 < rest.z1 && rest.z1 - b.z1 >= kGreyRoomEps) out.push_back({rest.x0, rest.x1, rest.y0, rest.y1, b.z1, rest.z1});
}

inline void carve(std::vector<Aabb>& solid, const Aabb& cut, std::vector<Aabb>& scratch) {
    scratch.clear();
    for (const Aabb& s : solid) subtract(s, cut, scratch);
    solid.swap(scratch);
}

// A turned rectangle's half extents along its own axes, its centre and its turn: the plan overlap test (separating
// axes), the edges not counting.
struct Rect {
    double cx = 0.0, cy = 0.0, hx = 0.0, hy = 0.0, rot = 0.0;
};

inline bool rectsOverlap(const Rect& a, const Rect& b) {
    const double ax[2][2] = {{std::cos(a.rot * kDeg), std::sin(a.rot * kDeg)}, {-std::sin(a.rot * kDeg), std::cos(a.rot * kDeg)}};
    const double bx[2][2] = {{std::cos(b.rot * kDeg), std::sin(b.rot * kDeg)}, {-std::sin(b.rot * kDeg), std::cos(b.rot * kDeg)}};
    const double dx = b.cx - a.cx, dy = b.cy - a.cy;
    const double* axes[4] = {ax[0], ax[1], bx[0], bx[1]};
    for (const double* n : axes) {
        const double ra = a.hx * std::fabs(ax[0][0] * n[0] + ax[0][1] * n[1]) + a.hy * std::fabs(ax[1][0] * n[0] + ax[1][1] * n[1]);
        const double rb = b.hx * std::fabs(bx[0][0] * n[0] + bx[0][1] * n[1]) + b.hy * std::fabs(bx[1][0] * n[0] + bx[1][1] * n[1]);
        if (std::fabs(dx * n[0] + dy * n[1]) >= ra + rb - kGreyRoomEps) return false;
    }
    return true;
}

inline Rect rectOf(const MassingBox& b) { return {b.cx, b.cy, b.sx * 0.5, b.sy * 0.5, b.rot}; }

// A face's outward normal in the room's own frame (u, w).
inline void normalOf(GreyFace f, double& nu, double& nw) {
    nu = f == GreyFace::U1 ? 1.0 : f == GreyFace::U0 ? -1.0 : 0.0;
    nw = f == GreyFace::W1 ? 1.0 : f == GreyFace::W0 ? -1.0 : 0.0;
}

// A compass face to the room's own side, by the room's turn; false within kGreyRoomCompassTol of a diagonal.
inline bool compassFace(GreyFace f, double rotDeg, GreyFace& out) {
    const double want = f == GreyFace::East ? 0.0 : f == GreyFace::North ? 90.0 : f == GreyFace::West ? 180.0 : 270.0;
    // The side whose normal is nearest: U1 points at rot, W1 at rot + 90, U0 at rot + 180, W0 at rot + 270.
    double off = std::fmod(want - rotDeg, 360.0);
    if (off < 0.0) off += 360.0;
    const double q = off / 90.0;
    const double nearest = std::round(q);
    if (std::fabs(q - nearest) * 90.0 > 45.0 - kGreyRoomCompassTol) return false;
    static constexpr GreyFace bySide[4] = {GreyFace::U1, GreyFace::W1, GreyFace::U0, GreyFace::W0};
    out = bySide[static_cast<int>(nearest) % 4];
    return true;
}

// A round room's wall pieces round a clear radius r: about kGreyRoomRoundPiece m each, at least kGreyRoomRoundMinPieces.
inline int roundPieces(double r) {
    const int n = static_cast<int>(std::ceil(2.0 * 3.14159265358979323846 * r / kGreyRoomRoundPiece - kGreyRoomEps));
    return std::max(n, kGreyRoomRoundMinPieces);
}

// Strips along w that cover the disc of radius r in the room's frame, each within r + t of the centre: the strip from
// |u| = a to b stands as wide as the disc at a, so b * b - a * a <= 2rt + t * t keeps its corners inside r + t.
inline void roundStrips(double r, double t, double z0, double z1, std::vector<Aabb>& out) {
    const double step = 2.0 * r * t + t * t;
    const int m = static_cast<int>(std::ceil(r * r / step - kGreyRoomEps));
    for (int k = 0; k < m; ++k) {
        const double a = std::sqrt(k * step), b = std::min(r, std::sqrt((k + 1) * step)), half = std::sqrt(std::max(0.0, r * r - a * a));
        if (k == 0) {
            out.push_back({-b, b, -half, half, z0, z1});
        } else {
            out.push_back({a, b, -half, half, z0, z1});
            out.push_back({-b, -a, -half, half, z0, z1});
        }
    }
}

// A disc (centre, radius) against a turned rectangle, the edges not counting.
inline bool discRectOverlap(double cx, double cy, double radius, const Rect& b) {
    const double c = std::cos(b.rot * kDeg), s = std::sin(b.rot * kDeg), dx = cx - b.cx, dy = cy - b.cy;
    const double u = dx * c + dy * s, w = -dx * s + dy * c;
    const double nu = u - std::clamp(u, -b.hx, b.hx), nw = w - std::clamp(w, -b.hy, b.hy);
    return nu * nu + nw * nw < radius * radius - kGreyRoomEps;
}

} // namespace greyroom_detail

inline const char* greyFaceText(GreyFace f) {
    static constexpr const char* names[] = {"U0", "U1", "W0", "W1", "floor", "ceiling", "N", "E", "S", "W", "B"};
    return names[static_cast<int>(f)];
}

inline const char* greySizeSourceText(GreySizeSource s) {
    return s == GreySizeSource::Record ? "record" : s == GreySizeSource::Proposed ? "proposed" : "none";
}

inline const char* greyRoomFateText(GreyRoomFate f) {
    switch (f) {
    case GreyRoomFate::Carved: return "carved";
    case GreyRoomFate::Shell: return "shell";
    case GreyRoomFate::Refused: return "refused";
    case GreyRoomFate::Skipped: return "skipped";
    }
    return "?";
}

inline const char* greyBurialText(GreyBurial b) {
    return b == GreyBurial::Buried ? "buried" : b == GreyBurial::Part ? "part buried" : "open";
}

// Under the ground: buried when the lowest ground over it stands at or over its top, part buried when the highest
// ground stands over its foot, open otherwise.
inline GreyBurial greyBurial(double groundLow, double groundHigh, double foot, double top) {
    if (groundLow >= top - kGreyRoomEps) return GreyBurial::Buried;
    if (groundHigh > foot + kGreyRoomEps) return GreyBurial::Part;
    return GreyBurial::Open;
}

// Reads the rooms table into `out` (cleared first). False, with the line and the reason, on the first error.
inline bool greyRoomsParse(std::string_view csv, std::vector<GreyRoomRow>& out, std::string* error = nullptr) {
    using namespace greyroom_detail;
    out.clear();
    auto fail = [&](int line, std::string_view why) {
        if (error) *error = "rooms table line " + std::to_string(line) + ": " + std::string(why);
        return false;
    };
    static constexpr std::string_view kHeader = "room,anchor,host,w,d,h,pw,pd,ph,u,v,floor,openings,keeps,shape,scenes,build";
    std::vector<std::string_view> f, list, part;
    bool header = false;
    int line = 0;
    std::size_t at = 0;
    if (csv.substr(0, 3) == "\xEF\xBB\xBF") at = 3;
    while (at <= csv.size()) {
        std::size_t end = csv.find('\n', at);
        if (end == std::string_view::npos) end = csv.size();
        const std::string_view raw = trim(csv.substr(at, end - at));
        ++line;
        at = end + 1;
        if (raw.empty() || raw.front() == '#') {
            if (end == csv.size()) break;
            continue;
        }
        if (!header) {
            if (raw != kHeader) return fail(line, "the header is not '" + std::string(kHeader) + "'");
            header = true;
            if (end == csv.size()) break;
            continue;
        }
        split(raw, ',', f);
        if (f.size() != 17) return fail(line, "want 17 columns, got " + std::to_string(f.size()));
        GreyRoomRow r;
        r.line = line;
        if (!roomId(f[0])) return fail(line, "room id '" + std::string(f[0]) + "' is not RM-<2 to 4 digits>");
        for (const GreyRoomRow& o : out)
            if (o.room == f[0]) return fail(line, "room id " + std::string(f[0]) + " used twice");
        r.room = f[0];
        if (f[16] == "no") r.build = false;
        else if (f[16] != "yes") return fail(line, "build '" + std::string(f[16]) + "' is not yes or no");
        if (!r.build) { // marked not built: nothing else is read
            r.anchor = f[1] == "-" ? std::string() : std::string(f[1]);
            r.host = f[2] == "none" || f[2] == "-" ? std::string() : std::string(f[2]);
            out.push_back(std::move(r));
            if (end == csv.size()) break;
            continue;
        }
        if (f[1].empty() || f[2].empty()) return fail(line, "anchor and host must be given ('-' and 'none' for none)");
        r.anchor = f[1] == "-" ? std::string() : std::string(f[1]);
        r.host = f[2] == "none" ? std::string() : std::string(f[2]);
        for (int k = 0; k < 3; ++k) {
            if (f[3 + k] != "-") {
                if (!number(f[3 + k], r.rec[k]) || r.rec[k] <= 0.0) return fail(line, "a size on record is not a number over 0");
                r.hasRec[k] = true;
            }
            if (f[6 + k] != "-") {
                if (!number(f[6 + k], r.prop[k]) || r.prop[k] <= 0.0) return fail(line, "a proposed size is not a number over 0");
                r.hasProp[k] = true;
            }
        }
        if ((f[9] == "-") != (f[10] == "-")) return fail(line, "u and v are given together or not at all");
        if (f[9] != "-") {
            if (!number(f[9], r.u) || !number(f[10], r.v)) return fail(line, "u or v is not a number");
            r.hasUV = true;
        }
        if (f[11] == "anchor") {
            r.floorRef = GreyFloorRef::Anchor;
        } else if (f[11].substr(0, 5) == "host+" && number(f[11].substr(5), r.floorDz)) {
            r.floorRef = GreyFloorRef::Host;
        } else if (f[11].substr(0, 7) == "street+" && number(f[11].substr(7), r.floorDz)) {
            r.floorRef = GreyFloorRef::Street;
        } else if (f[11].substr(0, 7) == "street-" && number(f[11].substr(6), r.floorDz)) { // street+ a negative m
            r.floorRef = GreyFloorRef::Street;
        } else {
            return fail(line, "floor '" + std::string(f[11]) + "' is not anchor, host+<m> or street+<m>");
        }
        if (f[12] != "-") {
            split(f[12], ';', list);
            for (const std::string_view o : list) {
                std::vector<std::string_view> p;
                split(o, ':', p);
                if (p.size() != 7 && p.size() != 8) return fail(line, "opening '" + std::string(o) + "' wants 7 or 8 ':' fields");
                GreyOpening g;
                if (!kind(p[0], g.kind)) return fail(line, "opening kind '" + std::string(p[0]) + "' is not door, window, stair or roof");
                const bool bearing = p[1].size() > 1 && p[1][0] == 'B' && number(p[1].substr(1), g.bearing) && g.bearing >= 0.0 && g.bearing < 360.0;
                if (bearing) g.face = GreyFace::Bearing;
                else if (!face(p[1], g.face))
                    return fail(line, "face '" + std::string(p[1]) + "' is not U0, U1, W0, W1, N, E, S, W, floor, ceiling or B<deg> (0 to under 360)");
                const bool onBearing = g.face == GreyFace::Bearing;
                if (onBearing && p[2] != "-") return fail(line, "on a bearing face a is '-': the bearing places the opening");
                g.full = p[2] == "full";
                if ((!g.full && !onBearing && !number(p[2], g.a)) || !number(p[3], g.b) || !number(p[4], g.c) || !number(p[5], g.d))
                    return fail(line, "opening '" + std::string(o) + "' has a field that is not a number");
                if (p[6] == "out") g.lead = GreyLead::Out;
                else if (p[6] == "none") g.lead = GreyLead::None;
                else if (roomId(p[6])) g.lead = GreyLead::Room, g.leadRoom = p[6];
                else return fail(line, "lead '" + std::string(p[6]) + "' is not out, none or a room id");
                if (p.size() == 8) {
                    if (g.kind != GreyOpeningKind::Stair || p[7].empty()) return fail(line, "only a stair names a row it uses");
                    g.uses = p[7];
                }
                const bool flat = g.face == GreyFace::Floor || g.face == GreyFace::Ceiling;
                const bool wantFlat = g.kind == GreyOpeningKind::Stair || g.kind == GreyOpeningKind::Roof;
                if (flat != wantFlat) return fail(line, "a door or window stands in a wall; a stair or roof opening in the floor or ceiling");
                if (g.kind == GreyOpeningKind::Roof && g.face != GreyFace::Ceiling) return fail(line, "a roof opening is in the ceiling");
                if (g.full && flat) return fail(line, "a 'full' opening stands in a wall");
                if (g.b <= 0.0 && !flat) return fail(line, "an opening's width is over 0");
                r.openings.push_back(std::move(g));
            }
        }
        if (f[13] != "-") {
            split(f[13], ';', list);
            for (const std::string_view k : list) {
                if (k.empty()) return fail(line, "an empty id in keeps");
                r.keeps.emplace_back(k);
            }
            std::sort(r.keeps.begin(), r.keeps.end());
        }
        if (f[14] == "box") r.shape = GreyShape::Box;
        else if (f[14] == "round") r.shape = GreyShape::Round;
        else if (f[14].substr(0, 6) == "slope:" && number(f[14].substr(6), r.rise) && r.rise > 0.0) r.shape = GreyShape::Slope;
        else return fail(line, "shape '" + std::string(f[14]) + "' is not box, round or slope:<rise over 0>");
        if (f[15] != "-") {
            split(f[15], ';', list);
            for (const std::string_view s : list) r.scenes.emplace_back(s);
        }
        out.push_back(std::move(r));
        if (end == csv.size()) break;
    }
    if (!header) return fail(line, "no header line");
    return true;
}

namespace greyroom_detail {

inline std::size_t findBox(const std::vector<MassingBox>& boxes, std::string_view id) {
    for (std::size_t i = 0; i < boxes.size(); ++i)
        if (boxes[i].id == id) return i;
    return static_cast<std::size_t>(-1);
}

inline std::size_t findRow(const std::vector<GreyRoomRow>& rows, std::string_view id) {
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].room == id) return i;
    return static_cast<std::size_t>(-1);
}

// A room's quarter turns against its host (0-3), or -1 when it stands off a quarter turn.
inline int quarterTurns(double roomRot, double hostRot) {
    double d = std::fmod(roomRot - hostRot, 360.0);
    if (d < 0.0) d += 360.0;
    const double q = std::round(d / 90.0);
    if (std::fabs(d - q * 90.0) > kGreyRoomTurnTol) return -1;
    return static_cast<int>(q) % 4;
}

// A box in the room's frame (centred on the room's middle) to the host's frame, by q quarter turns and the room's
// centre (cu, cw) in the host's frame. z unchanged.
inline Aabb toHost(const Aabb& r, int q, double cu, double cw) {
    Aabb h = r;
    double x0 = r.x0, x1 = r.x1, y0 = r.y0, y1 = r.y1;
    for (int i = 0; i < q; ++i) { // a quarter turn counter-clockwise: (x, y) -> (-y, x)
        const double nx0 = -y1, nx1 = -y0, ny0 = x0, ny1 = x1;
        x0 = nx0, x1 = nx1, y0 = ny0, y1 = ny1;
    }
    h.x0 = x0 + cu, h.x1 = x1 + cu, h.y0 = y0 + cw, h.y1 = y1 + cw;
    return h;
}

inline MassingBox toPlan(const Aabb& a, double ox, double oy, double rotDeg, std::string id, std::string kindText) {
    MassingBox b;
    b.id = std::move(id);
    b.kind = std::move(kindText);
    b.source = MassingSource::Invented;
    const double mu = (a.x0 + a.x1) * 0.5, mw = (a.y0 + a.y1) * 0.5;
    const double c = std::cos(rotDeg * kDeg), s = std::sin(rotDeg * kDeg);
    b.cx = ox + mu * c - mw * s;
    b.cy = oy + mu * s + mw * c;
    b.sx = a.x1 - a.x0;
    b.sy = a.y1 - a.y0;
    b.rot = rotDeg;
    b.z0 = a.z0;
    b.z1 = a.z1;
    return b;
}

// The plan point of a room-frame point (u, w).
inline void roomToPlan(const GreyRoomPlan& p, double u, double w, double& x, double& y) {
    const double c = std::cos(p.rot * kDeg), s = std::sin(p.rot * kDeg);
    x = p.cx + u * c - w * s;
    y = p.cy + u * s + w * c;
}

struct Cut {
    Aabb box;            // the room's frame
    bool passage = false; // a cut out through the host's solid (its depth is printed)
};

} // namespace greyroom_detail

// Places every row and decides each room's fate; carves the hosts and makes the shells of the rooms that stand. A
// refused room makes no piece. Ground: for street+ floors and nothing else (null: none given). Same input, same output.
inline void greyRoomsBuild(const std::vector<GreyRoomRow>& rows, const std::vector<MassingBox>& boxes, const GreyGround* ground,
                           GreyRooms& out) {
    using namespace greyroom_detail;
    out = GreyRooms{};
    out.plans.resize(rows.size());
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    const char* dimName[3] = {"width", "depth", "height"};

    // 1. Each row alone: its record, its size, its place, its walls and openings.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const GreyRoomRow& r = rows[i];
        GreyRoomPlan& p = out.plans[i];
        if (!r.build) {
            p.fate = GreyRoomFate::Skipped;
            p.why = "not built: marked";
            continue;
        }
        if (r.anchor.empty() && r.host.empty()) {
            p.fate = GreyRoomFate::Skipped;
            p.why = "no anchor and no host: no record in the layout";
            continue;
        }
        std::string why;
        for (int k = 0; k < 3; ++k) {
            if (r.hasRec[k]) p.size[k] = r.rec[k], p.source[k] = GreySizeSource::Record;
            else if (r.hasProp[k]) p.size[k] = r.prop[k], p.source[k] = GreySizeSource::Proposed, p.proposed = true;
            else add(why, std::string("no ") + dimName[k] + " on record or proposed");
        }
        const bool isRound = r.shape == GreyShape::Round;
        if (isRound && std::fabs(p.size[0] - p.size[1]) > kGreyRoomEps) add(why, "a round room wants equal width and depth");
        if (isRound && !r.host.empty()) add(why, "a round room is a shell: it takes no host");
        if (p.size[0] > 0.0 && (p.size[0] < kGreyRoomMinSide || p.size[1] < kGreyRoomMinSide))
            add(why, "under " + fmt(kGreyRoomMinSide) + " m either way");
        if (p.size[2] > 0.0 && p.size[2] < kGreyRoomMinHeight) add(why, "under " + fmt(kGreyRoomMinHeight) + " m clear");
        if (!r.anchor.empty()) {
            p.anchor = findBox(boxes, r.anchor);
            if (p.anchor == none) add(why, "anchor " + r.anchor + " is not in the boxes table");
        }
        if (!r.host.empty()) {
            p.host = findBox(boxes, r.host);
            if (p.host == none) add(why, "host " + r.host + " is not in the boxes table");
            else if (!massingBuilt(massingRole(boxes[p.host])) || massingRole(boxes[p.host]) == MassingRole::Wall)
                add(why, "host " + r.host + " is not a built box");
        }
        if (r.host.empty() && r.hasUV) add(why, "u and v place a room in its host; a shell is placed by its anchor");
        const bool slope = r.shape == GreyShape::Slope;
        if (slope && !r.host.empty()) add(why, "a sloped room is a shell: it takes no host");
        if (slope && p.size[0] > 0.0 && r.rise > p.size[0] * std::tan(kGreyRoomStairPitchMax * kDeg) + kGreyRoomEps)
            add(why, "a slope rising " + fmt(r.rise) + " m over " + fmt(p.size[0]) + " m is steeper than " + fmt(kGreyRoomStairPitchMax) +
                         " degrees");
        if (!why.empty()) {
            p.fate = GreyRoomFate::Refused, p.why = why;
            continue;
        }
        // Place: the anchor's centre and turn, else the host's centre (offset by u, v in its frame) and turn.
        if (p.anchor != none) {
            p.cx = boxes[p.anchor].cx, p.cy = boxes[p.anchor].cy, p.rot = boxes[p.anchor].rot;
            if (r.hasUV) add(why, "u and v are for a room with no anchor");
            const double rowRise = boxes[p.anchor].z1 - boxes[p.anchor].z0;
            if (slope && std::fabs(rowRise - r.rise) > kGreyRoomEps)
                p.notes.push_back("it rises " + fmt(r.rise) + " m; its anchor's row rises " + fmt(rowRise) + " m");
        } else {
            const MassingBox& h = boxes[p.host];
            const double c = std::cos(h.rot * kDeg), s = std::sin(h.rot * kDeg);
            p.cx = h.cx + r.u * c - r.v * s, p.cy = h.cy + r.u * s + r.v * c, p.rot = h.rot;
        }
        switch (r.floorRef) {
        case GreyFloorRef::Anchor:
            if (p.anchor == none) add(why, "floor 'anchor' with no anchor");
            else p.floor = boxes[p.anchor].z0;
            break;
        case GreyFloorRef::Host:
            if (p.host == none) add(why, "floor 'host+' with no host");
            else p.floor = boxes[p.host].z0 + r.floorDz;
            break;
        case GreyFloorRef::Street:
            if (ground == nullptr || ground->at == nullptr) add(why, "floor 'street+' with no ground given");
            else p.floor = ground->at(ground->ctx, p.cx, p.cy) + r.floorDz;
            break;
        }
        p.top = p.floor + p.size[2] + (slope ? r.rise : 0.0);
        if (slope) p.notes.push_back("sloped: its floor rises " + fmt(r.rise) + " m along u");
        const double w = p.size[0], d = p.size[1], h = p.size[2];
        if (isRound) p.notes.push_back("round: drawn as its circle, " + std::to_string(roundPieces(w * 0.5)) + " wall pieces");
        std::vector<double> mids(r.openings.size(), 0.0); // each wall opening's middle along its wall
        // Openings on the room's own faces: compass faces resolved, the wall's clear length, overlaps on one face.
        std::vector<GreyFace> faces(r.openings.size());
        for (std::size_t o = 0; o < r.openings.size(); ++o) {
            const GreyOpening& g = r.openings[o];
            GreyFace f = g.face;
            const bool wallFace = f != GreyFace::Floor && f != GreyFace::Ceiling;
            if (f == GreyFace::Bearing && !isRound) {
                add(why, "a bearing B" + fmt(g.bearing) + " is a round room's wall; a box room names U0, U1, W0, W1, N, E, S or W");
                continue;
            }
            if (isRound && wallFace && f != GreyFace::Bearing) {
                add(why, std::string("a round room's wall openings stand on bearings B<deg>, not ") + greyFaceText(f));
                continue;
            }
            if ((f == GreyFace::North || f == GreyFace::East || f == GreyFace::South || f == GreyFace::West) &&
                !compassFace(g.face, p.rot, f)) {
                add(why, std::string("face ") + greyFaceText(g.face) + " is within " + fmt(kGreyRoomCompassTol) +
                             " degrees of a diagonal at turn " + fmt(p.rot) + ": name U0, U1, W0 or W1");
                continue;
            }
            faces[o] = f;
            if (g.lead == GreyLead::Room && g.leadRoom == r.room) add(why, "an opening leads to its own room");
            if (g.lead == GreyLead::Room && findRow(rows, g.leadRoom) == none) add(why, "an opening leads to " + g.leadRoom + ", not in the table");
            if (!g.uses.empty() && findBox(boxes, g.uses) == none) add(why, "a stair uses " + g.uses + ", not in the boxes table");
            if (f == GreyFace::Floor || f == GreyFace::Ceiling) {
                if (slope) add(why, "a sloped room takes no floor or ceiling opening");
                if (g.c <= 0.0 || g.d <= 0.0 || g.a - g.c * 0.5 < -kGreyRoomEps || g.a + g.c * 0.5 > w + kGreyRoomEps ||
                    g.b - g.d * 0.5 < -kGreyRoomEps || g.b + g.d * 0.5 > d + kGreyRoomEps)
                    add(why, std::string("a ") + greyFaceText(f) + " opening is not inside the room's floor");
                if (f == GreyFace::Floor && g.lead == GreyLead::Out) add(why, "a floor opening cannot lead out");
                continue;
            }
            if (slope && f != GreyFace::U0 && f != GreyFace::U1)
                add(why, std::string("a sloped room takes wall openings on its ends only (U0, U1), not ") + greyFaceText(f));
            const std::string fname = f == GreyFace::Bearing ? "B" + fmt(g.bearing) : std::string(greyFaceText(f));
            const double len = (f == GreyFace::U0 || f == GreyFace::U1) ? d : w;
            const double clear = len - 2.0 * kGreyRoomWall;
            mids[o] = f == GreyFace::Bearing ? g.bearing : g.full ? len * 0.5 : g.a;
            if (f == GreyFace::Bearing) { // a is '-' there, so never 'full'
                if (g.b > w * 0.5 + kGreyRoomEps)
                    add(why, "an opening " + fmt(g.b) + " m wide on " + fname + ", over the room's radius " + fmt(w * 0.5) + " m");
            } else if (g.full) {
                if (g.b > clear + kGreyRoomEps)
                    p.notes.push_back(std::string("an opening ") + fmt(g.b) + " m wide on " + greyFaceText(f) + ", past the face's clear " +
                                      fmt(clear) + " m: full");
            } else if (g.b > clear + kGreyRoomEps) {
                add(why, std::string("an opening ") + fmt(g.b) + " m wide on " + greyFaceText(f) + ", whose clear length is " + fmt(clear) + " m");
            } else if (g.a - g.b * 0.5 < kGreyRoomWall - kGreyRoomEps || g.a + g.b * 0.5 > len - kGreyRoomWall + kGreyRoomEps) {
                add(why, std::string("an opening on ") + greyFaceText(f) + " reaches within " + fmt(kGreyRoomWall) + " m of a corner");
            }
            if (g.d < -kGreyRoomEps) add(why, "a sill under 0");
            if (g.c <= 0.0 || g.d + g.c > h + kGreyRoomEps) add(why, "an opening's head over the room's clear height");
            if (g.kind == GreyOpeningKind::Door && g.b < kGreyRoomDoorNote)
                p.notes.push_back("a door " + fmt(g.b) + " m wide, under " + fmt(kGreyRoomDoorNote) + " m");
            if (g.lead == GreyLead::None) p.notes.push_back("an opening on " + fname + " leads nowhere yet");
        }
        for (std::size_t o = 0; o < r.openings.size(); ++o)
            for (std::size_t q = o + 1; q < r.openings.size(); ++q) {
                const GreyOpening &a = r.openings[o], &b = r.openings[q];
                if (faces[o] != faces[q]) continue;
                bool hit;
                if (faces[o] == GreyFace::Floor || faces[o] == GreyFace::Ceiling) {
                    hit = std::fabs(a.a - b.a) < (a.c + b.c) * 0.5 - kGreyRoomEps && std::fabs(a.b - b.b) < (a.d + b.d) * 0.5 - kGreyRoomEps;
                } else if (faces[o] == GreyFace::Bearing) { // the chord between them through the wall's middle
                    double apart = std::fmod(std::fabs(mids[o] - mids[q]), 360.0);
                    if (apart > 180.0) apart = 360.0 - apart;
                    hit = 2.0 * (w * 0.5 + kGreyRoomWall * 0.5) * std::sin(apart * 0.5 * kDeg) < (a.b + b.b) * 0.5 - kGreyRoomEps;
                } else
                    hit = std::fabs(mids[o] - mids[q]) < (a.b + b.b) * 0.5 - kGreyRoomEps;
                if (hit) add(why, std::string("two openings overlap on ") + greyFaceText(faces[o]));
            }
        // In its host: the clear volume with its walls round it and the slab over it, the edges counting.
        if (p.host != none) {
            const MassingBox& hb = boxes[p.host];
            const int q = quarterTurns(p.rot, hb.rot);
            if (q < 0) {
                add(why, "the room stands at " + fmt(p.rot) + " degrees against its host's " + fmt(hb.rot) + ": not a quarter turn");
            } else {
                const double c = std::cos(hb.rot * kDeg), s = std::sin(hb.rot * kDeg);
                const double dx = p.cx - hb.cx, dy = p.cy - hb.cy;
                const double cu = dx * c + dy * s, cw = -dx * s + dy * c;
                const Aabb grown = toHost({-w * 0.5 - kGreyRoomWall, w * 0.5 + kGreyRoomWall, -d * 0.5 - kGreyRoomWall,
                                           d * 0.5 + kGreyRoomWall, p.floor, p.top + kGreyRoomSlab}, q, cu, cw);
                const Aabb host{-hb.sx * 0.5, hb.sx * 0.5, -hb.sy * 0.5, hb.sy * 0.5, hb.z0, hb.z1};
                if (!within(grown, host)) {
                    std::string side;
                    if (grown.x0 < host.x0 - kGreyRoomEps || grown.x1 > host.x1 + kGreyRoomEps || grown.y0 < host.y0 - kGreyRoomEps ||
                        grown.y1 > host.y1 + kGreyRoomEps)
                        side = "its walls reach past the host's sides";
                    else if (grown.z0 < host.z0 - kGreyRoomEps)
                        side = "its floor " + fmt(p.floor) + " is under the host's foot " + fmt(hb.z0);
                    else
                        side = "its ceiling " + fmt(p.top) + " and " + fmt(kGreyRoomSlab) + " m slab reach past the host's top " + fmt(hb.z1);
                    add(why, "outside its host " + r.host + ": " + side);
                }
            }
        }
        if (!why.empty()) {
            p.fate = GreyRoomFate::Refused, p.why = why;
            continue;
        }
        p.fate = p.host != none ? GreyRoomFate::Carved : GreyRoomFate::Shell;
    }

    // 2. Built rows inside a room's clear volume, unless the room keeps them.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        GreyRoomPlan& p = out.plans[i];
        if (p.fate != GreyRoomFate::Carved && p.fate != GreyRoomFate::Shell) continue;
        const Rect clear{p.cx, p.cy, p.size[0] * 0.5, p.size[1] * 0.5, p.rot};
        std::string found;
        int count = 0;
        for (std::size_t b = 0; b < boxes.size(); ++b) {
            if (b == p.host || b == p.anchor) continue;
            const MassingRole role = massingRole(boxes[b]);
            if (!massingBuilt(role) || role == MassingRole::Wall) continue;
            if (!(boxes[b].z0 < p.top - kGreyRoomEps && p.floor < boxes[b].z1 - kGreyRoomEps)) continue;
            if (!rectsOverlap(clear, rectOf(boxes[b]))) continue;
            bool used = false; // a stair's own run is kept with it
            for (const GreyOpening& g : rows[i].openings) used = used || (!g.uses.empty() && g.uses == boxes[b].id);
            if (used || std::binary_search(rows[i].keeps.begin(), rows[i].keeps.end(), boxes[b].id)) {
                ++p.kept;
                continue;
            }
            if (count < 5) found += (count ? ", " : "") + boxes[b].id;
            ++count;
        }
        if (count) {
            add(p.why, std::to_string(count) + " built row" + (count > 1 ? "s" : "") + " inside its clear volume not kept: " + found +
                           (count > 5 ? ", ..." : ""));
            p.fate = GreyRoomFate::Refused;
        }
        for (const std::string& k : rows[i].keeps)
            if (findBox(boxes, k) == none) {
                add(p.why, "keeps " + k + ", not in the boxes table");
                p.fate = GreyRoomFate::Refused;
            }
    }

    // 3. Rooms against each other: in one host, walls and slab between them; shells, apart unless one leads to the other.
    auto standing = [&](std::size_t i) { return out.plans[i].fate == GreyRoomFate::Carved || out.plans[i].fate == GreyRoomFate::Shell; };
    auto leadsTo = [&](std::size_t a, std::size_t b) {
        for (const GreyOpening& g : rows[a].openings)
            if (g.lead == GreyLead::Room && g.leadRoom == rows[b].room) return true;
        return false;
    };
    std::vector<std::string> pairWhy(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i)
        for (std::size_t j = i + 1; j < rows.size(); ++j) {
            if (!standing(i) || !standing(j)) continue;
            const GreyRoomPlan &a = out.plans[i], &b = out.plans[j];
            const bool sameHost = a.host != none && a.host == b.host;
            const bool bothShells = a.host == none && b.host == none;
            if (!sameHost && !bothShells) continue;
            // a grown by its walls (and the slab, above and below) against b's clear volume; shells: both grown.
            const double gw = kGreyRoomWall, gz = sameHost ? kGreyRoomSlab : kGreyRoomWall;
            const Rect ra{a.cx, a.cy, a.size[0] * 0.5 + gw, a.size[1] * 0.5 + gw, a.rot};
            const Rect rb{b.cx, b.cy, b.size[0] * 0.5 + (bothShells ? gw : 0.0), b.size[1] * 0.5 + (bothShells ? gw : 0.0), b.rot};
            const bool zHit = a.floor - gz < b.top + (bothShells ? gz : 0.0) - kGreyRoomEps &&
                              b.floor - (bothShells ? gz : 0.0) < a.top + gz - kGreyRoomEps;
            // A round room by its circle (its half side the radius, grown the same way).
            const bool aRound = rows[i].shape == GreyShape::Round, bRound = rows[j].shape == GreyShape::Round;
            bool planHit;
            if (aRound && bRound) planHit = std::hypot(rb.cx - ra.cx, rb.cy - ra.cy) < ra.hx + rb.hx - kGreyRoomEps;
            else if (aRound) planHit = discRectOverlap(ra.cx, ra.cy, ra.hx, rb);
            else if (bRound) planHit = discRectOverlap(rb.cx, rb.cy, rb.hx, ra);
            else planHit = rectsOverlap(ra, rb);
            if (!zHit || !planHit) continue;
            if (bothShells && (leadsTo(i, j) || leadsTo(j, i))) {
                out.plans[i].notes.push_back("its shell meets " + rows[j].room + "'s, which an opening joins");
                continue;
            }
            const std::string text = sameHost ? " within its " + fmt(kGreyRoomWall) + " m walls or " + fmt(kGreyRoomSlab) + " m slab of "
                                              : "'s shell overlaps the shell of ";
            add(pairWhy[i], rows[i].room + text + rows[j].room);
            add(pairWhy[j], rows[j].room + text + rows[i].room);
        }
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (!pairWhy[i].empty() && standing(i)) {
            add(out.plans[i].why, pairWhy[i]);
            out.plans[i].fate = GreyRoomFate::Refused;
        } else if (!pairWhy[i].empty()) {
            add(out.plans[i].why, pairWhy[i]);
        }

    // 4. The cuts of each standing room, in its own frame; carved hosts, then shells.
    // holes: each stair's hole in this room's ceiling with the room it rises into, in this room's frame.
    auto cutsOf = [&](std::size_t i, std::vector<Cut>& cuts, std::string& why, std::vector<MassingBox>& runs,
                      std::vector<std::pair<std::size_t, Aabb>>& holes) {
        const GreyRoomRow& r = rows[i];
        GreyRoomPlan& p = out.plans[i];
        const double w = p.size[0], d = p.size[1];
        const bool carved = p.host != none;
        cuts.clear();
        holes.clear();
        p.doorsOut.clear();
        cuts.push_back({{-w * 0.5, w * 0.5, -d * 0.5, d * 0.5, p.floor, p.top}, false});
        // How far out of the room a cut through the host goes along a face: to the host's face (carved, out), to the
        // other room's face (room, same host), or the wall only.
        double hu0 = 0, hu1 = 0, hw0 = 0, hw1 = 0, hz0 = 0, hz1 = 0; // the host's extent in the room's frame
        if (carved) {
            const MassingBox& hb = boxes[p.host];
            const double c = std::cos(p.rot * kDeg), s = std::sin(p.rot * kDeg);
            // The host's corners in the room's frame (a quarter turn apart, so its extent is a box there too).
            double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
            const double hc = std::cos(hb.rot * kDeg), hs = std::sin(hb.rot * kDeg);
            for (int k = 0; k < 4; ++k) {
                const double su = (k & 1) ? 0.5 : -0.5, sw = (k & 2) ? 0.5 : -0.5;
                const double px = hb.cx + su * hb.sx * hc - sw * hb.sy * hs, py = hb.cy + su * hb.sx * hs + sw * hb.sy * hc;
                const double ru = (px - p.cx) * c + (py - p.cy) * s, rw = -(px - p.cx) * s + (py - p.cy) * c;
                lo[0] = std::min(lo[0], ru), hi[0] = std::max(hi[0], ru), lo[1] = std::min(lo[1], rw), hi[1] = std::max(hi[1], rw);
            }
            hu0 = lo[0], hu1 = hi[0], hw0 = lo[1], hw1 = hi[1], hz0 = hb.z0, hz1 = hb.z1;
        }
        for (std::size_t o = 0; o < r.openings.size(); ++o) {
            const GreyOpening& g = r.openings[o];
            GreyFace f = g.face;
            if (f == GreyFace::North || f == GreyFace::East || f == GreyFace::South || f == GreyFace::West) compassFace(g.face, p.rot, f);
            const std::size_t j = g.lead == GreyLead::Room ? findRow(rows, g.leadRoom) : none;
            // To a room marked not built: this room's own wall or slab only, as leading nowhere.
            const GreyLead lead = j != none && !rows[j].build ? GreyLead::None : g.lead;
            const bool toRoomHere = lead == GreyLead::Room && j != none && standing(j) && carved && out.plans[j].host == p.host;
            const GreyRoomPlan* other = toRoomHere ? &out.plans[j] : nullptr;
            if (f == GreyFace::Floor || f == GreyFace::Ceiling) {
                const double u0 = -w * 0.5 + g.a - g.c * 0.5, u1 = u0 + g.c;
                const double w0 = -d * 0.5 + g.b - g.d * 0.5, w1 = w0 + g.d;
                double z0, z1;
                if (f == GreyFace::Ceiling) {
                    z0 = p.top;
                    if (lead == GreyLead::Out) z1 = carved ? hz1 : p.top + kGreyRoomWall;
                    else if (other) z1 = other->floor;
                    else z1 = p.top + (carved ? kGreyRoomSlab : kGreyRoomWall);
                    if (other && other->floor < p.top - kGreyRoomEps) add(why, "a ceiling opening leads to " + g.leadRoom + ", which is not above it");
                } else {
                    z1 = p.floor;
                    if (other) z0 = other->top;
                    else z0 = p.floor - (carved ? kGreyRoomSlab : kGreyRoomWall);
                    if (other && other->top > p.floor + kGreyRoomEps) add(why, "a floor opening leads to " + g.leadRoom + ", which is not under it");
                }
                if (carved && lead == GreyLead::Room && !other) {
                    // A room in another host: the cut runs on through this host, as an opening out does.
                    if (f == GreyFace::Ceiling) z1 = hz1;
                    else z0 = hz0;
                }
                cuts.push_back({{u0, u1, w0, w1, z0, z1}, carved && z1 - z0 > kGreyRoomSlab + kGreyRoomEps});
                // A stair up into a room: that room's floor lining is cut over the hole too, or it lies across the run's top.
                if (g.kind == GreyOpeningKind::Stair && f == GreyFace::Ceiling && lead == GreyLead::Room && j != none)
                    holes.push_back({j, Aabb{u0, u1, w0, w1, z0, z1}});
                if (g.kind == GreyOpeningKind::Stair && f == GreyFace::Ceiling && g.uses.empty()) {
                    // The run: a ramp along +w under the hole, its top at the hole's far edge, at the floor it reaches.
                    const double rise = z1 - p.floor;
                    double len = rise / std::tan(kGreyRoomStairPitch * kDeg);
                    const double room = w1 - (-d * 0.5);
                    if (len > room) {
                        if (rise / room > std::tan(kGreyRoomStairPitchMax * kDeg) + kGreyRoomEps) {
                            add(why, "a stair rising " + fmt(rise) + " m needs " + fmt(rise / std::tan(kGreyRoomStairPitchMax * kDeg)) +
                                         " m of run at " + fmt(kGreyRoomStairPitchMax) + " degrees; the room has " + fmt(room) + " m");
                            continue;
                        }
                        len = room;
                    }
                    Aabb run{u0, u1, w1 - len, w1, p.floor, z1};
                    double x, y;
                    roomToPlan(p, (run.x0 + run.x1) * 0.5, (run.y0 + run.y1) * 0.5, x, y);
                    MassingBox ramp;
                    ramp.id = r.room + "/RUN" + std::to_string(runs.size() + 1);
                    ramp.kind = "ramp";
                    ramp.source = MassingSource::Invented;
                    ramp.cx = x, ramp.cy = y;
                    ramp.sx = len, ramp.sy = g.c; // its u runs up the room's +w
                    ramp.rot = p.rot + 90.0;
                    ramp.z0 = p.floor, ramp.z1 = z1;
                    ramp.sloped = true;
                    ramp.slopeFrom = p.floor, ramp.slopeTo = z1;
                    runs.push_back(std::move(ramp));
                }
                continue;
            }
            if (f == GreyFace::Bearing) continue; // a round room's wall: cut in its own ring below
            // A wall opening: along the face's own axis, from the room's face outward.
            const double len = (f == GreyFace::U0 || f == GreyFace::U1) ? d : w;
            const double mid = g.full ? len * 0.5 : g.a;
            double s0 = mid - g.b * 0.5, s1 = mid + g.b * 0.5; // along the wall from its left end seen from inside
            double c0, c1;                                    // the same span in the room's frame
            if (f == GreyFace::U1) c0 = len * 0.5 - s1, c1 = len * 0.5 - s0;      // facing +u, left is +w
            else if (f == GreyFace::U0) c0 = -len * 0.5 + s0, c1 = -len * 0.5 + s1; // facing -u, left is -w
            else if (f == GreyFace::W1) c0 = -len * 0.5 + s0, c1 = -len * 0.5 + s1; // facing +w, left is -u
            else c0 = len * 0.5 - s1, c1 = len * 0.5 - s0;                          // facing -w, left is +u
            // A sloped room's U1 end stands at the top of its rise.
            const double base = r.shape == GreyShape::Slope && f == GreyFace::U1 ? p.floor + r.rise : p.floor;
            const double z0 = base + g.d, z1 = z0 + g.c;
            double depth = kGreyRoomWall;
            if (carved && lead == GreyLead::Out) {
                depth = f == GreyFace::U1 ? hu1 - w * 0.5 : f == GreyFace::U0 ? -hu0 - w * 0.5 : f == GreyFace::W1 ? hw1 - d * 0.5 : -hw0 - d * 0.5;
            } else if (other) {
                // The other room's clear box in this room's frame; the cut must meet it straight out of this face.
                const double c = std::cos(p.rot * kDeg), s = std::sin(p.rot * kDeg);
                const double ou = (other->cx - p.cx) * c + (other->cy - p.cy) * s, ow = -(other->cx - p.cx) * s + (other->cy - p.cy) * c;
                const int oq = quarterTurns(other->rot, p.rot);
                const double ohu = (oq % 2 ? other->size[1] : other->size[0]) * 0.5, ohw = (oq % 2 ? other->size[0] : other->size[1]) * 0.5;
                const bool alongU = f == GreyFace::U0 || f == GreyFace::U1;
                const double lo = alongU ? ow - ohw : ou - ohu, hi = alongU ? ow + ohw : ou + ohu;
                const double zlo = other->floor, zhi = other->top;
                const double gap = f == GreyFace::U1 ? (ou - ohu) - w * 0.5 : f == GreyFace::U0 ? -(ou + ohu) - w * 0.5
                                 : f == GreyFace::W1 ? (ow - ohw) - d * 0.5 : -(ow + ohw) - d * 0.5;
                if (c0 < lo - kGreyRoomEps || c1 > hi + kGreyRoomEps || z0 < zlo - kGreyRoomEps || z1 > zhi + kGreyRoomEps || gap < -kGreyRoomEps) {
                    add(why, std::string("an opening on ") + greyFaceText(f) + " leads to " + g.leadRoom + ", which is not straight out of it");
                    continue;
                }
                depth = gap;
            }
            Aabb cut;
            if (f == GreyFace::U1) cut = {w * 0.5, w * 0.5 + depth, c0, c1, z0, z1};
            else if (f == GreyFace::U0) cut = {-w * 0.5 - depth, -w * 0.5, c0, c1, z0, z1};
            else if (f == GreyFace::W1) cut = {c0, c1, d * 0.5, d * 0.5 + depth, z0, z1};
            else cut = {c0, c1, -d * 0.5 - depth, -d * 0.5, z0, z1};
            cuts.push_back({cut, carved});
            if (g.kind == GreyOpeningKind::Door && lead == GreyLead::Out) {
                GreyDoorOut door;
                door.face = f;
                const double ou = f == GreyFace::U1 ? w * 0.5 + depth : f == GreyFace::U0 ? -w * 0.5 - depth : (c0 + c1) * 0.5;
                const double ow = f == GreyFace::W1 ? d * 0.5 + depth : f == GreyFace::W0 ? -d * 0.5 - depth : (c0 + c1) * 0.5;
                roomToPlan(p, ou, ow, door.x, door.y);
                double nu = 0.0, nw = 0.0;
                normalOf(f, nu, nw);
                const double rc = std::cos(p.rot * kDeg), rs = std::sin(p.rot * kDeg);
                door.nx = nu * rc - nw * rs;
                door.ny = nu * rs + nw * rc;
                door.width = g.b;
                door.sill = z0;
                door.head = z1;
                door.depth = depth;
                p.doorsOut.push_back(door);
            }
            if (carved) {
                ++p.passages;
                p.longestPassage = std::max(p.longestPassage, depth);
                if (lead == GreyLead::Out && depth > kGreyRoomLongPassage + kGreyRoomEps)
                    p.notes.push_back(std::string("the opening on ") + greyFaceText(f) + " runs " + fmt(depth) + " m out to its host's face");
                if (lead == GreyLead::Out) {
                    double mx, my;
                    const double mu = f == GreyFace::U1 ? w * 0.5 + depth : f == GreyFace::U0 ? -w * 0.5 - depth : (c0 + c1) * 0.5;
                    const double mw = f == GreyFace::W1 ? d * 0.5 + depth : f == GreyFace::W0 ? -d * 0.5 - depth : (c0 + c1) * 0.5;
                    roomToPlan(p, mu, mw, mx, my);
                    p.notes.push_back(std::string("the opening on ") + greyFaceText(f) + " opens at (" + fmt(mx) + ", " + fmt(my) + ") sill " + fmt(z0));
                }
            }
        }
    };

    std::vector<Aabb> solid, scratch;
    std::vector<Cut> cuts;
    std::vector<MassingBox> runs;
    std::vector<std::vector<Cut>> hostCuts;
    std::vector<std::vector<MassingBox>> roomRuns(rows.size());
    std::vector<std::vector<Cut>> roomCuts(rows.size());
    std::vector<std::pair<std::size_t, Aabb>> holes;
    std::vector<std::vector<std::pair<std::size_t, Aabb>>> roomHoles(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!standing(i)) continue;
        std::string why;
        runs.clear();
        cutsOf(i, cuts, why, runs, holes);
        if (!why.empty()) {
            add(out.plans[i].why, why);
            out.plans[i].fate = GreyRoomFate::Refused;
            continue;
        }
        roomCuts[i] = cuts;
        roomRuns[i] = runs;
        roomHoles[i] = holes;
    }
    // A room led to by a refused room's opening stands on its own; one leading to a room refused just now is refused.
    // One leading to a room marked not built stands, noted.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (!standing(i)) continue;
        for (const GreyOpening& g : rows[i].openings) {
            if (g.lead != GreyLead::Room) continue;
            const std::size_t j = findRow(rows, g.leadRoom);
            if (j != none && !rows[j].build) {
                out.plans[i].notes.push_back("an opening leads to " + g.leadRoom + ", which is not built");
            } else if (j != none && !standing(j)) {
                add(out.plans[i].why, "an opening leads to " + g.leadRoom + ", which does not stand");
                out.plans[i].fate = GreyRoomFate::Refused;
            }
        }
    }

    // Carve each host once, with every standing room in it.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const GreyRoomPlan& p = out.plans[i];
        if (p.fate != GreyRoomFate::Carved) continue;
        if (std::find(out.hosts.begin(), out.hosts.end(), p.host) != out.hosts.end()) continue;
        const std::size_t hostIndex = p.host;
        out.hosts.push_back(hostIndex);
        const MassingBox& hb = boxes[hostIndex];
        solid.assign(1, Aabb{-hb.sx * 0.5, hb.sx * 0.5, -hb.sy * 0.5, hb.sy * 0.5, hb.z0, hb.z1});
        for (std::size_t j = i; j < rows.size(); ++j) {
            const GreyRoomPlan& q = out.plans[j];
            if (q.fate != GreyRoomFate::Carved || q.host != hostIndex) continue;
            const double c = std::cos(hb.rot * kDeg), s = std::sin(hb.rot * kDeg);
            const double cu = (q.cx - hb.cx) * c + (q.cy - hb.cy) * s, cw = -(q.cx - hb.cx) * s + (q.cy - hb.cy) * c;
            const int qt = quarterTurns(q.rot, hb.rot);
            for (const Cut& k : roomCuts[j]) carve(solid, toHost(k.box, qt, cu, cw), scratch);
        }
        std::size_t n = 0;
        for (const Aabb& a : solid) {
            GreyPiece piece;
            piece.box = toPlan(a, hb.cx, hb.cy, hb.rot, hb.id + "/P" + std::to_string(++n), "grey_room");
            piece.kind = GreyPieceKind::Solid;
            piece.room = i;
            piece.host = hostIndex;
            out.pieces.push_back(std::move(piece));
        }
        out.plans[i].pieces += n;
    }
    // Shells: the clear volume grown by a wall each way, less the clear volume and the openings through the wall.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        GreyRoomPlan& p = out.plans[i];
        if (p.fate != GreyRoomFate::Shell) continue;
        const double w = p.size[0], d = p.size[1];
        std::size_t n = 0;
        if (rows[i].shape == GreyShape::Round) {
            // A round shell: its floor and ceiling as strips inside the ring (cut by the floor and ceiling openings), then
            // the ring of turned wall pieces, each cut between sill and head where a bearing's opening crosses it.
            const double rr = w * 0.5, t = kGreyRoomWall;
            solid.clear();
            roundStrips(rr, t, p.floor - t, p.floor, solid);
            roundStrips(rr, t, p.top, p.top + t, solid);
            for (std::size_t k = 1; k < roomCuts[i].size(); ++k) carve(solid, roomCuts[i][k].box, scratch);
            for (const Aabb& a : solid) {
                GreyPiece piece;
                piece.box = toPlan(a, p.cx, p.cy, p.rot, rows[i].room + "/P" + std::to_string(++n), "grey_room");
                piece.room = i;
                out.pieces.push_back(std::move(piece));
            }
            const int count = roundPieces(rr);
            const double step = 360.0 / count, mid = rr + t * 0.5;
            const double half = (rr + t) * std::tan(step * 0.5 * kDeg); // the outer edge's half length
            for (int k = 0; k < count; ++k) {
                // The piece's own frame: x along the wall (clockwise), y outward from the centre, at plan angle `at`.
                const double at = k * step;
                solid.assign(1, Aabb{-half, half, rr, rr + t, p.floor - t, p.top + t});
                for (const GreyOpening& g : rows[i].openings) {
                    if (g.face != GreyFace::Bearing) continue;
                    double off = std::fmod(90.0 - g.bearing - at, 360.0); // the opening's plan angle off the piece's
                    if (off > 180.0) off -= 360.0;
                    if (off <= -180.0) off += 360.0;
                    if (std::fabs(off) >= 90.0 - kGreyRoomEps) continue;
                    // Its centre line crosses the wall's middle at x = -mid tan(off), b wide square to it.
                    const double c = std::cos(off * kDeg), x = -mid * std::tan(off * kDeg), reach = g.b * 0.5 / c;
                    if (x + reach <= -half + kGreyRoomEps || x - reach >= half - kGreyRoomEps) continue;
                    carve(solid, {x - reach, x + reach, rr - t, rr + 2.0 * t, p.floor + g.d, p.floor + g.d + g.c}, scratch);
                }
                for (const Aabb& a : solid) {
                    GreyPiece piece;
                    piece.box = toPlan(a, p.cx, p.cy, at - 90.0, rows[i].room + "/P" + std::to_string(++n), "grey_room");
                    piece.room = i;
                    out.pieces.push_back(std::move(piece));
                }
            }
            p.pieces = n;
            continue;
        }
        if (rows[i].shape == GreyShape::Slope) {
            // A sloped shell: its two end walls (flat, at each end's own floor, cut by the openings), then the sloped
            // floor, ceiling and side walls, each parallel to the rise (slopeThick under its top).
            const double h = p.size[2], rise = rows[i].rise, t = kGreyRoomWall;
            solid.clear();
            solid.push_back({-w * 0.5 - t, -w * 0.5, -d * 0.5 - t, d * 0.5 + t, p.floor - t, p.floor + h + t});
            solid.push_back({w * 0.5, w * 0.5 + t, -d * 0.5 - t, d * 0.5 + t, p.floor + rise - t, p.floor + rise + h + t});
            for (std::size_t k = 1; k < roomCuts[i].size(); ++k) carve(solid, roomCuts[i][k].box, scratch);
            for (const Aabb& a : solid) {
                GreyPiece piece;
                piece.box = toPlan(a, p.cx, p.cy, p.rot, rows[i].room + "/P" + std::to_string(++n), "grey_room");
                piece.room = i;
                out.pieces.push_back(std::move(piece));
            }
            // u span, w span, top at the low end over the floor, thickness.
            const double slabs[4][4] = {{-d * 0.5, d * 0.5, 0.0, t},
                                        {-d * 0.5, d * 0.5, h + t, t},
                                        {-d * 0.5 - t, -d * 0.5, h + t, h + 2.0 * t},
                                        {d * 0.5, d * 0.5 + t, h + t, h + 2.0 * t}};
            for (const auto& sl : slabs) {
                const double from = p.floor + sl[2], to = from + rise;
                GreyPiece piece;
                piece.box = toPlan({-w * 0.5, w * 0.5, sl[0], sl[1], from - sl[3], to}, p.cx, p.cy, p.rot,
                                   rows[i].room + "/P" + std::to_string(++n), "grey_room");
                piece.box.sloped = true;
                piece.box.slopeFrom = from, piece.box.slopeTo = to, piece.box.slopeThick = sl[3];
                piece.room = i;
                out.pieces.push_back(std::move(piece));
            }
            p.pieces = n;
            continue;
        }
        solid.assign(1, Aabb{-w * 0.5 - kGreyRoomWall, w * 0.5 + kGreyRoomWall, -d * 0.5 - kGreyRoomWall, d * 0.5 + kGreyRoomWall,
                             p.floor - kGreyRoomWall, p.top + kGreyRoomWall});
        for (const Cut& k : roomCuts[i]) carve(solid, k.box, scratch);
        for (const Aabb& a : solid) {
            GreyPiece piece;
            piece.box = toPlan(a, p.cx, p.cy, p.rot, rows[i].room + "/P" + std::to_string(++n), "grey_room");
            piece.room = i;
            out.pieces.push_back(std::move(piece));
        }
        p.pieces = n;
    }
    // A box room's floor lining less the holes of the stairs that rise into it from standing rooms below, in
    // its own frame, into parts; false, parts untouched, when no stair rises into it (its lining stays one piece, as before).
    auto liningHoles = [&](std::size_t i, std::vector<Aabb>& parts) {
        const GreyRoomPlan& p = out.plans[i];
        const double rise = rows[i].shape == GreyShape::Slope ? rows[i].rise : 0.0;
        const Aabb whole{-p.size[0] * 0.5, p.size[0] * 0.5, -p.size[1] * 0.5, p.size[1] * 0.5, p.floor, p.floor + rise + kGreyRoomLining};
        bool any = false;
        const double c = std::cos(p.rot * kDeg), s = std::sin(p.rot * kDeg);
        for (std::size_t j = 0; j < rows.size(); ++j) {
            if (!standing(j)) continue;
            for (const auto& [up, hole] : roomHoles[j]) {
                if (up != i) continue;
                // The hole's corners from the room below's frame to the plan, then into this room's frame.
                double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
                for (int k = 0; k < 4; ++k) {
                    double x, y;
                    roomToPlan(out.plans[j], (k & 1) ? hole.x1 : hole.x0, (k & 2) ? hole.y1 : hole.y0, x, y);
                    const double ru = (x - p.cx) * c + (y - p.cy) * s, rw = -(x - p.cx) * s + (y - p.cy) * c;
                    lo[0] = std::min(lo[0], ru), hi[0] = std::max(hi[0], ru), lo[1] = std::min(lo[1], rw), hi[1] = std::max(hi[1], rw);
                }
                const Aabb cut{lo[0], hi[0], lo[1], hi[1], whole.z0, whole.z1};
                if (!overlaps(cut, whole)) continue;
                if (!any) parts.assign(1, whole);
                any = true;
                carve(parts, cut, scratch);
            }
        }
        return any;
    };
    // Every standing room: its floor lining, its runs and its light.
    for (std::size_t i = 0; i < rows.size(); ++i) {
        GreyRoomPlan& p = out.plans[i];
        if (!standing(i)) continue;
        const double rise = rows[i].shape == GreyShape::Slope ? rows[i].rise : 0.0;
        if (rows[i].shape == GreyShape::Round) { // strips inside the ring: /FLOOR, then /FLOOR2 on
            solid.clear();
            roundStrips(p.size[0] * 0.5, kGreyRoomWall, p.floor, p.floor + kGreyRoomLining, solid);
            for (std::size_t k = 0; k < solid.size(); ++k) {
                GreyPiece strip;
                strip.box = toPlan(solid[k], p.cx, p.cy, p.rot, rows[i].room + "/FLOOR" + (k ? std::to_string(k + 1) : std::string()),
                                   "grey_room_floor");
                strip.kind = GreyPieceKind::Lining;
                strip.room = i;
                strip.host = p.host;
                out.pieces.push_back(std::move(strip));
            }
        } else if (liningHoles(i, solid)) { // cut over the stairs rising into it: /FLOOR, then /FLOOR2 on
            const double width = p.size[0];
            for (std::size_t k = 0; k < solid.size(); ++k) {
                const Aabb& a = solid[k];
                GreyPiece part;
                part.box = toPlan(a, p.cx, p.cy, p.rot, rows[i].room + "/FLOOR" + (k ? std::to_string(k + 1) : std::string()),
                                  "grey_room_floor");
                if (rise > 0.0) { // each part keeps the slope under it
                    const double t0 = (a.x0 + width * 0.5) / width, t1 = (a.x1 + width * 0.5) / width;
                    part.box.z0 = p.floor + rise * t0, part.box.z1 = p.floor + rise * t1 + kGreyRoomLining;
                    part.box.sloped = true;
                    part.box.slopeFrom = p.floor + rise * t0 + kGreyRoomLining, part.box.slopeTo = p.floor + rise * t1 + kGreyRoomLining;
                    part.box.slopeThick = kGreyRoomLining;
                }
                part.kind = GreyPieceKind::Lining;
                part.room = i;
                part.host = p.host;
                out.pieces.push_back(std::move(part));
            }
        } else {
            GreyPiece lining;
            lining.box = toPlan({-p.size[0] * 0.5, p.size[0] * 0.5, -p.size[1] * 0.5, p.size[1] * 0.5, p.floor, p.floor + rise + kGreyRoomLining},
                                p.cx, p.cy, p.rot, rows[i].room + "/FLOOR", "grey_room_floor");
            if (rise > 0.0) {
                lining.box.sloped = true;
                lining.box.slopeFrom = p.floor + kGreyRoomLining, lining.box.slopeTo = p.floor + rise + kGreyRoomLining;
                lining.box.slopeThick = kGreyRoomLining;
            }
            lining.kind = GreyPieceKind::Lining;
            lining.room = i;
            lining.host = p.host;
            out.pieces.push_back(std::move(lining));
        }
        for (MassingBox& ramp : roomRuns[i]) {
            GreyPiece run;
            run.box = std::move(ramp);
            run.kind = GreyPieceKind::Run;
            run.room = i;
            run.host = p.host;
            out.pieces.push_back(std::move(run));
            ++p.runs;
        }
        out.lights.push_back({i, p.cx, p.cy, p.top - rise * 0.5 - kGreyRoomLightDrop}); // a slope's ceiling at its middle
    }
    for (const GreyRoomPlan& p : out.plans) {
        out.carved += p.fate == GreyRoomFate::Carved ? 1 : 0;
        out.shells += p.fate == GreyRoomFate::Shell ? 1 : 0;
        out.refused += p.fate == GreyRoomFate::Refused ? 1 : 0;
        out.skipped += p.fate == GreyRoomFate::Skipped ? 1 : 0;
    }
}

// The rooms into the grey build's boxes: each carved host leaves the build (its source becomes Proxy, a reference that
// is never built: massingRole), and every piece is appended as a row of its own, in piece order, as it stands: a solid
// (a host's remains, a shell's wall, floor, ceiling or ring piece) as kit "grey_room", a floor lining as
// "grey_room_floor", a run as a sloped "ramp". A round room's pieces are turned boxes like any other. An id keeps
// letters, digits, '-' and '_'; anything else becomes '_' (an engine object name takes no '/'). False, with nothing
// changed, when a host is not a row of `boxes` or an id so spelt is already a row's or another piece's.
inline bool greyRoomsIntoBoxes(const GreyRooms& rooms, std::vector<MassingBox>& boxes, std::string* error = nullptr) {
    const auto fail = [error](std::string why) {
        if (error) *error = std::move(why);
        return false;
    };
    for (const std::size_t h : rooms.hosts)
        if (h >= boxes.size()) return fail("a carved host is not a row of the boxes table");
    std::vector<std::string> rowIds, pieceIds; // the table's own ids are not checked here: only what the rooms add
    rowIds.reserve(boxes.size());
    for (const MassingBox& b : boxes) rowIds.push_back(b.id);
    std::sort(rowIds.begin(), rowIds.end());
    std::vector<MassingBox> added;
    added.reserve(rooms.pieces.size());
    pieceIds.reserve(rooms.pieces.size());
    for (const GreyPiece& piece : rooms.pieces) {
        added.push_back(piece.box);
        for (char& c : added.back().id) {
            const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
            c = keep ? c : '_';
        }
        if (std::binary_search(rowIds.begin(), rowIds.end(), added.back().id))
            return fail("the piece id " + added.back().id + " is already a row's");
        pieceIds.push_back(added.back().id);
    }
    std::sort(pieceIds.begin(), pieceIds.end());
    const auto twice = std::adjacent_find(pieceIds.begin(), pieceIds.end());
    if (twice != pieceIds.end()) return fail("the piece id " + *twice + " is used twice");
    for (const std::size_t h : rooms.hosts) boxes[h].source = MassingSource::Proxy;
    boxes.insert(boxes.end(), std::make_move_iterator(added.begin()), std::make_move_iterator(added.end()));
    return true;
}

// The log line for one room: its id, fate, host, size by source, floor, openings and pieces; or why it is refused or
// skipped. Names nothing but the room's id and the boxes table's ids.
inline std::string greyRoomLine(const GreyRoomRow& row, const GreyRoomPlan& p, const std::vector<MassingBox>& boxes) {
    using greyroom_detail::fmt;
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    std::string s = row.room + " " + greyRoomFateText(p.fate);
    if (p.fate == GreyRoomFate::Skipped) return s + ": " + p.why;
    if (p.host != none) s += " in " + boxes[p.host].id;
    if (p.anchor != none) s += " at " + boxes[p.anchor].id;
    const char* dims[3] = {"w", "d", "h"};
    for (int k = 0; k < 3; ++k)
        s += std::string(k ? ", " : "; ") + dims[k] + " " + (p.source[k] == GreySizeSource::None ? std::string("-") : fmt(p.size[k])) + " " +
             greySizeSourceText(p.source[k]);
    if (p.fate == GreyRoomFate::Refused) return s + ": " + p.why;
    s += "; floor " + fmt(p.floor) + ", turn " + fmt(p.rot) + "; " + std::to_string(row.openings.size()) + " openings, " +
         std::to_string(p.passages) + " passages, " + std::to_string(p.runs) + " runs, " + std::to_string(p.kept) + " kept";
    if (p.fate == GreyRoomFate::Shell) s += ", " + std::to_string(p.pieces) + " shell pieces";
    if (p.proposed) s += "; marked: a proposed size";
    for (const std::string& n : p.notes) s += "; " + n;
    return s;
}

} // namespace ftcore
