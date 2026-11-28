// Vertical travel routes: the route checker (rules 1-4, the lead envelope) and the stair layout.
// Synthetic graphs only.
#include "AllocCounter.h"
#include "ftcore/VerticalRoutes.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <initializer_list>

using namespace ftcore;

namespace {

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
    g.link(static_cast<std::size_t>(climb)).topDepth = 1.0;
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
    g.addLink(0, spur, VLinkKind::Walk);
    static FlatGround ground;
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    REQUIRE(r.count(VFaultKind::DeadEnd) == 1);
    CHECK(r.faults[0].index == spur);
    CHECK(r.faults[0].value == doctest::Approx(1.0));

    static VerticalGraph h;
    h = VerticalGraph{};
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
    // Under 10 m there is no window: a short path passes only as a bench (ruling 18270 pt 3.1). A level 8 m path
    // over a 3 m ridge faults; over a 1.4 m ridge it is a bench and passes.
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
        g = VerticalGraph{};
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
    g = VerticalGraph{};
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

    // The capacities as ruled: 512 nodes, 1024 links, 2048 waypoints, 256 stored faults.
    CHECK(VerticalGraph::kMaxNodes == 512);
    CHECK(VerticalGraph::kMaxLinks == 1024);
    CHECK(VerticalGraph::kMaxPoints == 2048);
    CHECK(VerticalReport::kMaxFaults == 256);
    // Link capacity 1024 and point capacity 2048.
    g = VerticalGraph{};
    g.addNode({});
    g.addNode({});
    for (std::size_t i = 0; i < VerticalGraph::kMaxLinks; ++i) CHECK(g.addLink(0, 1, VLinkKind::Walk) == static_cast<int>(i));
    CHECK(g.linkCount() == VerticalGraph::kMaxLinks);
    CHECK(g.addLink(0, 1, VLinkKind::Walk) == -1);
    CHECK(g.linkCount() == VerticalGraph::kMaxLinks);
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    // The step-up exemption (0.45 m, the navmesh step left open in ruling 18270 pt 4.4): 0.45 m over 1 m passes,
    // 0.46 m over 1 m is a steep walk.
    for (int side = 0; side < 2; ++side) {
        g = VerticalGraph{};
        ring(g);
        const int s = g.addNode({21, 0, side == 0 ? 0.45 : 0.46});
        g.addLink(1, s, VLinkKind::Walk);
        g.addLink(s, 1, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::WalkTooSteep) == (side == 0 ? 0u : 2u));
    }
    // The A end's gap: lifted 0.46 m at the start faults, 0.45 m passes.
    for (int side = 0; side < 2; ++side) {
        g = VerticalGraph{};
        ring(g);
        const int s = g.addNode({30, 10, side == 0 ? 0.45 : 0.46});
        g.addLink(s, 1, VLinkKind::Walk, true);
        g.addLink(s, 2, VLinkKind::Walk);
        const VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
        CHECK(r.count(VFaultKind::GroundGap) == (side == 0 ? 0u : 1u));
        if (side == 1) CHECK(r.faults[0].value == doctest::Approx(0.46));
    }
    // A steep short path: 8 m on a 20 % slope, draped on the ground, has no window and fails as a bench on its
    // own grade; at 14 % it is a bench.
    {
        static SlopeGround s20(0.20);
        g = VerticalGraph{};
        g.addNode({10, 10, 2.0});
        g.addNode({18, 10, 3.6});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Stair);
        VerticalReport r = checkVerticalRoutes(g, s20.grid, measuredEnvelope());
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 1);
        CHECK(r.count(VFaultKind::WalkTooSteep) == 1);
        static SlopeGround s14(0.14);
        g = VerticalGraph{};
        g.addNode({10, 10, 1.4});
        g.addNode({18, 10, 1.4 + 8 * 0.14});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        r = checkVerticalRoutes(g, s14.grid, measuredEnvelope());
        CHECK(r.pass());
        CHECK(r.ground[0] == VGroundOption::Bench);
    }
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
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
            one = VerticalGraph{};
            many = VerticalGraph{};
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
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
        g = VerticalGraph{};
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
    // The last 10 m is a window of its own: a 40.5 m path whose ground climbs 2 m in its last metre. Sample-started
    // windows end by 39.6 m and see at most 12.6 %; the last window sees 20 %.
    {
        static float z[64 * 64];
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) z[j * 64 + i] = i >= 40 ? 2.0f : 0.0f;
        GroundGrid cliff;
        cliff.w = cliff.h = 64;
        cliff.z = z;
        g = VerticalGraph{};
        g.addNode({0, 10, 0.0});
        g.addNode({40.5, 10, 2.0});
        g.addLink(0, 1, VLinkKind::Walk, true);
        g.addLink(0, 1, VLinkKind::Walk, true);
        const VerticalReport r = checkVerticalRoutes(g, cliff, measuredEnvelope());
        REQUIRE(r.count(VFaultKind::GroundNotFollowed) == 2);
        CHECK(r.faults[0].value == doctest::Approx(0.2));
    }
}

TEST_CASE("vertical routes: bad positions and bad specs") {
    static FlatGround ground;
    static VerticalGraph g;
    const double nan = std::nan("");
    // A node not finite: one fault for the node, and the links it touches are not judged.
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    CHECK(checkVerticalRoutes(g, ground.grid, measuredEnvelope()).pass());
}

TEST_CASE("vertical routes: stair links lay out or fault") {
    static FlatGround ground;
    static VerticalGraph g;
    // A stair that lays out passes: 3 m on 10 m.
    g = VerticalGraph{};
    ring(g);
    const int top = g.addNode({20, -10, 3.0});
    g.addLink(1, top, VLinkKind::Stair);
    g.addLink(top, 1, VLinkKind::Stair);
    VerticalReport r = checkVerticalRoutes(g, ground.grid, measuredEnvelope());
    CHECK(r.pass());
    // 3 m on 3 m does not lay out; a stair straight up has no run.
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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
    g = VerticalGraph{};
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

    // Ruling 18270 pt 3.2: 7.70 m on a 6.06 m run. 47 risers as 10, 10, 9, 9, 9 in a five-flight
    // switchback, two near landings of 1.8 m, 6.00 m of run, 2.79 m of headroom.
    s = StairSpec{};
    s.rise = 7.70;
    s.run = 6.06;
    p = layoutStair(s);
    checkJoined(p, 7.70);
    CHECK(p.switchback);
    CHECK(p.risers == 47);
    REQUIRE(p.flightCount == 5);
    const int l009[5] = {10, 10, 9, 9, 9};
    for (int i = 0; i < 5; ++i) CHECK(p.flights[i].risers == l009[i]);
    CHECK(p.planRun == doctest::Approx(6.00));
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

TEST_CASE("vertical routes: the check and the layout allocate nothing") {
    static VerticalGraph g;
    g = VerticalGraph{};
    ring(g);
    g.addPoint(5, 10);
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
