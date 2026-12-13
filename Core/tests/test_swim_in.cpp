// SwimIn: the swim-in judge (made-up ground, water and doors only).
#include "ftcore/SwimIn.h"
#include "ftcore/GreyRoom.h"
#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/WorldChecks.h"

#include <ostream>
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

constexpr std::size_t kNx = 60, kNy = 40;

std::uint16_t heightValue(double h) { return static_cast<std::uint16_t>(32768.0 + h * 128.0); }

MassingBox solid(double cx, double cy, double sx, double sy, double z0, double z1, double rot = 0.0) {
    MassingBox b;
    b.id = "S";
    b.kind = "slab";
    b.cx = cx, b.cy = cy, b.sx = sx, b.sy = sy, b.z0 = z0, b.z1 = z1, b.rot = rot;
    return b;
}

// A 60 x 40 m ground at 1 m a sample: land 1 m up west of x = 10, the sea's bed 4.5 m down from x = 10 on, and the sea
// at level 0 over all of it; the entry's navmesh over the land. A host 10 x 10 m at (45, 20), from 6 m down to 8 m up,
// with a door out of its west face at (40, 20): 1.6 m wide, its sill 1.05, its head 2.40 over that, its passage 1 m
// deep; the room's floor 1.05 and its ceiling 4.0.
struct Scene {
    std::vector<std::uint16_t> heights;
    std::vector<WaterBody> bodies;
    std::vector<MassingBox> solids;
    std::vector<MassingVec> corners;
    std::vector<NavPolyRef> polys;
    std::vector<std::uint32_t> islandOf;
    std::uint32_t home = 0;
    GreyDoorOut door;
    double floor = 1.05, top = 4.0;

    Scene() {
        heights.resize(kNx * kNy);
        for (std::size_t j = 0; j < kNy; ++j)
            for (std::size_t i = 0; i < kNx; ++i) heights[j * kNx + i] = heightValue(i < 10 ? 1.0 : -4.5);
        bodies.push_back(waterSea(-100.f, 0.f, -10.f, 0.f));
        solids.push_back(solid(45.0, 20.0, 10.0, 10.0, -6.0, 8.0));
        corners = {{-0.4, -0.4, 1.0}, {9.4, -0.4, 1.0}, {9.4, 39.4, 1.0}, {-0.4, 39.4, 1.0}};
        NavPolyRef p;
        p.first = 0;
        p.count = 4;
        polys.push_back(p);
        islandOf.push_back(0);
        door.face = GreyFace::U0;
        door.x = 40.0, door.y = 20.0, door.nx = -1.0, door.ny = 0.0;
        door.width = 1.6, door.sill = 1.05, door.head = 3.45, door.depth = 1.0;
    }
    void land(std::size_t i0, std::size_t i1) {
        for (std::size_t j = 0; j < kNy; ++j)
            for (std::size_t i = i0; i <= i1; ++i) heights[j * kNx + i] = heightValue(1.0);
    }
    SwimGrid grid() const {
        const MassingGround ground{heights.data(), kNx, kNy, 1.0, 0.0, 0.0};
        SwimGrid g;
        swimGridInit(g, ground, bodies.data(), bodies.size());
        swimGridBlock(g, solids.data(), solids.size(), SwimCapsule{});
        swimGridShore(g, corners.data(), corners.size(), polys.data(), islandOf.data(), polys.size(), home);
        swimGridReach(g);
        return g;
    }
    SwimInVerdict judge() const { return swimInJudgeDoor(grid(), door, floor, top, SwimCapsule{}); }
};

} // namespace

TEST_CASE("swim-in: the grid's water, solids, shore and reach") {
    const Scene s;
    const SwimGrid g = s.grid();
    CHECK(g.nx == kNx);
    CHECK(g.ny == kNy);
    CHECK(g.waterCells == 50 * kNy);   // from x = 10 on
    CHECK(g.blockedCells == 11 * 11);  // the host's cells: their squares overlap it, x 40 to 50 and y 15 to 25
    CHECK(g.shoreCells == 10 * kNy);   // the land under the poly
    CHECK(g.seeds == kNy);             // the first water column, beside the shore
    CHECK(g.reached == 50 * kNy - 121);
    std::size_t c = 0;
    REQUIRE(g.cellAt(30.2, 20.4, c));
    CHECK(g.dist[c] == doctest::Approx(20.0)); // straight out from x = 10
    CHECK_FALSE(g.cellAt(-1.0, 20.0, c));
}

