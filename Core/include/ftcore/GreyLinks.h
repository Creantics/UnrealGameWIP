#pragma once
// GreyLinks: the off-mesh links that join a grey room's narrow doors and the grey gates to the navmesh. The navmesh's
// agent (Interior.h: radius 0.34 m, cell 0.38 m) does not fit a door narrower than kInteriorGapMin (1.44 m), so such a
// door is joined by one link, both ways, on its centre line: from kGreyLinkReach inside the room's face to kGreyLinkReach
// out past the wall it cuts (the host's face for a carved room, the shell's wall for a shell), as greyRoomsBuild cuts the
// passage. A gate (a closed box row walkable from one side only) gets one link from its dry side to its far side, one
// way; the row stays closed. Pure, header-only: plan points from the tables (greyRoomsBuild's plans and the rows), the
// heights from the caller. The commandlet places them before the navmesh bakes.
//
// Heights: each end's z is the caller's (GreyLinkHeight), since where an end stands (a floor's top, the ground, a
// route's top) is the build's question, not this rule's. With no height given, each end stands at its sill: a door's
// opening foot (its floor, or a sloped room's top for its U1 face, plus the opening's d), a gate's z0.

#include "ftcore/GreyRoom.h"
#include "ftcore/Interior.h"
#include "ftcore/MassingPlan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ftcore {

inline constexpr double kGreyLinkReach = 0.5; // m: each end this far from the face it passes (in, or out)

enum class GreyLinkKind : std::uint8_t { Door, Gate };

// One link end handed to the caller for its height.
struct GreyLinkEnd {
    GreyLinkKind kind = GreyLinkKind::Door;
    std::size_t index = 0;   // a door: the room's row; a gate: its entry in the gates list
    std::size_t opening = 0; // a door: the opening's index in its row; a gate: 0
    bool start = true;       // a door: the inside end; a gate: the dry side's end
    double x = 0.0, y = 0.0; // plan, m
    double sill = 0.0;       // the opening's foot (a door) or the row's z0 (a gate), m
};

struct GreyLinkHeight {
    double (*at)(const void* ctx, const GreyLinkEnd& end) = nullptr;
    const void* ctx = nullptr;
};

struct GreyLink {
    GreyLinkKind kind = GreyLinkKind::Door;
    std::size_t index = 0, opening = 0; // as GreyLinkEnd
    bool twoWay = true;                 // a door both ways; a gate from `from` to `to` only
    double from[3] = {0.0, 0.0, 0.0};   // plan x, y and z, m: a door's inside end, a gate's dry end
    double to[3] = {0.0, 0.0, 0.0};
    double width = 0.0; // the opening's width (a door) or the row's width across the link (a gate), m
};

// A gate: a box row and the side (its own frame: U0/U1 across its sx, W0/W1 across its sy) a walker comes from.
struct GreyGate {
    std::size_t box = 0;
    GreyFace dry = GreyFace::W0;
};

struct GreyLinks {
    std::vector<GreyLink> links;
    int doors = 0;        // lead-out wall doors of standing rooms looked at
    int wide = 0;         // of them, at least kInteriorGapMin wide: no link
    int gatesSkipped = 0; // a gate whose box is not in the table or whose dry side is not a wall face
};

namespace greylinks_detail {

inline double endHeight(const GreyLinkHeight* h, const GreyLinkEnd& e) { return h && h->at ? h->at(h->ctx, e) : e.sill; }

} // namespace greylinks_detail

