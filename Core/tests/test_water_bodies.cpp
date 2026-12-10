#include "ftcore/WaterBodies.h"

#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/Roads.h"
#include "ftcore/SeaWaves.h"
#include "ftcore/Terrain.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

// A north-south canal 9 m wide and 150 m long, floor 1.5 m, water 2.5 m, running north at 0.25 m/s.
RoadWater northCanal() {
    RoadWater w;
    w.id = "CN-A";
    w.cx = 896.5;
    w.cy = 739.0;
    w.sx = 7.0;
    w.sy = 148.0;
    w.z = 2.5;
    w.depth = 1.0;
    w.flowX = 0.0;
    w.flowY = 1.0;
    w.flow = 0.25;
    w.halfWidth = 3.5;
    return w;
}

// An east-west pool that meets the canal's north end: the two overlap over x 893 to 895.
RoadWater pool() {
    RoadWater w;
    w.id = "CN-B";
    w.cx = 820.0;
    w.cy = 800.0;
    w.sx = 150.0;
    w.sy = 26.0;
    w.z = 2.5;
    w.depth = 1.0;
    w.flowX = 1.0;
    w.flowY = 0.0;
    w.flow = 0.08;
    w.halfWidth = 13.0;
    return w;
}

void town(WaterBodies& water) {
    water.reset();
    REQUIRE(water.add(waterBodyFromCanal(northCanal())));
    REQUIRE(water.add(waterBodyFromCanal(pool())));
    REQUIRE(water.add(waterSea(940.f, 0.f, -33.f)));
}

WaterCapsule standing(Vec2 p, float groundZ) {
    WaterCapsule c;
    c.p = p;
    c.feetZ = groundZ;
    c.groundZ = groundZ;
    c.hasGround = true;
    c.height = 1.8f;
    return c;
}

} // namespace

static_assert(WorldTerrain::kWadeDepth == kWaterWadeDepth, "one wade depth");

TEST_CASE("water bodies: a canal row becomes a box with its level, bed and flow") {
    const WaterBody b = waterBodyFromCanal(northCanal());
    CHECK(b.kind == WaterKind::Canal);
    CHECK(b.shape == WaterShape::Box);
    CHECK(b.level == doctest::Approx(2.5f));
    CHECK(b.bed == doctest::Approx(1.5f));
    CHECK(b.flow.x == doctest::Approx(0.f));
    CHECK(b.flow.y == doctest::Approx(0.25f));
    CHECK(b.covers({896.5f, 700.f}));
    CHECK(b.covers({893.f, 665.f}));  // its corner: the edge is in
    CHECK_FALSE(b.covers({892.9f, 700.f})); // the bank
    CHECK_FALSE(b.covers({896.5f, 813.1f}));
}

TEST_CASE("water bodies: surface and depth inside, on the bank and outside every body") {
    static WaterBodies water;
    town(water);
    float z = -1.f;
    CHECK(water.surfaceHeight({896.5f, 700.f}, 0.f, z));
    CHECK(z == doctest::Approx(2.5f));
    CHECK(water.depth({896.5f, 700.f}) == doctest::Approx(1.f));
    // The bank, a step outside the wall.
    z = -1.f;
    CHECK_FALSE(water.surfaceHeight({892.5f, 700.f}, 0.f, z));
    CHECK(z == -1.f);
    CHECK(water.depth({892.5f, 700.f}) == 0.f);
    CHECK(water.bodyAt({500.f, 500.f}) == -1);
    // The sea, flat at the datum.
    CHECK(water.surfaceHeight({960.f, 300.f}, 12.f, z));
    CHECK(z == doctest::Approx(0.f));
    CHECK(water.depth({960.f, 300.f}) == doctest::Approx(33.f));
    CHECK(water.bodyAt({939.9f, 300.f}) == -1);
    CHECK(water.bodyAt({940.f, 300.f}) == 2); // on the edge
    CHECK_FALSE(water.bodyAt({std::nanf(""), 0.f}) >= 0);
}

TEST_CASE("water bodies: where two overlap, the higher surface, then the deeper, then the first") {
    static WaterBodies water;
    town(water);
    // The canal and the pool meet: same level and bed, so the first added.
    const Vec2 meet{894.f, 805.f};
    REQUIRE(water.body(0).covers(meet));
    REQUIRE(water.body(1).covers(meet));
    CHECK(water.bodyAt(meet) == 0);
    CHECK(water.depth(meet) == doctest::Approx(1.f));
    // A lock basin over the meeting point, a metre higher: it is the water there.
    WaterBody basin;
    basin.shape = WaterShape::Box;
    basin.kind = WaterKind::Pool;
    basin.centre = meet;
    basin.half = {1.f, 1.f};
    basin.level = 3.5f;
    basin.bed = 2.f;
    REQUIRE(water.add(basin));
    CHECK(water.bodyAt(meet) == 3);
    float z = 0.f;
    CHECK(water.surfaceHeight(meet, 0.f, z));
    CHECK(z == doctest::Approx(3.5f));
    CHECK(water.depth(meet) == doctest::Approx(1.5f));
    // Equal surfaces: the deeper.
    WaterBody pit = basin;
    pit.bed = 0.f;
    REQUIRE(water.add(pit));
    CHECK(water.bodyAt(meet) == 4);
    // The camera takes the body it is deepest in.
    const WaterCamera cam = water.camera(meet, 1.8f, 0.f);
    CHECK(cam.under);
    CHECK(cam.body == 4); // under the basin's bed, so the pit's (the canal's surface is only 0.7 m over the eye)
    CHECK(cam.depth == doctest::Approx(1.7f));
}

TEST_CASE("water bodies: a turned box, a polygon, and bodies that are refused") {
    static WaterBodies water;
    water.reset();
    WaterBody box;
    box.centre = {10.f, 10.f};
    box.half = {5.f, 1.f};
    box.cosYaw = std::cos(0.78539816f) * 3.f; // not unit: add() sets it right
    box.sinYaw = std::sin(0.78539816f) * 3.f;
    box.level = 1.f;
    box.bed = 0.f;
    REQUIRE(water.add(box));
    CHECK(water.bodyAt({13.f, 13.f}) == 0);  // along its long axis
    CHECK(water.bodyAt({13.f, 7.f}) == -1);  // across it
    WaterBody lake;
    lake.shape = WaterShape::Polygon;
    lake.kind = WaterKind::Lake;
    lake.pointCount = 6; // an L
    lake.points[0] = {100.f, 100.f};
    lake.points[1] = {110.f, 100.f};
    lake.points[2] = {110.f, 104.f};
    lake.points[3] = {104.f, 104.f};
    lake.points[4] = {104.f, 110.f};
    lake.level = 0.5f;
    lake.bed = -2.f;
    lake.points[5] = {100.f, 110.f};
    CHECK(water.count() == 1);
    REQUIRE(water.add(lake));
    CHECK(water.bodyAt({108.f, 102.f}) == 1);
    CHECK(water.bodyAt({102.f, 108.f}) == 1);
    CHECK(water.bodyAt({108.f, 108.f}) == -1); // the L's notch
    CHECK(water.bodyAt({100.f, 105.f}) == 1);  // on its edge
    WaterBody bad = box;
    bad.half = {0.f, 1.f};
    CHECK_FALSE(water.add(bad));
    bad = box;
    bad.bed = 2.f; // over its surface
    CHECK_FALSE(water.add(bad));
    bad = lake;
    bad.pointCount = 2;
    CHECK_FALSE(water.add(bad));
    for (std::size_t i = water.count(); i < kWaterMaxBodies; ++i) REQUIRE(water.add(box));
    CHECK_FALSE(water.add(box)); // full
}

