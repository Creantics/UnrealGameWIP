// Vertical travel routes: the route checker (rules 1-4, the lead envelope) and the stair layout.
// Synthetic graphs only.
#include "AllocCounter.h"
#include "ftcore/VerticalRoutes.h"

#include <doctest/doctest.h>

#include <climits>
#include <cmath>
#include <cstddef>
#include <initializer_list>

using namespace ftcore;

namespace {

// Clears a graph in place. In an MSVC Debug build each `g = VerticalGraph{}` in a test body keeps its own ~80 KB
// temporary in that test's frame; here the temporary lives in this short frame only.
void freshGraph(VerticalGraph& x) { x = VerticalGraph{}; }

LeadEnvelope measuredEnvelope() {
    LeadEnvelope e;
    e.vault = {0.5, 1.0};
    e.climb = {1.0, 2.2};
    e.catchUp = {1.5, 3.0};
    e.drop = {0.0, 2.5};
    return e;
}

// A flat ground grid, 64 m square at 1 m.
struct FlatGround {
    float z[64 * 64];
    GroundGrid grid;
    explicit FlatGround(float h = 0.0f) {
        for (float& v : z) v = h;
        grid.x0 = 0.0;
        grid.y0 = 0.0;
        grid.cell = 1.0;
        grid.w = 64;
        grid.h = 64;
        grid.z = z;
    }
};

// A ground that rises along x by `grade` (z = grade * x).
struct SlopeGround {
    float z[64 * 64];
    GroundGrid grid;
    explicit SlopeGround(double grade) {
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = static_cast<float>(grade * i);
        grid.x0 = 0.0;
        grid.y0 = 0.0;
        grid.cell = 1.0;
        grid.w = 64;
        grid.h = 64;
        grid.z = z;
    }
};

// A square ring of four plain nodes joined by walks (one loop), on flat ground at z = 0.
void ring(VerticalGraph& g, double side = 20.0) {
    g.addNode({0, 0, 0});
    g.addNode({side, 0, 0});
    g.addNode({side, side, 0});
    g.addNode({0, side, 0});
    for (int i = 0; i < 4; ++i) g.addLink(i, (i + 1) % 4, VLinkKind::Walk, true);
}

// The sample steps every rule 4 case of ruling 19026 pt 5 runs at.
constexpr double kSteps[] = {1.0, 0.5, 0.25, 0.01};

// Two parallel ground walks from a to b (a loop, so rules 1 and 2 hold), checked at sample step `step`.
VerticalReport walkPair(const GroundGrid& grid, VNode a, VNode b, double step) {
    static VerticalGraph g;
    freshGraph(g);
    g.addNode(a);
    g.addNode(b);
    g.addLink(0, 1, VLinkKind::Walk, true);
    g.addLink(0, 1, VLinkKind::Walk, true);
    VerticalLimits lim;
    lim.sampleStep = step;
    return checkVerticalRoutes(g, grid, measuredEnvelope(), lim);
}

// A 64 x 64 grid at `cell` from the origin, heights from f(i, j).
template <class F> GroundGrid fillGrid(float* z, double cell, F f) {
    for (int j = 0; j < 64; ++j)
        for (int i = 0; i < 64; ++i) z[j * 64 + i] = static_cast<float>(f(i, j));
    GroundGrid gr;
    gr.cell = cell;
    gr.w = gr.h = 64;
    gr.z = z;
    return gr;
}

} // namespace

TEST_CASE("vertical routes: a closed ring of ground walks passes, one loop") {
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    static FlatGround ground;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    CHECK(r.nodes == 4);
    CHECK(r.followerLinks == 4);
    CHECK(r.components == 1);
    CHECK(r.independentLoops == 1);
}

TEST_CASE("vertical routes rule 1: a lead-only link as the only way splits the routes") {
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    // A roof pair (a lookout and its partner) reached only by a climb from the ring.
    const int r0 = g.addNode({30, 0, 2.0});
    const int r1 = g.addNode({30, 10, 2.0});
    g.addLink(r0, r1, VLinkKind::Bridge);
    g.addLink(r1, r0, VLinkKind::Bridge); // two decks, so neither roof node is a dead end
    const int climb = g.addLink(1, r0, VLinkKind::Climb);
    static FlatGround ground;
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::SplitRoutes) == 2);
    CHECK(r.count(VFaultKind::LeadOnlyAlone) == 1);
    CHECK(r.components == 2);
    CHECK(r.faults[r.faultCount - 1].index == climb); // the last fault: the climb is the only way up
    // Add a stair beside the climb: now the climb is a shortcut and rule 1 holds.
    g.addLink(1, r0, VLinkKind::Stair);
    g.link(static_cast<std::size_t>(climb)).moveHeight = 2.0;
    g.link(static_cast<std::size_t>(climb)).topDepth = 1.0;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::SplitRoutes) == 0);
    CHECK(r.count(VFaultKind::LeadOnlyAlone) == 0);
    CHECK(r.components == 1);
    CHECK(r.pass());
}

TEST_CASE("vertical routes rule 2: dead ends, lookouts and onward ends") {
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    const int spur = g.addNode({0, -10, 0});
    g.addLink(0, spur, VLinkKind::Walk);
    static FlatGround ground;
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::DeadEnd) == 1);
    CHECK(r.faults[0].index == spur);
    CHECK(r.faults[0].value == doctest::Approx(1.0));

    static VerticalGraph h;
    freshGraph(h);
    ring(h);
    h.addNode({0, -10, 0, VNodeTag::Lookout});
    h.addLink(0, 4, VLinkKind::Walk);
    h.addNode({20, -10, 0, VNodeTag::Onward});
    h.addLink(1, 5, VLinkKind::Walk);
    r = checkVerticalRoutes(h, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    CHECK(r.independentLoops == 1);

    // A lead-only link does not count toward the degree.
    static VerticalGraph k;
    freshGraph(k);
    ring(k);
    k.addNode({10, 10, 0.8});
    k.addLink(0, 4, VLinkKind::Walk);
    k.link(static_cast<std::size_t>(k.addLink(2, 4, VLinkKind::Vault))).moveHeight = 0.8;
    r = checkVerticalRoutes(k, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::DeadEnd) == 1);
}

TEST_CASE("vertical routes rule 3: walk, bridge and stair grades") {
    static FlatGround ground;
    static VerticalGraph g;
    // A rise over the step-up (0.25 m, ruling 18270 pt 4.4) passes at 14 % or less; over it, it needs a step aid.
    freshGraph(g);
    ring(g);
    const int up = g.addNode({20, -4, 0.4}); // 0.4 m over 4 m: over the step-up, at 10 %
    g.addLink(1, up, VLinkKind::Walk);
    g.addLink(up, 1, VLinkKind::Walk);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());

    freshGraph(g);
    ring(g);
    const int hi = g.addNode({20, -10, 1.5}); // 1.5 m over 10 m = 15 %, no step aid
    const int steep = g.addLink(1, hi, VLinkKind::Walk);
    g.addLink(hi, 2, VLinkKind::Stair);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StepNoAid) == 1);
    CHECK(r.count(VFaultKind::WalkTooSteep) == 0); // no longer raised (ruling 22234)
    CHECK(r.faults[0].index == steep);
    CHECK(r.faults[0].value == doctest::Approx(1.5));
    // The same walk with risers under it (9 of 0.167) or a ramp passes.
    g.link(static_cast<std::size_t>(steep)).stepAid = VStepAid::Risers;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());
    g.link(static_cast<std::size_t>(steep)).stepAid = VStepAid::Ramp;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());

    freshGraph(g);
    ring(g);
    const int at14 = g.addNode({20, -10, 1.4}); // exactly 14 %
    g.addLink(1, at14, VLinkKind::Walk);
    g.addLink(at14, 2, VLinkKind::Stair);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());

    // Bridges: 8 % passes, 9 % fails.
    freshGraph(g);
    ring(g);
    const int b8 = g.addNode({20, -10, 0.8});
    g.addLink(1, b8, VLinkKind::Bridge);
    g.addLink(b8, 0, VLinkKind::Bridge); // 0.8 over about 22.4 m
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::BridgeTooSteep) == 0);
    const int b9n = g.addNode({0, -10, 0.9});
    g.addLink(0, b9n, VLinkKind::Bridge); // 0.9 over 10 m = 9 %
    g.addLink(b9n, b8, VLinkKind::Walk);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::BridgeTooSteep) == 1);

    // Stairs: a 0.2 m rise has no riser count in 0.15-0.17.
    freshGraph(g);
    ring(g);
    const int s = g.addNode({20, -3, 0.2});
    const int bad = g.addLink(1, s, VLinkKind::Stair);
    g.addLink(s, 1, VLinkKind::Walk);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairNoFit) == 1);
    CHECK(r.faults[0].index == bad);
}

TEST_CASE("vertical routes rule 4: a ground path follows the ground") {
    static VerticalGraph g;
    // Ends off the ground.
    {
        static FlatGround ground;
        freshGraph(g);
        ring(g);
        const int n = g.addNode({30, 10, 0.6});
        const int lifted = g.addLink(1, n, VLinkKind::Walk, true);
        g.addLink(n, 0, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        REQUIRE(r.count(VFaultKind::GroundGap) == 1);
        CHECK(r.faults[0].index == lifted);
        CHECK(r.faults[0].value == doctest::Approx(0.6));
    }
    // A 10 % slope followed exactly passes; a 20 % slope fails on the window grade unless benched.
    {
        static SlopeGround s10(0.10);
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 4.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, s10.grid, measuredEnvelope());
        CHECK(r.pass());
    }
    {
        static SlopeGround s20(0.20);
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 8.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Stair);
        const VerticalReport r = checkVerticalRoutes(g, s20.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::StepNoAid) == 1);
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 1);
        CHECK(r.faults[1].value == doctest::Approx(2.0).epsilon(0.01)); // the worst 10 m rise (ruling 19026 pt 5)
    }
    // Knolls under a level path: the ground grade, a bench, and neither.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) {
                const int d = i < 20 ? i - 10 : 30 - i; // a tent from x 10 to 30, peak 1.4 m at x 20
                z[j * 64 + i] = static_cast<float>(d > 0 ? 0.14 * d : 0.0);
            }
        GroundGrid knoll;
        knoll.w = knoll.h = 64;
        knoll.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, knoll, measuredEnvelope());
        CHECK(r.pass()); // 14 % over every 10 m at most, and within 1.5 m

        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) {
                const int d = (i - 12) < (36 - i) ? i - 12 : 36 - i; // 20 % ramps to a 1.5 m plateau
                z[j * 64 + i] = static_cast<float>(d > 0 ? (0.2 * d < 1.5 ? 0.2 * d : 1.5) : 0.0);
            }
        r = checkVerticalRoutes(g, knoll, measuredEnvelope());
        CHECK(r.pass()); // 15 % over x 10-20 fails the ground grade, but the level path is within 1.5 m: a bench

        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) {
                const int d = i < 20 ? i - 10 : 30 - i; // 20 % over x 10-20, peak 2.0 m
                z[j * 64 + i] = static_cast<float>(d > 0 ? 0.2 * d : 0.0);
            }
        r = checkVerticalRoutes(g, knoll, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundNotFollowed) == 2); // cut 2.0 m: no bench either
    }
    // Waypoints: a path bending around the knoll follows flat ground and passes.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i > 10 && i < 30 && j < 20) ? 3.0f : 0.0f;
        GroundGrid block;
        block.w = block.h = 64;
        block.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, block, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundNotFollowed) == 1);
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(g.addPoint(5, 30));
        CHECK(g.addPoint(35, 30));
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(g.addPoint(5, 35));
        CHECK(g.addPoint(35, 35));
        r = checkVerticalRoutes(g, block, measuredEnvelope());
        CHECK(r.pass());
        CHECK(g.planLength(0) == doctest::Approx(2 * std::hypot(5.0, 20.0) + 30.0));
    }
    // Under 10 m there is no window: a short path passes only as a bench (ruling 18270 pt 3.1). A level 8 m path
    // over a 3 m ridge faults; over a 1.4 m ridge it is a bench and passes.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i >= 3 && i <= 5) ? 3.0f : 0.0f;
        GroundGrid ridge;
        ridge.w = ridge.h = 64;
        ridge.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({8, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, ridge, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundNotFollowed) == 2);
        CHECK(r.faultCount == 2);
        CHECK(r.faults[0].value == doctest::Approx(0.0)); // the short path's own grade
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i >= 3 && i <= 5) ? 1.4f : 0.0f;
        r = checkVerticalRoutes(g, ridge, measuredEnvelope());
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Bench);
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i >= 3 && i <= 5) ? 1.6f : 0.0f;
        CHECK(checkVerticalRoutes(g, ridge, measuredEnvelope()).count(VFaultKind::GroundNotFollowed) == 2);
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i >= 3 && i <= 5) ? 3.0f : 0.0f;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({4, 10, 0.0}); // ends on the ridge's top
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(checkVerticalRoutes(g, ridge, measuredEnvelope()).count(VFaultKind::GroundGap) == 2);
    }
    // No grid given.
    {
        freshGraph(g);
        ring(g);
        const VerticalReport r = checkVerticalRoutes(g, GroundGrid{}, measuredEnvelope());
        CHECK(r.count(VFaultKind::NoGround) == 4);
    }
}

