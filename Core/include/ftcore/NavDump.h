#pragma once

// -NavDump: a read-only print of the built navmesh's polygons inside one box, for reading a break in a walk. The box is
// given in plan metres (the boxes table's frame) as "x0,y0,x1,y1" or "x0,y0,x1,y1,z0,z1"; the build reads the navmesh
// in the engine's frame, so the box is turned into engine bounds here, and every vertex printed is turned back into plan
// metres here (massingEnginePoint and its inverse). At most kNavDumpMaxPolys polygons are printed, then "and N more".
// Header-only; no engine types; no allocation.

#include "ftcore/MassingPlan.h"

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace ftcore {

inline constexpr std::size_t kNavDumpMaxPolys = 200;

// Engine frame to plan frame, metres: massingEnginePoint's inverse for the same `side`.
inline MassingVec massingPlanPoint(double side, double ex, double ey, double ez) { return {ex + side * 0.5, side * 0.5 - ey, ez}; }

struct NavDumpBox {
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0; // plan metres, x0 < x1 and y0 < y1
    double z0 = -std::numeric_limits<double>::infinity(), z1 = std::numeric_limits<double>::infinity(); // any height when not given
    bool hasZ = false;
};

// The box's engine bounds, metres: the plan's y runs the other way, so the plan's y1 is the engine's low y.
struct NavDumpEngineBounds {
    MassingVec lo, hi;
};
inline NavDumpEngineBounds navDumpEngineBounds(double side, const NavDumpBox& b) {
    const MassingVec a = massingEnginePoint(side, b.x0, b.y1, b.z0), c = massingEnginePoint(side, b.x1, b.y0, b.z1);
    return {a, c};
}

// Whether a plan point lies in the box (its edge included), its height too when the box has one.
inline bool navDumpHolds(const NavDumpBox& b, double x, double y, double z) {
    return x >= b.x0 && x <= b.x1 && y >= b.y0 && y <= b.y1 && (!b.hasZ || (z >= b.z0 && z <= b.z1));
}

// Reads "x0,y0,x1,y1" or "x0,y0,x1,y1,z0,z1" (plan metres, finite, each pair low then high). False, with the reason,
// on anything else; `out` is left as it was.
inline bool parseNavDumpBox(std::string_view text, NavDumpBox& out, std::string* error = nullptr) {
    auto fail = [&](const char* why) {
        if (error) *error = std::string("-NavDump: ") + why + " (want x0,y0,x1,y1 or x0,y0,x1,y1,z0,z1 in plan metres)";
        return false;
    };
    double v[6] = {};
    std::size_t n = 0;
    std::size_t at = 0;
    while (true) {
        if (n == 6) return fail("more than six numbers");
        const std::size_t comma = text.find(',', at);
        const std::string_view part = text.substr(at, comma == std::string_view::npos ? std::string_view::npos : comma - at);
        if (part.empty()) return fail("an empty number");
        const char* first = part.data();
        const char* last = part.data() + part.size();
        const auto r = std::from_chars(first, last, v[n]);
        if (r.ec != std::errc() || r.ptr != last || !std::isfinite(v[n])) return fail("not a number");
        ++n;
        if (comma == std::string_view::npos) break;
        at = comma + 1;
    }
    if (n != 4 && n != 6) return fail("four or six numbers");
    NavDumpBox b;
    b.x0 = v[0];
    b.y0 = v[1];
    b.x1 = v[2];
    b.y1 = v[3];
    if (!(b.x0 < b.x1) || !(b.y0 < b.y1)) return fail("each pair low then high");
    if (n == 6) {
        b.z0 = v[4];
        b.z1 = v[5];
        b.hasZ = true;
        if (!(b.z0 < b.z1)) return fail("z0 under z1");
    }
    out = b;
    return true;
}

// The navmesh bounds of the grey build, plan metres: the square 0..side, widened to each hidden wall's footprint (its
// bounding box at its turn) and `margin` metres past it. A point just beyond a wall then lies on the navmesh, so a walk to
// it shows the wall holding rather than the navmesh ending. With no walls, the square alone. No allocation.
inline constexpr double kMassingNavWallMargin = 20.0;

struct MassingNavBounds {
    double x0 = 0.0, x1 = 0.0, y0 = 0.0, y1 = 0.0;
};

inline MassingNavBounds massingNavBounds(double side, const std::vector<MassingBox>& walls, double margin) {
    MassingNavBounds b{0.0, side, 0.0, side};
    for (const MassingBox& w : walls) {
        const double t = w.rot * 3.14159265358979323846 / 180.0;
        const double c = std::fabs(std::cos(t)), s = std::fabs(std::sin(t));
        const double hx = 0.5 * (c * w.sx + s * w.sy) + margin;
        const double hy = 0.5 * (s * w.sx + c * w.sy) + margin;
        b.x0 = std::fmin(b.x0, w.cx - hx);
        b.x1 = std::fmax(b.x1, w.cx + hx);
        b.y0 = std::fmin(b.y0, w.cy - hy);
        b.y1 = std::fmax(b.y1, w.cy + hy);
    }
    return b;
}

// Takes a goal the reach walks to into the bounds, with `margin` metres round it, so the navmesh is built under a goal that
// stands past the square and the walls (a real place beyond the plan's edge) instead of ending short of it. A goal already
// inside the bounds by its margin leaves them as they are. No allocation.
inline void massingNavBoundsTakeIn(MassingNavBounds& b, double x, double y, double margin) {
    b.x0 = std::fmin(b.x0, x - margin);
    b.x1 = std::fmax(b.x1, x + margin);
    b.y0 = std::fmin(b.y0, y - margin);
    b.y1 = std::fmax(b.y1, y + margin);
}

// The nav box's height. The ground's span sets it: kMassingNavBelowGround under the lowest ground and kMassingNavAboveGround
// over the highest. A goal, a start or a place can stand higher than that, on a roof, so a point whose floor plus the
// lead's capsule plus kMassingNavHeadroom rises past the top gets a box of its own (massingNavHighBox). The engine gives
// every tile the height of all the boxes together, so the towers' tops are rasterised either way. Outside every box their
// spans are marked unwalkable, so only the high boxes' few tiles gain navmesh. With no point above the top there is no
// extra box, and the build is the one box it was before. No allocation.
inline constexpr double kMassingNavBelowGround = 10.0;
inline constexpr double kMassingNavAboveGround = 20.0;
inline constexpr double kMassingNavHeadroom = 2.0;

struct MassingNavSpan {
    double low = 0.0, high = 0.0;
};

inline MassingNavSpan massingNavSpan(double lowestGround, double highestGround) {
    return MassingNavSpan{lowestGround - kMassingNavBelowGround, highestGround + kMassingNavAboveGround};
}

// True when a floor at `z` (plan m), with a capsule `capsuleHeight` m tall and kMassingNavHeadroom over it, rises past the top.
inline bool massingNavPointAbove(const MassingNavSpan& span, double z, double capsuleHeight) {
    return z + capsuleHeight + kMassingNavHeadroom > span.high;
}

struct MassingNavBox3 {
    double x0 = 0.0, x1 = 0.0, y0 = 0.0, y1 = 0.0, z0 = 0.0, z1 = 0.0;
};

// The box for a walk whose goal (a) or start (b) rises past the top: both points, `margin` m round them in x and y, from
// kMassingNavBelowGround under the lower floor to the higher floor plus the capsule and kMassingNavHeadroom. A goal with no
// start passes its own point twice. One box holds the walk, so the start and the goal stand on one piece of navmesh.
inline MassingNavBox3 massingNavHighBox(double ax, double ay, double az, double bx, double by, double bz, double margin,
                                        double capsuleHeight) {
    MassingNavBox3 b;
    b.x0 = std::fmin(ax, bx) - margin;
    b.x1 = std::fmax(ax, bx) + margin;
    b.y0 = std::fmin(ay, by) - margin;
    b.y1 = std::fmax(ay, by) + margin;
    b.z0 = std::fmin(az, bz) - kMassingNavBelowGround;
    b.z1 = std::fmax(az, bz) + capsuleHeight + kMassingNavHeadroom;
    return b;
}

// -ReachNodes=<n>: the reach check's path search budget, in search nodes. Not given: kReachSearchNodesDefault, the budget
// every run before this switch used, so an old run reads the same. The engine's ceiling is kReachSearchNodesMax: Detour's
// node pool indexes its nodes with an unsigned short whose all-ones value (65535) is its null, so the 65536th node of a
// search would take the null as its index and later ones would wrap onto earlier nodes.
inline constexpr std::uint32_t kReachSearchNodesDefault = 32768;
inline constexpr std::uint32_t kReachSearchNodesMax = 65535;

// Reads a whole number of search nodes, digits only, from 1 to kReachSearchNodesMax. False, with the reason, on anything
// else; `out` is left as it was.
inline bool parseReachSearchNodes(std::string_view text, std::uint32_t& out, std::string* error = nullptr) {
    auto fail = [&](const char* why) {
        if (error) *error = std::string("-ReachNodes: ") + why + " (want a whole number of search nodes from 1 to 65535)";
        return false;
    };
    if (text.empty()) return fail("empty");
    for (const char c : text)
        if (c < '0' || c > '9') return fail("not a whole number");
    std::uint32_t v = 0;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
    if (r.ec == std::errc::result_out_of_range || (r.ec == std::errc() && v > kReachSearchNodesMax)) return fail("over the engine's ceiling");
    if (r.ec != std::errc() || r.ptr != text.data() + text.size()) return fail("not a whole number");
    if (v == 0) return fail("zero");
    out = v;
    return true;
}

// The reach both ways. One path search from the entry to a goal answers full (reached), or partial or none
// with its node pool emptied (the whole component the entry stands on was searched: unreached), or partial or none with
// the pool spent before that (the search ran out: nothing is known). For that last case the reach asks a second search
// from the goal's own projected point back toward the entry, with the same budget: a goal on a small island empties its
// pool there. Read back:
//  - the reverse full: a walk joins them; on a mesh whose links all run both ways the entry reaches the goal (reached);
//  - the reverse partial, its pool emptied: the goal's component holds no entry (unreached), on such a mesh;
//  - the reverse none, its pool not spent: undecided: no path at all says the search found nothing to
//    walk (a start off the mesh, a filtered start poly), not that it searched the goal's component through;
//  - the reverse spent too: undecided.
// A one-way link (an off-mesh link not marked both ways, such as a generated jump-down) breaks the symmetry: a path from
// the goal to the entry then says nothing of the way back, so with oneWayLinks every reverse answer is undecided. The
// forward answers stand either way: that search walks the links as the lead would.
enum class ReachWay : std::uint8_t { Full, Partial, None };
struct ReachQuery {
    ReachWay way = ReachWay::None;
    bool limitHit = false; // the search spent its node pool before it emptied its open list
};
enum class ReachDecision : std::uint8_t { Reached, Unreached, Undecided };

// Whether the reverse search is asked for at all: only when the forward one ran out of nodes short of the goal.
inline bool reachWantsReverse(ReachQuery forward) { return forward.way != ReachWay::Full && forward.limitHit; }

inline ReachDecision reachBothWays(ReachQuery forward, bool reverseRan, ReachQuery reverse, bool oneWayLinks) {
    if (forward.way == ReachWay::Full) return ReachDecision::Reached;
    if (!forward.limitHit) return ReachDecision::Unreached;
    if (!reverseRan || oneWayLinks) return ReachDecision::Undecided;
    if (reverse.way == ReachWay::Full) return ReachDecision::Reached;
    if (reverse.way == ReachWay::Partial && !reverse.limitHit) return ReachDecision::Unreached;
    return ReachDecision::Undecided;
}

inline const char* reachDecisionName(ReachDecision d) {
    switch (d) {
    case ReachDecision::Reached: return "reached";
    case ReachDecision::Unreached: return "unreached";
    case ReachDecision::Undecided: return "undecided";
    }
    return "undecided";
}

// The walk judge: a goal's want against its both-ways answer (reachBothWays), so a want is judged reached or unreached
// where the forward search ran out and the reverse settled it. onMesh: the goal projects onto the navmesh (a search
// ran); a goal off it is never reached, so a Reached want fails and a Miss want stays undecided (no search says
// whether the place is cut off or only drawn off the mesh).
//  - Reached: passes on reached, fails on unreached, undecided on undecided.
//  - Miss: passes on unreached, fails on reached, undecided on undecided.
// A forward answer the reverse did not ask (full, or a partial or none with the pool emptied) decides as before.
enum class ReachWant : std::uint8_t { Reached, Miss };
enum class ReachVerdict : std::uint8_t { Pass, Fail, Undecided };

inline ReachVerdict reachJudge(ReachWant want, bool onMesh, ReachDecision both) {
    if (!onMesh) return want == ReachWant::Reached ? ReachVerdict::Fail : ReachVerdict::Undecided;
    if (both == ReachDecision::Undecided) return ReachVerdict::Undecided;
    const bool reached = both == ReachDecision::Reached;
    return (reached == (want == ReachWant::Reached)) ? ReachVerdict::Pass : ReachVerdict::Fail;
}

// A goal's own start, the goals table's start_x, start_y and start_z: all three empty, none (the goal is walked from the
// map's entry); all three numbers, the start (plan m); anything else is refused (Bad). Spaces round a field are ignored.
// No allocation.
enum class GoalStartRead : std::uint8_t { None, Start, Bad };
inline GoalStartRead goalStartRead(std::string_view x, std::string_view y, std::string_view z, double& sx, double& sy, double& sz) {
    const auto trim = [](std::string_view s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
        return s;
    };
    const std::string_view f[3] = {trim(x), trim(y), trim(z)};
    if (f[0].empty() && f[1].empty() && f[2].empty()) return GoalStartRead::None;
    double* const out[3] = {&sx, &sy, &sz};
    for (int k = 0; k < 3; ++k) {
        std::string_view s = f[k];
        if (!s.empty() && s.front() == '+') s.remove_prefix(1);
        if (s.empty()) return GoalStartRead::Bad;
        const char* end = s.data() + s.size();
        const auto r = std::from_chars(s.data(), end, *out[k]);
        if (r.ec != std::errc() || r.ptr != end || !std::isfinite(*out[k])) return GoalStartRead::Bad;
    }
    return GoalStartRead::Start;
}

// Whether a goal's start stands on the navmesh: the point it projects to (m) lies within the goal slack of it, across
// and up or down, as a goal's own place is judged.
inline bool goalStartOnMesh(double x, double y, double z, double mx, double my, double mz, double slackAcross, double slackVertical) {
    return std::hypot(mx - x, my - y) <= slackAcross && std::fabs(mz - z) <= slackVertical;
}

inline const char* reachVerdictName(ReachVerdict v) {
    switch (v) {
    case ReachVerdict::Pass: return "pass";
    case ReachVerdict::Fail: return "fail";
    case ReachVerdict::Undecided: return "undecided";
    }
    return "undecided";
}

} // namespace ftcore
