#pragma once

// Vertical travel routes: a route graph (nodes, links and link kinds) and its load-time checker, plus the stair
// layout a kit placer builds from. Header only, fixed storage, no allocation; nothing here runs per frame.
//
// Link kinds. Follower kinds (walk, stair, bridge) are the ones the whole party can take; the rest are the lead's
// moves (vault, climb, catch, drop, the half-weight jump), bounded by a measured envelope.
//
// Route rules checked by checkVerticalRoutes():
//  1. Every loop closes on follower links alone: the follower links join all nodes into one component, and both
//     ends of every lead-only link lie in it (a lead-only link is a shortcut beside a follower way, never the only
//     way).
//  2. No dead ends: every node has at least two follower links, except a lookout or an onward node, which needs one.
//  3. Every follower link is a walk, a stair or a bridge. A walk rising more than the step-up (0.45 m) is graded at
//     no more than 14 %; a bridge is level or up to 8 %; a stair's rise has a riser count in range (StairLayout).
//  4. A ground path follows the ground: both ends within 0.45 m of the ground, and either the ground under it rises
//     no more than 14 % over every 10 m, or the path is a bench at an even grade of no more than 14 % within 1.5 m
//     of the ground all along. The ground is a height grid passed in.
// Lead-only links are checked against LeadEnvelope instead of rule 3.
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ftcore {

enum class VLinkKind : std::uint8_t { Walk, Stair, Bridge, Vault, Climb, Catch, Drop, HalfJump, Count };
constexpr bool vIsFollower(VLinkKind k) { return k == VLinkKind::Walk || k == VLinkKind::Stair || k == VLinkKind::Bridge; }

enum class VNodeTag : std::uint8_t { Plain, Lookout, Onward };

struct VNode {
    double x = 0.0, y = 0.0, z = 0.0; // plan metres (x east, y north), z up
    VNodeTag tag = VNodeTag::Plain;
};

struct VPoint {
    double x = 0.0, y = 0.0;
};

struct VLink {
    std::uint16_t a = 0, b = 0;
    VLinkKind kind = VLinkKind::Walk;
    bool groundPath = false;      // rule 4 applies (a walk laid on the ground)
    std::uint16_t firstPoint = 0; // plan waypoints between a and b, in the graph's point pool
    std::uint16_t pointCount = 0;
    double moveHeight = -1.0;     // lead moves: the height the move clears or reaches (m); < 0 takes |rise|
    double topDepth = -1.0;       // vault and climb: the top's depth (m); < 0 not given
};

// A ground-height grid: z at (x0 + i*cell, y0 + j*cell), row-major by j, sampled bilinearly, clamped at the edges.
struct GroundGrid {
    double x0 = 0.0, y0 = 0.0, cell = 1.0;
    int w = 0, h = 0;
    const float* z = nullptr; // w*h heights; not owned
    bool valid() const { return z != nullptr && w > 0 && h > 0 && cell > 0.0; }
    double at(double x, double y) const {
        const double fx = std::fmin(std::fmax((x - x0) / cell, 0.0), static_cast<double>(w - 1));
        const double fy = std::fmin(std::fmax((y - y0) / cell, 0.0), static_cast<double>(h - 1));
        const int i = static_cast<int>(fx), j = static_cast<int>(fy);
        const int i1 = i + 1 < w ? i + 1 : i, j1 = j + 1 < h ? j + 1 : j;
        const double tx = fx - i, ty = fy - j;
        const auto Z = [this](int a, int b) { return static_cast<double>(z[static_cast<std::size_t>(b) * static_cast<std::size_t>(w) + static_cast<std::size_t>(a)]); };
        return (Z(i, j) * (1.0 - tx) + Z(i1, j) * tx) * (1.0 - ty) + (Z(i, j1) * (1.0 - tx) + Z(i1, j1) * tx) * ty;
    }
};

// A lead move's measured range (m). hi <= 0: not measured, so any link of that kind is a fault.
struct VRange {
    double lo = 0.0, hi = 0.0;
};

// The lead's measured envelope (from the clips; pass 0 measures it). Ranges are on the move height: the height a
// vault clears, a climb or catch reaches, a drop falls or a half-weight jump rises. Drops go down only.
struct LeadEnvelope {
    VRange vault, climb, catchUp, drop, halfJump;
    double standDepth = 0.6; // a top under this depth is thin (vault); at or over it is deep (climb)
    const VRange& range(VLinkKind k) const {
        switch (k) {
        case VLinkKind::Vault: return vault;
        case VLinkKind::Climb: return climb;
        case VLinkKind::Catch: return catchUp;
        case VLinkKind::Drop: return drop;
        default: return halfJump;
        }
    }
};

struct VerticalLimits {
    double stepUp = 0.45, walkGrade = 0.14, bridgeGrade = 0.08;
    double groundGap = 0.45, groundGrade = 0.14, groundWindow = 10.0, benchCutFill = 1.5;
};

// ---- StairLayout ----------------------------------------------------------------------------------------------
// From a rise, a plan run and a width to risers, flights and landings. The riser count is ceil(rise / 0.165), as the
// interim table check counts it, held inside 0.15-0.17. A flight's plan run is one tread per riser (the top tread
// flush with the landing). Straight when the flights and the landings between them fit the run; otherwise a
// switchback in two lanes side by side (twice the width), with a turn landing at the far end and, from three
// flights on, one at the near end too; flights are split shorter until they fit. Flights two apart share a lane
// and stack in plan, so a switchback needs the headroom between them (the rise of two flights less a riser);
// below it the stair does not fit. A near landing reaches both flights it joins (deeper than 1.5 m when the
// flights differ in length).
struct StairSpec {
    double rise = 0.0, run = 0.0, width = 1.2;
    double riserLo = 0.15, riserHi = 0.17, riserAim = 0.165, tread = 0.30, landing = 1.5;
    double headroom = 2.1; // clear height between stacked switchback flights
    int maxPerFlight = 16;
};

enum class StairFault : std::uint8_t { None, NoRise, NoRun, NoRiserFits, TooManyRisers, DoesNotFit };

struct StairFlight {
    int risers = 0;
    int lane = 0;          // 0 or 1 (switchback lanes)
    bool reversed = false; // climbs toward the near end
    double fromRun = 0.0, toRun = 0.0; // plan position along the stair's axis, bottom tread to top
    double fromZ = 0.0, toZ = 0.0;
};

struct StairLanding {
    double fromRun = 0.0, depth = 0.0, z = 0.0;
    bool spansLanes = false;
};

struct StairPlan {
    static constexpr int kMaxFlights = 64;
    StairFault fault = StairFault::None;
    int risers = 0;
    double riser = 0.0, tread = 0.0, width = 0.0;
    bool switchback = false;
    double planRun = 0.0;   // plan length used along the axis
    double planWidth = 0.0; // width used (twice the stair width for a switchback)
    int flightCount = 0, landingCount = 0;
    StairFlight flights[kMaxFlights];
    StairLanding landings[kMaxFlights];
    bool ok() const { return fault == StairFault::None; }
};

inline StairPlan layoutStair(const StairSpec& s) {
    StairPlan p;
    p.tread = s.tread;
    p.width = s.width;
    if (!(s.rise > 0.0)) { p.fault = StairFault::NoRise; return p; }
    if (!(s.run > 0.0)) { p.fault = StairFault::NoRun; return p; }
    const int nLo = static_cast<int>(std::ceil(s.rise / s.riserHi - 1e-9));
    const int nHi = static_cast<int>(std::floor(s.rise / s.riserLo + 1e-9));
    if (nLo < 1 || nLo > nHi) { p.fault = StairFault::NoRiserFits; return p; }
    int n = static_cast<int>(std::ceil(s.rise / s.riserAim - 1e-9));
    n = n < nLo ? nLo : (n > nHi ? nHi : n);
    const int per = s.maxPerFlight > 0 ? s.maxPerFlight : 1;
    if (n > StairPlan::kMaxFlights * per) { p.fault = StairFault::TooManyRisers; return p; }
    p.risers = n;
    p.riser = s.rise / n;
    int f = (n + per - 1) / per;
    const double straight = n * s.tread + (f - 1) * s.landing;
    if (straight > s.run + 1e-9) {
        // Switchback: the longest flight plus its turn landings must fit the run; split into more flights if not.
        bool fits = false;
        for (int g = f > 1 ? f : 2; g <= n && g <= StairPlan::kMaxFlights; ++g) {
            const int longest = (n + g - 1) / g;
            const double len = longest * s.tread + s.landing + (g > 2 ? s.landing : 0.0);
            if (len <= s.run + 1e-9) { f = g; fits = true; break; }
        }
        // Stacked flights (from three on): the two shortest neighbours set the least clearance.
        if (fits && f > 2 && (2 * (n / f) - 1) * (s.rise / n) < s.headroom - 1e-9) fits = false;
        if (!fits) { p.fault = StairFault::DoesNotFit; p.risers = 0; return p; }
        p.switchback = true;
    }
    p.flightCount = f;
    p.landingCount = f - 1;
    const int base = n / f, extra = n % f;
    double z = 0.0;
    if (!p.switchback) {
        double at = 0.0;
        for (int i = 0; i < f; ++i) {
            StairFlight& fl = p.flights[i];
            fl.risers = base + (i < extra ? 1 : 0);
            fl.fromRun = at;
            fl.toRun = at + fl.risers * s.tread;
            fl.fromZ = z;
            z += fl.risers * p.riser;
            fl.toZ = z;
            at = fl.toRun;
            if (i + 1 < f) {
                p.landings[i] = StairLanding{at, s.landing, z, false};
                at += s.landing;
            }
        }
        p.planRun = at;
        p.planWidth = s.width;
    } else {
        const double nearL = f > 2 ? s.landing : 0.0;
        const int longest = base + (extra > 0 ? 1 : 0);
        const double farEdge = nearL + longest * s.tread; // where the far turn landing starts
        for (int i = 0; i < f; ++i) {
            StairFlight& fl = p.flights[i];
            fl.risers = base + (i < extra ? 1 : 0);
            fl.lane = i % 2;
            fl.reversed = i % 2 == 1;
            const double len = fl.risers * s.tread;
            fl.fromRun = fl.reversed ? farEdge : farEdge - len; // forward flights end at the far landing
            fl.toRun = fl.reversed ? farEdge - len : farEdge;
            fl.fromZ = z;
            z += fl.risers * p.riser;
            fl.toZ = z;
            if (i + 1 < f) {
                const int nextRisers = base + (i + 1 < extra ? 1 : 0);
                const double shorter = (fl.risers < nextRisers ? fl.risers : nextRisers) * s.tread;
                p.landings[i] = fl.reversed ? StairLanding{0.0, farEdge - shorter, z, true}
                                            : StairLanding{farEdge, s.landing, z, true};
            }
        }
        p.planRun = farEdge + s.landing;
        p.planWidth = 2.0 * s.width;
    }
    return p;
}

// ---- the route graph ----------------------------------------------------------------------------------------
class VerticalGraph {
public:
    static constexpr std::size_t kMaxNodes = 512, kMaxLinks = 1024, kMaxPoints = 2048;

    // Each returns the new index, or -1 when full (or a link's ends are not nodes).
    int addNode(const VNode& n) {
        if (nodeCount_ >= kMaxNodes) return -1;
        nodes_[nodeCount_] = n;
        return static_cast<int>(nodeCount_++);
    }
    int addLink(int a, int b, VLinkKind kind, bool groundPath = false) {
        if (linkCount_ >= kMaxLinks || a < 0 || b < 0 || static_cast<std::size_t>(a) >= nodeCount_ ||
            static_cast<std::size_t>(b) >= nodeCount_ || a == b)
            return -1;
        VLink& l = links_[linkCount_];
        l = VLink{};
        l.a = static_cast<std::uint16_t>(a);
        l.b = static_cast<std::uint16_t>(b);
        l.kind = kind;
        l.groundPath = groundPath;
        l.firstPoint = static_cast<std::uint16_t>(pointCount_);
        return static_cast<int>(linkCount_++);
    }
    // Adds a plan waypoint to the last link added; false when full or no link is open.
    bool addPoint(double x, double y) {
        if (linkCount_ == 0 || pointCount_ >= kMaxPoints) return false;
        VLink& l = links_[linkCount_ - 1];
        if (static_cast<std::size_t>(l.firstPoint) + l.pointCount != pointCount_) return false;
        points_[pointCount_++] = VPoint{x, y};
        ++l.pointCount;
        return true;
    }
    VLink& link(std::size_t i) { return links_[i]; }
    const VLink& link(std::size_t i) const { return links_[i]; }
    const VNode& node(std::size_t i) const { return nodes_[i]; }
    std::size_t nodeCount() const { return nodeCount_; }
    std::size_t linkCount() const { return linkCount_; }

    // Vertex k of link i's plan polyline: 0 is node a, pointCount+1 is node b.
    VPoint vertex(std::size_t i, std::size_t k) const {
        const VLink& l = links_[i];
        if (k == 0) return VPoint{nodes_[l.a].x, nodes_[l.a].y};
        if (k > l.pointCount) return VPoint{nodes_[l.b].x, nodes_[l.b].y};
        return points_[l.firstPoint + k - 1];
    }
    double planLength(std::size_t i) const {
        double s = 0.0;
        for (std::size_t k = 0; k + 1 < links_[i].pointCount + 2u; ++k) {
            const VPoint p = vertex(i, k), q = vertex(i, k + 1);
            s += std::hypot(q.x - p.x, q.y - p.y);
        }
        return s;
    }
    double rise(std::size_t i) const { return nodes_[links_[i].b].z - nodes_[links_[i].a].z; }

private:
    VNode nodes_[kMaxNodes];
    VLink links_[kMaxLinks];
    VPoint points_[kMaxPoints];
    std::size_t nodeCount_ = 0, linkCount_ = 0, pointCount_ = 0;
};

// ---- the checker --------------------------------------------------------------------------------------------
enum class VFaultKind : std::uint8_t {
    SplitRoutes,      // rule 1: a node outside node 0's follower component
    LeadOnlyAlone,    // rule 1: a lead-only link whose ends no follower way joins
    DeadEnd,          // rule 2
    WalkTooSteep,     // rule 3: a walk rising over the step-up at more than the walk grade
    BridgeTooSteep,   // rule 3
    StairNoFit,       // rule 3: no riser count in range for the stair's rise
    GroundGap,        // rule 4: an end more than the gap off the ground
    GroundNotFollowed,// rule 4: neither the ground grade nor a bench holds
    NoGround,         // rule 4: a ground path with no valid grid
    LeadUnmeasured,   // envelope: that move's range is not measured
    LeadOutOfRange,   // envelope: the move height is outside the range
    LeadWrongTop,     // envelope: a vault onto a deep top or a climb onto a thin one
    DropUpward,       // envelope: a drop that does not go down
};

struct VFault {
    VFaultKind kind = VFaultKind::SplitRoutes;
    std::uint16_t index = 0; // the link (or, for SplitRoutes and DeadEnd, the node)
    double value = 0.0;      // the measured figure at fault (grade, gap, height, degree)
};

struct VerticalReport {
    static constexpr std::size_t kMaxFaults = 256;
    std::size_t nodes = 0, links = 0, followerLinks = 0, components = 0;
    std::size_t faultCount = 0; // all faults, also past kMaxFaults
    int independentLoops = 0;   // follower links - nodes + components
    VFault faults[kMaxFaults];
    bool pass() const { return faultCount == 0; }
    std::size_t count(VFaultKind k) const {
        std::size_t c = 0;
        for (std::size_t i = 0; i < faultCount && i < kMaxFaults; ++i) c += faults[i].kind == k ? 1u : 0u;
        return c;
    }
    void add(VFaultKind k, std::size_t index, double value) {
        if (faultCount < kMaxFaults) faults[faultCount] = VFault{k, static_cast<std::uint16_t>(index), value};
        ++faultCount;
    }
};

namespace vertical_detail {
inline std::uint16_t findRoot(std::uint16_t* parent, std::uint16_t i) {
    while (parent[i] != i) {
        parent[i] = parent[parent[i]];
        i = parent[i];
    }
    return i;
}

// Rule 4 on one ground path: samples the ground at about 1 m along each leg (as the interim table check does) and
// keeps the last samples in a ring for the 10 m grade window.
inline void checkGroundPath(const VerticalGraph& g, std::size_t li, const GroundGrid& grid, const VerticalLimits& lim,
                            VerticalReport& r) {
    const VLink& l = g.link(li);
    const double total = g.planLength(li);
    const VNode& A = g.node(l.a);
    const VNode& B = g.node(l.b);
    constexpr std::size_t kRing = 64;
    double ringD[kRing], ringZ[kRing];
    std::size_t taken = 0;
    double cutFill = 0.0, g10 = 0.0, acc = 0.0, firstZ = 0.0;
    const double window = lim.groundWindow;
    const std::size_t span = static_cast<std::size_t>(window + 0.5) < kRing ? static_cast<std::size_t>(window + 0.5) : kRing - 1;
    const auto take = [&](double d, double gz) {
        if (taken == 0) firstZ = gz;
        const double pathZ = total > 0.0 ? A.z + (B.z - A.z) * d / total : A.z;
        cutFill = std::fmax(cutFill, std::fabs(pathZ - gz));
        ringD[taken % kRing] = d;
        ringZ[taken % kRing] = gz;
        if (taken >= span) {
            const std::size_t j = (taken - span) % kRing;
            const double dd = std::fmax(d - ringD[j], 1e-6);
            g10 = std::fmax(g10, std::fabs(gz - ringZ[j]) / dd);
        }
        ++taken;
    };
    const std::size_t legs = l.pointCount + 1u;
    for (std::size_t k = 0; k < legs; ++k) {
        const VPoint p = g.vertex(li, k), q = g.vertex(li, k + 1);
        const double seg = std::hypot(q.x - p.x, q.y - p.y);
        const int m = seg >= 1.0 ? static_cast<int>(seg) : 1;
        for (int i = 0; i < m; ++i) {
            const double t = static_cast<double>(i) / m;
            take(acc + t * seg, grid.at(p.x + t * (q.x - p.x), p.y + t * (q.y - p.y)));
        }
        acc += seg;
    }
    const VPoint e = g.vertex(li, legs);
    const double lastZ = grid.at(e.x, e.y);
    take(total, lastZ);
    const double grade = total > 0.0 ? std::fabs(B.z - A.z) / total : 0.0;
    if (taken <= span) g10 = grade; // shorter than the window: the path's own grade stands in (as the table check)
    const double gap = std::fmax(std::fabs(A.z - firstZ), std::fabs(B.z - lastZ));
    if (gap > lim.groundGap + 1e-9) r.add(VFaultKind::GroundGap, li, gap);
    else if (!(g10 <= lim.groundGrade + 1e-9 || (grade <= lim.groundGrade + 1e-9 && cutFill <= lim.benchCutFill + 1e-9)))
        r.add(VFaultKind::GroundNotFollowed, li, g10);
}
} // namespace vertical_detail

// Checks rules 1-4 and the lead-only envelope. Load-time; fixed storage on the stack (about 2 KB), no allocation.
inline VerticalReport checkVerticalRoutes(const VerticalGraph& g, const GroundGrid& grid, const LeadEnvelope& env,
                                          const VerticalLimits& lim = VerticalLimits{}) {
    VerticalReport r;
    r.nodes = g.nodeCount();
    r.links = g.linkCount();
    std::uint16_t parent[VerticalGraph::kMaxNodes];
    std::uint16_t degree[VerticalGraph::kMaxNodes];
    for (std::size_t i = 0; i < r.nodes; ++i) {
        parent[i] = static_cast<std::uint16_t>(i);
        degree[i] = 0;
    }
    for (std::size_t i = 0; i < r.links; ++i) {
        const VLink& l = g.link(i);
        if (!vIsFollower(l.kind)) continue;
        ++r.followerLinks;
        ++degree[l.a];
        ++degree[l.b];
        const std::uint16_t x = vertical_detail::findRoot(parent, l.a), y = vertical_detail::findRoot(parent, l.b);
        if (x != y) parent[x] = y;
    }
    for (std::size_t i = 0; i < r.nodes; ++i)
        if (vertical_detail::findRoot(parent, static_cast<std::uint16_t>(i)) == i) ++r.components;
    r.independentLoops = static_cast<int>(r.followerLinks) - static_cast<int>(r.nodes) + static_cast<int>(r.components);
    // Rule 1.
    if (r.nodes > 0) {
        const std::uint16_t home = vertical_detail::findRoot(parent, 0);
        for (std::size_t i = 1; i < r.nodes; ++i)
            if (vertical_detail::findRoot(parent, static_cast<std::uint16_t>(i)) != home) r.add(VFaultKind::SplitRoutes, i, 0.0);
    }
    for (std::size_t i = 0; i < r.links; ++i) {
        const VLink& l = g.link(i);
        if (!vIsFollower(l.kind) && vertical_detail::findRoot(parent, l.a) != vertical_detail::findRoot(parent, l.b))
            r.add(VFaultKind::LeadOnlyAlone, i, 0.0);
    }
    // Rule 2.
    for (std::size_t i = 0; i < r.nodes; ++i) {
        const int need = g.node(i).tag == VNodeTag::Plain ? 2 : 1;
        if (degree[i] < need) r.add(VFaultKind::DeadEnd, i, degree[i]);
    }
    // Rules 3 and 4, and the envelope.
    for (std::size_t i = 0; i < r.links; ++i) {
        const VLink& l = g.link(i);
        const double rise = g.rise(i), run = g.planLength(i);
        const double grade = run > 0.0 ? std::fabs(rise) / run : (rise == 0.0 ? 0.0 : INFINITY);
        switch (l.kind) {
        case VLinkKind::Walk:
            if (std::fabs(rise) > lim.stepUp + 1e-9 && grade > lim.walkGrade + 1e-9) r.add(VFaultKind::WalkTooSteep, i, grade);
            if (l.groundPath) {
                if (!grid.valid()) r.add(VFaultKind::NoGround, i, 0.0);
                else vertical_detail::checkGroundPath(g, i, grid, lim, r);
            }
            break;
        case VLinkKind::Bridge:
            if (grade > lim.bridgeGrade + 1e-9) r.add(VFaultKind::BridgeTooSteep, i, grade);
            break;
        case VLinkKind::Stair: {
            StairSpec s;
            s.rise = std::fabs(rise);
            s.run = run;
            const StairPlan p = layoutStair(s);
            if (p.fault == StairFault::NoRiserFits || p.fault == StairFault::NoRise || p.fault == StairFault::TooManyRisers)
                r.add(VFaultKind::StairNoFit, i, s.rise);
            break; // a short run is not a fault here: the kit builds a switchback or flights on the face
        }
        default: {
            const VRange& rg = env.range(l.kind);
            const double h = l.moveHeight >= 0.0 ? l.moveHeight : std::fabs(rise);
            if (l.kind == VLinkKind::Drop && !(rise < 0.0)) r.add(VFaultKind::DropUpward, i, rise);
            if (!(rg.hi > 0.0)) r.add(VFaultKind::LeadUnmeasured, i, h);
            else if (h < rg.lo - 1e-9 || h > rg.hi + 1e-9) r.add(VFaultKind::LeadOutOfRange, i, h);
            if (l.topDepth >= 0.0 && ((l.kind == VLinkKind::Vault && l.topDepth >= env.standDepth) ||
                                      (l.kind == VLinkKind::Climb && l.topDepth < env.standDepth)))
                r.add(VFaultKind::LeadWrongTop, i, l.topDepth);
            break;
        }
        }
    }
    return r;
}

} // namespace ftcore