TEST_CASE("swim-in: a door the swim reaches and whose sill the lead climbs passes") {
    const Scene s;
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(v.fail == SwimInFail::None);
    CHECK(v.reached);
    CHECK(v.length == doctest::Approx(30.0)); // from x = 10 to the face at 40
    CHECK(v.level == doctest::Approx(0.0));
    CHECK(v.way == WaterExitClass::ClimbOut);
    CHECK(v.sillOverFeet == doctest::Approx(1.05 + kWaterSwimDraft).epsilon(1e-6));
    CHECK(v.climbTop == doctest::Approx(1.05));
    CHECK(v.climbPast == doctest::Approx(0.46)); // the first trace, in the passage
    CHECK(v.headroom == doctest::Approx(3.45 - (1.05 + 0.02 + 1.76)));
    CHECK(v.startOpen);
    CHECK(v.startX == doctest::Approx(20.0));
    CHECK(v.startY == doctest::Approx(20.0));
    CHECK(v.startFeet == doctest::Approx(-kWaterSwimDraft).epsilon(1e-6));
    CHECK(v.startYaw == doctest::Approx(0.0)); // facing +x, at the door
    CHECK(v.startKind == SwimInStartKind::Straight);
    CHECK(v.startBack == doctest::Approx(0.0));
}

TEST_CASE("swim-in FAILS: a sill too high to climb out") {
    Scene s;
    s.door.sill = 4.0;
    s.door.head = 6.4;
    const SwimInVerdict v = s.judge();
    CHECK_FALSE(v.pass);
    CHECK(v.reached);
    CHECK(v.fail == SwimInFail::SillHigh);
    CHECK(v.way == WaterExitClass::High);
}

TEST_CASE("swim-in FAILS: a room behind land (dry ground off the navmesh between the shore and the door)") {
    Scene s;
    s.land(25, 27);
    const SwimInVerdict v = s.judge();
    CHECK_FALSE(v.pass);
    CHECK_FALSE(v.reached);
    CHECK(v.fail == SwimInFail::NotReached);
    CHECK_FALSE(v.startOpen);
}

TEST_CASE("swim-in FAILS: a room outside the swim edge (no water in front of its door)") {
    Scene s;
    s.bodies[0] = waterSeaSwimEdge(-100.f, 42.f, 0.f, -10.f, 0.f);
    const SwimInVerdict v = s.judge();
    CHECK_FALSE(v.pass);
    CHECK(v.fail == SwimInFail::FrontDry);
    CHECK_FALSE(v.startOpen);
}

TEST_CASE("swim-in: a wall across the water blocks the swim; a deck over it or a slab under the feet does not") {
    Scene wall;
    wall.solids.push_back(solid(30.0, 20.0, 0.4, 40.0, -6.0, 3.0));
    CHECK(wall.judge().fail == SwimInFail::NotReached);
    Scene deck;
    deck.solids.push_back(solid(30.0, 20.0, 0.4, 40.0, 1.5, 1.7));
    CHECK(deck.judge().pass);
    Scene slab;
    slab.solids.push_back(solid(30.0, 20.0, 0.4, 40.0, -6.0, -2.0));
    CHECK(slab.judge().pass);
    // A wall turned 45 degrees across the whole width blocks too.
    Scene turned;
    turned.solids.push_back(solid(30.0, 20.0, 0.3, 80.0, -6.0, 3.0, 45.0));
    CHECK(turned.judge().fail == SwimInFail::NotReached);
}

TEST_CASE("swim-in: no swim slips through a corner two solids meet at") {
    Scene s;
    s.solids.push_back(solid(30.0, 10.0, 0.2, 20.0, -6.0, 3.0)); // x 30, y 0 to 20
    s.solids.push_back(solid(31.0, 30.5, 0.2, 19.0, -6.0, 3.0)); // x 31, y 21 to 40
    CHECK(s.judge().fail == SwimInFail::NotReached);
}

TEST_CASE("swim-in: the shore is the entry's island only") {
    Scene s;
    s.home = 1;
    const SwimGrid g = s.grid();
    CHECK(g.shoreCells == 0);
    CHECK(g.seeds == 0);
    CHECK(s.judge().fail == SwimInFail::NotReached);
}

TEST_CASE("swim-in: the climb by the game's own rule: a step-out, a sill under the feet, no wall, no room to stand") {
    Scene step;
    step.door.sill = -0.9; // within the lead's step over the feet (-1.28)
    CHECK(step.judge().pass);
    CHECK(step.judge().way == WaterExitClass::StepOut);
    Scene under;
    under.door.sill = -2.0;
    CHECK(under.judge().fail == SwimInFail::SillUnder);
    Scene low;
    low.door.sill = 0.05; // over the surface, but under the wall trace 10 cm over it
    CHECK(low.judge().fail == SwimInFail::NoWall);
    Scene head;
    head.door.head = 2.5; // the standing capsule (1.05 + 0.02 + 1.76) does not fit, in the passage or the room
    head.top = 2.5;
    CHECK(head.judge().fail == SwimInFail::NoStand);
    // The room's floor stands the climb when the passage is too short for the first traces to fall in it.
    Scene thin;
    thin.door.depth = 0.2;
    const SwimInVerdict v = thin.judge();
    CHECK(v.pass);
    CHECK(v.climbPast == doctest::Approx(0.46));
    CHECK(v.climbTop == doctest::Approx(1.05));
    CHECK(v.headroom == doctest::Approx(4.0 - (1.05 + 0.02 + 1.76)));
}

