#pragma once

// Where a party follower stands when its slot runs into something solid. A follower is placed, not steered
// (PartyTrail.h), and has no collision: its slot, a metre to the side of the lead's path, can run through a wall or a
// rock. The look down from above it then begins inside the solid and finds no floor there. Keeping its old height there
// left it hanging in the air, frame on frame, while the slot stayed in the solid (and at a start, where its old height
// is the lead's capsule centre, a half-height up).
//
// Instead, in order:
//   1. the first look (the host's, from above its feet and the lead's) not begun in a solid: that floor;
//   2. begun in a solid: a look from a step above its feet (before its first placement, the lead's): a floor there;
//   3. none: the nearest clear floor on the way from its slot to the lead's trail point (where the lead walked at its
//      place on the trail, so a point the lead's capsule went through), and a body's width further toward it;
//   4. nowhere clear on that way: once placed, it holds where it stood; before its first placement the way goes on from
//      the trail point to the lead's own spot, and with no floor on it either it starts at the lead's spot, at the
//      lead's feet. A stand the footing put within reach of the lead is hidden (footingHidden) until it stands on a
//      floor clear of the lead.
// It never rises to where a look begun in a solid began.
//
//   const FootingStand s = standOnFooting(first, spot, trail, was, wasZ, leadFeetZ, placed, noTraversal,
//                                         [&](Vec2 p) { return lookDown(p, stepUpFrom(placed, wasZ, leadFeetZ, t)); }, t);
//
// Positions are metres on the ground plane; heights are in one unit of the host's (stepHeight in it). Header-only, no
// allocation: lookAt is called at most 1 + maxSteps + halvings + 1 times once placed, and maxSteps more at a start.

#include "ftcore/Explore.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ftcore {

// One look down, as the host traced it: whether it met anything, whether it began inside a solid, and where it met.
struct FootLook {
    bool hit = false;
    bool inSolid = false;
    double z = 0.0;
};

enum class FootingWay : std::uint8_t {
    First,            // the first look found a floor (or met nothing: the lead's feet)
    StepUp,           // the first began in a solid; the look from a step above its feet found a floor at the slot
    ClearTowardTrail, // the nearest clear floor toward the lead's trail point (or, at a start, the lead's spot)
    Held,             // placed, nowhere clear: where it stood
    StartAtLead,      // its first placement, nowhere clear: the lead's spot at the lead's feet
    Legacy,           // the host's no-traversal switch: the first look's height, as before
};

struct PartyFootingTuning {
    float step = 0.25f;      // metres: the way toward the trail point is looked along this far a step...
    int maxSteps = 16;       // ...at most this many (a longer way takes longer steps)
    int halvings = 4;        // then the step that found a floor is halved this many times toward the solid
    float inset = 0.34f;     // metres past the edge toward the trail point (a capsule radius), never past the point
    double stepHeight = 45.0; // host height unit: the second look starts this far above its feet
    float unhideAt = 0.68f;  // metres from the lead (two capsule radii) a hidden follower must be to show again
};

struct FootingStand {
    Vec2 at;
    double z = 0.0;
    FootingWay way = FootingWay::First;
    int looks = 0; // calls to lookAt
};

// The height the second and later looks start from: a step above its feet, or above the lead's before its first
// placement (its actor height then is the lead's capsule centre, not a feet height).
inline double stepUpFrom(bool placed, double wasZ, double leadFeetZ, const PartyFootingTuning& t) {
    return (placed ? wasZ : leadFeetZ) + t.stepHeight;
}

// A look counts as a floor only if it met something and did not begin inside a solid.
inline bool footingFloor(const FootLook& look) { return look.hit && !look.inSolid && std::isfinite(look.z); }

namespace detail {

inline bool finite2(Vec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); }