TEST_CASE("vertical routes: lead-only links against the envelope") {
    static FlatGround ground;
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    const int roof = g.addNode({20, -6, 2.5});
    g.addLink(1, roof, VLinkKind::Stair);
    g.addLink(roof, 1, VLinkKind::Stair);
    const int vaultOk = g.addLink(0, 1, VLinkKind::Vault);
    g.link(static_cast<std::size_t>(vaultOk)).moveHeight = 0.8;
    g.link(static_cast<std::size_t>(vaultOk)).topDepth = 0.3;
    const int catchOk = g.addLink(1, roof, VLinkKind::Catch); // 2.5 m rise, in 1.5-3.0
    const int dropOk = g.addLink(roof, 1, VLinkKind::Drop);   // 2.5 m down, the roll's top
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    (void)catchOk;
    (void)dropOk;

    const int vaultHigh = g.addLink(2, 3, VLinkKind::Vault);
    g.link(static_cast<std::size_t>(vaultHigh)).moveHeight = 1.2;
    const int vaultDeep = g.addLink(2, 3, VLinkKind::Vault);
    g.link(static_cast<std::size_t>(vaultDeep)).moveHeight = 0.7;
    g.link(static_cast<std::size_t>(vaultDeep)).topDepth = 0.9;
    const int dropFar = g.addLink(roof, 0, VLinkKind::Drop);
    g.link(static_cast<std::size_t>(dropFar)).moveHeight = 3.0;
    const int dropUp = g.addLink(1, roof, VLinkKind::Drop);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::LeadOutOfRange) == 2); // vaultHigh, dropFar
    CHECK(r.count(VFaultKind::LeadWrongTop) == 1);
    CHECK(r.count(VFaultKind::DropUpward) == 1);
    CHECK(r.count(VFaultKind::LeadUnmeasured) == 0);
    REQUIRE(r.count(VFaultKind::LeadTopUnknown) == 1); // the high vault has no top depth
    CHECK(r.faultCount == 5);
    bool sawTop = false, sawUp = false;
    for (std::size_t i = 0; i < r.faultCount; ++i) {
        sawTop = sawTop || (r.faults[i].kind == VFaultKind::LeadTopUnknown && r.faults[i].index == vaultHigh);
        sawUp = sawUp || (r.faults[i].kind == VFaultKind::DropUpward && r.faults[i].index == dropUp);
    }
    CHECK(sawTop);
    CHECK(sawUp);

    // An unmeasured envelope (the clip log reads zeros) faults every lead-only link.
    r = checkVerticalRoutes(g, ground.grid, LeadEnvelope{});
    CHECK(r.count(VFaultKind::LeadUnmeasured) == 7);
}

TEST_CASE("vertical routes: envelope bounds and tops") {
    static FlatGround ground;
    static VerticalGraph g;
    const auto one = [&](VLinkKind k, double height, double top) {
        freshGraph(g);
        ring(g);
        const int l = g.addLink(0, 1, k);
        g.link(static_cast<std::size_t>(l)).moveHeight = height;
        g.link(static_cast<std::size_t>(l)).topDepth = top;
        return checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    };
    // The lower bound: a vault of 0.5 m passes, 0.49 m is out of range; the upper bound likewise.
    CHECK(one(VLinkKind::Vault, 0.5, 0.3).pass());
    CHECK(one(VLinkKind::Vault, 0.49, 0.3).count(VFaultKind::LeadOutOfRange) == 1);
    CHECK(one(VLinkKind::Vault, 1.0, 0.3).pass());
    CHECK(one(VLinkKind::Vault, 1.01, 0.3).count(VFaultKind::LeadOutOfRange) == 1);
    CHECK(one(VLinkKind::Catch, 1.49, -1.0).count(VFaultKind::LeadOutOfRange) == 1);
    // A climb onto a thin top (under the 0.6 m stand depth) is the wrong move; at 0.6 m it stands.
    CHECK(one(VLinkKind::Climb, 1.5, 0.59).count(VFaultKind::LeadWrongTop) == 1);
    CHECK(one(VLinkKind::Climb, 1.5, 0.6).pass());
    CHECK(one(VLinkKind::Vault, 0.8, 0.6).count(VFaultKind::LeadWrongTop) == 1);
    CHECK(one(VLinkKind::Vault, 0.8, 0.59).pass());
    // No top depth on a vault or climb is a fault; catches and drops need none.
    VerticalReport r = one(VLinkKind::Climb, 1.5, -1.0);
    REQUIRE(r.faultCount == 1);
    CHECK(r.faults[0].kind == VFaultKind::LeadTopUnknown);
    CHECK(one(VLinkKind::Vault, 0.8, -1.0).count(VFaultKind::LeadTopUnknown) == 1);
    CHECK(one(VLinkKind::Catch, 2.0, -1.0).pass());
    CHECK(one(VLinkKind::Drop, 0.0, -1.0).count(VFaultKind::LeadTopUnknown) == 0);
}

TEST_CASE("vertical routes: capacity and bad links") {
    static VerticalGraph g;
    freshGraph(g);
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == -1);
    CHECK_FALSE(g.addPoint(1, 1));
    g.addNode({});
    g.addNode({});
    CHECK(g.addLink(0, 0, VLinkKind::Walk) == -1);
    CHECK(g.addLink(0, 2, VLinkKind::Walk) == -1);
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == 0);
    for (std::size_t i = 2; i < VerticalGraph::kMaxNodes; ++i) CHECK(g.addNode({}) >= 0);
    CHECK(g.nodeCount() == VerticalGraph::kMaxNodes);
    CHECK(g.addNode({}) == -1);
    // Faults past the report's store still count: 510 nodes outside node 0's component, then 512 dead ends.
    static FlatGround ground;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.faultCount == 510 + 512);
    CHECK(r.count(VFaultKind::SplitRoutes) == VerticalReport::kMaxFaults); // the store holds the first 256
    CHECK(r.count(VFaultKind::DeadEnd) == 0);
    CHECK(static_cast<std::size_t>(r.faults[VerticalReport::kMaxFaults - 1].index) == VerticalReport::kMaxFaults + 1);
    CHECK_FALSE(r.pass());
    // A write past the store would land on ground[] (ruling 19026 pt 4): the first links' options stay None.
    for (std::size_t i = 0; i < 16; ++i) CHECK(r.ground[i] == VGroundOption::None);

    // The capacities as ruled: 512 nodes, 1024 links, 2048 waypoints, 256 stored faults.
    CHECK(VerticalGraph::kMaxNodes == 512);
    CHECK(VerticalGraph::kMaxLinks == 1024);
    CHECK(VerticalGraph::kMaxPoints == 2048);
    CHECK(VerticalReport::kMaxFaults == 256);
    // Link capacity 1024 and point capacity 2048.
    freshGraph(g);
    g.addNode({});
    g.addNode({});
    for (std::size_t i = 0; i < VerticalGraph::kMaxLinks; ++i) CHECK(g.addLink(0, 1, VLinkKind::Walk) == static_cast<int>(i));
    CHECK(g.linkCount() == VerticalGraph::kMaxLinks);
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == -1);
    CHECK(g.linkCount() == VerticalGraph::kMaxLinks);
    freshGraph(g);
    g.addNode({});
    g.addNode({0, 1, 0});
    g.addLink(0, 1, VLinkKind::Walk);
    int added = 0;
    for (std::size_t i = 0; i < VerticalGraph::kMaxPoints; ++i) added += g.addPoint(0.0, 0.5) ? 1 : 0;
    CHECK(added == static_cast<int>(VerticalGraph::kMaxPoints));
    CHECK(static_cast<std::size_t>(g.link(0).pointCount) == VerticalGraph::kMaxPoints);
    CHECK_FALSE(g.addPoint(0.0, 0.5));
    CHECK(static_cast<std::size_t>(g.link(0).pointCount) == VerticalGraph::kMaxPoints);

    // A failed addLink closes the last link: no waypoint attaches until an addLink succeeds.
    freshGraph(g);
    g.addNode({});
    g.addNode({10, 0, 0});
    REQUIRE(g.addLink(0, 1, VLinkKind::Walk) == 0);
    CHECK(g.addPoint(5, 1));
    CHECK(g.addLink(0, 7, VLinkKind::Walk) == -1);
    CHECK_FALSE(g.addPoint(5, 2));
    CHECK_FALSE(g.addPoint(5, 3));
    CHECK(g.link(0).pointCount == 1);
    REQUIRE(g.addLink(1, 0, VLinkKind::Walk) == 1);
    CHECK(g.addPoint(5, 4));
    CHECK(g.link(1).pointCount == 1);
    CHECK(g.link(0).pointCount == 1);
}

TEST_CASE("vertical routes: loops over two components") {
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    for (int i = 0; i < 4; ++i) g.addNode({40.0 + (i == 1 || i == 2 ? 10.0 : 0.0), i >= 2 ? 10.0 : 0.0, 0.0});
    for (int i = 0; i < 4; ++i) g.addLink(4 + i, 4 + (i + 1) % 4, VLinkKind::Walk);
    g.addLink(4, 6, VLinkKind::Walk); // a chord: a second loop in that ring
    static FlatGround ground;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.components == 2);
    CHECK(r.followerLinks == 9);
    CHECK(r.independentLoops == 3); // 9 - 8 + 2
    CHECK(r.count(VFaultKind::SplitRoutes) == 4);
}