TEST_CASE("water bodies: wade, deep wade and swim by the column, exactly at the thresholds") {
    static WaterBodies water;
    water.reset();
    REQUIRE(water.add(waterSea(0.f, 0.f, -33.f)));
    auto at = [&](float groundZ, bool swimming = false) {
        WaterCapsule c = standing({10.f, 0.f}, groundZ);
        c.swimming = swimming;
        return waterState(water, c, 0.f);
    };
    CHECK(at(0.f).mode == WaterMode::Dry); // feet on the surface: not in it
    CHECK(at(0.5f).mode == WaterMode::Dry);
    CHECK(at(-0.01f).mode == WaterMode::Wade);
    CHECK(at(-0.01f).speedFactor == doctest::Approx(1.f).epsilon(0.01));
    CHECK(at(-kWaterWadeDepth).mode == WaterMode::Wade); // the threshold is still a wade
    CHECK(at(-kWaterWadeDepth).speedFactor == doctest::Approx(kWaterWadeFactor));
    CHECK(at(-0.71f).mode == WaterMode::DeepWade);
    CHECK(at(-kWaterSwimDepth).mode == WaterMode::DeepWade); // and this one still a deep wade
    CHECK(at(-kWaterSwimDepth).speedFactor == doctest::Approx(kWaterDeepFactor));
    CHECK(at(-1.21f).mode == WaterMode::Swim);
    CHECK(at(-20.f).mode == WaterMode::Swim);
    // Slower all the way down.
    float last = 1.01f;
    for (float d = 0.05f; d < 1.3f; d += 0.05f) {
        const float f = waterWadeFactor(d);
        CHECK(f < last);
        CHECK(f >= kWaterDeepFactor);
        last = f + 1e-6f;
        if (d > 1.2f) break;
    }
    CHECK(waterWadeFactor(-1.f) == 1.f);
    CHECK(waterWadeFactor(5.f) == kWaterDeepFactor);
    // A swimmer keeps swimming down to the exit depth; a wader starts only past the swim depth.
    CHECK(at(-1.15f, true).mode == WaterMode::Swim);
    CHECK(at(-1.15f, false).mode == WaterMode::DeepWade);
    CHECK(at(-kWaterSwimExit, true).mode == WaterMode::Swim);
    CHECK(at(-1.05f, true).mode == WaterMode::DeepWade);
    // Submerged share from the feet.
    CHECK(at(-0.9f).submerged == doctest::Approx(0.5f));
    CHECK(at(-0.9f).immersion == doctest::Approx(0.9f));
    CHECK(at(-0.9f).column == doctest::Approx(0.9f));
    CHECK(at(-5.f).submerged == 1.f);
}

TEST_CASE("water bodies: a body held at the surface over deep water swims; over the water it is dry") {
    static WaterBodies water;
    town(water);
    WaterCapsule c;
    c.p = {970.f, 300.f};
    c.height = 1.8f;
    c.hasGround = true;
    c.groundZ = -12.f;
    // Falling in: the first toe under the surface is already a swim (the wrapper eases it to the draft).
    c.feetZ = -0.05f;
    CHECK(waterState(water, c, 0.f).mode == WaterMode::Swim);
    // Riding at the draft with its bob, it never leaves the swim.
    for (float t = 0.f; t < 6.f; t += 0.1f) {
        c.feetZ = waterSwimFeetZ(0.f, t);
        c.swimming = true;
        const WaterState s = waterState(water, c, t);
        CHECK(s.mode == WaterMode::Swim);
        CHECK(s.submerged > 0.65f);
        CHECK(s.submerged < 0.8f);
        CHECK(c.feetZ == doctest::Approx(-kWaterSwimDraft).epsilon(0.05));
    }
    // In the air over it.
    c.feetZ = 0.4f;
    CHECK(waterState(water, c, 0.f).mode == WaterMode::Dry);
    CHECK(waterState(water, c, 0.f).body == -1);
    // On a bridge deck over the canal: dry, whatever the canal under it.
    CHECK(waterState(water, standing({896.5f, 700.f}, 6.f), 0.f).mode == WaterMode::Dry);
    // On the canal's floor: a deep wade, never a swim (a metre of water).
    const WaterState floor = waterState(water, standing({896.5f, 700.f}, 1.5f), 0.f);
    CHECK(floor.mode == WaterMode::DeepWade);
    CHECK(floor.body == 0);
    CHECK(floor.speedFactor < kWaterWadeFactor);
    CHECK(floor.speedFactor > kWaterDeepFactor);
    // Without a ground the body's bed is the ground.
    WaterCapsule bare;
    bare.p = {896.5f, 700.f};
    bare.feetZ = 2.f;
    CHECK(waterState(water, bare, 0.f).column == doctest::Approx(1.f));
    CHECK(waterState(water, bare, 0.f).mode == WaterMode::Wade); // only its feet are in
    // A hop out of a wade: less held than the wade.
    WaterCapsule hop = standing({896.5f, 700.f}, 1.5f);
    hop.feetZ = 2.2f;
    CHECK(waterState(water, hop, 0.f).speedFactor > floor.speedFactor);
    // Off every body.
    CHECK(waterState(water, standing({500.f, 500.f}, -3.f), 0.f).mode == WaterMode::Dry);
}

TEST_CASE("water bodies: the camera is under inside a footprint and below the surface only") {
    static WaterBodies water;
    town(water);
    WaterCamera cam = water.camera({896.5f, 700.f}, 2.2f, 0.f);
    CHECK(cam.under);
    CHECK(cam.body == 0);
    CHECK(cam.depth == doctest::Approx(0.3f));
    CHECK(cam.surface == doctest::Approx(2.5f));
    CHECK_FALSE(water.camera({896.5f, 700.f}, 2.5f, 0.f).under);  // on the surface: not under
    CHECK(water.camera({896.5f, 700.f}, 2.55f, 0.f, 0.1f).under); // within the margin (the near plane)
    CHECK(water.camera({896.5f, 700.f}, 2.55f, 0.f, 0.1f).depth == 0.f);
    CHECK_FALSE(water.camera({896.5f, 700.f}, 3.f, 0.f, 0.1f).under);
    CHECK_FALSE(water.camera({892.5f, 700.f}, 2.2f, 0.f).under);  // in the bank
    CHECK_FALSE(water.camera({896.5f, 700.f}, 1.2f, 0.f).under);  // under the floor
    // The ground by the sea lies under the canal's level: an eye there, off the canal, is not under.
    CHECK_FALSE(water.camera({930.f, 300.f}, 1.f, 0.f).under);
    cam = water.camera({980.f, 300.f}, -6.f, 0.f);
    CHECK(cam.under);
    CHECK(cam.body == 2);
    CHECK(cam.depth == doctest::Approx(6.f));
}