// The way from `from` (in a solid) toward `to`: the first clear floor on it, the edge to the solid found by halving,
// then `inset` further toward `to` (capped at `to`) if that point has a floor too. False if no point on it has one.
template <class LookAt>
bool clearOnWay(Vec2 from, Vec2 to, LookAt& lookAt, const PartyFootingTuning& t, FootingStand& out) {
    if (!finite2(from) || !finite2(to)) return false;
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float length = std::hypot(dx, dy);
    if (!(length > 0.f)) return false;
    const float step = t.step > 0.f ? t.step : length;
    const int steps = std::clamp(static_cast<int>(std::ceil(length / step)), 1, std::max(t.maxSteps, 1));
    auto along = [&](float f) { return Vec2{from.x + dx * f, from.y + dy * f}; };
    float solid = 0.f; // the furthest share of the way known to be in a solid (or to have no floor)...
    float clear = -1.f; // ...and the nearest found with a floor
    double clearZ = 0.0;
    for (int k = 1; k <= steps; ++k) {
        const float f = k == steps ? 1.f : static_cast<float>(k) / static_cast<float>(steps);
        ++out.looks;
        const FootLook look = lookAt(along(f));
        if (footingFloor(look)) {
            clear = f;
            clearZ = look.z;
            break;
        }
        solid = f;
    }
    if (clear < 0.f) return false;
    for (int h = 0; h < t.halvings; ++h) {
        const float mid = 0.5f * (solid + clear);
        ++out.looks;
        const FootLook look = lookAt(along(mid));
        if (footingFloor(look)) {
            clear = mid;
            clearZ = look.z;
        } else {
            solid = mid;
        }
    }
    out.at = along(clear);
    out.z = clearZ;
    out.way = FootingWay::ClearTowardTrail;
    const float in = std::min(clear + std::max(t.inset, 0.f) / length, 1.f);
    if (in > clear) {
        ++out.looks;
        const FootLook look = lookAt(along(in));
        if (footingFloor(look)) {
            out.at = along(in);
            out.z = look.z;
        }
    }
    return true;
}

} // namespace detail

// Where the follower stands this frame. `first` is the host's first look at `spot`; `trail` the lead's trail point (or
// `was` when the host has none); `was` its own ground position before this frame (before its first placement, the
// lead's spot), `wasZ` its height then. `lookAt(Vec2)` looks down from stepUpFrom(...) at a point.
template <class LookAt>
FootingStand standOnFooting(const FootLook& first, Vec2 spot, Vec2 trail, Vec2 was, double wasZ, double leadFeetZ,
                            bool placed, bool noTraversal, LookAt&& lookAt, const PartyFootingTuning& t = {}) {
    FootingStand out;
    out.at = spot;
    out.z = first.hit && std::isfinite(first.z) ? first.z : leadFeetZ;
    if (noTraversal) {
        out.way = first.hit && first.inSolid ? FootingWay::Legacy : FootingWay::First;
        return out;
    }
    if (!first.hit || !first.inSolid) {
        out.z = footingFloor(first) ? first.z : leadFeetZ;
        return out;
    }
    // Begun in a solid: a step above its feet at the slot.
    if (detail::finite2(spot)) {
        ++out.looks;
        const FootLook look = lookAt(spot);
        if (footingFloor(look)) {
            out.z = look.z;
            out.way = FootingWay::StepUp;
            return out;
        }
    }
    // Clear toward the lead's trail.
    if (detail::clearOnWay(spot, trail, lookAt, t, out)) return out;
    if (placed) {
        out.at = was;
        out.z = wasZ;
        out.way = FootingWay::Held;
        return out;
    }
    // Its first placement: on from the trail point to the lead's spot, the one point known clear at a start.
    const Vec2 from = detail::finite2(trail) ? trail : spot;
    if (detail::clearOnWay(from, was, lookAt, t, out)) return out;
    out.at = was;
    out.z = leadFeetZ;
    out.way = FootingWay::StartAtLead;
    return out;
}

// Whether the follower is hidden after this frame's stand. A stand the footing chose (clear toward the trail, or the
// lead's spot at a start) within unhideAt of the lead would show it standing in the lead, so it hides; once hidden it
// shows again only on a floor (First, StepUp or ClearTowardTrail) at least unhideAt from the lead. `distToLead` in
// metres, from the stand to the lead; not finite counts as near.
inline bool footingHidden(bool wasHidden, FootingWay way, double distToLead, const PartyFootingTuning& t = {}) {
    const bool clearOfLead = distToLead >= static_cast<double>(t.unhideAt);
    if (way == FootingWay::StartAtLead) return true;
    if (way == FootingWay::ClearTowardTrail && !clearOfLead) return true;
    if (!wasHidden) return false;
    if (way == FootingWay::Held || way == FootingWay::Legacy) return true;
    return !clearOfLead;
}

} // namespace ftcore