TEST_CASE("vertical routes: step-up, ground gaps and short paths at their bounds") {
    static FlatGround ground;
    static VerticalGraph g;
    // The step-up (0.25 m, ruling 18270 pt 4.4): 0.25 m over 1 m passes, 0.26 m over 1 m with no step aid faults.
    for (int side = 0; side < 2; ++side) {
        freshGraph(g);
        ring(g);
        const int s = g.addNode({21, 0, side == 0 ? 0.25 : 0.26});
        g.addLink(1, s, VLinkKind::Walk);
        g.addLink(s, 1, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::StepNoAid) == (side == 0 ? 0u : 2u));
        CHECK(r.count(VFaultKind::WalkTooSteep) == 0);
    }
    // The A end's gap (0.25 m, ruling 22234 pt 6): lifted 0.26 m at the start faults, 0.25 m passes.
    for (int side = 0; side < 2; ++side) {
        freshGraph(g);
        ring(g);
        const int s = g.addNode({30, 10, side == 0 ? 0.25 : 0.26});
        g.addLink(s, 1, VLinkKind::Walk, true);
        g.addLink(s, 2, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundGap) == (side == 0 ? 0u : 1u));
        if (side == 1) CHECK(r.faults[0].value == doctest::Approx(0.26));
    }
    // The A end at the bound itself: the node's z is the checker's own bound expression (groundGap + 1e-9) and the
    // flat ground is 0, so the gap equals the bound bit for bit; within the gap (>, not >=).
    {
        const VerticalLimits lim;
        const double atBound = lim.groundGap + 1e-9;
        freshGraph(g);
        ring(g);
        const int s = g.addNode({30, 10, atBound});
        g.addLink(s, 1, VLinkKind::Walk, true);
        g.addLink(s, 2, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim);
        CHECK(r.count(VFaultKind::GroundGap) == 0);
        CHECK(r.count(VFaultKind::StepNoAid) == 0);
    }
    // A step aid under an end gap (ruling 22234 pt 6): each end is judged on its own, and the larger failing end is
    // the fault's value. A 6 m ground path between two lifted nodes, each joined to the ring.
    {
        const auto ends = [&](double za, double zb, VStepAid aid) {
            freshGraph(g);
            ring(g);
            const int a = g.addNode({30, 10, za});
            const int b = g.addNode({30, 16, zb});
            g.link(static_cast<std::size_t>(g.addLink(a, b, VLinkKind::Walk, true))).stepAid = aid;
            g.addLink(a, 1, VLinkKind::Walk);
            g.addLink(b, 2, VLinkKind::Walk);
            return checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        };
        CHECK(ends(0.30, 0.0, VStepAid::Risers).pass()); // two risers of 0.15
        CHECK(ends(0.30, 0.0, VStepAid::Ramp).pass());
        VerticalReport r = ends(0.30, 0.0, VStepAid::None);
        REQUIRE(r.count(VFaultKind::GroundGap) == 1);
        CHECK(r.faults[0].value == doctest::Approx(0.30));
        r = ends(0.30, 0.27, VStepAid::Risers); // 0.30 fits two risers; 0.27 fits none (one is over 0.17, two under 0.15)
        REQUIRE(r.count(VFaultKind::StepNoRiserFits) == 1);
        CHECK(r.count(VFaultKind::GroundGap) == 0);
        CHECK(r.faults[0].value == doctest::Approx(0.27));
        r = ends(0.0, 0.27, VStepAid::Risers); // the B end alone
        REQUIRE(r.count(VFaultKind::StepNoRiserFits) == 1);
        CHECK(r.faults[0].value == doctest::Approx(0.27));
        r = ends(0.30, 0.27, VStepAid::None); // both fail: the larger is reported
        REQUIRE(r.count(VFaultKind::GroundGap) == 1);
        CHECK(r.faults[0].value == doctest::Approx(0.30));
        r = ends(0.27, 0.30, VStepAid::None);
        REQUIRE(r.count(VFaultKind::GroundGap) == 1);
        CHECK(r.faults[0].value == doctest::Approx(0.30));
        CHECK(ends(0.25, 0.25, VStepAid::None).pass()); // both ends at the gap
    }
    // A steep short path: 8 m on a 20 % slope, draped on the ground, has no window and fails as a bench on its
    // own grade; at 14 % it is a bench.
    {
        static SlopeGround s20(0.20);
        freshGraph(g);
        g.addNode({10, 10, 2.0});
        g.addNode({18, 10, 3.6});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Stair);
        VerticalReport r = checkVerticalRoutes(g, s20.grid, measuredEnvelope());
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 1);
        CHECK(r.count(VFaultKind::StepNoAid) == 1);
        static SlopeGround s14(0.14);
        freshGraph(g);
        g.addNode({10, 10, 1.4});
        g.addNode({18, 10, 1.4 + 8 * 0.14});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        r = checkVerticalRoutes(g, s14.grid, measuredEnvelope());
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Bench);
    }
}

TEST_CASE("vertical routes rule 3: a step over 0.25 m takes a riser count or a ramp (rulings 18270 pt 4.4, 22006 pt 4)") {
    static FlatGround ground;
    static VerticalGraph g;
    // A walk 1 m from the ring to a node at height h and back, both with the same aid.
    const auto step = [&](double h, VStepAid aid) {
        freshGraph(g);
        ring(g);
        const int s = g.addNode({21, 0, h});
        g.link(static_cast<std::size_t>(g.addLink(1, s, VLinkKind::Walk))).stepAid = aid;
        g.link(static_cast<std::size_t>(g.addLink(s, 1, VLinkKind::Walk))).stepAid = aid;
        return checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    };
    CHECK(step(0.25, VStepAid::None).pass());
    VerticalReport r = step(0.26, VStepAid::None);
    REQUIRE(r.count(VFaultKind::StepNoAid) == 2);
    CHECK(r.faults[0].value == doctest::Approx(0.26));
    CHECK(step(0.30, VStepAid::Risers).pass()); // 2 x 0.15
    CHECK(step(0.34, VStepAid::Risers).pass()); // 2 x 0.17
    r = step(0.27, VStepAid::Risers);           // 1 riser is over 0.17, 2 are under 0.15
    REQUIRE(r.count(VFaultKind::StepNoRiserFits) == 2);
    CHECK(r.faults[0].value == doctest::Approx(0.27));
    CHECK(step(0.35, VStepAid::Risers).count(VFaultKind::StepNoRiserFits) == 2);
    CHECK(step(0.27, VStepAid::Ramp).pass());
    // The riser count is held to the flight length (16): 16 x 0.17 = 2.72 m fits, 2.73 m needs 17.
    CHECK(step(2.72, VStepAid::Risers).pass());
    CHECK(step(2.73, VStepAid::Risers).count(VFaultKind::StepNoRiserFits) == 2);
    // The helper on its own: a step of no height takes no riser count (at least one riser).
    const StairSpec spec;
    CHECK(vertical_detail::stepAidFault(0.0, VStepAid::Risers, spec) == 2);
    CHECK(vertical_detail::stepAidFault(0.0, VStepAid::Ramp, spec) == 0);
    CHECK(vertical_detail::stepAidFault(0.0, VStepAid::None, spec) == 1);
}

TEST_CASE("vertical routes rule 4: Follow's 1 m rise is followRise1, not the step-up (ruling 22234 pt 7)") {
    static SlopeGround s10(0.10); // the ground rises 0.10 m in every 1 m
    static VerticalGraph g;
    freshGraph(g);
    g.addNode({0, 10, 0.0});
    g.addNode({40, 10, 4.0});
    g.addLink(0, 1, VLinkKind::Walk, true);
    g.addLink(0, 1, VLinkKind::Walk, true);
    VerticalLimits lim;
    CHECK(lim.followRise1 == doctest::Approx(0.45));
    CHECK(lim.stepUp == doctest::Approx(0.25));
    lim.stepUp = 0.05; // under the ground's 1 m rise; Follow does not read it
    VerticalReport r = checkVerticalRoutes(g, s10.grid, measuredEnvelope(), lim);
    CHECK(r.pass());
    CHECK(r.ground[0] == VGroundOption::Follow);
    lim = VerticalLimits{};
    lim.followRise1 = 0.09; // under the 1 m rise: no Follow; the even grade benches
    r = checkVerticalRoutes(g, s10.grid, measuredEnvelope(), lim);
    CHECK(r.pass());
    CHECK(r.ground[0] == VGroundOption::Bench);
    lim.followRise1 = 0.11;
    CHECK(checkVerticalRoutes(g, s10.grid, measuredEnvelope(), lim).ground[0] == VGroundOption::Follow);
    lim.followRise1 = NAN;
    CHECK(checkVerticalRoutes(g, s10.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    // At the bound (<=), on ground whose 1 m rise is exact in float and double: 0.0625 m.
    static SlopeGround s16(0.0625);
    static VerticalGraph e;
    freshGraph(e);
    e.addNode({0, 10, 0.0});
    e.addNode({40, 10, 2.5});
    e.addLink(0, 1, VLinkKind::Walk, true);
    lim = VerticalLimits{};
    lim.followRise1 = 0.0625;
    CHECK(checkVerticalRoutes(e, s16.grid, measuredEnvelope(), lim).ground[0] == VGroundOption::Follow);
    lim.followRise1 = 0.0624;
    CHECK(checkVerticalRoutes(e, s16.grid, measuredEnvelope(), lim).ground[0] == VGroundOption::Bench);
}

TEST_CASE("vertical routes rule 4: Follow or Bench, collinear legs, off the grid") {
    static VerticalGraph g;
    // Follow only: a 60 m path from flat ground up a 12 % ramp (x 30-60) to 3.6 m. Its even-grade chord cuts 1.8 m
    // at the ramp's foot, so it is no bench, but the ground's 10 m grade holds.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = static_cast<float>(i > 30 ? 0.12 * (i - 30) : 0.0);
        GroundGrid ramp;
        ramp.w = ramp.h = 64;
        ramp.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({60, 10, 3.6});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, ramp, measuredEnvelope());
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Follow);
        CHECK(r.ground[1] == VGroundOption::Follow);
        VerticalLimits noFollow; // the same path with no Follow option left (a 11 % ground limit): not a bench either
        noFollow.groundGrade = 0.11;
        CHECK(checkVerticalRoutes(g, ramp, measuredEnvelope(), noFollow).count(VFaultKind::GroundNotFollowed) == 2);
    }
    // Bench only: the 1.5 m plateau under a level 40 m path (the ground's 10 m grade is 15 %).
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) {
                const int d = (i - 12) < (36 - i) ? i - 12 : 36 - i;
                z[j * 64 + i] = static_cast<float>(d > 0 ? (0.2 * d < 1.5 ? 0.2 * d : 1.5) : 0.0);
            }
        GroundGrid plateau;
        plateau.w = plateau.h = 64;
        plateau.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, plateau, measuredEnvelope());
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Bench);
    }
    // Both hold on flat ground: Follow is preferred. A non-ground link reports None.
    {
        static FlatGround ground;
        freshGraph(g);
        ring(g);
        g.addLink(0, 2, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.pass());
        for (int i = 0; i < 4; ++i) CHECK(r.ground[i] == VGroundOption::Follow);
        CHECK(r.ground[4] == VGroundOption::None);
    }
    // The same path as 1 leg and as 20 collinear legs gives the same faults and options, on ground that faults
    // (a 3 m block across it) and on ground that passes (the 14 % tent).
    {
        static float z[64 * 64];
        for (int pass = 0; pass < 2; ++pass) {
            for (int j = 0; j < 64; ++j)
                for (int i = 0; i < 64; ++i) {
                    const int d = i < 20 ? i - 10 : 30 - i;
                    z[j * 64 + i] = pass == 0 ? ((i > 16 && i < 23) ? 3.0f : 0.0f) : static_cast<float>(d > 0 ? 0.14 * d : 0.0);
                }
            GroundGrid ground;
            ground.w = ground.h = 64;
            ground.z = z;
            static VerticalGraph one, many;
            freshGraph(one);
            freshGraph(many);
            for (VerticalGraph* x : {&one, &many}) {
                x->addNode({1, 3, 0.0});
                x->addNode({39, 21, 0.0});
                x->addLink(0, 1, VLinkKind::Walk, true);
            }
            for (int k = 1; k < 20; ++k) CHECK(many.addPoint(1 + 38.0 * k / 20, 3 + 18.0 * k / 20));
            many.addLink(0, 1, VLinkKind::Walk, true);
            one.addLink(0, 1, VLinkKind::Walk, true);
            const VerticalReport a = checkVerticalRoutes(one, ground, measuredEnvelope());
            const VerticalReport b = checkVerticalRoutes(many, ground, measuredEnvelope());
            CHECK(a.pass() == (pass == 1));
            REQUIRE(a.faultCount == b.faultCount);
            for (std::size_t i = 0; i < a.faultCount; ++i) {
                CHECK(a.faults[i].kind == b.faults[i].kind);
                CHECK(a.faults[i].index == b.faults[i].index);
                CHECK(a.faults[i].value == doctest::Approx(b.faults[i].value));
            }
            CHECK(a.ground[0] == b.ground[0]);
            CHECK(a.ground[1] == b.ground[1]);
        }
    }
    // A path off the grid: the grid clamps at its edges, so the check must catch it.
    {
        static FlatGround ground;
        freshGraph(g);
        g.addNode({10, 10, 0.0});
        g.addNode({30, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(g.addPoint(20, -3)); // a bend 3 m off the grid's south edge
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        REQUIRE(r.faultCount == 1);
        CHECK(r.faults[0].kind == VFaultKind::OffGrid);
        CHECK(r.faults[0].index == 0);
        CHECK(r.faults[0].value == doctest::Approx(1.0)); // vertex 1, the bend
        CHECK(r.ground[0] == VGroundOption::None);
        CHECK(r.ground[1] == VGroundOption::Follow);
        // An end node on the grid's edge is on it; past the far edge it is off.
        freshGraph(g);
        g.addNode({0, 0, 0.0});
        g.addNode({63, 0, 0.0});
        g.addNode({63.5, 30, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(1, 2, VLinkKind::Walk, true);
        g.addLink(1, 2, VLinkKind::Walk);
        r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        REQUIRE(r.faultCount == 1);
        CHECK(r.faults[0].kind == VFaultKind::OffGrid);
        CHECK(r.faults[0].index == 2);
        CHECK(r.faults[0].value == doctest::Approx(1.0)); // vertex 1, node b
        // A bend 0.4 m off the edge, shorter than a sample step, is still caught.
        freshGraph(g);
        g.addNode({10, 0.5, 0.0});
        g.addNode({12, 0.5, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(g.addPoint(11, -0.4));
        g.addLink(0, 1, VLinkKind::Walk);
        r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::OffGrid) == 1);
    }
    // Samples at most 1 m apart: a wall 2 m wide at its foot (one 3 m grid column) under a level 40 m path is
    // caught; samples 2 m apart would step over it.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = i == 13 ? 3.0f : 0.0f;
        GroundGrid wall;
        wall.w = wall.h = 64;
        wall.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(checkVerticalRoutes(g, wall, measuredEnvelope()).count(VFaultKind::GroundNotFollowed) == 2);
        VerticalLimits coarse;
        coarse.sampleStep = 2.0; // a step that would let the wall through is not a spec (ruling 18270 pt 3.1)
        const VerticalReport rc = checkVerticalRoutes(g, wall, measuredEnvelope(), coarse);
        REQUIRE(rc.faultCount == 1);
        CHECK(rc.faults[0].kind == VFaultKind::BadSpec);
    }
    // The last 10 m: a 40.5 m path whose ground climbs 2 m in its last metre. The windows end at the newest sample,
    // so the last one sees the full 2 m (ruling 19026 pt 5).
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = i >= 40 ? 2.0f : 0.0f;
        GroundGrid cliff;
        cliff.w = cliff.h = 64;
        cliff.z = z;
        freshGraph(g);
        g.addNode({0, 10, 0.0});
        g.addNode({40.5, 10, 2.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, cliff, measuredEnvelope());
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
        CHECK(r.faults[0].value == doctest::Approx(2.0));
    }
}

TEST_CASE("vertical routes: bad positions and bad specs") {
    static FlatGround ground;
    static VerticalGraph g;
    const double nan = std::nan("");
    // A node not finite: one fault for the node, and the links it touches are not judged.
    freshGraph(g);
    ring(g);
    const int bad = g.addNode({nan, 5, 0});
    g.addLink(0, bad, VLinkKind::Walk, true);
    g.addLink(bad, 1, VLinkKind::Stair);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.faultCount == 1);
    CHECK(r.faults[0].kind == VFaultKind::BadPosition);
    CHECK(r.faults[0].index == bad);
    CHECK(r.faults[0].value == doctest::Approx(0.0));
    g.addNode({5, 5, INFINITY});
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::BadPosition) == 2);
    // A waypoint not finite: one fault for the link (value 1).
    freshGraph(g);
    ring(g);
    g.addLink(0, 2, VLinkKind::Walk, true);
    CHECK(g.addPoint(10, -INFINITY));
    g.addLink(0, 2, VLinkKind::Walk, true);
    CHECK(g.addPoint(5, nan));
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.faultCount == 2);
    CHECK(r.faults[0].kind == VFaultKind::BadPosition);
    CHECK(r.faults[0].index == 4);
    CHECK(r.faults[0].value == doctest::Approx(1.0));
    CHECK(r.faults[1].index == 5);

    // A zero or reversed riser range is a bad spec, checked before any division.
    StairSpec s;
    s.rise = 3.0;
    s.run = 10.0;
    CHECK(layoutStair(s).ok());
    s.riserLo = s.riserHi = 0.0;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.riserLo = 0.16;
    s.riserHi = 0.16;
    s.riserAim = 0.16;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.riserLo = 0.17;
    s.riserHi = 0.15;
    s.riserAim = 0.16;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s = StairSpec{};
    s.rise = 3.0;
    s.run = 10.0;
    s.riserLo = 0.0; // a zero low bound
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.riserLo = 0.15;
    s.riserAim = 0.18; // outside its range
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.riserAim = 0.165;
    s.tread = 0.0;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.tread = 0.3;
    s.maxPerFlight = 0;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    s.maxPerFlight = 16;
    s.rise = nan;
    CHECK(layoutStair(s).fault == StairFault::BadSpec);
    // The checker: a bad stair spec or bad limits give one BadSpec fault and nothing else.
    freshGraph(g);
    ring(g);
    StairSpec reversed;
    reversed.riserLo = 0.17;
    reversed.riserHi = 0.15;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope(), VerticalLimits{}, reversed);
    REQUIRE(r.faultCount == 1);
    CHECK(r.faults[0].kind == VFaultKind::BadSpec);
    VerticalLimits lim;
    lim.sampleStep = 0.0;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    for (double st : {1.0, 0.01}) { // the step's bounds pass; just outside either is BadSpec
        lim.sampleStep = st;
        CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 0);
    }
    for (double st : {1.0 + 1e-6, 0.01 - 1e-6, 1e-300}) {
        lim.sampleStep = st;
        CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    }
    lim = VerticalLimits{};
    lim.groundWindow = 0.0;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    lim = VerticalLimits{};
    lim.groundGrade = nan;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    // The 1 m window (ruling 19026 pt 5): more than 0 and at most the 10 m window.
    for (const double sw : {0.0, -1.0, 10.0 * (1.0 + 1e-9), nan}) {
        lim = VerticalLimits{};
        lim.stepWindow = sw;
        CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 1);
    }
    lim = VerticalLimits{};
    lim.stepWindow = 10.0;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), lim).count(VFaultKind::BadSpec) == 0);
    // An envelope that is not finite is a bad spec too.
    LeadEnvelope env = measuredEnvelope();
    env.climb.hi = nan;
    CHECK(checkVerticalRoutes(g, ground.grid, env).count(VFaultKind::BadSpec) == 1);
    env = measuredEnvelope();
    env.standDepth = HUGE_VAL;
    CHECK(checkVerticalRoutes(g, ground.grid, env).count(VFaultKind::BadSpec) == 1);
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());
}

