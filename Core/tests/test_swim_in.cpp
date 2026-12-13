// SwimIn: the swim-in judge (made-up ground, water and doors only).
#include "ftcore/SwimIn.h"
#include "ftcore/GreyRoom.h"
#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/WorldChecks.h"

#include <ostream>
#include <doctest/doctest.h>

#include <algorithm>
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
    CHECK(v.startSwim == doctest::Approx(kSwimInStartOut - 1.0)); // to the face's end point, a metre out
    CHECK(v.startMiss == SwimInStartMiss::None);
    CHECK(v.startAngle == doctest::Approx(0.0));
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
// The angle (degrees) of the bearing from (px, py) to a metre out from the face off the door's inward normal.
double angleOff(const GreyDoorOut& d, double px, double py) {
    const double ex = d.x + d.nx, ey = d.y + d.ny;
    return std::acos(((ex - px) * -d.nx + (ey - py) * -d.ny) / std::hypot(ex - px, ey - py)) * 180.0 / 3.14159265358979323846;
}
// By brute force: the longest straight swim to a metre out from the face from any reached open cell out past it, within
// 20 m of the door, with a clear line (every 10 cm), and off the normal by at most `most` degrees. 0 when none.
double longestClear(const SwimGrid& g, const GreyDoorOut& d, double most) {
    double best = 0.0;
    for (std::size_t j = 0; j < g.ny; ++j)
        for (std::size_t i = 0; i < g.nx; ++i) {
            const std::size_t c = j * g.nx + i;
            const double px = g.x0 + static_cast<double>(i) * g.step, py = g.y0 + static_cast<double>(j) * g.step;
            if (!g.open(c) || !std::isfinite(g.dist[c])) continue;
            if ((px - d.x) * d.nx + (py - d.y) * d.ny <= 1.0 + 1e-9) continue;
            if (std::hypot(px - d.x, py - d.y) > kSwimInStartOut + 1e-9) continue;
            if (angleOff(d, px, py) > most + 1e-9) continue;
            if (!straightClear(g, d, px, py)) continue;
            best = std::max(best, std::hypot(d.x + d.nx - px, d.y + d.ny - py));
        }
    return best;
}
// A start taken: open, reached, within 20 m, a clear line, its swim and angle, facing the end point, at least the least.
void checkStart(const Scene& s, const SwimInVerdict& v) {
    const SwimGrid g = s.grid();
    REQUIRE(v.startOpen);
    std::size_t c = 0;
    REQUIRE(g.cellAt(v.startX, v.startY, c));
    CHECK(g.open(c));
    CHECK(std::isfinite(g.dist[c]));
    CHECK(std::hypot(v.startX - s.door.x, v.startY - s.door.y) <= kSwimInStartOut + 1e-9);
    CHECK(straightClear(g, s.door, v.startX, v.startY));
    const double ex = s.door.x + s.door.nx, ey = s.door.y + s.door.ny;
    CHECK(v.startSwim == doctest::Approx(std::hypot(ex - v.startX, ey - v.startY)));
    CHECK(v.startSwim >= kSwimInStartLeast);
    CHECK(v.startAngle == doctest::Approx(angleOff(s.door, v.startX, v.startY)).epsilon(1e-6));
    CHECK(v.startAngle <= v.startAngleMost + 1e-9);
    CHECK(v.startYaw == doctest::Approx(std::atan2(ey - v.startY, ex - v.startX) * 180.0 / 3.14159265358979323846));
    CHECK(v.startFeet == doctest::Approx(-kWaterSwimDraft).epsilon(1e-6));
    CHECK(v.startMiss == SwimInStartMiss::None);
}
// A 5 m channel in front of the face, x 35 to 39, its whole height; west of it land from x 10 to 34 but the row y 0, the
// swim's way in from the shore. The door at (40, 30), its host 10 x 10 m at (45, 30). The swim comes up the channel and
// arrives along the face: its last 25 m run straight up the row 1 m out (x 39).
Scene channelScene() {
    Scene s;
    for (std::size_t j = 1; j < kNy; ++j)
        for (std::size_t i = 10; i <= 34; ++i) s.heights[j * kNx + i] = heightValue(1.0);
    s.solids[0] = solid(45.0, 30.0, 10.0, 10.0, -6.0, 8.0);
    s.door.y = 30.0;
    return s;
}
// A pocket x x0 to 39, y 18 to 22, in front of the door, reached by a 1 m way up x `way` from y 23 to a canal along y 36
// to 38 from the shore; land elsewhere from x 10 to 39.
Scene pocketScene(std::size_t x0, std::size_t way) {
    Scene s;
    for (std::size_t j = 0; j < kNy; ++j)
        for (std::size_t i = 10; i <= 39; ++i) {
            const bool canal = j >= 36 && j <= 38 && i <= way;
            const bool path = i == way && j >= 23;
            const bool pocket = i >= x0 && j >= 18 && j <= 22;
            if (!(canal || path || pocket)) s.heights[j * kNx + i] = heightValue(1.0);
        }
    return s;
}
} // namespace