TEST_CASE("water bodies: the flow pushes mid-channel, slackens at the walls, and is nothing outside") {
    static WaterBodies water;
    town(water);
    const Vec2 mid = water.flowAt({896.5f, 700.f});
    CHECK(mid.x == doctest::Approx(0.f));
    CHECK(mid.y == doctest::Approx(0.25f));
    const Vec2 wall = water.flowAt({893.f, 700.f});
    CHECK(wall.y == doctest::Approx(0.25f * kWaterBankSlack));
    const Vec2 between = water.flowAt({894.75f, 700.f});
    CHECK(between.y < mid.y);
    CHECK(between.y > wall.y);
    const Vec2 poolMid = water.flowAt({820.f, 800.f});
    CHECK(poolMid.x == doctest::Approx(0.08f));
    CHECK(poolMid.y == doctest::Approx(0.f));
    const Vec2 none = water.flowAt({500.f, 500.f});
    CHECK(none.x == 0.f);
    CHECK(none.y == 0.f);
    // The state carries the push.
    CHECK(waterState(water, standing({896.5f, 700.f}, 1.5f), 0.f).flow.y == doctest::Approx(0.25f));
}

TEST_CASE("water bodies: past the buoy line the sea's current turns a swimmer back") {
    static WaterBodies water;
    town(water);
    // Inside the line: no current.
    CHECK(water.flowAt({940.f + kWaterBuoyLine - 0.5f, 300.f}).x == 0.f);
    CHECK(water.flowAt({940.f + kWaterBuoyLine, 300.f}).x == 0.f);
    // Past it: back toward the shore, harder the further out, never past its cap.
    const float one = water.flowAt({940.f + kWaterBuoyLine + 1.f, 300.f}).x;
    const float three = water.flowAt({940.f + kWaterBuoyLine + 3.f, 300.f}).x;
    CHECK(one == doctest::Approx(-kWaterBuoyPull));
    CHECK(three < one);
    CHECK(water.flowAt({2000.f, 300.f}).x == doctest::Approx(-kWaterBuoyPullMax));
    CHECK(water.flowAt({2000.f, 300.f}).y == 0.f);
    // A swimmer heading straight out at full speed for five minutes never gets 3 m past the line, and is let go
    // the moment it turns back.
    Vec2 p{945.f, 300.f};
    float furthest = 0.f;
    const float dt = 1.f / 30.f;
    for (int i = 0; i < 30 * 300; ++i) {
        const Vec2 push = water.flowAt(p);
        p.x += (kWaterSwimSpeed + push.x) * dt;
        p.y += push.y * dt;
        furthest = std::max(furthest, p.x - 940.f);
    }
    CHECK(furthest > kWaterBuoyLine);
    CHECK(furthest < kWaterBuoyLine + 3.f);
    CHECK(p.x - 940.f == doctest::Approx(kWaterBuoyLine + kWaterSwimSpeed / kWaterBuoyPull).epsilon(0.01));
    // A sea with no line has no current.
    static WaterBodies open;
    open.reset();
    REQUIRE(open.add(waterSea(0.f, 0.f, -10.f, 0.f)));
    CHECK(open.flowAt({5000.f, 0.f}).x == 0.f);
}

TEST_CASE("water bodies: ground under a body's surface is the water's, for a follower's footing") {
    static WaterBodies water;
    town(water);
    CHECK(water.overWater({896.5f, 700.f}, 1.5f));        // the canal's floor
    CHECK_FALSE(water.overWater({896.5f, 700.f}, 6.f));   // a bridge deck over it
    CHECK_FALSE(water.overWater({892.5f, 700.f}, 1.5f));  // the bank (whatever its height)
    CHECK(water.overWater({960.f, 300.f}, -4.f));
    CHECK(water.overWater({896.5f, 700.f}, 2.55f, 0.1f)); // within the margin over the surface
    CHECK_FALSE(water.overWater({896.5f, 700.f}, 2.55f));
}

TEST_CASE("water bodies: a sea on waves reads the waves' height; flat without them") {
    SceneLook look;
    const SeaWaves sea = seaWaves(look);
    static WaterBodies water;
    water.reset();
    WaterBody body = waterSea(0.f, 0.f, -33.f);
    body.waves = true;
    REQUIRE(water.add(body));
    float z = 9.f;
    CHECK(water.surfaceHeight({40.f, 20.f}, 3.f, z));
    CHECK(z == 0.f); // no waves given: flat
    water.setWaves(&sea);
    CHECK(water.surfaceHeight({40.f, 20.f}, 3.f, z));
    CHECK(z == doctest::Approx(seaHeight(sea, 4000.f, 2000.f, 3.f) * 0.01f));
    // The state and the camera read the same surface.
    WaterCapsule c;
    c.p = {40.f, 20.f};
    c.feetZ = z - 0.3f;
    CHECK(waterState(water, c, 3.f).immersion == doctest::Approx(0.3f).epsilon(0.01));
    CHECK(water.camera({40.f, 20.f}, z - 0.5f, 3.f).depth == doctest::Approx(0.5f).epsilon(0.01));
}

TEST_CASE("water bodies: a sea's swim edge moved out to the quay face keeps its buoy line and bed") {
    const WaterBody plain = waterSea(0.f, 0.f, -33.f);
    const WaterBody quay = waterSeaSwimEdge(0.f, 15.f, 0.f, -33.f);
    CHECK(quay.kind == WaterKind::Sea);
    CHECK(quay.shape == WaterShape::HalfPlane);
    // The ground under the quay is no longer water; the open water off its face still is.
    CHECK(plain.covers({10.f, 50.f}));
    CHECK_FALSE(quay.covers({10.f, 50.f}));
    CHECK_FALSE(quay.covers({14.9f, 50.f}));
    CHECK(quay.covers({15.f, 50.f}));
    CHECK(quay.covers({15.35f, -400.f}));
    CHECK(quay.bedAt({30.f, 0.f}) == plain.bedAt({30.f, 0.f}));
    CHECK(quay.level == plain.level);
    // The current back begins at the same place: the dive's edge distance is the same past the new edge.
    CHECK(quay.buoyLine == doctest::Approx(plain.buoyLine - 15.f));
    WaterBody plainDeep = plain, quayDeep = quay;
    plainDeep.swimDeep = quayDeep.swimDeep = true;
    static WaterBodies a, b;
    a.reset();
    b.reset();
    REQUIRE(a.add(plainDeep));
    REQUIRE(b.add(quayDeep));
    for (const float x : {15.f, 30.f, 59.f, 60.f, 75.f}) {
        const WaterDive da = a.dive({x, 7.f}), db = b.dive({x, 7.f});
        CHECK(db.edgeDistance < 1.0e8f);
        CHECK(db.edgeDistance == doctest::Approx(da.edgeDistance));
        CHECK(db.edgeInward.x == da.edgeInward.x);
    }
    // A swim edge inland of the sea's (or not a number) leaves the sea as it is; one past the buoy line ends the line.
    CHECK(waterSeaSwimEdge(0.f, -5.f, 0.f, -33.f).out({0.f, 0.f}) == doctest::Approx(0.f));
    CHECK(waterSeaSwimEdge(0.f, std::nanf(""), 0.f, -33.f).covers({0.f, 0.f}));
    CHECK(waterSeaSwimEdge(0.f, 70.f, 0.f, -33.f).buoyLine == 0.f);
    CHECK(waterSeaSwimEdge(0.f, 15.f, 0.f, -33.f, 0.f).buoyLine == 0.f);
}