namespace {
// The straight line from (sx, sy) to a metre out from the door's face crosses only open water cells (every 10 cm).
bool straightClear(const SwimGrid& g, const GreyDoorOut& d, double sx, double sy) {
    const double ex = d.x + d.nx, ey = d.y + d.ny;
    for (int k = 0; k <= 400; ++k) {
        const double t = k / 400.0;
        std::size_t c = 0;
        if (!g.cellAt(sx + (ex - sx) * t, sy + (ey - sy) * t, c) || !g.open(c)) return false;
    }
    return true;
}
} // namespace

TEST_CASE("swim-in: a solid on the straight line: the start comes from the swim's route, nearer, past the solid") {
    // A post 1 x 7 m at (30, 20) on the straight line: the swim goes round it, and the route point 20 m back sees the
    // post on its straight line to the door, so the start is the first route point nearer whose line is clear.
    Scene s;
    s.solids.push_back(solid(30.0, 20.0, 1.0, 7.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(std::string(v.startWhy).find("crosses") != std::string::npos); // the straight point's reason, kept
    REQUIRE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::Route);
    CHECK(v.startBack > 1.0);
    CHECK(v.startBack < kSwimInStartOut);
    CHECK(v.startX == doctest::Approx(30.0)); // beside the post's end: (30, 16), 9.66 m back (4 straight, 4 diagonal)
    CHECK(v.startY == doctest::Approx(16.0));
    CHECK(v.startBack == doctest::Approx(4.0 + 4.0 * std::sqrt(2.0)));
    const SwimGrid g = s.grid();
    std::size_t c = 0;
    REQUIRE(g.cellAt(v.startX, v.startY, c));
    CHECK(g.open(c));
    CHECK(std::isfinite(g.dist[c]));
    CHECK(straightClear(g, s.door, v.startX, v.startY));
    CHECK(v.startFeet == doctest::Approx(-kWaterSwimDraft).epsilon(1e-6));
}

TEST_CASE("swim-in: a 1 m post on the straight line: the route steps round it, and the start is the nearest clear point") {
    // The route: straight in from (39, 20) to (31, 20), one diagonal round the post's cell, then straight along y 19.
    // At 20 m back its line to the door clips the post's cell; at (22, 19), 16.41 m back, it passes the post.
    Scene s;
    s.solids.push_back(solid(30.0, 20.0, 1.0, 1.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    REQUIRE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::Route);
    CHECK(v.startX == doctest::Approx(22.0));
    CHECK(v.startY == doctest::Approx(19.0));
    CHECK(v.startBack == doctest::Approx(15.0 + std::sqrt(2.0)));
    CHECK(straightClear(s.grid(), s.door, v.startX, v.startY));
}

TEST_CASE("swim-in: the straight point on a pier: the start is about 20 m back along the swim's route, facing the door") {
    // A pier wall x 20, y 10 to 30, across the straight line; the swim comes round its end.
    Scene s;
    s.solids.push_back(solid(20.0, 20.0, 0.4, 20.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(std::string(v.startWhy) == "a solid stands there");
    REQUIRE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::Route);
    CHECK(v.startBack >= kSwimInStartOut);
    CHECK(v.startBack < kSwimInStartOut + 1.5); // the step that passed 20 m: at most a diagonal
    CHECK(v.startX == doctest::Approx(22.0)); // (22, 10), 20.14 m back, round the pier's end
    CHECK(v.startY == doctest::Approx(10.0));
    CHECK(straightClear(s.grid(), s.door, v.startX, v.startY));
    const double ex = s.door.x - 1.0, ey = s.door.y; // the face's end point, a metre out
    CHECK(v.startYaw == doctest::Approx(std::atan2(ey - v.startY, ex - v.startX) * 180.0 / 3.14159265358979323846));
    CHECK(std::string(swimInStartKindName(v.startKind)) == "on the swim's route");
}

TEST_CASE("swim-in: no swim to the door: no start of either kind") {
    Scene s;
    s.land(25, 27);
    const SwimInVerdict v = s.judge();
    CHECK_FALSE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::None);
    CHECK(std::string(swimInStartKindName(SwimInStartKind::Straight)) == "straight");
}

TEST_CASE("swim-in: the fail names") {
    CHECK(std::string(swimInFailName(SwimInFail::NotReached)) == "no swim reaches it");
    CHECK(std::string(swimInFailName(SwimInFail::SillHigh)) == "the sill is too high to climb out");
    CHECK(std::string(swimInFailName(SwimInFail::FrontDry)) == "no water in front of the door");
}