TEST_CASE("vertical routes: stair links lay out or fault") {
    static FlatGround ground;
    static VerticalGraph g;
    // A stair that lays out passes: 3 m on 10 m.
    freshGraph(g);
    ring(g);
    const int top = g.addNode({20, -10, 3.0});
    g.addLink(1, top, VLinkKind::Stair);
    g.addLink(top, 1, VLinkKind::Stair);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    // 3 m on 3 m does not lay out; a stair straight up has no run.
    freshGraph(g);
    ring(g);
    const int t3 = g.addNode({20, -3, 3.0});
    const int shortRun = g.addLink(1, t3, VLinkKind::Stair);
    const int above = g.addNode({20, 0, 3.0});
    const int noRun = g.addLink(1, above, VLinkKind::Stair);
    g.addLink(t3, above, VLinkKind::Walk);
    g.addLink(t3, above, VLinkKind::Walk);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairDoesNotFit) == 2);
    REQUIRE(r.faultCount == 2);
    CHECK(r.faults[0].index == shortRun);
    CHECK(r.faults[0].value == doctest::Approx(3.0));
    CHECK(r.faults[1].index == noRun);
    // Too many risers: 200 m is more than 64 flights of 16.
    freshGraph(g);
    ring(g);
    const int sky = g.addNode({20, -40, 200.0});
    const int tall = g.addLink(1, sky, VLinkKind::Stair);
    g.addLink(sky, 1, VLinkKind::Bridge);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairNoFit) == 1);
    CHECK(r.faults[0].index == tall);
    StairSpec s;
    s.rise = 200.0;
    s.run = 1000.0;
    CHECK(layoutStair(s).fault == StairFault::TooManyRisers);
    s.rise = 1024 * 0.165 - 0.01; // 1024 risers, 64 flights of 16, lays out
    CHECK(layoutStair(s).ok());
    // Stair links lay out from the spec passed in: 6 m on 8 m is a three-flight switchback with 3.7 m of
    // clearance; it fits at the default 2.1 m and not under a 4 m headroom.
    freshGraph(g);
    ring(g);
    const int t6 = g.addNode({20, -8, 6.0});
    g.addLink(1, t6, VLinkKind::Stair);
    g.addLink(t6, 1, VLinkKind::Stair);
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());
    StairSpec tall6;
    tall6.headroom = 4.0;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope(), VerticalLimits{}, tall6).count(VFaultKind::StairDoesNotFit) == 2);
}


namespace {
// Every landing meets the flight below and the flight above it, at their height; every flight in 0.15-0.17 risers
// of at most 16; the top at the rise.
void checkJoined(const StairPlan& p, double rise) {
    REQUIRE(p.ok());
    REQUIRE(p.landingCount == p.flightCount - 1);
    CHECK(p.riser >= 0.15 - 1e-9);
    CHECK(p.riser <= 0.17 + 1e-9);
    int sum = 0;
    for (int i = 0; i < p.flightCount; ++i) {
        CHECK(p.flights[i].risers <= 16);
        CHECK(p.flights[i].risers >= 1);
        sum += p.flights[i].risers;
    }
    CHECK(sum == p.risers);
    CHECK(p.flights[p.flightCount - 1].toZ == doctest::Approx(rise));
    // n - 1 treads a flight (ruling 22006 pt 2), and each landing's edges meet its flights' ends exactly: a straight
    // landing from the flight below to the flight above, a far turn landing at both, a near turn landing out to the
    // later of the two (ruling 22234 pt 9: the near landing's shorter flight takes n - 1 with the rest).
    for (int i = 0; i < p.flightCount; ++i)
        CHECK(std::fabs(p.flights[i].toRun - p.flights[i].fromRun) ==
              doctest::Approx((p.flights[i].risers - 1) * p.tread));
    for (int i = 0; i < p.landingCount; ++i) {
        const StairLanding& l = p.landings[i];
        const StairFlight& below = p.flights[i];
        const StairFlight& above = p.flights[i + 1];
        if (!l.spansLanes) {
            CHECK(l.fromRun == doctest::Approx(below.toRun));
            CHECK(l.fromRun + l.depth == doctest::Approx(above.fromRun));
        } else if (below.reversed) {
            CHECK(l.fromRun == doctest::Approx(0.0));
            CHECK(l.fromRun + l.depth == doctest::Approx(std::fmax(below.toRun, above.fromRun)));
        } else {
            CHECK(l.fromRun == doctest::Approx(below.toRun));
            CHECK(l.fromRun == doctest::Approx(above.fromRun));
        }
    }
    for (int i = 0; i < p.landingCount; ++i) {
        const StairLanding& l = p.landings[i];
        CHECK(l.depth >= 1.5 - 1e-9);
        const double lo = l.fromRun - 1e-9, hi = l.fromRun + l.depth + 1e-9;
        CHECK(p.flights[i].toRun >= lo);
        CHECK(p.flights[i].toRun <= hi);
        CHECK(p.flights[i + 1].fromRun >= lo);
        CHECK(p.flights[i + 1].fromRun <= hi);
        CHECK(p.flights[i].toZ == doctest::Approx(l.z));
        CHECK(p.flights[i + 1].fromZ == doctest::Approx(l.z));
    }
}

// A placed stair from its flights' risers, bottom first.
PlacedStair placed(double rise, double run, bool switchback, const int* risers, int flights) {
    PlacedStair ps;
    ps.rise = rise;
    ps.run = run;
    ps.switchback = switchback;
    ps.flightCount = flights;
    for (int i = 0; i < flights && i < PlacedStair::kMaxFlights; ++i) ps.risers[i] = static_cast<std::uint16_t>(risers[i]);
    return ps;
}
} // namespace