TEST_CASE("water bodies: the plan frame to the engine's turns y, the flow and the sea's way over") {
    const float side = 1000.f;
    const WaterBody canal = waterBodyToEngine(waterBodyFromCanal(northCanal()), side);
    CHECK(canal.centre.x == doctest::Approx(396.5f));
    CHECK(canal.centre.y == doctest::Approx(-239.f));
    CHECK(canal.flow.y == doctest::Approx(-0.25f)); // north is -y there
    CHECK(canal.covers({396.5f, -200.f}));
    CHECK_FALSE(canal.covers({396.5f, 200.f}));
    const WaterBody sea = waterBodyToEngine(waterSea(940.f, 0.f, -33.f), side);
    CHECK(sea.covers({440.f, 77.f}));
    CHECK_FALSE(sea.covers({439.f, 77.f}));
    CHECK(sea.out({500.f, -300.f}) == doctest::Approx(60.f));
    WaterBody tilted = waterBodyFromCanal(northCanal());
    tilted.cosYaw = std::cos(0.5f);
    tilted.sinYaw = std::sin(0.5f);
    const Vec2 planPoint{tilted.centre.x + 3.f * tilted.cosYaw, tilted.centre.y + 3.f * tilted.sinYaw};
    const WaterBody turned = waterBodyToEngine(tilted, side);
    CHECK(tilted.covers(planPoint));
    CHECK(turned.covers({planPoint.x - 500.f, 500.f - planPoint.y}));
    const Vec2 off{tilted.centre.x - 20.f * tilted.sinYaw, tilted.centre.y + 20.f * tilted.cosYaw};
    CHECK(tilted.covers(off) == turned.covers({off.x - 500.f, 500.f - off.y}));
}

TEST_CASE("water bodies: no query allocates") {
    static WaterBodies water;
    town(water);
    const WaterCapsule c = standing({896.5f, 700.f}, 1.5f);
    const auto before = ftcore_test::allocStats();
    float z = 0.f;
    float sum = 0.f;
    for (int i = 0; i < 200; ++i) {
        const Vec2 p{880.f + static_cast<float>(i) * 0.5f, 700.f};
        sum += water.surfaceHeight(p, 1.f, z) ? z : 0.f;
        sum += water.depth(p) + water.flowAt(p).y + (water.overWater(p, 1.f) ? 1.f : 0.f);
        sum += water.camera(p, 2.f, 1.f).depth;
        sum += waterState(water, c, 1.f).speedFactor;
    }
    const auto after = ftcore_test::allocStats();
    CHECK(after.count == before.count);
    CHECK(sum > 0.f);
}

TEST_CASE("water ripples: a ring grows, fades and ages out") {
    WaterRipples rings;
    CHECK(rings.live() == 0u);
    rings.add({10.f, 20.f}, 0.8f, 2.f, 1.f, 0.1f);
    CHECK(rings.live() == 1u);
    rings.advance(0.5f);
    WaterRing r{};
    std::size_t found = 0;
    for (std::size_t i = 0; i < kWaterRippleCount; ++i) {
        if (rings.ring(i).amplitude > 0.f) {
            r = rings.ring(i);
            ++found;
        }
    }
    REQUIRE(found == 1u);
    CHECK(r.p.x == doctest::Approx(10.f));
    CHECK(r.p.y == doctest::Approx(20.f));
    CHECK(r.radius == doctest::Approx(0.6f));
    CHECK(r.amplitude > 0.3f);
    CHECK(r.amplitude < 0.8f);
    const float early = r.amplitude;
    rings.advance(1.f);
    float late = 0.f;
    for (std::size_t i = 0; i < kWaterRippleCount; ++i) late = std::max(late, rings.ring(i).amplitude);
    CHECK(late > 0.f);
    CHECK(late < early);
    rings.advance(0.6f);
    CHECK(rings.live() == 0u);
    CHECK(rings.ring(99).amplitude == 0.f);
}

TEST_CASE("water ripples: bad input adds nothing; a full ring gives up its faintest") {
    WaterRipples rings;
    rings.add({0.f, 0.f}, 0.f, 1.f, 1.f);
    rings.add({0.f, 0.f}, 1.f, 0.f, 1.f);
    rings.add({std::nanf(""), 0.f}, 1.f, 1.f, 1.f);
    CHECK(rings.live() == 0u);
    // A splash, then more wake rings than the ring holds: the splash is still there.
    rings.add({5.f, 5.f}, 1.f, kWaterSplashLife, kWaterSplashSpeed);
    for (int i = 0; i < 20; ++i) {
        rings.advance(0.05f);
        rings.add({6.f + static_cast<float>(i), 5.f}, 0.5f, kWaterWakeLife, 0.5f);
    }
    CHECK(rings.live() == kWaterRippleCount);
    bool splash = false;
    bool newest = false;
    for (std::size_t i = 0; i < kWaterRippleCount; ++i) {
        const WaterRing r = rings.ring(i);
        splash = splash || (r.amplitude > 0.f && r.p.x == doctest::Approx(5.f));
        newest = newest || rings.ring(i).p.x == doctest::Approx(24.f);
    }
    CHECK(splash);
    rings.advance(0.07f);
    for (std::size_t i = 0; i < kWaterRippleCount; ++i) newest = newest || rings.ring(i).p.x == doctest::Approx(25.f);
    CHECK(newest);
}