TEST_CASE("swim-in: the climb's angle, from the game's climb numbers") {
    // The lead's capsule 0.34 m (SwimCapsule; the game's CapsuleRadius 34 cm), the trace's reach kWaterClimbReachCm 90,
    // the nearest landing kWaterClimbOntoPastCm[0] 12 cm past the radius: onto 0.46 m. A 1.6 m door, the end point 1 m out.
    CHECK(kWaterClimbReachCm == doctest::Approx(90.0));
    CHECK(kWaterClimbOntoPastCm[0] == doctest::Approx(12.0));
    const double onto = 0.34 + kWaterClimbOntoPastCm[0] * 0.01;
    const double a = swimInClimbAngleMost(0.8, 1.0, onto, 0.34, kWaterClimbReachCm * 0.01);
    const double r = a * 3.14159265358979323846 / 180.0;
    CHECK(a > 17.0);
    CHECK(a < 18.5);
    CHECK(1.0 * std::tan(r) + onto * std::sin(r) + 0.34 == doctest::Approx(0.8).epsilon(1e-6)); // the capsule's edge at the door's
    // A wide door: the reach decides, past it the capsule meets the face before the trace does.
    CHECK(swimInClimbAngleMost(10.0, 1.0, onto, 0.34, 0.9) == doctest::Approx(std::acos(0.34 / 0.9) * 180.0 / 3.14159265358979323846));
    // A capsule as wide as the door: no angle.
    CHECK(swimInClimbAngleMost(0.34, 1.0, onto, 0.34, 0.9) == doctest::Approx(0.0));
    // The judge's own door: its climb's landing, 0.46 m past the face.
    const Scene s;
    const SwimInVerdict v = s.judge();
    CHECK(v.climbPast == doctest::Approx(onto));
    CHECK(v.startAngleMost == doctest::Approx(a));
}