TEST_CASE("stair layout: risers, flights, landings, straight and switchback") {
    StairSpec s;
    // 3.0 m: ceil(3.0 / 0.165) = 19 risers of 0.158, flights of 10 and 9, one landing; straight needs
    // (19 - 2) * 0.3 + 1.5 = 6.6 m, n - 1 treads a flight (ruling 22006 pt 2).
    s.rise = 3.0;
    s.run = 6.6;
    StairPlan p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.risers == 19);
    CHECK(p.riser == doctest::Approx(3.0 / 19));
    CHECK_FALSE(p.switchback);
    REQUIRE(p.flightCount == 2);
    CHECK(p.flights[0].risers == 10);
    CHECK(p.flights[1].risers == 9);
    CHECK(p.landings[0].z == doctest::Approx(10 * 3.0 / 19));
    CHECK(p.planRun == doctest::Approx(6.6));
    CHECK(p.planWidth == doctest::Approx(1.2));
    s.run = 6.6 - 1e-6; // just short of it: a switchback
    CHECK(layoutStair(s).switchback);

    // 6.5 m of run is short of 6.6: a switchback of two flights (9 treads and the far turn landing, 4.2 m).
    s.run = 6.5;
    p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.switchback);
    CHECK(p.flightCount == 2);
    CHECK(p.planWidth == doctest::Approx(2.4));
    CHECK(p.planRun == doctest::Approx(4.2));
    CHECK(p.flights[0].lane == 0);
    CHECK(p.flights[1].lane == 1);
    CHECK(p.flights[1].reversed);
    CHECK(p.landings[0].spansLanes);

    // On a 4.0 m run only flights of 4 risers fit, and flights two apart would stack under 2.1 m: no fit.
    s.run = 4.0;
    CHECK(layoutStair(s).fault == StairFault::DoesNotFit);
    s.headroom = 0.4; // a test value only, to show the split
    p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.switchback);
    CHECK(p.flightCount == 5);
    CHECK(p.planRun <= 4.0 + 1e-9);
    s.headroom = StairSpec{}.headroom;

    // 6.0 m: 37 risers, three straight flights of 13, 12 and 12 when the run allows.
    s.rise = 6.0;
    s.run = 30.0;
    p = layoutStair(s);
    checkJoined(p, 6.0);
    CHECK(p.risers == 37);
    CHECK(p.flightCount == 3);
    CHECK_FALSE(p.switchback);
    CHECK(p.flights[0].risers == 13);
    CHECK(p.flights[2].risers == 12);

    // The same on 8.0 m: a three-flight switchback; the near landing reaches the shorter third flight (1.8 m deep).
    s.run = 8.0;
    p = layoutStair(s);
    checkJoined(p, 6.0);
    CHECK(p.switchback);
    CHECK(p.flightCount == 3);
    CHECK(p.planRun == doctest::Approx(1.5 + 12 * 0.3 + 1.5)); // 6.6
    CHECK(p.landings[1].fromRun == doctest::Approx(0.0));
    CHECK(p.landings[1].depth == doctest::Approx(1.8));

    // 6.27 m on 8.0 m: 38 risers as 13, 13, 12.
    s.rise = 6.27;
    p = layoutStair(s);
    checkJoined(p, 6.27);
    CHECK(p.risers == 38);
    CHECK(p.flightCount == 3);
    CHECK(p.landings[1].depth == doctest::Approx(1.8));

    // 12 m on 8 m: five flights stacked in two lanes, each landing joined.
    s.rise = 12.0;
    p = layoutStair(s);
    checkJoined(p, 12.0);
    CHECK(p.switchback);
    CHECK(p.flightCount >= 5);

    // Ruling 18270 pt 3.2: 7.70 m on a 6.06 m run. 47 risers as 10, 10, 9, 9, 9 in a five-flight
    // switchback, two near landings of 1.8 m, 5.70 m of run (n - 1 treads), 2.79 m of headroom.
    s = StairSpec{};
    s.rise = 7.70;
    s.run = 6.06;
    p = layoutStair(s);
    checkJoined(p, 7.70);
    CHECK(p.switchback);
    CHECK(p.risers == 47);
    REQUIRE(p.flightCount == 5);
    const int fiveFlights[5] = {10, 10, 9, 9, 9};
    for (int i = 0; i < 5; ++i) CHECK(p.flights[i].risers == fiveFlights[i]);
    CHECK(p.planRun == doctest::Approx(5.70));
    int nearCount = 0;
    for (int i = 0; i < p.landingCount; ++i)
        if (p.flights[i].reversed) {
            ++nearCount;
            CHECK(p.landings[i].fromRun == doctest::Approx(0.0));
            CHECK(p.landings[i].depth == doctest::Approx(1.8));
        }
    CHECK(nearCount == 2);
    const double clear = (2 * 9 - 1) * p.riser; // two 9-riser flights less one riser
    CHECK(clear == doctest::Approx(2.785).epsilon(0.001));
    // The headroom bound, one riser either side: the clearance is 17 risers; at exactly that it fits, and half a
    // riser more does not (a count of 16 or 18 risers would flip one of these).
    s.headroom = clear;
    CHECK(layoutStair(s).ok());
    s.headroom = clear + 0.5 * p.riser;
    CHECK(layoutStair(s).fault == StairFault::DoesNotFit);
    s.headroom = clear - 0.5 * p.riser;
    CHECK(layoutStair(s).ok());
    s = StairSpec{};

    // The riser count is clamped into range: 0.17 m is one riser of 0.17 (ceil(0.17 / 0.165) = 2 would be 0.085).
    s.rise = 0.17;
    s.run = 1.0;
    p = layoutStair(s);
    checkJoined(p, 0.17);
    CHECK(p.risers == 1);
    CHECK(p.riser == doctest::Approx(0.17));

    // Faults.
    s.rise = 0.2; // no riser count in 0.15-0.17
    s.run = 3.0;
    CHECK(layoutStair(s).fault == StairFault::NoRiserFits);
    s.rise = 3.0;
    s.run = 3.0;
    CHECK(layoutStair(s).fault == StairFault::DoesNotFit);
    s.rise = 0.0;
    CHECK(layoutStair(s).fault == StairFault::NoRise);
    s.rise = 1.0;
    s.run = 0.0;
    CHECK(layoutStair(s).fault == StairFault::NoRun);
    // A single step: 0.16 m is one riser.
    s.rise = 0.16;
    s.run = 1.0;
    p = layoutStair(s);
    checkJoined(p, 0.16);
    CHECK(p.risers == 1);
    CHECK(p.landingCount == 0);
}

TEST_CASE("stair layout: checkPlacedStair checks the flights as placed (ruling 22234 pts 2-5)") {
    const StairSpec s;
    // A 3-flight stair as placed: 3 flights of 16 on 7.70 m in a 7.50 m run, a switchback. 48 risers of 0.160417; the plan is
    // 15 treads and two turn landings, 7.50 m; the least clearance is 31 risers, 4.973 m.
    const int threeBy16[3] = {16, 16, 16};
    StairPlan p = checkPlacedStair(placed(7.70, 7.50, true, threeBy16, 3), s);
    checkJoined(p, 7.70);
    CHECK(p.risers == 48);
    CHECK(p.riser == doctest::Approx(0.160417).epsilon(1e-5));
    CHECK(p.planRun == doctest::Approx(7.5));
    CHECK(31 * p.riser == doctest::Approx(4.973).epsilon(1e-3));
    CHECK(checkPlacedStair(placed(7.70, 7.4999, true, threeBy16, 3), s).fault == StairFault::DoesNotFit);
    // A 4-flight stair as placed: 4 flights of 16 on 10.63 m in 7.50 m; least clearance 31 risers, 5.149 m.
    const int fourBy16[4] = {16, 16, 16, 16};
    p = checkPlacedStair(placed(10.63, 7.50, true, fourBy16, 4), s);
    checkJoined(p, 10.63);
    CHECK(p.planRun == doctest::Approx(7.5));
    CHECK(31 * p.riser == doctest::Approx(5.149).epsilon(1e-3));
    // The riser band at its bounds: 10 risers on 1.50 m (0.15) and 1.70 m (0.17) pass; 1.49 m and 1.71 m do not.
    const int ten[1] = {10};
    CHECK(checkPlacedStair(placed(1.50, 3.0, false, ten, 1), s).ok());
    CHECK(checkPlacedStair(placed(1.70, 3.0, false, ten, 1), s).ok());
    CHECK(checkPlacedStair(placed(-1.70, 3.0, false, ten, 1), s).ok()); // the rise's size
    CHECK(checkPlacedStair(placed(1.49, 3.0, false, ten, 1), s).fault == StairFault::RiserOutOfBand);
    CHECK(checkPlacedStair(placed(1.71, 3.0, false, ten, 1), s).fault == StairFault::RiserOutOfBand);
    // A flight of 16 passes; 17 is over the flight length.
    const int sixteen[1] = {16}, seventeen[1] = {17};
    CHECK(checkPlacedStair(placed(2.56, 5.0, false, sixteen, 1), s).ok());
    CHECK(checkPlacedStair(placed(2.72, 5.0, false, seventeen, 1), s).fault == StairFault::FlightTooLong);
    // A flight over the spec's hard bound is a bad spec, not a long flight.
    const int overBound[1] = {StairSpec::kMaxPerFlight + 1};
    CHECK(checkPlacedStair(placed(2.72, 5.0, false, overBound, 1), s).fault == StairFault::BadSpec);
    // A flight of no risers; no flights or too many; a switchback of one flight; no rise; no run.
    const int withEmpty[2] = {10, 0};
    CHECK(checkPlacedStair(placed(1.6, 9.0, false, withEmpty, 2), s).fault == StairFault::NoFlights);
    CHECK(checkPlacedStair(placed(1.6, 9.0, false, ten, 0), s).fault == StairFault::BadSpec);
    PlacedStair many = placed(1.6, 9.0, false, ten, 1);
    many.flightCount = PlacedStair::kMaxFlights + 1;
    CHECK(checkPlacedStair(many, s).fault == StairFault::BadSpec);
    CHECK(checkPlacedStair(placed(1.6, 9.0, true, ten, 1), s).fault == StairFault::BadSpec);
    CHECK(checkPlacedStair(placed(0.0, 9.0, false, ten, 1), s).fault == StairFault::NoRise);
    CHECK(checkPlacedStair(placed(1.6, 0.0, false, ten, 1), s).fault == StairFault::NoRun);
    // Straight plans: n - f treads and f - 1 landings. 10 and 10 on 3.2 m need (20 - 2) * 0.3 + 1.5 = 6.9 m.
    const int twoTen[2] = {10, 10};
    CHECK(checkPlacedStair(placed(3.2, 6.9, false, twoTen, 2), s).ok());
    CHECK(checkPlacedStair(placed(3.2, 6.9 - 1e-6, false, twoTen, 2), s).fault == StairFault::DoesNotFit);
    // Levels (ruling 22234 pt 5): 3, 5, 16 on 24 risers of 0.16 stacks 7 risers (1.12 m) over the bottom landing;
    // layoutStair's own form for an even split, (2 * 8 - 1) risers = 2.4 m, would pass. Headroom 2.1 m sits between
    // 7 and 20 risers.
    const int uneven[3] = {3, 5, 16};
    CHECK(checkPlacedStair(placed(3.84, 7.5, true, uneven, 3), s).fault == StairFault::Headroom);
    StairSpec low = s;
    low.headroom = 7 * 0.16;
    CHECK(checkPlacedStair(placed(3.84, 7.5, true, uneven, 3), low).ok());
    // 16, 16, 16, 3 on 51 risers of 0.16 (ruling 23026 pt 3): the upper floor's edge is over flight 2's 13th tread,
    // so the top flight sets the least, 2 * 3 - 1 = 5 risers (the pairs give 18); at it fits, half a riser over does
    // not, half under does.
    const int topShort[4] = {16, 16, 16, 3};
    StairSpec at = s;
    at.headroom = 5 * 0.16;
    CHECK(checkPlacedStair(placed(8.16, 7.5, true, topShort, 4), at).ok());
    at.headroom = 5.5 * 0.16;
    CHECK(checkPlacedStair(placed(8.16, 7.5, true, topShort, 4), at).fault == StairFault::Headroom);
    at.headroom = 4.5 * 0.16;
    CHECK(checkPlacedStair(placed(8.16, 7.5, true, topShort, 4), at).ok());
    // Two flights (ruling 23026 route (a)): 5, 5 on 1.6 m clears 2 * 5 - 1 = 9 risers (1.44 m), under 2.1 m.
    const int fiveFive[2] = {5, 5};
    CHECK(checkPlacedStair(placed(1.6, 7.5, true, fiveFive, 2), s).fault == StairFault::Headroom);
    // 6, 5: the top flight is the shorter, 2 * 5 - 1 = 9 risers; at it fits, half a riser over does not.
    const int sixFive[2] = {6, 5};
    StairSpec two = s;
    two.headroom = 9 * 0.16;
    CHECK(checkPlacedStair(placed(1.76, 7.5, true, sixFive, 2), two).ok());
    two.headroom = 9.5 * 0.16;
    CHECK(checkPlacedStair(placed(1.76, 7.5, true, sixFive, 2), two).fault == StairFault::Headroom);
    // 5, 6: the top flight is the longer, so the upper floor ends at the far edge and the top flight reads nothing.
    const int fiveSix[2] = {5, 6};
    CHECK(checkPlacedStair(placed(1.76, 7.5, true, fiveSix, 2), s).ok());
}