TEST_CASE("water stir: splash on entry by fall speed, wake while moving, idle rings, leaving") {
    CHECK(waterSplashStrength(0.f) == doctest::Approx(kWaterSplashMin));
    CHECK(waterSplashStrength(kWaterSplashFall) == doctest::Approx(1.f));
    CHECK(waterSplashStrength(100.f) == doctest::Approx(1.f));
    CHECK(waterSplashStrength(3.f) > waterSplashStrength(1.f));
    WaterRipples rings;
    WaterStir stir;
    WaterState dry;
    WaterState wade;
    wade.mode = WaterMode::DeepWade;
    wade.immersion = 1.f;
    wade.surface = 2.5f;
    WaterStirEvents e = stir.step(rings, dry, {0.f, 0.f}, {1.f, 0.f}, 0.f, 0.033f);
    CHECK_FALSE(e.entered);
    CHECK_FALSE(e.moving);
    CHECK(rings.live() == 0u);
    e = stir.step(rings, wade, {0.f, 0.f}, {0.f, 0.f}, 5.f, 0.033f);
    CHECK(e.entered);
    CHECK(e.splash == doctest::Approx(waterSplashStrength(5.f)));
    CHECK(stir.inWater());
    CHECK(rings.live() == 2u);
    // Moving at 1.2 m/s for a second: a ring about every 0.15 s, none twice in a step.
    int fed = 0;
    for (int i = 0; i < 30; ++i) {
        rings.advance(1.f / 30.f);
        e = stir.step(rings, wade, {0.04f * static_cast<float>(i), 0.f}, {1.2f, 0.f}, 0.f, 1.f / 30.f);
        CHECK_FALSE(e.entered);
        CHECK(e.moving);
        CHECK(e.speed == doctest::Approx(1.2f));
        fed += e.fed ? 1 : 0;
    }
    CHECK(fed >= 5);
    CHECK(fed <= 7);
    // The wake's rings grow slower than the body moves, so their edge is a V.
    CHECK(rings.live() <= kWaterRippleCount);
    // Standing: a faint ring now and then.
    fed = 0;
    for (int i = 0; i < 90; ++i) {
        rings.advance(1.f / 30.f);
        e = stir.step(rings, wade, {1.2f, 0.f}, {0.05f, 0.f}, 0.f, 1.f / 30.f);
        CHECK_FALSE(e.moving);
        fed += e.fed ? 1 : 0;
    }
    CHECK(fed >= 2);
    CHECK(fed <= 3);
    e = stir.step(rings, dry, {1.2f, 0.f}, {0.f, 0.f}, 0.f, 1.f / 30.f);
    CHECK(e.left);
    CHECK_FALSE(stir.inWater());
    e = stir.step(rings, dry, {1.2f, 0.f}, {0.f, 0.f}, 0.f, 1.f / 30.f);
    CHECK_FALSE(e.left);
}

TEST_CASE("water wetness: soaked to the line, dries in about 90 s") {
    WaterWetness wet;
    wet.step(0.f, 1.8f, 1.f);
    CHECK(wet.wetness == 0.f);
    wet.step(1.1f, 1.8f, 0.1f);
    CHECK(wet.wetness == doctest::Approx(1.f));
    CHECK(wet.line == doctest::Approx(1.1f));
    // Shallower water does not lower a line that is still wet.
    wet.step(0.4f, 1.8f, 0.1f);
    CHECK(wet.line == doctest::Approx(1.1f));
    // A full dunk carries it over the head, no further.
    wet.step(5.f, 1.8f, 0.1f);
    CHECK(wet.line == doctest::Approx(2.0f));
    // Out: the wetness ends in kWaterDryTime.
    for (int i = 0; i < 30; ++i) wet.step(0.f, 1.8f, 0.1f);
    CHECK(wet.wetness == doctest::Approx(1.f - 3.f / kWaterDryTime).epsilon(0.001));
    for (int i = 0; i < 40; ++i) wet.step(0.f, 1.8f, 0.1f);
    CHECK(wet.line == doctest::Approx(2.0f));
    for (int i = 0; i < 430; ++i) wet.step(0.f, 1.8f, 0.1f);
    CHECK(wet.wetness > 0.4f);
    CHECK(wet.wetness < 0.5f);
    // Mostly dry: stepping into the shallows wets to the new line only.
    wet.step(0.3f, 1.8f, 0.1f);
    CHECK(wet.wetness == doctest::Approx(1.f));
    CHECK(wet.line == doctest::Approx(0.3f));
    // Rain: no drying. Sun and wind: faster.
    wet.step(0.f, 1.8f, 30.f, 0.f);
    CHECK(wet.wetness == doctest::Approx(1.f));
    wet.step(0.f, 1.8f, 30.f, 2.f);
    CHECK(wet.wetness == doctest::Approx(1.f - 60.f / kWaterDryTime));
    wet.step(0.f, 1.8f, 100.f);
    CHECK(wet.wetness == 0.f);
    CHECK(wet.line == 0.f);
}

TEST_CASE("water wetness: the silt is set on immersion by the water's kind, stays as it dries, the next water replaces it") {
    CHECK(waterSilt(WaterKind::Canal) == doctest::Approx(0.6f));
    CHECK(waterSilt(WaterKind::Sea) == doctest::Approx(0.15f));
    CHECK(waterSilt(WaterKind::Pool) == 0.f);
    WaterWetness wet;
    wet.step(1.2f, 1.8f, 0.1f, 1.f, waterSilt(WaterKind::Canal));
    CHECK(wet.silt == doctest::Approx(0.6f));
    // Out of the water a silt passed in is not taken: only immersion sets it.
    wet.step(0.f, 1.8f, 0.1f, 1.f, waterSilt(WaterKind::Sea));
    CHECK(wet.silt == doctest::Approx(0.6f));
    // Dry: the stain and its line stay.
    for (int i = 0; i < 1000; ++i) wet.step(0.f, 1.8f, 0.1f);
    CHECK(wet.wetness == 0.f);
    CHECK(wet.silt == doctest::Approx(0.6f));
    CHECK(wet.line == doctest::Approx(1.2f));
    // The sea next: its silt replaces the canal's.
    wet.step(0.5f, 1.8f, 0.1f, 1.f, waterSilt(WaterKind::Sea));
    CHECK(wet.silt == doctest::Approx(0.15f));
    CHECK(wet.line == doctest::Approx(0.5f));
    // A clean pool washes it out; dry then, the line goes too.
    wet.step(0.5f, 1.8f, 0.1f, 1.f, waterSilt(WaterKind::Pool));
    CHECK(wet.silt == 0.f);
    wet.step(0.f, 1.8f, 100.f);
    CHECK(wet.line == 0.f);
}

TEST_CASE("water ripples, stir and wetness: no heap") {
    WaterRipples rings;
    WaterStir stir;
    WaterWetness wet;
    WaterState wade;
    wade.mode = WaterMode::Wade;
    wade.immersion = 0.5f;
    const auto before = ftcore_test::allocStats();
    float sum = 0.f;
    for (int i = 0; i < 300; ++i) {
        const float x = 0.03f * static_cast<float>(i);
        sum += stir.step(rings, wade, {x, 0.f}, {0.9f, 0.f}, 2.f, 1.f / 30.f).speed;
        rings.advance(1.f / 30.f);
        wet.step(i < 200 ? 0.5f : 0.f, 1.8f, 1.f / 30.f);
        for (std::size_t k = 0; k < kWaterRippleCount; ++k) sum += rings.ring(k).amplitude;
        sum += static_cast<float>(rings.live()) + wet.wetness;
    }
    const auto after = ftcore_test::allocStats();
    CHECK(after.count == before.count);
    CHECK(sum > 0.f);
}

namespace {

// The swim strip against bedAt itself: across the canal, every point is in the strip exactly when its bed lies more
// than kWaterSwimDepth under the level (OR:72645 B 1: keyed on the ground's height, not a volume from the surface).
void checkStripMatchesBed(const WaterBody& b, const WaterSwimStrip& s) {
    const float halfShort = s.acrossIsY ? b.half.y : b.half.x;
    for (int i = 1; i < 400; ++i) {
        const float across = -halfShort + 2.f * halfShort * static_cast<float>(i) / 400.f;
        // 2 cm either side of the strip's edge is the sampling's, not the rule's.
        if (std::fabs(std::fabs(across) - s.halfAcross) < 0.02f) continue;
        const float lx = s.acrossIsY ? 0.f : across, ly = s.acrossIsY ? across : 0.f;
        const Vec2 p{b.centre.x + b.cosYaw * lx - b.sinYaw * ly, b.centre.y + b.sinYaw * lx + b.cosYaw * ly};
        const float column = b.level - b.bedAt(p);
        const bool inStrip = std::fabs(across) < s.halfAcross;
        CHECK(inStrip == (column > kWaterSwimDepth));
    }
}

} // namespace