TEST_CASE("swim-in: a solid on the straight line: the farthest open point on the door's normal") {
    // A post 1 x 7 m at (30, 20) on the straight line: every normal point to x 30 sees it; (31, 20), 9 m out, is clear.
    Scene s;
    s.solids.push_back(solid(30.0, 20.0, 1.0, 7.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(std::string(v.startWhy).find("crosses") != std::string::npos); // the straight point's reason, kept
    checkStart(s, v);
    CHECK(v.startKind == SwimInStartKind::Normal);
    CHECK(v.startX == doctest::Approx(31.0));
    CHECK(v.startY == doctest::Approx(20.0));
    CHECK(v.startSwim == doctest::Approx(8.0));
    CHECK(v.startAngle == doctest::Approx(0.0));
    CHECK(std::string(swimInStartKindName(v.startKind)) == "on the door's normal");
}

TEST_CASE("swim-in: the straight point on a pier: the normal point just this side of it") {
    // A pier wall x 20, y 10 to 30, across the straight line; the 20 m point stands on it, 19 m out is clear.
    Scene s;
    s.solids.push_back(solid(20.0, 20.0, 0.4, 20.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(std::string(v.startWhy) == "a solid stands there");
    checkStart(s, v);
    CHECK(v.startKind == SwimInStartKind::Normal);
    CHECK(v.startX == doctest::Approx(21.0));
    CHECK(v.startSwim == doctest::Approx(18.0));
}

TEST_CASE("swim-in: a door on a 5 m channel, the swim arriving along the face: the channel's far side on the normal") {
    // The old rule took a start only on the swim's route 20 m back, all of it 1 m out here, so none. Now the farthest
    // open normal point: (35, 30), 5 m out, a 4 m swim.
    const Scene s = channelScene();
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK(std::string(v.startWhy) == "not water"); // the straight point (20, 30) is on the land
    checkStart(s, v);
    CHECK(v.startKind == SwimInStartKind::Normal);
    CHECK(v.startX == doctest::Approx(35.0));
    CHECK(v.startY == doctest::Approx(30.0));
    CHECK(v.startSwim == doctest::Approx(4.0));
}

TEST_CASE("swim-in: the normal blocked near the door: the longest clear swim inside the climb's angle") {
    // A 3 m door (its angle about 40 degrees) with a 1 m post 3 m out on its normal: no normal point has a 3 m swim, so
    // the start is the cell inside the angle with the longest clear swim, past the post's side.
    Scene s;
    s.door.width = 3.0;
    s.solids.push_back(solid(37.0, 20.0, 1.0, 1.0, -6.0, 3.0));
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    checkStart(s, v);
    CHECK(v.startKind == SwimInStartKind::Clear);
    CHECK(v.startAngleMost > 35.0);
    CHECK(v.startAngle > 1.0);
    CHECK(v.startSwim == doctest::Approx(longestClear(s.grid(), s.door, v.startAngleMost)));
    CHECK(std::string(swimInStartKindName(v.startKind)) == "the clearest within 20 m inside the climb's angle");
}

TEST_CASE("swim-in: a 6 m pocket, the swim along the building's side: the farthest open point on the normal") {
    // A pocket x 35 to 39, y 17 to 23, in front of the door, open on the normal 1 to 5 m out; the swim comes in along
    // the building's side, up x 39 from a canal, a metre out. The start: (35, 20), 5 m out, a 4 m swim at no angle.
    Scene s;
    for (std::size_t j = 0; j < kNy; ++j)
        for (std::size_t i = 10; i <= 39; ++i) {
            const bool canal = j >= 36 && j <= 38;
            const bool path = i == 39 && j >= 23;
            const bool pocket = i >= 35 && j >= 17 && j <= 23;
            if (!(canal || path || pocket)) s.heights[j * kNx + i] = heightValue(1.0);
        }
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    checkStart(s, v);
    CHECK(v.startKind == SwimInStartKind::Normal);
    CHECK(v.startX == doctest::Approx(35.0));
    CHECK(v.startY == doctest::Approx(20.0));
    CHECK(v.startSwim == doctest::Approx(4.0));
    CHECK(v.startAngle == doctest::Approx(0.0));
}

TEST_CASE("swim-in FAILS its start: the clearest straight swim within 20 m is under 3 m") {
    // A pocket x 37 to 39 reached up x 39 (the way 1 m out, never a start): the longest swim is from a pocket corner,
    // (37, 18) to (39, 20), 2.83 m.
    const Scene s = pocketScene(37, 39);
    const SwimInVerdict v = s.judge();
    CHECK(v.pass); // the door itself: reached and climbed
    CHECK_FALSE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::None);
    CHECK(v.startMiss == SwimInStartMiss::Short);
    CHECK(v.startBest == doctest::Approx(std::hypot(2.0, 2.0)));
    CHECK(v.startBestAngle == doctest::Approx(45.0));
    CHECK(std::string(swimInStartMissName(v.startMiss)) == "the longest clear straight swim within 20 m is under the least");
}

TEST_CASE("swim-in FAILS its start: the only 3 m swim comes in past the climb's angle") {
    // A pocket x 37 to 39 reached up x 37: (37, 23) swims 3.61 m to (39, 20), 56.3 degrees off the normal.
    const Scene s = pocketScene(37, 37);
    const SwimInVerdict v = s.judge();
    CHECK(v.pass);
    CHECK_FALSE(v.startOpen);
    CHECK(v.startMiss == SwimInStartMiss::Slant);
    CHECK(v.startBest >= kSwimInStartLeast);
    CHECK(v.startBestAngle > v.startAngleMost);
    CHECK(longestClear(s.grid(), s.door, v.startAngleMost) < kSwimInStartLeast);
    CHECK(std::string(swimInStartMissName(v.startMiss)) == "the longest clear straight swim within 20 m is off the door's normal past the climb's angle");
}

TEST_CASE("swim-in: no swim to the door: no start of either kind") {
    Scene s;
    s.land(25, 27);
    const SwimInVerdict v = s.judge();
    CHECK_FALSE(v.startOpen);
    CHECK(v.startKind == SwimInStartKind::None);
    CHECK(v.startMiss == SwimInStartMiss::NoClear);
    CHECK(v.startBest == doctest::Approx(0.0));
    CHECK(std::string(swimInStartMissName(v.startMiss)) == "no clear straight swim to the door within 20 m");
    CHECK(std::string(swimInStartKindName(SwimInStartKind::Straight)) == "straight");
}

TEST_CASE("swim-in: the fail names") {
    CHECK(std::string(swimInFailName(SwimInFail::NotReached)) == "no swim reaches it");
    CHECK(std::string(swimInFailName(SwimInFail::SillHigh)) == "the sill is too high to climb out");
    CHECK(std::string(swimInFailName(SwimInFail::FrontDry)) == "no water in front of the door");
}

TEST_CASE("swim-in: the swim pilot's goal reads as two numbers, and is passed once across its line") {
    using namespace ftcore;
    const SwimGoal g = parseSwimGoal("12.50,40.00");
    CHECK(g.on);
    CHECK(g.x == doctest::Approx(12.5));
    CHECK(g.y == doctest::Approx(40.0));
    CHECK(parseSwimGoal("-5,3").on);
    CHECK_FALSE(parseSwimGoal("").on);
    CHECK_FALSE(parseSwimGoal("1").on);
    CHECK_FALSE(parseSwimGoal("1,2,3").on); // a point, not a start with its z
    CHECK_FALSE(parseSwimGoal("a,2").on);
    CHECK_FALSE(parseSwimGoal("1,").on);
    // Heading east at a door 7 m on: short of it, at it, past it; the heading's length does not matter.
    CHECK(swimGoalPast(5.0, 40.0, 12.0, 40.0, 1.0, 0.0) == doctest::Approx(-7.0));
    CHECK(swimGoalPast(12.0, 40.0, 12.0, 40.0, 3.0, 0.0) == doctest::Approx(0.0));
    CHECK(swimGoalPast(13.5, 44.0, 12.0, 40.0, 2.0, 0.0) == doctest::Approx(1.5)); // to one side: the line counts
    CHECK(swimGoalPast(0.0, 0.0, 0.0, 10.0, 0.0, -1.0) == doctest::Approx(10.0));  // heading south, past by 10
    CHECK(swimGoalPast(5.0, 5.0, 0.0, 0.0, 0.0, 0.0) < -1e300);                    // no heading: never past
    // A goal at a wall's face: the 34 cm body touching it stands with its middle 34 cm short, and is at its goal;
    // 10 cm of slack over the radius, no more; a never-past heading never reaches it.
    CHECK(swimGoalReached(-34.0, 34.0));
    CHECK(swimGoalReached(-44.0, 34.0));
    CHECK_FALSE(swimGoalReached(-44.5, 34.0));
    CHECK(swimGoalReached(5.0, 34.0));
    CHECK_FALSE(swimGoalReached(swimGoalPast(5.0, 5.0, 0.0, 0.0, 0.0, 0.0), 34.0));
    CHECK_FALSE(swimGoalReached(-11.0, 0.0)); // no body: the slack alone
    CHECK(swimGoalReached(-10.0, -3.0));      // a bad radius counts as none
    // Where it lets go, the climb still reaches the wall: the middle's farthest from the face is inside the reach.
    CHECK(34.0 + kSwimGoalSlackCm < kWaterClimbReachCm);
}
