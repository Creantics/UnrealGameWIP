#pragma once
// RingFit: the largest fight ring a room's floor holds near a point, by the arena fit's own shrink rule
// (ArenaZone.cpp: the size asked, then 0.88, 0.77 and 0.68 of it; never under the body radius + 5 m), as a whole circle:
// a ring may never overlap a wall. The arena fit sees no room walls (a place fight has no world layout), so this runs
// offline on a room's pieces and its ring is pinned on the place row.
//
// A room is its floor pieces (their union is the floor; abutting pieces join with no gap) and its solids (walls, pillars,
// stair runs, linings: anything a fight's ring may not cover). A ring of R fits at a centre when the circle of
// R + kRingFitMargin lies on the floor and keeps clear of every solid. The disc is sampled at a fixed spacing of at most
// kRingFitSpacing, along each circle and between circles, so a gap in the floor wider than that is found whatever the
// ring's size. The centres
// tried are the arena fit's: the point itself, then 0.12 R and 0.25 R out in eight directions.
// No allocation.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ftcore {

inline constexpr double kRingFitMargin = 0.6;    // m, a ring keeps this far from a wall (the arena fit's building margin)
inline constexpr double kRingFitMinPinned = 6.0; // m, the least ring a pinned row plays (a smaller one is played at 6)
inline constexpr double kRingFitBodyPad = 5.0;   // m over the body radius, the least ring the arena fit allows
inline constexpr int kRingFitSteps = 4;
inline constexpr double kRingFitShrink[kRingFitSteps] = {1.0, 0.88, 0.77, 0.68};
inline constexpr double kRingFitSpacing = 0.25;  // m, the most between two sampled points, round a circle or across circles

// A rectangle in the plan (m): its centre, half sizes along its own axes, and its turn (degrees, counter-clockwise).
struct FitRect {
    double cx = 0.0, cy = 0.0;
    double hx = 0.0, hy = 0.0;
    double yaw = 0.0;
};

enum class RingFitResult { Fits, Shrunk, NoFit };

struct RingFit {
    RingFitResult result = RingFitResult::NoFit;
    double asked = 0.0;   // m
    double ring = 0.0;    // m, the ring that fits (0 for none)
    double scale = 0.0;   // ring / asked
    double cx = 0.0, cy = 0.0; // its centre
    double least = 0.0;   // m, the least ring this ask may shrink to
};

namespace ringfit_detail {
inline void toLocal(const FitRect& r, double x, double y, double& u, double& v) {
    const double a = r.yaw * 3.14159265358979323846 / 180.0;
    const double dx = x - r.cx, dy = y - r.cy;
    const double c = std::cos(a), s = std::sin(a);
    u = dx * c + dy * s;
    v = -dx * s + dy * c;
}
} // namespace ringfit_detail

// True when (x, y) lies on the rectangle (its edge included, to 1 mm).
inline bool fitRectHolds(const FitRect& r, double x, double y) {
    double u = 0.0, v = 0.0;
    ringfit_detail::toLocal(r, x, y, u, v);
    return std::fabs(u) <= r.hx + 1e-3 && std::fabs(v) <= r.hy + 1e-3;
}

// The distance from (x, y) to the rectangle (0 on or in it).
inline double fitRectDistance(const FitRect& r, double x, double y) {
    double u = 0.0, v = 0.0;
    ringfit_detail::toLocal(r, x, y, u, v);
    const double du = std::fmax(std::fabs(u) - r.hx, 0.0);
    const double dv = std::fmax(std::fabs(v) - r.hy, 0.0);
    return std::sqrt(du * du + dv * dv);
}