TEST_CASE("swim strip: a shelf of 1.00 m at water 2.50 stays; the channel past its lip is cut") {
    RoadWater w = northCanal();
    w.sx = 9.0;
    w.halfWidth = 4.5;
    w.shelf = 1.5;
    w.batter = 2.0;
    w.deep = 3.0;
    w.lip = static_cast<double>(kWaterLipDepth) - 1.0; // the shelf's lip drops the bed to 1.48 m of water
    const WaterBody b = waterBodyFromCanal(w);
    REQUIRE(b.lip > 0.f);
    WaterSwimStrip s;
    REQUIRE(waterSwimStrip(b, kWaterSwimDepth, s));
    CHECK(s.fromWall == doctest::Approx(1.5f)); // the lip's foot is already deeper than 1.20
    CHECK(s.halfAcross == doctest::Approx(4.5f - 1.5f));
    CHECK(s.halfAlong == doctest::Approx(74.f));
    checkStripMatchesBed(b, s);
}

TEST_CASE("swim strip: no lip, the batter crosses 1.20 m part way down") {
    RoadWater w = northCanal();
    w.sx = 9.0;
    w.halfWidth = 4.5;
    w.shelf = 1.5;
    w.batter = 2.0;
    w.deep = 3.0;
    const WaterBody b = waterBodyFromCanal(w);
    WaterSwimStrip s;
    REQUIRE(waterSwimStrip(b, kWaterSwimDepth, s));
    CHECK(s.fromWall == doctest::Approx(1.5f + 2.f * (0.2f / 2.f))); // 1.00 at the shelf, 3.00 at 3.5 m in
    checkStripMatchesBed(b, s);
}

TEST_CASE("swim strip: a flat bed is all or none; a sea is never cut by its body") {
    WaterSwimStrip s;
    const WaterBody shallow = waterBodyFromCanal(northCanal()); // 1.00 m of water, flat
    CHECK_FALSE(waterSwimStrip(shallow, kWaterSwimDepth, s));
    RoadWater deepW = northCanal();
    deepW.depth = 2.0;
    const WaterBody deep = waterBodyFromCanal(deepW);
    REQUIRE(waterSwimStrip(deep, kWaterSwimDepth, s));
    CHECK(s.fromWall == 0.f);
    CHECK(s.halfAcross == doctest::Approx(3.5f));
    checkStripMatchesBed(deep, s);
    // Under 1.20 m the column is a deep wade (WaterBodies.h :15): not cut.
    RoadWater edgeW = northCanal();
    edgeW.depth = 1.19;
    CHECK_FALSE(waterSwimStrip(waterBodyFromCanal(edgeW), kWaterSwimDepth, s));
    CHECK_FALSE(waterSwimStrip(waterSea(900.f, 0.f, -10.f), kWaterSwimDepth, s));
}

TEST_CASE("a grey water row as a body: level its top, bed as given, turned with the row; a deep one is cut whole") {
    MassingBox row;
    row.id = "WAT-T";
    row.kind = "water";
    row.cx = 100.0;
    row.cy = 50.0;
    row.sx = 20.0;
    row.sy = 8.0;
    row.rot = 90.0; // its long side runs north
    row.z0 = -4.6; // a 0.6 m slab at the surface, as the Lattice's reservoir rows: its base is not the bed
    row.z1 = -4.0;
    const WaterBody b = waterBodyFromRow(row, -32.f);
    CHECK(b.kind == WaterKind::Pool);
    CHECK(b.level == doctest::Approx(-4.f));
    CHECK(b.bed == doctest::Approx(-32.f));
    CHECK(b.covers({100.f, 59.f}));        // 9 m north: inside the 10 m half length
    CHECK_FALSE(b.covers({105.f, 50.f})); // 5 m east: past the 4 m half width
    CHECK(b.bedAt({100.f, 50.f}) == doctest::Approx(-32.f));
    WaterSwimStrip s;
    REQUIRE(waterSwimStrip(b, kWaterSwimDepth, s));
    CHECK(s.fromWall == 0.f);
    CHECK(s.halfAcross == doctest::Approx(4.f));
    CHECK(s.halfAlong == doctest::Approx(10.f));
    CHECK_FALSE(waterSwimStrip(waterBodyFromRow(row, -5.f), kWaterSwimDepth, s)); // 1.00 m of water: a wade, not cut
}

TEST_CASE("swim-out rule: the escape run's two flights, by their lowest treads") {
    // Feet 1.28 under the surface, step 0.45: a step-out top lies from 1.28 to 0.83 under it.
    const float level = 0.f, step = 0.45f;
    // A tread 1.00 m under the surface (SC-CUT100R's rows, OR:72690 B 4): 0.28 over the feet, a step-out.
    CHECK(waterStepOutOf(level, level - 1.00f, step) == WaterStepOut::StepOut);
    // A tread 0.55 m under the surface: 0.73 over the feet, too high.
    CHECK(waterStepOutOf(level, level - kWaterSwimDraft + 0.73f, step) == WaterStepOut::High);
    CHECK(waterStepOutOf(level, level - kWaterSwimDraft - 0.01f, step) == WaterStepOut::Under);
    CHECK(waterStepOutOf(level, level - 0.83f, step) == WaterStepOut::StepOut); // the reach's own edge
    CHECK(std::string(waterStepOutName(WaterStepOut::High)) == "too high");
}

TEST_CASE("swim-out rule: which rows stand at the water") {
    const WaterBody sea = waterSea(400.f, 0.f, -10.f); // the sea over x >= 400
    MassingBox flight;
    flight.cx = 399.f;
    flight.cy = 100.f;
    flight.sx = 1.f;
    flight.sy = 2.f;
    flight.rot = 0.0;
    CHECK(waterRowTouches(sea, flight, 0.6f));        // its east face at 399.5, grown to 400.1
    CHECK_FALSE(waterRowTouches(sea, flight, 0.4f));  // grown only to 399.9
    flight.rot = 90.0;                                // turned: its long side now runs along x, to 400.0
    CHECK(waterRowTouches(sea, flight, 0.05f));
    flight.cx = 380.f;
    CHECK_FALSE(waterRowTouches(sea, flight, 0.5f));
}

