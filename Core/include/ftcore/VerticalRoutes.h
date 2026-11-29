#pragma once

// Vertical travel routes: a route graph (nodes, links and link kinds) and its load-time checker, plus the stair
// layout a kit placer builds from. Header only, fixed storage, no allocation; nothing here runs per frame.
//
// Link kinds. Follower kinds (walk, stair, bridge) are the ones the whole party can take; the rest are the lead's
// moves (vault, climb, catch, drop), bounded by a measured envelope. The half-weight jump is not a kind here
// (ruling 18270 pt 4.3).
//
// Route rules checked by checkVerticalRoutes():
//  1. Every loop closes on follower links alone: the follower links join all nodes into one component, and both
//     ends of every lead-only link lie in it (a lead-only link is a shortcut beside a follower way, never the only
//     way). Components are judged against node 0's, so the caller puts a hub at node 0 (accepted, ruling 18270).
//  2. No dead ends: every node has at least two follower links, except a lookout or an onward node, which needs one.
//  3. Every follower link is a walk, a stair or a bridge. A walk rising more than the step-up (0.25 m, ruling 18270
//     pt 4.4: the navmesh step) is graded at no more than 14 %, or has a riser count that fits it or a ramp under it
//     (VLink::stepAid; ruling 22006 pt 4); a bridge is level or up to 8 %; a stair's rise has a riser count in range
//     and the stair lays out in its plan run (layoutStair at the default width and headroom), or, given its placed
//     flights, they pass checkPlacedStair in its landing-edge run (VLink::stairRun; ruling 22234 pts 3-5).
//  4. A ground path follows the ground: both ends within 0.25 m of the ground, or with a riser count or ramp under
//     the gap (VLink::stepAid; ruling 22234 pt 6), and either
//     Follow (rulings 19026 pt 5 and 19439 pt 3): the path is at least 10 m long, and in every 10 m of length the
//             highest ground less the lowest is at most 1.4 m (14 % of 10 m), and in every 1 m at most 0.45 m
//             (followRise1: how far the ground may climb in 1 m under a draped path; not the step-up; ruling 22234
//             pt 7). Each window is read over the samples in it and the ground at its exact ends: for every sample,
//             the points exactly one window length behind it and ahead of it. On ground that is linear between
//             samples the largest window rise always has a sample at one end, so the verdict there does not depend
//             on the step. Or
//     Bench:  the path's even grade is at most 14 % and it stays within 1.5 m of the ground all along.
//     A path under 10 m has no 10 m window, so it passes only as a bench (ruling 18270 pt 3.1).
//     Samples (both options and the end gaps): a fixed step of at most 1 m along the length (so waypoints on a
//     straight line never change a verdict), every grid-line crossing and every waypoint. The ground is bilinear,
//     so between two samples in one cell it is a quadratic along the path; what can be missed there is an interior
//     extreme on a diagonal crossing, at most a quarter of the cell's twist |z00 - z10 - z01 + z11| beyond the
//     nearer sample (zero on a path along a grid axis). One window can miss a maximum in one cell and a minimum in
//     another, so its rise can read low by up to twice a quarter of the largest twist it crosses. That bound is
//     against the bilinear surface; a heightfield of two triangles per cell differs from it by up to a quarter of
//     the twist again at any point.
//     The ground is a height grid passed in; a vertex off the grid is a fault (the grid clamps at its edges, so it
//     would hide one). More than VerticalLimits::kMaxGroundSamples samples on one path, or a 10 m stretch with more
//     than kWindowSamples of them, is a fault (GroundSampleCap), checked before any count is cast.
//     The report gives the option that passed per ground path, Follow when both do (ruling 18270 pt 4.1).
//     No clearance check: the placer drapes a Follow path on the ground and builds a Bench path as the even-grade
//     chord, so neither can pass under or through ground the check has not sampled.
// Lead-only links are checked against LeadEnvelope instead of rule 3; a vault or climb needs its top depth.
// A node or waypoint that is not finite or lies more than VerticalGraph::kMaxCoord from the origin is a fault, and
// its link's geometry is not judged. Every input that reaches an integer is bounded first (ruling 19026 pt 3): node
// and waypoint coordinates, the grid's cell and extent, the ground sample count, the riser range and the flight
// length.
// Ruled (18270 pt 4.4, ruling 21881 pt 5): the route checker's single-step limit is 0.25 m, the navmesh's
// AgentMaxStepHeight (DefaultEngine.ini); the lead's 0.45 m is the body's limit, not a route's. StairSpec::headroom
// 2.1 m is this lane's pick (accepted, ruling 18270).
// A step over the limit (a walk's whole rise under rule 3, or a ground path's end gap) passes with a riser count
// that fits it (some k from 1 to the flight length with riserLo * k <= h <= riserHi * k) or a ramp; whether a
// ramp's own grade is checked is open (ruling 22006 pt 4).
// Hole noted (ruling 18270 pt 1, recorded by ruling 19026): the end-to-end 10 m window let a run of 3 m walls 10 m
// apart pass as Follow; the max-min windows above close it.
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ftcore {

enum class VLinkKind : std::uint8_t { Walk, Stair, Bridge, Vault, Climb, Catch, Drop, Count };
constexpr bool vIsFollower(VLinkKind k) { return k == VLinkKind::Walk || k == VLinkKind::Stair || k == VLinkKind::Bridge; }

enum class VNodeTag : std::uint8_t { Plain, Lookout, Onward };

struct VNode {
    double x = 0.0, y = 0.0, z = 0.0; // plan metres (x east, y north), z up
    VNodeTag tag = VNodeTag::Plain;
};

struct VPoint {
    double x = 0.0, y = 0.0;
};

// What a walk has under a step over the step-up (rule 3) or under a ground path's end gap (rule 4).
enum class VStepAid : std::uint8_t { None, Risers, Ramp };

struct VLink {
    std::uint16_t a = 0, b = 0;
    VLinkKind kind = VLinkKind::Walk;
    bool groundPath = false;       // rule 4 applies (a walk laid on the ground)
    VStepAid stepAid = VStepAid::None;
    bool switchback = false;       // a stair with placed flights: they are laid out as a switchback
    std::uint16_t firstPoint = 0;  // plan waypoints between a and b, in the graph's point pool
    std::uint16_t pointCount = 0;
    std::uint16_t firstFlight = 0; // a stair's placed flights (risers each, bottom first), in the graph's flight pool
    std::uint16_t flightCount = 0; // 0: none placed, and layoutStair picks the split
    double moveHeight = -1.0;      // lead moves: the height the move clears or reaches (m); < 0 takes |rise|
    double topDepth = -1.0;        // vault and climb: the top's depth (m); < 0 not given
    double stairRun = -1.0;        // a stair's run, landing edge to landing edge along its axis (m); -1 not given
                                   // (the plan length is used); any other negative, or a value not finite, is a fault
};

// A ground-height grid: z at (x0 + i*cell, y0 + j*cell), row-major by j, sampled bilinearly, clamped at the edges.
// valid() bounds it so every index fits (ruling 19026 pt 3.3): the cell at least kMinCell, each side's extent
// (w * cell, h * cell) at most kMaxExtent, the origin within kMaxOrigin of 0. Solhaven's height field is 3529 x 3529
// at 1 m (3.5 km), well inside.
struct GroundGrid {
    static constexpr double kMinCell = 0.05, kMaxExtent = 1.0e5, kMaxOrigin = 1.0e6;
    double x0 = 0.0, y0 = 0.0, cell = 1.0;
    int w = 0, h = 0;
    const float* z = nullptr; // w*h heights; not owned
    bool valid() const {
        return z != nullptr && w > 0 && h > 0 && cell >= kMinCell && static_cast<double>(w) * cell <= kMaxExtent &&
               static_cast<double>(h) * cell <= kMaxExtent && std::fabs(x0) <= kMaxOrigin && std::fabs(y0) <= kMaxOrigin;
    }
    // True when (x, y) lies on the grid (edges included).
    bool covers(double x, double y) const {
        const double fx = (x - x0) / cell, fy = (y - y0) / cell;
        return fx >= -1e-9 && fy >= -1e-9 && fx <= static_cast<double>(w - 1) + 1e-9 &&
               fy <= static_cast<double>(h - 1) + 1e-9;
    }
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
// vault clears, a climb or catch reaches, or a drop falls. Drops go down only.
struct LeadEnvelope {
    VRange vault, climb, catchUp, drop;
    double standDepth = 0.6; // a top under this depth is thin (vault); at or over it is deep (climb)
    const VRange& range(VLinkKind k) const {
        switch (k) {
        case VLinkKind::Vault: return vault;
        case VLinkKind::Climb: return climb;
        case VLinkKind::Catch: return catchUp;
        default: return drop;
        }
    }
};

struct VerticalLimits {
    double stepUp = 0.25, walkGrade = 0.14, bridgeGrade = 0.08;               // stepUp: ruling 18270 pt 4.4
    double groundGap = 0.25, groundGrade = 0.14, groundWindow = 10.0, benchCutFill = 1.5; // groundGap: 22234 pt 6
    double sampleStep = 1.0; // rule 4: resample at most this far apart along the length; 0.01-1 m, else BadSpec
    double stepWindow = 1.0; // rule 4 Follow: the length over which the ground may rise at most followRise1
    double followRise1 = 0.45; // rule 4 Follow: a grade-spread measure, not a step (ruling 22234 pt 7)
    // Rule 4's sample cap per ground path (ruling 19026 pt 3.4): the longest ground path (368 m) at step 0.01 on
    // the 1 m grid needs at most 36 801 fixed samples plus 368 * sqrt(2) = 521 grid crossings (37 322, plus its
    // waypoints); at the 0.05 m cell floor 47 210. A 10 m stretch must fit kWindowSamples: 1 001 + 15 = 1 016 there, 1 284 at the floor.
    static constexpr double kMaxGroundSamples = 1048576.0;
    static constexpr std::size_t kWindowSamples = 2048;
};

// ---- StairLayout ----------------------------------------------------------------------------------------------
// From a rise, a plan run and a width to risers, flights and landings. The riser count is ceil(rise / 0.165), as the
// interim table check counts it, held inside 0.15-0.17. A flight of n risers has n - 1 treads between the landing
// edges (ruling 22006 pt 2): its first tread's depth lies on the landing or floor below, and its top riser meets the
// landing above at its edge; the run is measured landing edge to landing edge. Straight when the flights and the landings between them fit the run; otherwise a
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
    // Spec bounds, BadSpec outside them (ruling 19026 pt 3.5): every riser count and product then fits an int.
    static constexpr double kMinRiser = 0.01, kMaxRiser = 1.0;
    static constexpr int kMaxPerFlight = 1024;
    static constexpr double kMaxRiserCount = 1.0e9; // rise / riserLo above this: TooManyRisers before any cast
};

// The last four are checkPlacedStair's: the riser outside the band, a flight over the flight length, a flight with
// no risers, and stacked flights under the headroom.
enum class StairFault : std::uint8_t {
    None, BadSpec, NoRise, NoRun, NoRiserFits, TooManyRisers, DoesNotFit, RiserOutOfBand, FlightTooLong, NoFlights,
    Headroom
};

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

// A stair the placer built: its flights as given, bottom first. checkPlacedStair checks them against the spec's
// rules and picks no split (ruling 21881 pt 3).
struct PlacedStair {
    static constexpr int kMaxFlights = StairPlan::kMaxFlights;
    double rise = 0.0;  // the link's rise (m); its size is used
    double run = 0.0;   // the run it must fit, landing edge to landing edge along the axis (m)
    double width = 1.2;
    bool switchback = false;
    int flightCount = 0; // 1..kMaxFlights, else BadSpec
    std::uint16_t risers[kMaxFlights] = {};
};

// The compares layoutStair and checkPlacedStair share, with layoutStair's tolerances (ruling 22234 pt 4), and the
// one plan length both take under n - 1 (ruling 22006 pt 2).
namespace stair_detail {
// The spec alone (not the rise, run or width): BadSpec when true.
inline bool specBad(const StairSpec& s) {
    const bool finite = std::isfinite(s.riserLo) && std::isfinite(s.riserHi) && std::isfinite(s.riserAim) &&
                        std::isfinite(s.tread) && std::isfinite(s.landing) && std::isfinite(s.headroom);
    return !finite || !(s.riserLo >= StairSpec::kMinRiser) || !(s.riserHi > s.riserLo) ||
           !(s.riserHi <= StairSpec::kMaxRiser) || s.riserAim < s.riserLo || s.riserAim > s.riserHi ||
           !(s.tread > 0.0) || s.landing < 0.0 || s.headroom < 0.0 || s.maxPerFlight < 1 ||
           s.maxPerFlight > StairSpec::kMaxPerFlight;
}
// The riser counts a rise can take, in count space, as doubles (no cast): [lo, hi], empty when lo > hi.
inline void riserCountRange(double rise, const StairSpec& s, double& lo, double& hi) {
    lo = std::ceil(rise / s.riserHi - 1e-9);
    hi = std::floor(rise / s.riserLo + 1e-9);
}
} // namespace stair_detail

// n risers fit the rise inside the spec's riser band.
inline bool riserCountFits(double rise, double n, const StairSpec& s) {
    double lo = 0.0, hi = 0.0;
    stair_detail::riserCountRange(rise, s, lo, hi);
    return n >= 1.0 && n >= lo && n <= hi;
}
inline bool planFits(double plan, double run) { return plan <= run + 1e-9; }
inline bool headroomFits(double clear, double headroom) { return clear >= headroom - 1e-9; }
// Plan lengths, n - 1 treads a flight: straight, f flights of n risers in all; switchback, its longest flight and
// its turn landings.
inline double straightPlan(int risers, int flights, const StairSpec& s) {
    return (risers - flights) * s.tread + (flights - 1) * s.landing;
}
inline double switchbackPlan(int longest, int flights, const StairSpec& s) {
    return (longest - 1) * s.tread + s.landing + (flights > 2 ? s.landing : 0.0);
}

namespace stair_detail {
// Lays out p.flights[0..f)'s risers (already set) along the axis: positions, heights, landings and the plan run.
inline void placeFlights(StairPlan& p, const StairSpec& s, int f, bool switchback) {
    p.flightCount = f;
    p.landingCount = f - 1;
    p.switchback = switchback;
    double z = 0.0;
    if (!switchback) {
        double at = 0.0;
        for (int i = 0; i < f; ++i) {
            StairFlight& fl = p.flights[i];
            fl.lane = 0;
            fl.reversed = false;
            fl.fromRun = at;
            fl.toRun = at + (fl.risers - 1) * s.tread;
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
        p.planWidth = p.width;
        return;
    }
    int longest = 0;
    for (int i = 0; i < f; ++i) longest = p.flights[i].risers > longest ? p.flights[i].risers : longest;
    const double nearL = f > 2 ? s.landing : 0.0;
    const double farEdge = nearL + (longest - 1) * s.tread; // where the far turn landing starts
    for (int i = 0; i < f; ++i) {
        StairFlight& fl = p.flights[i];
        fl.lane = i % 2;
        fl.reversed = i % 2 == 1;
        const double len = (fl.risers - 1) * s.tread;
        fl.fromRun = fl.reversed ? farEdge : farEdge - len; // forward flights end at the far landing
        fl.toRun = fl.reversed ? farEdge - len : farEdge;
        fl.fromZ = z;
        z += fl.risers * p.riser;
        fl.toZ = z;
        if (i + 1 < f) {
            const int nextRisers = p.flights[i + 1].risers;
            const double shorter = ((fl.risers < nextRisers ? fl.risers : nextRisers) - 1) * s.tread;
            p.landings[i] = fl.reversed ? StairLanding{0.0, farEdge - shorter, z, true}
                                        : StairLanding{farEdge, s.landing, z, true};
        }
    }
    p.planRun = farEdge + s.landing;
    p.planWidth = 2.0 * p.width;
}
} // namespace stair_detail

inline StairPlan layoutStair(const StairSpec& s) {
    StairPlan p;
    p.tread = s.tread;
    p.width = s.width;
    // A spec that cannot be laid out, checked before any division: a value not finite, a zero or reversed riser
    // range, an aim outside it, no tread, a negative landing or headroom, or no flight length.
    if (!std::isfinite(s.rise) || !std::isfinite(s.run) || !std::isfinite(s.width) || stair_detail::specBad(s)) {
        p.fault = StairFault::BadSpec;
        return p;
    }
    if (!(s.rise > 0.0)) { p.fault = StairFault::NoRise; return p; }
    if (!(s.run > 0.0)) { p.fault = StairFault::NoRun; return p; }
    // Every count below is at most rise / riserLo + 1, so this bound keeps each cast and sum inside an int.
    if (!(s.rise / s.riserLo <= StairSpec::kMaxRiserCount)) { p.fault = StairFault::TooManyRisers; return p; }
    double lo = 0.0, hi = 0.0;
    stair_detail::riserCountRange(s.rise, s, lo, hi);
    const int nLo = static_cast<int>(lo), nHi = static_cast<int>(hi);
    if (nLo < 1 || nLo > nHi) { p.fault = StairFault::NoRiserFits; return p; }
    int n = static_cast<int>(std::ceil(s.rise / s.riserAim - 1e-9));
    n = n < nLo ? nLo : (n > nHi ? nHi : n);
    const int per = s.maxPerFlight;
    if (n > StairPlan::kMaxFlights * per) { p.fault = StairFault::TooManyRisers; return p; }
    p.risers = n;
    p.riser = s.rise / n;
    int f = (n + per - 1) / per;
    bool switchback = false;
    if (!planFits(straightPlan(n, f, s), s.run)) {
        // Switchback: the longest flight plus its turn landings must fit the run; split into more flights if not.
        bool fits = false;
        for (int g = f > 1 ? f : 2; g <= n && g <= StairPlan::kMaxFlights; ++g) {
            if (planFits(switchbackPlan((n + g - 1) / g, g, s), s.run)) { f = g; fits = true; break; }
        }
        // Stacked flights (from two on, ruling 23026 route (a)): the two shortest neighbours, and at even f twice the
        // top flight, set the least clearance; on this split both are 2 * (n / f) risers. This form picks; a placed
        // split is checked by levels and the top flight (checkPlacedStair).
        if (fits && f >= 2 && !headroomFits((2 * (n / f) - 1) * (s.rise / n), s.headroom)) fits = false;
        if (!fits) { p.fault = StairFault::DoesNotFit; p.risers = 0; return p; }
        switchback = true;
    }
    const int base = n / f, extra = n % f;
    for (int i = 0; i < f; ++i) p.flights[i].risers = base + (i < extra ? 1 : 0);
    stair_detail::placeFlights(p, s, f, switchback);
    return p;
}

// Checks a placed stair's flights against the spec's rules (riser band, flight length, plan run, headroom) with
// layoutStair's compares, and lays them out as layoutStair would. The spec's rise, run and width are not read; the
// stair's are. In order: the spec, the flight count and each flight's bound (BadSpec), the rise (NoRise) and run
// (NoRun), each flight's risers (NoFlights, FlightTooLong), the riser (RiserOutOfBand), the plan (DoesNotFit), and
// for a switchback the headroom (Headroom): by levels from three flights (ruling 22234 pt 5), the least of
// (risers[k] + risers[k + 1] - 1) * riser over k = 0..f-2, which reads the bottom landing under flight 2 and the
// upper floor over flight f-2; and at even f the top flight (ruling 23026 pt 3). At even f the upper floor's edge lies
// over flight f-2's tread r[f-2] - r[f-1] when r[f-1] <= r[f-2], which leaves 2 * r[f-1] - 1 risers.
inline StairPlan checkPlacedStair(const PlacedStair& ps, const StairSpec& s) {
    StairPlan p;
    p.tread = s.tread;
    p.width = ps.width;
    const int f = ps.flightCount;
    bool bad = !std::isfinite(ps.rise) || !std::isfinite(ps.run) || !std::isfinite(ps.width) ||
               stair_detail::specBad(s) || f < 1 || f > PlacedStair::kMaxFlights || (ps.switchback && f < 2);
    for (int i = 0; !bad && i < f; ++i) bad = ps.risers[i] > StairSpec::kMaxPerFlight;
    if (bad) { p.fault = StairFault::BadSpec; return p; }
    const double rise = std::fabs(ps.rise);
    if (!(rise > 0.0)) { p.fault = StairFault::NoRise; return p; }
    if (!(ps.run > 0.0)) { p.fault = StairFault::NoRun; return p; }
    int n = 0, longest = 0;
    for (int i = 0; i < f; ++i) {
        const int r = ps.risers[i];
        if (r < 1) { p.fault = StairFault::NoFlights; return p; }
        if (r > s.maxPerFlight) { p.fault = StairFault::FlightTooLong; return p; }
        n += r; // at most 64 * 1024
        longest = r > longest ? r : longest;
    }
    if (!riserCountFits(rise, static_cast<double>(n), s)) { p.fault = StairFault::RiserOutOfBand; return p; }
    p.risers = n;
    p.riser = rise / n;
    const double plan = ps.switchback ? switchbackPlan(longest, f, s) : straightPlan(n, f, s);
    if (!planFits(plan, ps.run)) { p.fault = StairFault::DoesNotFit; return p; }
    if (ps.switchback) {
        int least = 0; // 0: nothing reads
        for (int k = 0; f > 2 && k + 1 < f; ++k) {
            const int pair = ps.risers[k] + ps.risers[k + 1];
            least = least == 0 || pair < least ? pair : least;
        }
        // Even f: the upper floor's edge is over flight f-2's (r[f-2] - r[f-1])-th tread (ruling 23026 pt 3).
        if (f % 2 == 0 && ps.risers[f - 1] <= ps.risers[f - 2]) {
            const int top = 2 * ps.risers[f - 1];
            least = least == 0 || top < least ? top : least;
        }
        if (least > 0 && !headroomFits((least - 1) * p.riser, s.headroom)) { p.fault = StairFault::Headroom; return p; }
    }
    for (int i = 0; i < f; ++i) p.flights[i].risers = ps.risers[i];
    stair_detail::placeFlights(p, s, f, ps.switchback);
    return p;
}

// ---- the route graph ----------------------------------------------------------------------------------------
class VerticalGraph {
public:
    static constexpr std::size_t kMaxNodes = 512, kMaxLinks = 1024, kMaxPoints = 2048, kMaxFlightPool = 2048;
    static constexpr double kMaxCoord = 1.0e6; // |x|, |y|, |z| of a node or waypoint (m); beyond it BadPosition

    // Each returns the new index, or -1 when full (or a link's ends are not nodes).
    int addNode(const VNode& n) {
        if (nodeCount_ >= kMaxNodes) return -1;
        nodes_[nodeCount_] = n;
        return static_cast<int>(nodeCount_++);
    }
    int addLink(int a, int b, VLinkKind kind, bool groundPath = false) {
        if (linkCount_ >= kMaxLinks || a < 0 || b < 0 || static_cast<std::size_t>(a) >= nodeCount_ ||
            static_cast<std::size_t>(b) >= nodeCount_ || a == b) {
            open_ = false; // no waypoint may attach to the link before a failed one
            return -1;
        }
        VLink& l = links_[linkCount_];
        l = VLink{};
        l.a = static_cast<std::uint16_t>(a);
        l.b = static_cast<std::uint16_t>(b);
        l.kind = kind;
        l.groundPath = groundPath;
        l.firstPoint = static_cast<std::uint16_t>(pointCount_);
        l.firstFlight = static_cast<std::uint16_t>(flightCount_);
        open_ = true;
        return static_cast<int>(linkCount_++);
    }
    // Adds a placed flight of `risers` to the last link added (bottom flight first); false when the pool is full or
    // no link is open, as addPoint.
    bool addFlight(std::uint16_t risers) {
        if (!open_ || flightCount_ >= kMaxFlightPool) return false;
        VLink& l = links_[linkCount_ - 1];
        if (static_cast<std::size_t>(l.firstFlight) + l.flightCount != flightCount_) return false;
        flights_[flightCount_++] = risers;
        ++l.flightCount;
        return true;
    }
    // Flight k of link i's placed flights (k < its flightCount); 0 past the flights added to the pool.
    std::uint16_t flightRisers(std::size_t i, std::size_t k) const {
        const std::size_t at = static_cast<std::size_t>(links_[i].firstFlight) + k;
        return at < flightCount_ ? flights_[at] : std::uint16_t{0};
    }
    // Adds a plan waypoint to the last link added; false when full or no link is open (none added yet, or the last
    // addLink failed: from then until an addLink succeeds).
    bool addPoint(double x, double y) {
        if (!open_ || pointCount_ >= kMaxPoints) return false;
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
    std::uint16_t flights_[kMaxFlightPool] = {};
    std::size_t nodeCount_ = 0, linkCount_ = 0, pointCount_ = 0, flightCount_ = 0;
    bool open_ = false;
};

// ---- the checker --------------------------------------------------------------------------------------------
enum class VFaultKind : std::uint8_t {
    SplitRoutes,      // rule 1: a node outside node 0's follower component
    LeadOnlyAlone,    // rule 1: a lead-only link whose ends no follower way joins
    DeadEnd,          // rule 2
    WalkTooSteep,     // rule 3: no longer raised (a steep walk over the step-up is StepNoAid or StepNoRiserFits since
                      // ruling 22234); kept so the kinds keep their order
    BridgeTooSteep,   // rule 3
    StairNoFit,       // rule 3: no riser count in range for the stair's rise, or too many risers (value: the rise);
                      // placed flights: a bad flight count, a flight of no risers or over the flight length, or the
                      // riser out of band (value: the StairFault, as a number)
    StairDoesNotFit,  // rule 3: the stair does not lay out in its run (or has none) (value: the run); placed flights:
                      // the plan over the run, or the headroom (value: the StairFault, as a number)
    StairNoRun,       // rule 3: a stair with placed flights and no stairRun (value: the stairRun)
    StepNoAid,        // rule 3: a walk over the step-up and the walk grade with no step aid (value: the rise, m)
    StepNoRiserFits,  // rules 3 and 4: a step over the limit on risers no riser count fits (value: the step, m)
    GroundGap,        // rule 4: an end more than the gap off the ground with no step aid (value: the gap)
    GroundNotFollowed,// rule 4: neither Follow nor Bench holds (value: the worst 10 m rise, else the worst 1 m rise,
                      // m; under 10 m: the even grade)
    NoGround,         // rule 4: a ground path with no valid grid
    OffGrid,          // rule 4: a ground path vertex off the grid (value: the vertex, 0 = node a)
    GroundSampleCap,  // rule 4: over kMaxGroundSamples samples (value: the count) or a 10 m stretch over
                      // kWindowSamples (value: -1); the path is not judged
    LeadUnmeasured,   // envelope: that move's range is not measured
    LeadOutOfRange,   // envelope: the move height is outside the range
    LeadWrongTop,     // envelope: a vault onto a deep top or a climb onto a thin one
    DropUpward,       // envelope: a drop that does not go down
    LeadTopUnknown,   // envelope: a vault or climb with no top depth
    BadPosition,      // a node (index: the node, value 0) or a link's waypoint (index: the link, value 1) not finite
                      // or beyond kMaxCoord, or a link's stairRun neither -1 nor finite and >= 0 (index: the link,
                      // value 2)
    BadSpec,          // the limits, the envelope or the stair spec cannot be checked (index 0); nothing else is
                      // checked
};

// The rule 4 option a ground path passed: Follow (the ground's 10 m and 1 m rises hold; drape it) or Bench (build
// the even-grade chord). Follow when both hold.
enum class VGroundOption : std::uint8_t { None, Follow, Bench };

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
    VGroundOption ground[VerticalGraph::kMaxLinks] = {}; // per link; None unless a ground path passed rule 4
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

// The highest less the lowest z over the samples at most `span` behind the newest (inclusive), on a ring of the
// last kWindowSamples samples: monotonic queues of ring slots, so each sample costs O(1) amortised.
struct WindowRange {
    static constexpr std::size_t kCap = VerticalLimits::kWindowSamples;
    double span = 0.0;
    std::uint16_t hiQ[kCap], loQ[kCap];
    std::uint32_t hiH = 0, hiT = 0, loH = 0, loT = 0;
    // The rise over the window's samples and one more ground height z (a window end between samples).
    double withEnd(double z, const double* rz) const {
        return std::fmax(rz[hiQ[hiH % kCap]], z) - std::fmin(rz[loQ[loH % kCap]], z);
    }
    // Drops the samples now further than span behind d.
    void evict(double d, const double* rd) {
        while (hiH != hiT && rd[hiQ[hiH % kCap]] < d - span - 1e-9) ++hiH;
        while (loH != loT && rd[loQ[loH % kCap]] < d - span - 1e-9) ++loH;
    }
    double push(std::uint16_t slot, const double* rz) {
        const double z = rz[slot];
        while (hiH != hiT && rz[hiQ[(hiT - 1) % kCap]] <= z) --hiT;
        hiQ[hiT++ % kCap] = slot;
        while (loH != loT && rz[loQ[(loT - 1) % kCap]] >= z) --loT;
        loQ[loT++ % kCap] = slot;
        return rz[hiQ[hiH % kCap]] - rz[loQ[loH % kCap]];
    }
};

// A point at a distance along a ground path, for distances that only grow: O(1) amortised over the walk.
struct PathCursor {
    const VerticalGraph* g = nullptr;
    std::size_t li = 0, legs = 0, leg = 0;
    double s = 0.0, len = 0.0;
    VPoint p{}, q{};
    void start(const VerticalGraph& graph, std::size_t link, std::size_t legCount) {
        g = &graph;
        li = link;
        legs = legCount;
        p = g->vertex(li, 0);
        q = g->vertex(li, 1);
        len = std::hypot(q.x - p.x, q.y - p.y);
    }
    // The ground under the path at distance d (clamped to the path).
    double ground(double d, const GroundGrid& grid) {
        while (leg + 1 < legs && d > s + len) {
            s += len;
            ++leg;
            p = q;
            q = g->vertex(li, leg + 1);
            len = std::hypot(q.x - p.x, q.y - p.y);
        }
        const double u = len > 0.0 ? std::fmin(std::fmax((d - s) / len, 0.0), 1.0) : 0.0;
        return grid.at(p.x + u * (q.x - p.x), p.y + u * (q.y - p.y));
    }
};

// The grid lines strictly between grid coordinates a and b (a count, in a double: no cast).
inline double linesBetween(double a, double b) {
    const double lo = std::fmin(a, b), hi = std::fmax(a, b);
    return std::fmax(std::ceil(hi) - std::floor(lo) - 1.0, 0.0);
}

// A step of h m over the limit with this aid under it: 0 when a ramp is under it or a riser count fits it (some k
// from 1 to the flight length with riserLo * k <= h <= riserHi * k, in count space as layoutStair counts); 1 with no
// aid; 2 with risers and no count that fits.
inline int stepAidFault(double h, VStepAid aid, const StairSpec& s) {
    if (aid == VStepAid::Ramp) return 0;
    if (aid != VStepAid::Risers) return 1;
    double lo = 0.0, hi = 0.0;
    stair_detail::riserCountRange(h, s, lo, hi);
    lo = std::fmax(lo, 1.0);
    hi = std::fmin(hi, static_cast<double>(s.maxPerFlight));
    return lo <= hi ? 0 : 2;
}

// Rule 4 on one ground path (rulings 18270 pt 3.1 and 19026 pts 3 and 5). In order: every vertex on the grid, the
// sample count as a double against the cap, then the walk. Samples, in order of distance along the path: n + 1
// fixed ones evenly spaced (n = ceil(length / step)), every grid-line crossing and every waypoint. Each feeds the
// cut/fill, the end gaps and the 10 m and 1 m windows. Each window also reads the ground exactly one window length
// behind each sample and ahead of it (ruling 19439 pt 3); those heights are compared, not stored, so the sample
// count and the ring are as before.
inline void checkGroundPath(const VerticalGraph& g, std::size_t li, const GroundGrid& grid, const VerticalLimits& lim,
                            const StairSpec& stair, VerticalReport& r) {
    const VLink& l = g.link(li);
    const std::size_t legs = l.pointCount + 1u;
    for (std::size_t k = 0; k <= legs; ++k) {
        const VPoint v = g.vertex(li, k);
        if (!grid.covers(v.x, v.y)) { r.add(VFaultKind::OffGrid, li, static_cast<double>(k)); return; }
    }
    const double total = g.planLength(li);
    const double fixedN = std::ceil(total / lim.sampleStep - 1e-9);
    double count = fixedN + 1.0 + static_cast<double>(l.pointCount);
    for (std::size_t k = 0; k < legs; ++k) {
        const VPoint p = g.vertex(li, k), q = g.vertex(li, k + 1);
        count += linesBetween((p.x - grid.x0) / grid.cell, (q.x - grid.x0) / grid.cell) +
                 linesBetween((p.y - grid.y0) / grid.cell, (q.y - grid.y0) / grid.cell);
    }
    if (!(count <= VerticalLimits::kMaxGroundSamples) || !(fixedN >= 0.0)) {
        r.add(VFaultKind::GroundSampleCap, li, count);
        return;
    }
    const std::size_t n = static_cast<std::size_t>(fixedN); // guarded above: finite, 0..kMaxGroundSamples
    const double step = n > 0 ? total / static_cast<double>(n) : 0.0;
    const VNode& A = g.node(l.a);
    const VNode& B = g.node(l.b);
    const bool hasWindow = total >= lim.groundWindow - 1e-9;

    double rd[WindowRange::kCap], rz[WindowRange::kCap];
    WindowRange w10, w1;
    w10.span = lim.groundWindow;
    w1.span = lim.stepWindow;
    std::uint32_t serial = 0, oldest = 0; // samples taken; the oldest still in the 10 m window
    std::uint32_t ahead10 = 0, ahead1 = 0; // the next sample whose window end ahead is still to be read
    PathCursor back10, back1, fwd10, fwd1;  // the window ends behind the newest sample and ahead of older ones
    back10.start(g, li, legs);
    back1.start(g, li, legs);
    fwd10.start(g, li, legs);
    fwd1.start(g, li, legs);
    double cutFill = 0.0, rise10 = 0.0, rise1 = 0.0, firstZ = 0.0, lastZ = 0.0;
    bool dense = false;
    // The windows that start at a sample and end before distance `upto`: the samples in each and the ground at its
    // end. Run before a sample further on is taken, so each window holds exactly the samples up to its end. The
    // last sample is the path's end, so a window still unread after it ends there and is read from behind.
    const auto ahead = [&](WindowRange& w, std::uint32_t& next, PathCursor& c, double& rise, double upto) {
        while (next < serial) {
            const double e = rd[next % WindowRange::kCap] + w.span;
            if (!(e < upto)) return; // upto is at most the path's end
            ++next;
            w.evict(e, rd);
            rise = std::fmax(rise, w.withEnd(c.ground(e, grid), rz));
        }
    };
    const auto sample = [&](double d, double x, double y) {
        ahead(w10, ahead10, fwd10, rise10, d - 1e-9);
        ahead(w1, ahead1, fwd1, rise1, d - 1e-9);
        const std::uint32_t slot = serial % static_cast<std::uint32_t>(WindowRange::kCap);
        // The 10 m window spans the 1 m one; the ring holds every sample in it, or the stretch is too dense.
        while (oldest < serial && rd[oldest % WindowRange::kCap] < d - w10.span - 1e-9) ++oldest;
        if (serial - oldest >= WindowRange::kCap) { dense = true; return; }
        w10.evict(d, rd);
        w1.evict(d, rd);
        const double gz = grid.at(x, y);
        rd[slot] = d;
        rz[slot] = gz;
        ++serial;
        if (serial == 1) firstZ = gz;
        lastZ = gz;
        const double pathZ = total > 0.0 ? A.z + (B.z - A.z) * d / total : A.z;
        cutFill = std::fmax(cutFill, std::fabs(pathZ - gz));
        rise10 = std::fmax(rise10, w10.push(static_cast<std::uint16_t>(slot), rz));
        rise1 = std::fmax(rise1, w1.push(static_cast<std::uint16_t>(slot), rz));
        // The windows that end at this sample: their samples and the ground exactly one length behind it.
        if (d >= w10.span - 1e-9) rise10 = std::fmax(rise10, w10.withEnd(back10.ground(d - w10.span, grid), rz));
        if (d >= w1.span - 1e-9) rise1 = std::fmax(rise1, w1.withEnd(back1.ground(d - w1.span, grid), rz));
    };
    std::size_t k = 0; // the next fixed sample
    double s = 0.0;    // the leg's start, along the path
    for (std::size_t leg = 0; leg < legs && !dense; ++leg) {
        const VPoint p = g.vertex(li, leg), q = g.vertex(li, leg + 1);
        const double len = std::hypot(q.x - p.x, q.y - p.y);
        const bool last = leg + 1 == legs;
        const double fx0 = (p.x - grid.x0) / grid.cell, fx1 = (q.x - grid.x0) / grid.cell;
        const double fy0 = (p.y - grid.y0) / grid.cell, fy1 = (q.y - grid.y0) / grid.cell;
        const double dx = fx1 > fx0 ? 1.0 : -1.0, dy = fy1 > fy0 ? 1.0 : -1.0;
        double lx = fx1 > fx0 ? std::floor(fx0) + 1.0 : std::ceil(fx0) - 1.0; // the next x grid line
        double ly = fy1 > fy0 ? std::floor(fy0) + 1.0 : std::ceil(fy0) - 1.0;
        const auto lineU = [](double line, double a0, double a1, double dir) {
            return a1 != a0 && (dir > 0.0 ? line < a1 : line > a1) ? (line - a0) / (a1 - a0) : 2.0;
        };
        while (!dense) {
            double uf = 2.0, fd = 0.0; // the next fixed sample on this leg (the last leg takes the rest)
            if (k <= n) {
                fd = k == n ? total : step * static_cast<double>(k);
                if (last || fd < s + len) uf = len > 0.0 ? std::fmin(std::fmax((fd - s) / len, 0.0), 1.0) : 0.0;
            }
            const double ux = lineU(lx, fx0, fx1, dx), uy = lineU(ly, fy0, fy1, dy);
            const double u = std::fmin(uf, std::fmin(ux, uy));
            if (u > 1.0) break;
            sample(u == uf ? fd : s + u * len, p.x + u * (q.x - p.x), p.y + u * (q.y - p.y));
            if (u == uf) ++k;
            else if (u == ux) lx += dx;
            else ly += dy;
        }
        if (!last && !dense) sample(s + len, q.x, q.y); // the waypoint
        s += len;
    }
    if (dense) { r.add(VFaultKind::GroundSampleCap, li, -1.0); return; }
    const double grade = total > 0.0 ? std::fabs(B.z - A.z) / total : 0.0;
    // Each end on its own: within the gap, or a step aid under it (ruling 22234 pt 6); the larger failing end is
    // reported.
    const double gaps[2] = {std::fabs(A.z - firstZ), std::fabs(B.z - lastZ)};
    int endFault = 0;
    double failGap = -1.0;
    for (const double gap : gaps) {
        if (!(gap > lim.groundGap + 1e-9)) continue;
        const int f = stepAidFault(gap, l.stepAid, stair);
        if (f != 0 && gap > failGap) { failGap = gap; endFault = f; }
    }
    const double riseLimit = lim.groundGrade * lim.groundWindow;
    const bool follow = hasWindow && rise10 <= riseLimit + 1e-9 && rise1 <= lim.followRise1 + 1e-9;
    const bool bench = grade <= lim.groundGrade + 1e-9 && cutFill <= lim.benchCutFill + 1e-9;
    if (endFault != 0) r.add(endFault == 1 ? VFaultKind::GroundGap : VFaultKind::StepNoRiserFits, li, failGap);
    else if (follow) r.ground[li] = VGroundOption::Follow;
    else if (bench) r.ground[li] = VGroundOption::Bench;
    else r.add(VFaultKind::GroundNotFollowed, li, !hasWindow ? grade : (rise10 > riseLimit + 1e-9 ? rise10 : rise1));
}

// Finite and within kMaxCoord of the origin (a NaN fails every compare).
inline bool finite3(double x, double y, double z) {
    const double m = VerticalGraph::kMaxCoord;
    return std::fabs(x) <= m && std::fabs(y) <= m && std::fabs(z) <= m;
}
} // namespace vertical_detail

// Checks rules 1-4 and the lead-only envelope. Stairs lay out from `stair` with each link's rise and run (its width
// and headroom: the defaults, as the graph holds none). Load-time, no allocation; fixed storage on the stack. The
// data is about 62 KB, and a placed stair's check adds one more stair layout, 5 KB, not measured (measured: the
// report and a stair layout, 5 KB each; the union-find and position flags,
// 2.5 KB; the ground check's two 16 KB sample rings and two 8 KB window queues, 48 KB). Measured frames: this
// check and the ground check together take about 80 KB in an MSVC Debug build.
inline VerticalReport checkVerticalRoutes(const VerticalGraph& g, const GroundGrid& grid, const LeadEnvelope& env,
                                          const VerticalLimits& lim = VerticalLimits{},
                                          const StairSpec& stair = StairSpec{}) {
    VerticalReport r;
    r.nodes = g.nodeCount();
    r.links = g.linkCount();
    {
        StairSpec probe = stair; // the stair spec alone, at a rise and run that lay out under any sane spec
        probe.rise = 1.0;
        probe.run = 1000.0;
        const bool limitsOk = std::isfinite(lim.stepUp) && std::isfinite(lim.walkGrade) && std::isfinite(lim.bridgeGrade) &&
                              std::isfinite(lim.groundGap) && std::isfinite(lim.groundGrade) &&
                              std::isfinite(lim.benchCutFill) && lim.groundWindow > 0.0 && std::isfinite(lim.groundWindow) &&
                              lim.sampleStep >= 0.01 && lim.sampleStep <= 1.0 && // the rule's step is at most 1 m
                              lim.stepWindow > 0.0 && lim.stepWindow <= lim.groundWindow && std::isfinite(lim.followRise1);
        const auto rangeOk = [](const VRange& v) { return std::isfinite(v.lo) && std::isfinite(v.hi); };
        const bool envOk = rangeOk(env.vault) && rangeOk(env.climb) && rangeOk(env.catchUp) && rangeOk(env.drop) &&
                           std::isfinite(env.standDepth);
        if (!limitsOk || !envOk || layoutStair(probe).fault == StairFault::BadSpec) {
            r.add(VFaultKind::BadSpec, 0, 0.0);
            return r;
        }
    }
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
    // Positions: a node or waypoint not finite is a fault, and the links it touches are not judged further.
    bool badNode[VerticalGraph::kMaxNodes];
    for (std::size_t i = 0; i < r.nodes; ++i) {
        const VNode& v = g.node(i);
        badNode[i] = !vertical_detail::finite3(v.x, v.y, v.z);
        if (badNode[i]) r.add(VFaultKind::BadPosition, i, 0.0);
    }
    // Rules 3 and 4, and the envelope.
    for (std::size_t i = 0; i < r.links; ++i) {
        const VLink& l = g.link(i);
        bool badPoint = false;
        for (std::size_t k = 1; k <= l.pointCount; ++k) {
            const VPoint q = g.vertex(i, k);
            badPoint = badPoint || !vertical_detail::finite3(q.x, q.y, 0.0);
        }
        if (badPoint) r.add(VFaultKind::BadPosition, i, 1.0);
        // stairRun: -1 is not given; any other value must be finite and >= 0 (ruling 22234 pt 3).
        const bool badRun = l.stairRun != -1.0 && !(l.stairRun >= 0.0 && std::isfinite(l.stairRun));
        if (badRun) r.add(VFaultKind::BadPosition, i, 2.0);
        if (badPoint || badRun || badNode[l.a] || badNode[l.b]) continue;
        const double rise = g.rise(i), run = g.planLength(i);
        const double grade = run > 0.0 ? std::fabs(rise) / run : (rise == 0.0 ? 0.0 : INFINITY);
        switch (l.kind) {
        case VLinkKind::Walk:
            // Over the step-up and the walk grade: a riser count or ramp under it, else a fault (ruling 22006 pt 4).
            if (std::fabs(rise) > lim.stepUp + 1e-9 && grade > lim.walkGrade + 1e-9) {
                const int f = vertical_detail::stepAidFault(std::fabs(rise), l.stepAid, stair);
                if (f != 0) r.add(f == 1 ? VFaultKind::StepNoAid : VFaultKind::StepNoRiserFits, i, std::fabs(rise));
            }
            if (l.groundPath) {
                if (!grid.valid()) r.add(VFaultKind::NoGround, i, 0.0);
                else vertical_detail::checkGroundPath(g, i, grid, lim, stair, r);
            }
            break;
        case VLinkKind::Bridge:
            if (grade > lim.bridgeGrade + 1e-9) r.add(VFaultKind::BridgeTooSteep, i, grade);
            break;
        case VLinkKind::Stair: {
            if (l.flightCount > 0) {
                // Placed flights: checked as placed, in the run given (ruling 22234 pt 3); no split is picked.
                if (l.stairRun == -1.0) { r.add(VFaultKind::StairNoRun, i, l.stairRun); break; }
                PlacedStair ps;
                ps.rise = rise;
                ps.run = l.stairRun;
                ps.width = stair.width;
                ps.switchback = l.switchback;
                ps.flightCount = l.flightCount; // over kMaxFlights is BadSpec
                const int nf = l.flightCount < PlacedStair::kMaxFlights ? l.flightCount : PlacedStair::kMaxFlights;
                for (int k = 0; k < nf; ++k) ps.risers[k] = g.flightRisers(i, static_cast<std::size_t>(k));
                const StairFault f = checkPlacedStair(ps, stair).fault;
                if (f == StairFault::DoesNotFit || f == StairFault::NoRun || f == StairFault::Headroom)
                    r.add(VFaultKind::StairDoesNotFit, i, static_cast<double>(f));
                else if (f != StairFault::None)
                    r.add(VFaultKind::StairNoFit, i, static_cast<double>(f));
                break;
            }
            StairSpec s = stair;
            s.rise = std::fabs(rise);
            s.run = l.stairRun >= 0.0 ? l.stairRun : run; // no placed flights: the node run unless a run is given
            const StairPlan p = layoutStair(s);
            if (p.fault == StairFault::NoRiserFits || p.fault == StairFault::NoRise || p.fault == StairFault::TooManyRisers)
                r.add(VFaultKind::StairNoFit, i, s.rise);
            else if (p.fault == StairFault::DoesNotFit || p.fault == StairFault::NoRun)
                r.add(VFaultKind::StairDoesNotFit, i, s.run);
            break;
        }
        default: {
            const VRange& rg = env.range(l.kind);
            const double h = l.moveHeight >= 0.0 ? l.moveHeight : std::fabs(rise);
            if (l.kind == VLinkKind::Drop && !(rise < 0.0)) r.add(VFaultKind::DropUpward, i, rise);
            if (!(rg.hi > 0.0)) r.add(VFaultKind::LeadUnmeasured, i, h);
            else if (h < rg.lo - 1e-9 || h > rg.hi + 1e-9) r.add(VFaultKind::LeadOutOfRange, i, h);
            const bool needsTop = l.kind == VLinkKind::Vault || l.kind == VLinkKind::Climb;
            if (needsTop && !(l.topDepth >= 0.0)) r.add(VFaultKind::LeadTopUnknown, i, l.topDepth);
            else if ((l.kind == VLinkKind::Vault && l.topDepth >= env.standDepth) ||
                     (l.kind == VLinkKind::Climb && l.topDepth < env.standDepth))
                r.add(VFaultKind::LeadWrongTop, i, l.topDepth);
            break;
        }
        }
    }
    return r;
}

} // namespace ftcore