// True when a ring of `ring` m at (cx, cy) stands wholly on the floors' union, kRingFitMargin in from its edge, and
// kRingFitMargin clear of every solid.
inline bool ringFitsAt(const std::vector<FitRect>& floors, const std::vector<FitRect>& solids, double cx, double cy, double ring) {
    if (!(ring > 0.0) || floors.empty()) return false;
    const double outer = ring + kRingFitMargin;
    for (const FitRect& s : solids) {
        if (fitRectDistance(s, cx, cy) < outer) return false;
    }
    auto onFloor = [&floors](double x, double y) {
        for (const FitRect& f : floors) {
            if (fitRectHolds(f, x, y)) return true;
        }
        return false;
    };
    if (!onFloor(cx, cy)) return false;
    // Circles from the rim in, kRingFitSpacing or less apart; on each, points kRingFitSpacing or less apart along it.
    const int circles = static_cast<int>(std::ceil(outer / kRingFitSpacing));
    for (int k = 0; k < circles; ++k) {
        const double rad = outer * static_cast<double>(circles - k) / static_cast<double>(circles);
        const int points = std::max(8, static_cast<int>(std::ceil(2.0 * 3.14159265358979323846 * rad / kRingFitSpacing)));
        for (int i = 0; i < points; ++i) {
            const double a = 2.0 * 3.14159265358979323846 * static_cast<double>(i) / static_cast<double>(points);
            if (!onFloor(cx + rad * std::cos(a), cy + rad * std::sin(a))) return false;
        }
    }
    return true;
}

// The least ring an ask may shrink to: 0.68 of it, the body radius + 5 m, and the pinned floor of 6 m, the most of them.
inline double ringFitLeast(double asked, double bodyRadius) {
    return std::fmax(std::fmax(asked * kRingFitShrink[kRingFitSteps - 1], bodyRadius + kRingFitBodyPad), kRingFitMinPinned);
}

// The fit near (x, y) for a fight asking `asked` m with a body radius of `bodyRadius` m.
inline RingFit fitRingInFootprint(const std::vector<FitRect>& floors, const std::vector<FitRect>& solids, double x, double y, double asked,
                                  double bodyRadius) {
    RingFit out;
    out.asked = asked;
    out.least = ringFitLeast(asked, bodyRadius);
    for (int step = 0; step < kRingFitSteps; ++step) {
        const double ring = asked * kRingFitShrink[step];
        if (ring < out.least - 1e-6) break;
        for (int c = 0; c < 17; ++c) {
            double cx = x, cy = y;
            if (c > 0) {
                const double a = static_cast<double>((c - 1) % 8) * (3.14159265358979323846 / 4.0);
                const double r = ((c - 1) / 8 == 0 ? 0.12 : 0.25) * ring;
                cx += r * std::cos(a);
                cy += r * std::sin(a);
            }
            if (!ringFitsAt(floors, solids, cx, cy, ring)) continue;
            out.result = step == 0 ? RingFitResult::Fits : RingFitResult::Shrunk;
            out.ring = ring;
            out.scale = kRingFitShrink[step];
            out.cx = cx;
            out.cy = cy;
            return out;
        }
    }
    // The least ring itself: the size a pinned row plays when every step was under it, or none of them fit.
    for (int c = 0; c < 17; ++c) {
        double cx = x, cy = y;
        if (c > 0) {
            const double a = static_cast<double>((c - 1) % 8) * (3.14159265358979323846 / 4.0);
            const double r = ((c - 1) / 8 == 0 ? 0.12 : 0.25) * out.least;
            cx += r * std::cos(a);
            cy += r * std::sin(a);
        }
        if (!ringFitsAt(floors, solids, cx, cy, out.least)) continue;
        out.result = out.least >= asked - 1e-6 ? RingFitResult::Fits : RingFitResult::Shrunk;
        out.ring = out.least;
        out.scale = out.least / asked;
        out.cx = cx;
        out.cy = cy;
        return out;
    }
    return out;
}

inline const char* ringFitResultName(RingFitResult r) {
    switch (r) {
    case RingFitResult::Fits: return "fits";
    case RingFitResult::Shrunk: return "shrunk";
    case RingFitResult::NoFit: return "no_fit";
    }
    return "no_fit";
}

} // namespace ftcore