namespace {

// A height field for the cell cut's tests: `nx` by `ny` samples 1 m apart from (0, 0), each from h(x, y) in metres
// (heights a multiple of 1/128 m, so the encoding holds them exactly).
template <class H>
std::vector<std::uint16_t> cellField(std::size_t nx, std::size_t ny, H&& h) {
    std::vector<std::uint16_t> g(nx * ny);
    for (std::size_t r = 0; r < ny; ++r) {
        for (std::size_t c = 0; c < nx; ++c) {
            g[r * nx + c] = static_cast<std::uint16_t>(32768.0 + h(static_cast<double>(c), static_cast<double>(r)) * 128.0);
        }
    }
    return g;
}

MassingBox waterRow(double cx, double cy, double sx, double sy, double rot, double level) {
    MassingBox row;
    row.id = "WAT-C";
    row.kind = "water";
    row.cx = cx;
    row.cy = cy;
    row.sx = sx;
    row.sy = sy;
    row.rot = rot;
    row.z0 = level - 0.6;
    row.z1 = level;
    return row;
}

} // namespace

TEST_CASE("cell cut: a rim strip: the deep line of cells is cut, the wade rim beside it kept") {
    // A reservoir strip 20 by 6 m at water -4.00: the ground -10 along its south metre, -4.50 (a 0.50 m wade) from 2 m
    // north of its edge on, sloping between.
    const auto g = cellField(22, 8, [](double, double y) { return y <= 1.0 ? -10.0 : -4.5; });
    const MassingGround ground{g.data(), 22, 8, 1.0, 0.0, 0.0};
    const MassingBox row = waterRow(10.0, 3.0, 20.0, 6.0, 0.0, -4.0);
    WaterCellRun runs[8];
    WaterCellStats st;
    const auto before = ftcore_test::allocStats();
    const std::size_t n = waterCellRuns(row, ground, kWaterSwimDepth, 1.f, runs, 8, st);
    const auto after = ftcore_test::allocStats();
    CHECK(after.count == before.count);
    CHECK(st.cells == 120);
    CHECK(st.swimCells == 20); // the south line only: the line from 1 to 2 m north touches the rim at its north corners
    REQUIRE(n == 1);
    CHECK(st.runs == 1);
    CHECK(st.runsDropped == 0);
    CHECK(runs[0].u0 == doctest::Approx(-10.f));
    CHECK(runs[0].u1 == doctest::Approx(10.f));
    CHECK(runs[0].w0 == doctest::Approx(-3.f));
    CHECK(runs[0].w1 == doctest::Approx(-2.f));
    CHECK(runs[0].groundLow == doctest::Approx(-10.f));
    CHECK(runs[0].groundHigh == doctest::Approx(-10.f));
    CHECK(st.groundMin == doctest::Approx(-10.f));
    CHECK(st.groundMax == doctest::Approx(-4.5f));
    // The withdrawn rule (the footprint's highest ground as the bed) would have cut nothing here: -4.50 is a wade.
    CHECK_FALSE(-4.0 - static_cast<double>(st.groundMax) > static_cast<double>(kWaterSwimDepth));
}

TEST_CASE("cell cut: a pond: the deep middle is cut line by line, the wade rim kept; turned alike; the cap holds") {
    // A pond 10 by 10 m at water 0: -3.00 over the 4 by 4 m middle (x and y 3 to 7), -0.25 round it.
    const auto g = cellField(12, 12, [](double x, double y) { return x >= 3.0 && x <= 7.0 && y >= 3.0 && y <= 7.0 ? -3.0 : -0.25; });
    const MassingGround ground{g.data(), 12, 12, 1.0, 0.0, 0.0};
    WaterCellRun runs[8];
    WaterCellStats st;
    const std::size_t n = waterCellRuns(waterRow(5.0, 5.0, 10.0, 10.0, 0.0, 0.0), ground, kWaterSwimDepth, 1.f, runs, 8, st);
    CHECK(st.cells == 100);
    CHECK(st.swimCells == 16);
    REQUIRE(n == 4);
    for (std::size_t i = 0; i < n; ++i) {
        CHECK(runs[i].u0 == doctest::Approx(-2.f));
        CHECK(runs[i].u1 == doctest::Approx(2.f));
        CHECK(runs[i].w0 == doctest::Approx(-2.f + static_cast<float>(i)));
        CHECK(runs[i].groundHigh == doctest::Approx(-3.f));
    }
    // Turned a quarter: the same pond, the same cells.
    WaterCellStats turned;
    CHECK(waterCellRuns(waterRow(5.0, 5.0, 10.0, 10.0, 90.0, 0.0), ground, kWaterSwimDepth, 1.f, runs, 8, turned) == 4);
    CHECK(turned.swimCells == 16);
    // Past the cap: two written, two counted as dropped.
    WaterCellStats capped;
    CHECK(waterCellRuns(waterRow(5.0, 5.0, 10.0, 10.0, 0.0, 0.0), ground, kWaterSwimDepth, 1.f, runs, 2, capped) == 2);
    CHECK(capped.runs == 4);
    CHECK(capped.runsDropped == 2);
}

TEST_CASE("cell cut: the depth itself is no swim; no ground or no area cuts nothing") {
    WaterCellRun runs[4];
    WaterCellStats st;
    const auto at = cellField(6, 6, [](double, double) { return -1.25; });
    const MassingGround atGround{at.data(), 6, 6, 1.0, 0.0, 0.0};
    CHECK(waterCellRuns(waterRow(2.5, 2.5, 4.0, 4.0, 0.0, 0.0), atGround, 1.25f, 1.f, runs, 4, st) == 0);
    CHECK(st.cells == 16);
    CHECK(st.swimCells == 0);
    const auto past = cellField(6, 6, [](double, double) { return -1.25 - 1.0 / 128.0; });
    const MassingGround pastGround{past.data(), 6, 6, 1.0, 0.0, 0.0};
    CHECK(waterCellRuns(waterRow(2.5, 2.5, 4.0, 4.0, 0.0, 0.0), pastGround, 1.25f, 1.f, runs, 4, st) == 4);
    CHECK(st.swimCells == 16);
    CHECK(waterCellRuns(waterRow(2.5, 2.5, 4.0, 4.0, 0.0, 0.0), MassingGround{}, 1.25f, 1.f, runs, 4, st) == 0);
    CHECK(st.cells == 0);
    CHECK(waterCellRuns(waterRow(2.5, 2.5, 0.0, 4.0, 0.0, 0.0), pastGround, 1.25f, 1.f, runs, 4, st) == 0);
    CHECK(waterCellRuns(waterRow(2.5, 2.5, 4.0, 4.0, 0.0, 0.0), pastGround, 1.25f, 0.f, runs, 4, st) == 0);
}