TEST_CASE("stair layout: the near landing reaches the shorter flight's end under n - 1 (ruling 22234 pt 9)") {
    // 16, 5, 16 as a switchback: the far edge is 1.5 + 15 * 0.3 = 6.0 m; the short reversed flight ends at 4.8 m and
    // the near landing runs from 0 out to it, 4.8 m deep (with n treads it would stop 0.3 m short).
    StairSpec s;
    s.headroom = 0.4;
    const int r[3] = {16, 5, 16};
    const StairPlan p = checkPlacedStair(placed(37 * 0.16, 7.5, true, r, 3), s);
    checkJoined(p, 37 * 0.16);
    CHECK(p.flights[1].toRun == doctest::Approx(4.8));
    CHECK(p.landings[1].fromRun == doctest::Approx(0.0));
    CHECK(p.landings[1].depth == doctest::Approx(4.8));
    CHECK(p.flights[2].fromRun == doctest::Approx(1.5));
    // 16, 16, 16, 3: the near landing between the long flights is 1.5 m deep; the top 3-riser flight runs back 2
    // treads from the far edge, to 5.4 m.
    const int t[4] = {16, 16, 16, 3};
    const StairPlan q = checkPlacedStair(placed(51 * 0.16, 7.5, true, t, 4), s);
    checkJoined(q, 51 * 0.16);
    CHECK(q.landings[1].depth == doctest::Approx(1.5));
    CHECK(q.flights[3].fromRun == doctest::Approx(6.0));
    CHECK(q.flights[3].toRun == doctest::Approx(5.4));
}

TEST_CASE("stair layout: every split layoutStair picks passes checkPlacedStair (ruling 22234 pt 4)") {
    // Rises 0.15-15 m by 0.05 m, runs 0.5-30 m by 0.5 m, headroom 0.4, 2.1 and 4.0 m.
    const double rooms[3] = {0.4, 2.1, 4.0};
    int laid = 0, multi = 0, twoFlights = 0, failed = 0;
    for (int ri = 3; ri <= 300; ++ri)
        for (int ui = 1; ui <= 60; ++ui)
            for (const double room : rooms) {
                StairSpec s;
                s.rise = ri * 0.05;
                s.run = ui * 0.5;
                s.headroom = room;
                const StairPlan p = layoutStair(s);
                if (!p.ok()) continue;
                ++laid;
                if (p.switchback && p.flightCount > 2) ++multi;
                if (p.switchback && p.flightCount == 2) ++twoFlights;
                PlacedStair ps;
                ps.rise = s.rise;
                ps.run = s.run;
                ps.width = s.width;
                ps.switchback = p.switchback;
                ps.flightCount = p.flightCount;
                for (int i = 0; i < p.flightCount; ++i) ps.risers[i] = static_cast<std::uint16_t>(p.flights[i].risers);
                const StairPlan q = checkPlacedStair(ps, s);
                const bool same = q.ok() && q.risers == p.risers && q.flightCount == p.flightCount &&
                                  q.planRun == p.planRun && q.riser == p.riser;
                if (!same && ++failed <= 3) {
                    CAPTURE(s.rise);
                    CAPTURE(s.run);
                    CAPTURE(room);
                    CHECK(same);
                }
            }
    CHECK(failed == 0);
    MESSAGE("sweep: ", laid, " laid out, ", multi, " switchbacks of three or more flights, ", twoFlights, " of two");
    CHECK(laid > 40000);
    CHECK(multi > 15000);
    CHECK(twoFlights > 800);
}

TEST_CASE("vertical routes rule 3: a stair's placed flights and its run (ruling 22234 pt 3)") {
    static FlatGround ground;
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    const int t = g.addNode({20, -10, 7.70});
    const int placedLink = g.addLink(1, t, VLinkKind::Stair); // placed: 3 x 16, a switchback, in 7.50 m
    for (int k = 0; k < 3; ++k) CHECK(g.addFlight(16));
    const int plain = g.addLink(t, 1, VLinkKind::Stair); // no flights: layoutStair on the node run, 10 m
    VLink& pl = g.link(static_cast<std::size_t>(placedLink));
    pl.switchback = true;
    pl.stairRun = 7.5;
    CHECK(g.link(static_cast<std::size_t>(placedLink)).flightCount == 3);
    CHECK(g.flightRisers(static_cast<std::size_t>(placedLink), 2) == 16);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    // The placed stair's run short of its plan.
    pl.stairRun = 7.4999;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairDoesNotFit) == 1);
    CHECK(r.faults[0].index == placedLink);
    CHECK(r.faults[0].value == doctest::Approx(static_cast<double>(StairFault::DoesNotFit)));
    // No run given: StairNoRun (ruling 22234 pt 3); a bad run: BadPosition, value 2.
    pl.stairRun = -1.0;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairNoRun) == 1);
    CHECK(r.faults[0].value == doctest::Approx(-1.0));
    pl.stairRun = -0.5;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::BadPosition) == 1);
    CHECK(r.faults[0].index == placedLink);
    CHECK(r.faults[0].value == doctest::Approx(2.0));
    CHECK(r.faultCount == 1); // the link is not judged further
    pl.stairRun = NAN;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).count(VFaultKind::BadPosition) == 1);
    pl.stairRun = INFINITY;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).count(VFaultKind::BadPosition) == 1);
    pl.stairRun = 0.0; // given and zero: no run
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairDoesNotFit) == 1);
    CHECK(r.faults[0].value == doctest::Approx(static_cast<double>(StairFault::NoRun)));
    pl.stairRun = 7.5;
    // The unplaced stair takes a run when one is given: 6.0 m lays out (five flights, 5.70 m); 5.0 m does not.
    VLink& un = g.link(static_cast<std::size_t>(plain));
    un.stairRun = 6.0;
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());
    un.stairRun = 5.0;
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairDoesNotFit) == 1);
    CHECK(r.faults[0].index == plain);
    CHECK(r.faults[0].value == doctest::Approx(5.0));
}

TEST_CASE("vertical routes rule 3: placed faults map to the graph's kinds, the StairFault as the value (ruling 22234 pt 3)") {
    static FlatGround ground;
    static VerticalGraph g;
    // 3, 5, 16 placed as a switchback in 7.5 m up to height z, and an unplaced stair back down over 10 m.
    const auto uneven = [&](double z) {
        freshGraph(g);
        ring(g);
        const int up = g.addNode({20, -10, z});
        g.addLink(1, up, VLinkKind::Stair);
        for (const int n : {3, 5, 16}) CHECK(g.addFlight(static_cast<std::uint16_t>(n)));
        g.link(4).switchback = true;
        g.link(4).stairRun = 7.5;
        g.addLink(up, 1, VLinkKind::Stair);
        return checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    };
    VerticalReport r = uneven(3.84); // 24 risers of 0.16: 7 risers stacked over the bottom landing
    REQUIRE(r.count(VFaultKind::StairDoesNotFit) == 1);
    CHECK(r.faults[0].index == 4);
    CHECK(r.faults[0].value == doctest::Approx(static_cast<double>(StairFault::Headroom)));
    CHECK(uneven(3.6).count(VFaultKind::StairDoesNotFit) == 1); // 0.15 risers: in band, the headroom still short
    r = uneven(3.5);                                              // 0.146: out of band
    REQUIRE(r.count(VFaultKind::StairNoFit) == 1);
    CHECK(r.faults[0].index == 4);
    CHECK(r.faults[0].value == doctest::Approx(static_cast<double>(StairFault::RiserOutOfBand)));
}

TEST_CASE("vertical routes rule 3: over 64 placed flights is BadSpec (ruling 22234 pt 3)") {
    static FlatGround ground;
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    const int t = g.addNode({20, -10, 65 * 0.16});
    const int many = g.addLink(1, t, VLinkKind::Stair);
    for (int k = 0; k < PlacedStair::kMaxFlights + 1; ++k) CHECK(g.addFlight(1));
    g.link(static_cast<std::size_t>(many)).switchback = true;
    g.link(static_cast<std::size_t>(many)).stairRun = 100.0;
    g.addLink(t, 1, VLinkKind::Stair); // unplaced: four flights of 16 in a switchback, 7.5 m of the 10 m run
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::StairNoFit) == 1);
    CHECK(r.faults[0].index == many);
    CHECK(r.faults[0].value == doctest::Approx(static_cast<double>(StairFault::BadSpec)));
}

TEST_CASE("vertical routes: the check and the layout allocate nothing") {
    static VerticalGraph g;
    freshGraph(g);
    ring(g);
    g.addPoint(5, 10);
    static FlatGround ground;
    const LeadEnvelope env = measuredEnvelope();
    StairSpec s;
    s.rise = 6.0;
    s.run = 8.0;
    const int threeBy16[3] = {16, 16, 16};
    const PlacedStair ps = placed(7.70, 7.50, true, threeBy16, 3);
    const std::uint64_t before = ftcore_test::allocStats().count;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, env);
    const StairPlan p = layoutStair(s);
    const StairPlan q = checkPlacedStair(ps, StairSpec{});
    const std::uint64_t after = ftcore_test::allocStats().count;
    CHECK(r.pass()); // the waypoint bends the last ring link; flat ground, so it still passes
    CHECK(p.ok());
    CHECK(q.ok());
    if (ftcore_test::allocHookInstalled()) CHECK(after == before);
}

