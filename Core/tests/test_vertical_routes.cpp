// Vertical travel routes: the route checker (rules 1-4, the lead envelope) and the stair layout.
// Synthetic graphs only.
#include "AllocCounter.h"
#include "ftcore/VerticalRoutes.h"

#include <doctest/doctest.h>

using namespace ftcore;

namespace {

LeadEnvelope measuredEnvelope() {
    LeadEnvelope e;
    e.vault = {0.5, 1.0};
    e.climb = {1.0, 2.2};
    e.catchUp = {1.5, 3.0};
    e.drop = {0.0, 2.5};
    e.halfJump = {0.0, 0.0}; // design only, not measured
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

} // namespace

TEST_CASE("vertical routes: a closed ring of ground walks passes, one loop") {
    static VerticalGraph g;
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::SplitRoutes) == 0);
    CHECK(r.count(VFaultKind::LeadOnlyAlone) == 0);
    CHECK(r.components == 1);
    CHECK(r.pass());
}

TEST_CASE("vertical routes rule 2: dead ends, lookouts and onward ends") {
    static VerticalGraph g;
    g = VerticalGraph{};
    ring(g);
    const int spur = g.addNode({0, -10, 0});
    g.addLink(0, spur, VLinkKind::Walk, true);
    static FlatGround ground;
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::DeadEnd) == 1);
    CHECK(r.faults[0].index == spur);
    CHECK(r.faults[0].value == doctest::Approx(1.0));

    static VerticalGraph h;
    h = VerticalGraph{};
    ring(h);
    h.addNode({0, -10, 0, VNodeTag::Lookout});
    h.addLink(0, 4, VLinkKind::Walk, true);
    h.addNode({20, -10, 0, VNodeTag::Onward});
    h.addLink(1, 5, VLinkKind::Walk, true);
    r = checkVerticalRoutes(h, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    CHECK(r.independentLoops == 1);

    // A lead-only link does not count toward the degree.
    static VerticalGraph k;
    k = VerticalGraph{};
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
    // A small step is fine at any grade; a big rise needs 14 % or less.
    g = VerticalGraph{};
    ring(g);
    const int up = g.addNode({20, -4, 0.4}); // 0.4 m over 4 m: under the step-up
    g.addLink(1, up, VLinkKind::Walk);
    g.addLink(up, 1, VLinkKind::Walk);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::WalkTooSteep) == 0);

    g = VerticalGraph{};
    ring(g);
    const int hi = g.addNode({20, -10, 1.5}); // 1.5 m over 10 m = 15 %
    const int steep = g.addLink(1, hi, VLinkKind::Walk);
    g.addLink(hi, 2, VLinkKind::Stair);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::WalkTooSteep) == 1);
    CHECK(r.faults[0].index == steep);
    CHECK(r.faults[0].value == doctest::Approx(0.15));

    g = VerticalGraph{};
    ring(g);
    const int at14 = g.addNode({20, -10, 1.4}); // exactly 14 %
    g.addLink(1, at14, VLinkKind::Walk);
    g.addLink(at14, 2, VLinkKind::Stair);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());

    // Bridges: 8 % passes, 9 % fails.
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
        g = VerticalGraph{};
        ring(g);
        const int n = g.addNode({20, -10, 0.6});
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
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 4.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, s10.grid, measuredEnvelope());
        CHECK(r.pass());
    }
    {
        static SlopeGround s20(0.20);
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 8.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Stair);
        const VerticalReport r = checkVerticalRoutes(g, s20.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::WalkTooSteep) == 1);
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 1);
        CHECK(r.faults[1].value == doctest::Approx(0.20).epsilon(0.01));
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({40, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        VerticalReport r = checkVerticalRoutes(g, block, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundNotFollowed) == 1);
        g = VerticalGraph{};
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
    // Under the 10 m window the path's own grade stands in, as in the table check: a level 8 m path over a 3 m
    // ridge is not caught by rule 4 (an open point for the orchestrator), but its ends must be on the ground.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = (i >= 3 && i <= 5) ? 3.0f : 0.0f;
        GroundGrid ridge;
        ridge.w = ridge.h = 64;
        ridge.z = z;
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({8, 10, 0.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(checkVerticalRoutes(g, ridge, measuredEnvelope()).pass());
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({4, 10, 0.0}); // ends on the ridge's top
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        CHECK(checkVerticalRoutes(g, ridge, measuredEnvelope()).count(VFaultKind::GroundGap) == 2);
    }
    // No grid given.
    {
        g = VerticalGraph{};
        ring(g);
        const VerticalReport r = checkVerticalRoutes(g, GroundGrid{}, measuredEnvelope());
        CHECK(r.count(VFaultKind::NoGround) == 4);
    }
}

TEST_CASE("vertical routes: lead-only links against the envelope") {
    static FlatGround ground;
    static VerticalGraph g;
    g = VerticalGraph{};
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
    const int half = g.addLink(1, roof, VLinkKind::HalfJump);
    r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.count(VFaultKind::LeadOutOfRange) == 2); // vaultHigh, dropFar
    CHECK(r.count(VFaultKind::LeadWrongTop) == 1);
    CHECK(r.count(VFaultKind::DropUpward) == 1);
    CHECK(r.count(VFaultKind::LeadUnmeasured) == 1);
    bool sawHalf = false, sawUp = false;
    for (std::size_t i = 0; i < r.faultCount; ++i) {
        sawHalf = sawHalf || (r.faults[i].kind == VFaultKind::LeadUnmeasured && r.faults[i].index == half);
        sawUp = sawUp || (r.faults[i].kind == VFaultKind::DropUpward && r.faults[i].index == dropUp);
    }
    CHECK(sawHalf);
    CHECK(sawUp);

    // An unmeasured envelope (the clip log reads zeros) faults every lead-only link.
    r = checkVerticalRoutes(g, ground.grid, LeadEnvelope{});
    CHECK(r.count(VFaultKind::LeadUnmeasured) == 8);
}