// The links for every narrow lead-out wall door of a standing room (rows and rooms from greyRoomsBuild on the same
// boxes) and for every gate, appended to out.links in that order: doors by row and opening, then gates in list order.
// A door leading to another room, leading nowhere, on a floor, ceiling or round wall, or of a room refused or skipped
// gets none.
inline void greyLinks(const std::vector<GreyRoomRow>& rows, const GreyRooms& rooms, const std::vector<MassingBox>& boxes,
                      const std::vector<GreyGate>& gates, const GreyLinkHeight* height, GreyLinks& out) {
    using namespace greyroom_detail;
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    for (std::size_t i = 0; i < rows.size() && i < rooms.plans.size(); ++i) {
        const GreyRoomRow& r = rows[i];
        const GreyRoomPlan& p = rooms.plans[i];
        if (p.fate != GreyRoomFate::Carved && p.fate != GreyRoomFate::Shell) continue;
        const double w = p.size[0], d = p.size[1];
        const bool carved = p.host != none && p.host < boxes.size();
        // The host's extent in the room's frame, as greyRoomsBuild reads it for a cut out.
        double hu0 = 0.0, hu1 = 0.0, hw0 = 0.0, hw1 = 0.0;
        if (carved) {
            const MassingBox& hb = boxes[p.host];
            const double c = std::cos(p.rot * kDeg), s = std::sin(p.rot * kDeg);
            double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
            const double hc = std::cos(hb.rot * kDeg), hs = std::sin(hb.rot * kDeg);
            for (int k = 0; k < 4; ++k) {
                const double su = (k & 1) ? 0.5 : -0.5, sw = (k & 2) ? 0.5 : -0.5;
                const double px = hb.cx + su * hb.sx * hc - sw * hb.sy * hs, py = hb.cy + su * hb.sx * hs + sw * hb.sy * hc;
                const double ru = (px - p.cx) * c + (py - p.cy) * s, rw = -(px - p.cx) * s + (py - p.cy) * c;
                lo[0] = std::min(lo[0], ru), hi[0] = std::max(hi[0], ru), lo[1] = std::min(lo[1], rw), hi[1] = std::max(hi[1], rw);
            }
            hu0 = lo[0], hu1 = hi[0], hw0 = lo[1], hw1 = hi[1];
        }
        for (std::size_t o = 0; o < r.openings.size(); ++o) {
            const GreyOpening& g = r.openings[o];
            if (g.kind != GreyOpeningKind::Door || g.lead != GreyLead::Out) continue;
            GreyFace f = g.face;
            if ((f == GreyFace::North || f == GreyFace::East || f == GreyFace::South || f == GreyFace::West) && !compassFace(g.face, p.rot, f))
                continue;
            if (f != GreyFace::U0 && f != GreyFace::U1 && f != GreyFace::W0 && f != GreyFace::W1) continue;
            ++out.doors;
            if (g.b >= kInteriorGapMin) {
                ++out.wide;
                continue;
            }
            // The opening's span along its wall and its foot, as greyRoomsBuild's wall opening.
            const double len = (f == GreyFace::U0 || f == GreyFace::U1) ? d : w;
            const double mid = g.full ? len * 0.5 : g.a;
            const double s0 = mid - g.b * 0.5, s1 = mid + g.b * 0.5;
            double c0, c1;
            if (f == GreyFace::U1) c0 = len * 0.5 - s1, c1 = len * 0.5 - s0;
            else if (f == GreyFace::U0) c0 = -len * 0.5 + s0, c1 = -len * 0.5 + s1;
            else if (f == GreyFace::W1) c0 = -len * 0.5 + s0, c1 = -len * 0.5 + s1;
            else c0 = len * 0.5 - s1, c1 = len * 0.5 - s0;
            const double across = (c0 + c1) * 0.5;
            const double base = r.shape == GreyShape::Slope && f == GreyFace::U1 ? p.floor + r.rise : p.floor;
            const double sill = base + g.d;
            double depth = kGreyRoomWall;
            if (carved) depth = f == GreyFace::U1 ? hu1 - w * 0.5 : f == GreyFace::U0 ? -hu0 - w * 0.5 : f == GreyFace::W1 ? hw1 - d * 0.5 : -hw0 - d * 0.5;
            // Out along the face's normal: the room's face at `face`, the wall's outer face at face + depth.
            const double face = (f == GreyFace::U0 || f == GreyFace::U1) ? w * 0.5 : d * 0.5;
            const double sign = (f == GreyFace::U1 || f == GreyFace::W1) ? 1.0 : -1.0;
            const double inN = sign * (face - kGreyLinkReach), outN = sign * (face + depth + kGreyLinkReach);
            const bool alongU = f == GreyFace::U0 || f == GreyFace::U1;
            GreyLinkEnd in, ex;
            in.kind = ex.kind = GreyLinkKind::Door;
            in.index = ex.index = i;
            in.opening = ex.opening = o;
            in.sill = ex.sill = sill;
            in.start = true, ex.start = false;
            roomToPlan(p, alongU ? inN : across, alongU ? across : inN, in.x, in.y);
            roomToPlan(p, alongU ? outN : across, alongU ? across : outN, ex.x, ex.y);
            GreyLink link;
            link.kind = GreyLinkKind::Door;
            link.index = i, link.opening = o;
            link.twoWay = true;
            link.width = g.b;
            link.from[0] = in.x, link.from[1] = in.y, link.from[2] = greylinks_detail::endHeight(height, in);
            link.to[0] = ex.x, link.to[1] = ex.y, link.to[2] = greylinks_detail::endHeight(height, ex);
            out.links.push_back(link);
        }
    }
    for (std::size_t k = 0; k < gates.size(); ++k) {
        const GreyGate& gate = gates[k];
        if (gate.box >= boxes.size() ||
            (gate.dry != GreyFace::U0 && gate.dry != GreyFace::U1 && gate.dry != GreyFace::W0 && gate.dry != GreyFace::W1)) {
            ++out.gatesSkipped;
            continue;
        }
        const MassingBox& b = boxes[gate.box];
        const bool alongU = gate.dry == GreyFace::U0 || gate.dry == GreyFace::U1;
        const double half = (alongU ? b.sx : b.sy) * 0.5 + kGreyLinkReach;
        const double sign = (gate.dry == GreyFace::U1 || gate.dry == GreyFace::W1) ? 1.0 : -1.0; // the dry side's direction
        const double c = std::cos(b.rot * kDeg), s = std::sin(b.rot * kDeg);
        const auto plan = [&](double n, double& x, double& y) {
            const double u = alongU ? n : 0.0, v = alongU ? 0.0 : n;
            x = b.cx + u * c - v * s;
            y = b.cy + u * s + v * c;
        };
        GreyLinkEnd dry, far;
        dry.kind = far.kind = GreyLinkKind::Gate;
        dry.index = far.index = k;
        dry.sill = far.sill = b.z0;
        dry.start = true, far.start = false;
        plan(sign * half, dry.x, dry.y);
        plan(-sign * half, far.x, far.y);
        GreyLink link;
        link.kind = GreyLinkKind::Gate;
        link.index = k;
        link.twoWay = false;
        link.width = alongU ? b.sy : b.sx;
        link.from[0] = dry.x, link.from[1] = dry.y, link.from[2] = greylinks_detail::endHeight(height, dry);
        link.to[0] = far.x, link.to[1] = far.y, link.to[2] = greylinks_detail::endHeight(height, far);
        out.links.push_back(link);
    }
}

} // namespace ftcore