TEST_CASE("cell cut: a cell off the field's grid reads the sample inside it") {
    // One 1 m cell from (1.3, 1.3) to (2.3, 2.3) at water 0, the ground -5 but for one shoal sample at (2, 2), -0.50.
    // Its corners and middle read -2.12 to -3.88 (all swim); the sample inside it is a wade, so the cell is kept.
    WaterCellRun runs[2];
    WaterCellStats st;
    const auto shoal = cellField(5, 5, [](double x, double y) { return x == 2.0 && y == 2.0 ? -0.5 : -5.0; });
    const MassingGround shoalGround{shoal.data(), 5, 5, 1.0, 0.0, 0.0};
    CHECK(waterCellRuns(waterRow(1.8, 1.8, 1.0, 1.0, 0.0, 0.0), shoalGround, kWaterSwimDepth, 1.f, runs, 2, st) == 0);
    CHECK(st.cells == 1);
    CHECK(st.swimCells == 0);
    CHECK(st.groundMax == doctest::Approx(-0.5f));
    // Turned a quarter about the same middle: the same cell, the same sample.
    CHECK(waterCellRuns(waterRow(1.8, 1.8, 1.0, 1.0, 90.0, 0.0), shoalGround, kWaterSwimDepth, 1.f, runs, 2, st) == 0);
    CHECK(st.swimCells == 0);
    // Without the shoal the cell is a swim cell.
    const auto deep = cellField(5, 5, [](double, double) { return -5.0; });
    const MassingGround deepGround{deep.data(), 5, 5, 1.0, 0.0, 0.0};
    CHECK(waterCellRuns(waterRow(1.8, 1.8, 1.0, 1.0, 0.0, 0.0), deepGround, kWaterSwimDepth, 1.f, runs, 2, st) == 1);
    CHECK(st.swimCells == 1);
}

TEST_CASE("massingHasWater: a built water row, a sea or a canal row; not a hidden, wall or other row") {
    MassingBox row = waterRow(5.0, 5.0, 10.0, 10.0, 0.0, 0.0);
    CHECK(massingHasWater(&row, 1, false, false));
    MassingBox zone = row;
    zone.source = MassingSource::Zone;
    CHECK_FALSE(massingHasWater(&zone, 1, false, false));
    MassingBox wall = row;
    wall.source = MassingSource::Wall;
    CHECK_FALSE(massingHasWater(&wall, 1, false, false));
    MassingBox deck = row;
    deck.kind = "deck";
    CHECK_FALSE(massingHasWater(&deck, 1, false, false));
    const MassingBox mixed[3] = {deck, wall, row};
    CHECK(massingHasWater(mixed, 3, false, false));
    CHECK(massingHasWater(nullptr, 0, true, false));
    CHECK(massingHasWater(nullptr, 0, false, true));
    CHECK_FALSE(massingHasWater(nullptr, 0, false, false));
    CHECK_FALSE(massingHasWater(nullptr, 5, false, false)); // no rows given: none read
}

TEST_CASE("swim-out rule on the shelf: the feet stand on the floor over the draft; the compare is whole centimetres") {
    const float level = 2.5f, step = 0.45f;
    const float none = -std::numeric_limits<float>::infinity();
    // A canal at 2.50 with its shelf at 1.50: the feet on the shelf, 1.50 (over the draft's 1.22).
    CHECK(waterStepOutFeet(level, 1.5f) == doctest::Approx(1.5f));
    CHECK(waterStepOutFeet(level, none) == doctest::Approx(level - kWaterSwimDraft));
    CHECK(waterStepOutOf(level, 1.95f, step, 1.5f) == WaterStepOut::StepOut);
    CHECK(waterStepOutOf(level, 1.96f, step, 1.5f) == WaterStepOut::High);
    CHECK(waterStepOutOf(level, 1.40f, step, 1.5f) == WaterStepOut::Under);
    // Slice 1's canal flights (OR:73926 C): a top 1.67 stands 0.45 over the draft's feet, at the edge; from the shelf
    // it is 0.17 over the feet, well inside the step.
    CHECK(waterStepOutOf(level, 1.67f, step, 1.5f) == WaterStepOut::StepOut);
    // No floor: the draft's feet, and the edge judged on whole centimetres both ways (CN-01-STEP-127 and -161 both
    // printed "0.45 over the feet").
    CHECK(waterStepOutOf(level, 1.67f, step, none) == WaterStepOut::StepOut);
    CHECK(waterStepOutOf(level, 1.6749f, step, none) == WaterStepOut::StepOut);
    CHECK(waterStepOutOf(level, 1.6751f, step, none) == WaterStepOut::High); // 1.6751 rounds to 1.68
    CHECK(waterStepOutOf(level, 1.67f, step) == waterStepOutOf(level, 1.67f, step, none));
    // A floor under the draft changes nothing.
    for (const float top : {1.0f, 1.21f, 1.22f, 1.5f, 1.67f, 1.68f, 2.4f})
        CHECK(waterStepOutOf(level, top, step, 0.9f) == waterStepOutOf(level, top, step));
    CHECK(waterCm(1.6749f) == 167);
    CHECK(waterCm(1.6751f) == 168);
    CHECK(waterCm(-0.83f) == -83);
}

TEST_CASE("the climb-out pair is the game's own figures; the way out adds climb-out over the surface (OR:74171 C)") {
    // Pinned to FTExploreCharacter::TryWaterClimb's figures: 90 cm ahead, 330 cm over the feet.
    CHECK(kWaterClimbReachCm == 90.0);
    CHECK(kWaterClimbTopMostCm == 330.0);
    CHECK(kWaterClimbTopLeastCm == 20.0);
    // The floor: a top over the surface but under 20 cm over the feet is no climb; past the 45 cm step it can't arise
    // (a top within 20 cm of the feet is a step), so the floor is checked with a step of 0.
    CHECK(waterExitClassOf(2.5f, 2.55f, 0.f, 2.4f) == WaterExitClass::High);     // 15 cm over the feet on a 2.40 shelf
    CHECK(waterExitClassOf(2.5f, 2.60f, 0.f, 2.4f) == WaterExitClass::ClimbOut); // 20 cm: the floor itself
    const float level = 2.5f, step = 0.45f;
    const float none = -std::numeric_limits<float>::infinity();
    // No floor: the feet at 1.22. Under, step-out and the under-surface too-high are the step-out rule's.
    CHECK(waterExitClassOf(level, 1.0f, step, none) == WaterExitClass::Under);
    CHECK(waterExitClassOf(level, 1.67f, step, none) == WaterExitClass::StepOut);
    CHECK(waterExitClassOf(level, 2.4f, step, none) == WaterExitClass::High);   // under the surface, over the step
    CHECK(waterExitClassOf(level, 2.5f, step, none) == WaterExitClass::High);   // at the surface: not over it
    CHECK(waterExitClassOf(level, 2.51f, step, none) == WaterExitClass::ClimbOut);
    CHECK(waterExitClassOf(level, 4.52f, step, none) == WaterExitClass::ClimbOut); // 1.22 + 3.30, the edge
    CHECK(waterExitClassOf(level, 4.53f, step, none) == WaterExitClass::High);
    // On a shelf at 2.40 the feet are 2.40: a top at 2.80 is a step; at 5.70 the edge of the climb; at 5.71 too high.
    CHECK(waterExitClassOf(level, 2.8f, step, 2.4f) == WaterExitClass::StepOut);
    CHECK(waterExitClassOf(level, 5.7f, step, 2.4f) == WaterExitClass::ClimbOut);
    CHECK(waterExitClassOf(level, 5.71f, step, 2.4f) == WaterExitClass::High);
    CHECK(std::string(waterExitClassName(WaterExitClass::ClimbOut)) == "climb-out");
    CHECK(std::string(waterExitClassName(WaterExitClass::High)) == waterStepOutName(WaterStepOut::High));
}