TEST_CASE("vertical routes: capacity and bad links") {
    static VerticalGraph g;
    g = VerticalGraph{};
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == -1);
    CHECK_FALSE(g.addPoint(1, 1));
    g.addNode({});
    g.addNode({});
    CHECK(g.addLink(0, 0, VLinkKind::Walk) == -1);
    CHECK(g.addLink(0, 2, VLinkKind::Walk) == -1);
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == 0);
    for (std::size_t i = 2; i < VerticalGraph::kMaxNodes; ++i) CHECK(g.addNode({}) >= 0);
    CHECK(g.addNode({}) == -1);
    // Faults past the report's store still count.
    static FlatGround ground;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.faultCount > VerticalReport::kMaxFaults);
    CHECK_FALSE(r.pass());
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
} // namespace

TEST_CASE("stair layout: risers, flights, landings, straight and switchback") {
    StairSpec s;
    // 3.0 m: ceil(3.0 / 0.165) = 19 risers of 0.158, flights of 10 and 9, one landing; straight needs
    // 19 * 0.3 + 1.5 = 7.2 m, as the table check counts it.
    s.rise = 3.0;
    s.run = 7.2;
    StairPlan p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.risers == 19);
    CHECK(p.riser == doctest::Approx(3.0 / 19));
    CHECK_FALSE(p.switchback);
    REQUIRE(p.flightCount == 2);
    CHECK(p.flights[0].risers == 10);
    CHECK(p.flights[1].risers == 9);
    CHECK(p.landings[0].z == doctest::Approx(10 * 3.0 / 19));
    CHECK(p.planRun == doctest::Approx(7.2));
    CHECK(p.planWidth == doctest::Approx(1.2));

    // 7.0 m of run is short of 7.2: a switchback of two flights (10 treads and the far turn landing, 4.5 m).
    s.run = 7.0;
    p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.switchback);
    CHECK(p.flightCount == 2);
    CHECK(p.planWidth == doctest::Approx(2.4));
    CHECK(p.planRun == doctest::Approx(4.5));
    CHECK(p.flights[0].lane == 0);
    CHECK(p.flights[1].lane == 1);
    CHECK(p.flights[1].reversed);
    CHECK(p.landings[0].spansLanes);

    // On a 4.0 m run only flights of 3 risers fit, and flights two apart would stack under 2.1 m: no fit.
    s.run = 4.0;
    CHECK(layoutStair(s).fault == StairFault::DoesNotFit);
    s.headroom = 0.4; // a test value only, to show the split
    p = layoutStair(s);
    checkJoined(p, 3.0);
    CHECK(p.switchback);
    CHECK(p.flightCount == 7);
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
    CHECK(p.planRun == doctest::Approx(1.5 + 13 * 0.3 + 1.5));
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

TEST_CASE("vertical routes: the check and the layout allocate nothing") {
    static VerticalGraph g;
    g = VerticalGraph{};
    ring(g);
    g.addPoint(10, -5);
    static FlatGround ground;
    const LeadEnvelope env = measuredEnvelope();
    StairSpec s;
    s.rise = 6.0;
    s.run = 8.0;
    const std::uint64_t before = ftcore_test::allocStats().count;
    const VerticalReport r = checkVerticalRoutes(g, ground.grid, env);
    const StairPlan p = layoutStair(s);
    const std::uint64_t after = ftcore_test::allocStats().count;
    CHECK(r.pass()); // the waypoint bends the last ring link; flat ground, so it still passes
    CHECK(p.ok());
    if (ftcore_test::allocHookInstalled()) CHECK(after == before);
}