TEST_CASE("vertical routes rule 4: the windowed Follow rule at every step (ruling 19026 pt 5)") {
    static float z[64 * 64];
    for (const double step : kSteps) {
        CAPTURE(step);
        // Four 3 m walls 10 m apart under a level 40 m path: each 1 m holds 3 m, and the bench cuts 3 m.
        {
            const GroundGrid gr = fillGrid(z, 1.0, [](int i, int) { return (i % 10 == 5 && i < 40) ? 3.0 : 0.0; });
            const VerticalReport r = walkPair(gr, {0.25, 10, 0.0}, {40.25, 10, 0.0}, step);
            REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(r.faults[0].value == doctest::Approx(3.0)); // the grid-line samples see each wall's top
            CHECK(r.ground[0] == VGroundOption::None);
        }
        // A 2 m spike at one node of a 0.5 m grid (x 1.0, y 5.0) under a level path, along x with fixed samples
        // at x = 0.25 + k, and on a diagonal through the node: the crossing samples land on it.
        {
            const GroundGrid gr = fillGrid(z, 0.5, [](int i, int j) { return (i == 2 && j == 10) ? 2.0 : 0.0; });
            VerticalReport r = walkPair(gr, {0.25, 5.0, 0.0}, {20.25, 5.0, 0.0}, step);
            REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(r.faults[0].value == doctest::Approx(2.0).epsilon(1e-9));
            r = walkPair(gr, {0.25, 4.25, 0.0}, {11.25, 15.25, 0.0}, step);
            REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(r.faults[0].value == doctest::Approx(2.0).epsilon(1e-9));
            r = walkPair(gr, {1.0, 0.25, 0.0}, {1.0, 20.25, 0.0}, step); // along y: the y-line samples
            REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(r.faults[0].value == doctest::Approx(2.0).epsilon(1e-9));
        }
        // A step on level ground (a 1 m ramp from x 20 to 21), the path 0.25 m off the grid lines: 0.44 m is a
        // Follow, 0.46 m is over the 1 m step-up (only the grid-line samples, 1 m apart, see all of it) and is a
        // bench, and so is 1 m.
        for (const double h : {0.44, 0.46, 1.0}) {
            CAPTURE(h);
            const GroundGrid gr = fillGrid(z, 1.0, [h](int i, int) { return i >= 21 ? h : 0.0; });
            const VerticalReport r = walkPair(gr, {0.25, 10.25, 0.0}, {40.25, 10.25, h}, step);
            CHECK(r.pass());
            CHECK(r.ground[0] == (h < 0.45 ? VGroundOption::Follow : VGroundOption::Bench));
            CHECK(r.ground[1] == r.ground[0]);
        }
        // A hump rising over 5 m and falling over 5 m (x 15-25) under a level path: 1.38 m is a Follow, 1.42 m
        // is over the 10 m limit and a bench.
        for (const double peak : {1.38, 1.42}) {
            CAPTURE(peak);
            const GroundGrid gr = fillGrid(z, 1.0, [peak](int i, int) {
                const int d = i <= 20 ? i - 15 : 25 - i;
                return d > 0 ? peak * d / 5.0 : 0.0;
            });
            const VerticalReport r = walkPair(gr, {0.25, 10.25, 0.0}, {40.25, 10.25, 0.0}, step);
            CHECK(r.pass());
            CHECK(r.ground[0] == (peak < 1.4 ? VGroundOption::Follow : VGroundOption::Bench));
        }
        // Ruling 18270 pt 4's level path over a 2.4 m valley (here a V at 12 %, x 10-50): still a Follow, 1.2 m
        // in the worst 10 m and 0.12 m in the worst 1 m; no bench (it cuts 2.4 m).
        {
            const GroundGrid gr = fillGrid(z, 1.0, [](int i, int) {
                const int d = i <= 30 ? i - 10 : 50 - i;
                return d > 0 ? -0.12 * d : 0.0;
            });
            const VerticalReport r = walkPair(gr, {0.25, 10.25, 0.0}, {59.25, 10.25, 0.0}, step);
            CHECK(r.pass());
            CHECK(r.ground[0] == VGroundOption::Follow);
            VerticalLimits noFollow;
            noFollow.sampleStep = step;
            noFollow.groundGrade = 0.11; // 1.1 m per 10 m: the valley is then no Follow and no bench
            static VerticalGraph g;
            freshGraph(g);
            g.addNode({0.25, 10.25, 0.0});
            g.addNode({59.25, 10.25, 0.0});
            g.addLink(0, 1, VLinkKind::Walk, true);
            g.addLink(0, 1, VLinkKind::Walk, true);
            const VerticalReport n = checkVerticalRoutes(g, gr, measuredEnvelope(), noFollow);
            REQUIRE(n.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(n.faults[0].value == doctest::Approx(1.2).epsilon(1e-5));
        }
    }
}

TEST_CASE("vertical routes: finite huge input faults, never passes (ruling 19026 pt 3)") {
    static VerticalGraph g;
    static FlatGround flat;
    // Pinned probes (pt 3.6). Nodes 1e30 apart, by every link kind: BadPosition.
    for (const VLinkKind k : {VLinkKind::Walk, VLinkKind::Bridge, VLinkKind::Stair}) {
        freshGraph(g);
        g.addNode({0, 0, 0});
        g.addNode({1e30, 0, 0});
        g.addLink(0, 1, k, k == VLinkKind::Walk);
        g.addLink(0, 1, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, flat.grid, measuredEnvelope());
        CHECK_FALSE(r.pass());
        CHECK(r.count(VFaultKind::BadPosition) == 1);
    }
    // 2 x 2 grids with cells of 1e12, 1e20 and 1e30, each under a path of that length: the grid is not valid and
    // the path is not a position.
    for (const double cell : {1e12, 1e20, 1e30}) {
        static float z4[4] = {0, 0, 0, 0};
        GroundGrid gr;
        gr.cell = cell;
        gr.w = gr.h = 2;
        gr.z = z4;
        CHECK_FALSE(gr.valid());
        freshGraph(g);
        g.addNode({0, 0, 0});
        g.addNode({cell, 0, 0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, gr, measuredEnvelope());
        CHECK_FALSE(r.pass());
        CHECK(r.count(VFaultKind::BadPosition) == 1);
        freshGraph(g); // a path inside the coordinate bound on that grid: no ground
        g.addNode({0, 0, 0});
        g.addNode({1e6, 0, 0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        r = checkVerticalRoutes(g, gr, measuredEnvelope());
        CHECK(r.count(VFaultKind::NoGround) == 2);
    }
    // A stair rise of 1e30: as a link it is not a position; laid out alone it has too many risers.
    {
        freshGraph(g);
        g.addNode({0, 0, 0});
        g.addNode({10, 0, 1e30});
        g.addLink(0, 1, VLinkKind::Stair);
        g.addLink(0, 1, VLinkKind::Stair);
        CHECK(checkVerticalRoutes(g, flat.grid, measuredEnvelope()).count(VFaultKind::BadPosition) == 1);
        StairSpec s;
        s.run = 10.0;
        for (const double rise : {1e30, 1e10, 1.0e7, 1.0e7 * (1.0 + 1e-9)}) {
            s.rise = rise;
            CHECK(layoutStair(s).fault == StairFault::TooManyRisers);
        }
    }
    // maxPerFlight at INT_MAX and INT_MAX - 1: a bad spec, laid out alone and given to the checker.
    for (const int per : {INT_MAX, INT_MAX - 1}) {
        StairSpec s;
        s.rise = 3.0;
        s.run = 6.0;
        s.maxPerFlight = per;
        CHECK(layoutStair(s).fault == StairFault::BadSpec);
        freshGraph(g);
        ring(g);
        const VerticalReport r = checkVerticalRoutes(g, flat.grid, measuredEnvelope(), VerticalLimits{}, s);
        REQUIRE(r.faultCount == 1);
        CHECK(r.faults[0].kind == VFaultKind::BadSpec);
    }
    // Both sides of every bound (pts 3.3-3.5).
    {
        StairSpec s;
        s.rise = 3.0;
        s.run = 6.0;
        s.maxPerFlight = StairSpec::kMaxPerFlight;
        CHECK(layoutStair(s).fault == StairFault::None);
        s.maxPerFlight = StairSpec::kMaxPerFlight + 1;
        CHECK(layoutStair(s).fault == StairFault::BadSpec);
        s = StairSpec{};
        s.rise = 1.0;
        s.run = 2000.0;
        s.riserLo = s.riserAim = StairSpec::kMinRiser;
        s.riserHi = 0.02;
        s.maxPerFlight = StairSpec::kMaxPerFlight;
        CHECK(layoutStair(s).fault == StairFault::None);
        s.riserLo = s.riserAim = StairSpec::kMinRiser * (1.0 - 1e-6);
        CHECK(layoutStair(s).fault == StairFault::BadSpec);
        s = StairSpec{};
        s.rise = 3.0;
        s.run = 20.0;
        s.riserLo = 0.5;
        s.riserAim = s.riserHi = StairSpec::kMaxRiser;
        CHECK(layoutStair(s).fault == StairFault::None);
        s.riserAim = s.riserHi = StairSpec::kMaxRiser * (1.0 + 1e-6);
        CHECK(layoutStair(s).fault == StairFault::BadSpec);
        // The riser count bound: rise / riserLo at 1e9 passes the bound (and then has too many risers); a rise
        // that needs no more than the flights hold lays out.
        s = StairSpec{};
        s.run = 1.0e9;
        s.rise = 1.0e9 * s.riserLo * (1.0 - 1e-12);
        CHECK(layoutStair(s).fault == StairFault::TooManyRisers);
    }
    {
        static float z4[4] = {0, 0, 0, 0};
        GroundGrid gr;
        gr.w = gr.h = 2;
        gr.z = z4;
        gr.cell = GroundGrid::kMinCell;
        CHECK(gr.valid());
        gr.cell = GroundGrid::kMinCell * (1.0 - 1e-9);
        CHECK_FALSE(gr.valid());
        gr.cell = GroundGrid::kMaxExtent / 2.0;
        CHECK(gr.valid());
        gr.cell = GroundGrid::kMaxExtent / 2.0 * (1.0 + 1e-9);
        CHECK_FALSE(gr.valid());
        gr.cell = std::nan("");
        CHECK_FALSE(gr.valid());
        gr.cell = HUGE_VAL;
        CHECK_FALSE(gr.valid());
        gr.cell = 1.0;
        gr.x0 = -GroundGrid::kMaxOrigin;
        gr.y0 = GroundGrid::kMaxOrigin;
        CHECK(gr.valid());
        gr.x0 = -GroundGrid::kMaxOrigin * (1.0 + 1e-9);
        CHECK_FALSE(gr.valid());
        gr.x0 = 0.0;
        gr.y0 = std::nan("");
        CHECK_FALSE(gr.valid());
        gr.y0 = 0.0;
        gr.w = 100001; // 100 001 m at 1 m
        CHECK_FALSE(gr.valid());
        gr.w = 2;
        gr.h = 100001;
        CHECK_FALSE(gr.valid());
    }
    for (int side = 0; side < 2; ++side) { // the coordinate bound: 1e6 m is a position, just past it is not
        const double c = VerticalGraph::kMaxCoord * (side == 0 ? 1.0 : 1.0 + 1e-9);
        freshGraph(g);
        g.addNode({0, 0, 0});
        g.addNode({c, -c, 0});
        g.addNode({0, 0, -c});
        g.addLink(0, 1, VLinkKind::Bridge);
        g.addLink(1, 0, VLinkKind::Bridge);
        g.addLink(0, 2, VLinkKind::Catch);
        g.addLink(2, 0, VLinkKind::Catch);
        const VerticalReport r = checkVerticalRoutes(g, flat.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::BadPosition) == (side == 0 ? 0u : 2u));
    }
}

TEST_CASE("vertical routes rule 4: the sample cap (ruling 19026 pt 3.4)") {
    // A straight path along y = 0.5 from x = 0.5 on a 1 m grid at step 0.01: 100 L + 1 fixed samples and L
    // x-line crossings. L 10381 is 1 048 482 samples, under the cap; L 10382 is 1 048 583, over it.
    static float z[10400 * 2];
    GroundGrid gr;
    gr.w = 10400;
    gr.h = 2;
    gr.z = z;
    static VerticalGraph g;
    for (const int len : {10381, 10382}) {
        CAPTURE(len);
        freshGraph(g);
        g.addNode({0.5, 0.5, 0.0});
        g.addNode({0.5 + len, 0.5, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk);
        VerticalLimits lim;
        lim.sampleStep = 0.01;
        const VerticalReport r = checkVerticalRoutes(g, gr, measuredEnvelope(), lim);
        if (len == 10381) {
            CHECK(r.pass());
            CHECK(r.ground[0] == VGroundOption::Follow);
        } else {
            REQUIRE(r.faultCount == 1);
            CHECK(r.faults[0].kind == VFaultKind::GroundSampleCap);
            CHECK(r.faults[0].value == doctest::Approx(101.0 * len + 1.0).epsilon(1e-6));
            CHECK(r.faults[0].value > VerticalLimits::kMaxGroundSamples);
            CHECK(r.ground[0] == VGroundOption::None);
        }
    }
    // The longest ground path (368 m) at step 0.01 on the 1 m grid is about 37 000 samples, far under the cap.
    CHECK(368.0 / 0.01 + 1.0 + 2.0 * 368.0 < VerticalLimits::kMaxGroundSamples / 20.0);
    // A 10 m stretch denser than the windows hold (a zigzag of 0.004 m legs, 2 000 waypoints) is the same fault;
    // with 1 000 waypoints it is judged.
    static FlatGround flat;
    for (const int pts : {1000, 2000}) {
        CAPTURE(pts);
        freshGraph(g);
        g.addNode({5.0, 5.5, 0.0});
        g.addNode({5.0, 5.5 + (pts % 2 == 0 ? 0.004 : 0.0), 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        for (int k = 1; k <= pts; ++k) CHECK(g.addPoint(5.0, 5.5 + (k % 2 == 1 ? 0.004 : 0.0)));
        g.addLink(0, 1, VLinkKind::Walk);
        VerticalLimits lim;
        lim.sampleStep = 0.01;
        const VerticalReport r = checkVerticalRoutes(g, flat.grid, measuredEnvelope(), lim);
        if (pts == 1000) {
            CHECK(r.pass());
            CHECK(r.ground[0] == VGroundOption::Bench); // under 10 m long
        } else {
            REQUIRE(r.faultCount == 1);
            CHECK(r.faults[0].kind == VFaultKind::GroundSampleCap);
            CHECK(r.faults[0].value == doctest::Approx(-1.0));
        }
    }
}

namespace {

// The sample steps ruling 19439 pt 3 runs the step-invariance cases at: 19026 pt 5's four, plus 0.6 and 0.7.
constexpr double kSteps6[] = {1.0, 0.7, 0.6, 0.5, 0.25, 0.01};

// Two parallel ground walks from a to b under the given limits.
VerticalReport walkPairLim(const GroundGrid& grid, VNode a, VNode b, const VerticalLimits& lim) {
    static VerticalGraph g;
    freshGraph(g);
    g.addNode(a);
    g.addNode(b);
    g.addLink(0, 1, VLinkKind::Walk, true);
    g.addLink(0, 1, VLinkKind::Walk, true);
    return checkVerticalRoutes(g, grid, measuredEnvelope(), lim);
}

// Limits at `step` with rule 3's walk grade lifted, so a steep ground path reports only rule 4.
VerticalLimits groundOnly(double step) {
    VerticalLimits lim;
    lim.sampleStep = step;
    lim.walkGrade = 1e3;
    return lim;
}

} // namespace

TEST_CASE("vertical routes rule 4: Follow does not depend on the step on ground linear between samples (ruling 19439 pt 3)") {
    static float z[64 * 64];
    constexpr double lengths[] = {10.0, 10.01, 10.5, 10.9, 11.0};
    // The 10 m rule on planes along x: a 20 m grid from x 100, and a 1 m grid from x 3.3. 15 %, 14.25 % and
    // 14.05 % fault (no bench either: the grade is over 14 %), with the exact 10 m rise; 13.95 % is a Follow.
    struct Plane {
        double cell, x0, y0;
    };
    for (const Plane pl : {Plane{20.0, 100.0, 100.0}, Plane{1.0, 3.3, 10.3}}) {
        for (const double slope : {0.15, 0.1425, 0.1405, 0.1395}) {
            const GroundGrid gr = fillGrid(z, pl.cell, [&](int i, int) { return slope * pl.cell * i; });
            for (const double len : lengths) {
                for (const double step : kSteps6) {
                    CAPTURE(pl.cell);
                    CAPTURE(slope);
                    CAPTURE(len);
                    CAPTURE(step);
                    const VerticalReport r = walkPairLim(gr, {pl.x0, pl.y0, slope * pl.x0},
                                                         {pl.x0 + len, pl.y0, slope * (pl.x0 + len)}, groundOnly(step));
                    if (slope > 0.14) {
                        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
                        CHECK(r.faults[0].value == doctest::Approx(slope * 10.0).epsilon(1e-4));
                        CHECK(r.ground[0] == VGroundOption::None);
                    } else {
                        CHECK(r.pass());
                        CHECK(r.ground[0] == VGroundOption::Follow);
                    }
                }
            }
        }
    }
    // The 1 m rule alone (the 10 m limit lifted), on a plane along x on a 20 m grid and on a 1 m grid at 45
    // degrees from the node (3, 3). The 1 m limit is a 45 % slope, so "15 %" reads as 15/14 of the limit: slopes
    // of 15/14, 14.25/14 and 1.005 times 0.45 are no Follow (a bench: the plane is cut nowhere); 0.995 times is.
    struct Tilt {
        double cell, theta, x0, y0;
    };
    for (const Tilt t : {Tilt{20.0, 0.0, 100.0, 100.0}, Tilt{1.0, 0.78539816339744831, 3.0, 3.0}}) {
        const double ct = std::cos(t.theta), st = std::sin(t.theta);
        for (const double k : {15.0 / 14.0, 14.25 / 14.0, 1.005, 0.995}) {
            const double slope = 0.45 * k;
            const GroundGrid gr =
                fillGrid(z, t.cell, [&](int i, int j) { return slope * (ct * i * t.cell + st * j * t.cell); });
            for (const double len : lengths) {
                for (const double step : kSteps6) {
                    CAPTURE(t.cell);
                    CAPTURE(k);
                    CAPTURE(len);
                    CAPTURE(step);
                    VerticalLimits lim = groundOnly(step);
                    lim.groundGrade = 1e3;
                    const double bx = t.x0 + len * ct, by = t.y0 + len * st;
                    const VerticalReport r = walkPairLim(gr, {t.x0, t.y0, slope * (ct * t.x0 + st * t.y0)},
                                                         {bx, by, slope * (ct * bx + st * by)}, lim);
                    CHECK(r.pass());
                    CHECK(r.ground[0] == (k > 1.0 ? VGroundOption::Bench : VGroundOption::Follow));
                }
            }
        }
    }
}

TEST_CASE("vertical routes rule 4: each window reads the ground at both its ends (ruling 19439 pt 3)") {
    // A steep ramp then a gentle one, kinks on grid lines (so they are samples), and the worst window starting at
    // the first kink and ending between samples: only the end ahead of that sample finds it. Mirrored, the worst
    // window ends at a kink and starts between samples: only the end behind finds it. Each is just over its limit
    // (1.402 m in 10 m, 0.452 m in 1 m); a window a sample off reads under it at the coarse steps.
    static float z[64 * 64];
    static float z1[160 * 4];
    for (const double step : kSteps6) {
        CAPTURE(step);
        // The 10 m rule on a 0.75 m grid: flat to x 7.5, 40 % to x 10.5, then 0.202 / 7 per m. The worst window
        // is x 7.5-17.5 (ahead), or mirrored about x 30.75, x 13.25-23.25 (behind).
        const double s2 = 0.202 / 7.0;
        const auto f10 = [s2](double x) { return x <= 7.5 ? 0.0 : x <= 10.5 ? 0.4 * (x - 7.5) : 1.2 + s2 * (x - 10.5); };
        for (const bool mirror : {false, true}) {
            CAPTURE(mirror);
            const GroundGrid gr =
                fillGrid(z, 0.75, [&](int i, int) { return mirror ? f10(30.75 - 0.75 * i) : f10(0.75 * i); });
            const double xa = mirror ? 0.45 : 0.3, xb = xa + 30.0;
            const double za = mirror ? f10(30.75 - xa) : f10(xa), zb = mirror ? f10(30.75 - xb) : f10(xb);
            const VerticalReport r = walkPairLim(gr, {xa, 7.6, za}, {xb, 7.6, zb}, groundOnly(step));
            CHECK(r.pass());
            CHECK(r.ground[0] == VGroundOption::Bench); // the 30 m chord is within 1.5 m of the ground
            VerticalLimits noBench = groundOnly(step);
            noBench.benchCutFill = 0.1;
            const VerticalReport n = walkPairLim(gr, {xa, 7.6, za}, {xb, 7.6, zb}, noBench);
            REQUIRE(n.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(n.faults[0].value == doctest::Approx(1.402).epsilon(1e-5));
        }
        // The 1 m rule alone on a 0.075 m grid 160 x 4: flat to x 3.0, 100 % to x 3.3, then 0.152 / 0.7 per m.
        // The worst 1 m is x 3.0-4.0 (ahead), or mirrored about x 10.65, x 6.65-7.65 (behind).
        const double g2 = 0.152 / 0.7;
        const auto f1 = [g2](double x) { return x <= 3.0 ? 0.0 : x <= 3.3 ? (x - 3.0) : 0.3 + g2 * (x - 3.3); };
        for (const bool mirror : {false, true}) {
            CAPTURE(mirror);
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 160; ++i)
                    z1[j * 160 + i] = static_cast<float>(mirror ? f1(10.65 - 0.075 * i) : f1(0.075 * i));
            GroundGrid gr;
            gr.cell = 0.075;
            gr.w = 160;
            gr.h = 4;
            gr.z = z1;
            const double xa = mirror ? 0.34 : 0.31, xb = xa + 10.0;
            const double za = mirror ? f1(10.65 - xa) : f1(xa), zb = mirror ? f1(10.65 - xb) : f1(xb);
            VerticalLimits lim = groundOnly(step);
            lim.groundGrade = 1e3;
            lim.benchCutFill = 0.01;
            const VerticalReport r = walkPairLim(gr, {xa, 0.1, za}, {xb, 0.1, zb}, lim);
            REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
            CHECK(r.faults[0].value == doctest::Approx(0.452).epsilon(1e-5));
            CHECK(r.ground[0] == VGroundOption::None);
        }
    }
}

TEST_CASE("vertical routes rule 4: a level path over a 2.4 m valley is a Follow at every step (ruling 19439 pt 7)") {
    // Ruling 17901's probe C as given: a 64 x 64 grid at 1 m, z = -0.12 min(x, 40 - x) for x 0-40 and 0 beyond,
    // under a level path from (0, 10) to (40, 10).
    static float z[64 * 64];
    const GroundGrid gr = fillGrid(z, 1.0, [](int i, int) { return i <= 40 ? -0.12 * (i < 40 - i ? i : 40 - i) : 0.0; });
    for (const double step : kSteps6) {
        CAPTURE(step);
        const VerticalReport r = walkPair(gr, {0.0, 10.0, 0.0}, {40.0, 10.0, 0.0}, step);
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Follow);
    }
}

TEST_CASE("vertical routes rule 4: a window ending at the path end is read from behind at the last sample (ruling 19874)") {
    // The mirrored ramps of the case above, cut so the worst window ends exactly at the path end (a kink on a grid
    // line) and starts between samples. No window ahead reaches past the end, so only the end behind read at the
    // last sample finds it.
    static float z[64 * 64];
    static float z1[200 * 4];
    for (const double step : kSteps6) {
        CAPTURE(step);
        // The 10 m rule: the worst window is x 13.25-23.25, and the path ends at x 23.25.
        const double s2 = 0.202 / 7.0;
        const auto f10 = [s2](double x) { return x <= 7.5 ? 0.0 : x <= 10.5 ? 0.4 * (x - 7.5) : 1.2 + s2 * (x - 10.5); };
        const GroundGrid gr = fillGrid(z, 0.75, [&](int i, int) { return f10(30.75 - 0.75 * i); });
        const double xa = 0.45, xb = 23.25;
        VerticalLimits noBench = groundOnly(step);
        noBench.benchCutFill = 0.1;
        const VerticalReport n = walkPairLim(gr, {xa, 7.6, f10(30.75 - xa)}, {xb, 7.6, f10(30.75 - xb)}, noBench);
        REQUIRE(n.count(VFaultKind::GroundNotFollowed) == 2);
        CHECK(n.faults[0].value == doctest::Approx(1.402).epsilon(1e-5));
        // The 1 m rule alone on a 0.075 m grid 200 x 4, mirrored about x 13.65 so the path is over 10 m: the worst
        // 1 m is x 9.65-10.65, and the path ends at x 10.65.
        const double g2 = 0.152 / 0.7;
        const auto f1 = [g2](double x) { return x <= 3.0 ? 0.0 : x <= 3.3 ? (x - 3.0) : 0.3 + g2 * (x - 3.3); };
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 200; ++i)
                z1[j * 200 + i] = static_cast<float>(f1(13.65 - 0.075 * i));
        GroundGrid g1;
        g1.cell = 0.075;
        g1.w = 200;
        g1.h = 4;
        g1.z = z1;
        const double ya = 0.34, yb = 10.65;
        VerticalLimits lim = groundOnly(step);
        lim.groundGrade = 1e3;
        lim.benchCutFill = 0.01;
        const VerticalReport r = walkPairLim(g1, {ya, 0.1, f1(13.65 - ya)}, {yb, 0.1, f1(13.65 - yb)}, lim);
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
        CHECK(r.faults[0].value == doctest::Approx(0.452).epsilon(1e-5));
        CHECK(r.ground[0] == VGroundOption::None);
    }
}
