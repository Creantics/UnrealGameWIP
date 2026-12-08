#include <doctest/doctest.h>

#include "ftcore/MassingPlan.h"
#include "ftcore/WaterBodies.h"
#include "ftcore/WaterLevels.h"

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

MassingBox row(const char* id, double cx, double cy, double sx, double sy, const char* kind = "water", double rot = 0.0) {
    MassingBox b;
    b.id = id;
    b.kind = kind;
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.rot = rot;
    b.z0 = -3.0;
    b.z1 = 0.0;
    return b;
}

// A made-up river of three rows, split by two weirs into three reaches, plus a pond with a dive.
std::vector<MassingBox> table() {
    return {row("W1", 0, 0, 40, 8), row("W2", 40, 0, 40, 8), row("W3", 80, 0, 40, 8),
            row("P1", 0, 40, 20, 20), row("Q1", 0, 60, 4, 20, "stand")};
}

const char* kFile = R"({
  "_note": "made up",
  "world": "testworld",
  "states": ["calm", "drained"],
  "bodies": [
    { "id": "river", "kind": "flowing", "rows": ["W1", "W2", "W3"] },
    { "id": "pond", "kind": "still", "rows": ["P1"] }
  ],
  "reaches": [
    { "id": "r1", "body": "river", "rows": ["W1"], "bedZ": -3, "wallTopZ": 1.5, "levels": { "calm": 0.4, "drained": -1 }, "downstream": "r2" },
    { "id": "r2", "body": "river", "rows": ["W2"], "bedZ": -3.5, "wallTopZ": 1.0, "levels": { "calm": 0, "drained": -1.5 }, "downstream": "r3" },
    { "id": "r3", "body": "river", "rows": ["W3"], "bedZ": -4, "wallTopZ": 0.4, "levels": { "calm": -0.2, "drained": null } },
    { "id": "rp", "body": "pond", "rows": ["P1"], "bedZ": -5, "wallTopZ": 0.3, "levels": { "calm": 0, "drained": 0 } }
  ],
  "volumes": [
    { "id": "swim1", "kind": "swim", "rows": ["W1", "W2"] },
    { "id": "dive1", "kind": "dive", "rows": ["P1"], "deepAllowed": true, "startPost": [2, 45, 0.5],
      "onlyEntry": "Q1", "circle": [0, 42, 6], "exits": [[0, 50]] }
  ]
})";

WaterFile load(const std::string& text = kFile) {
    WaterFile f;
    std::string error;
    REQUIRE_MESSAGE(parseWaterFile(text, f, &error), error);
    return f;
}

std::string replaced(std::string s, const std::string& a, const std::string& b) {
    const std::size_t at = s.find(a);
    REQUIRE(at != std::string::npos);
    return s.replace(at, a.size(), b);
}

std::vector<std::string> faultsOf(const std::string& text, const std::vector<MassingBox>& boxes = table()) {
    std::vector<std::string> faults;
    checkWaterFile(load(text), boxes, faults);
    return faults;
}

bool has(const std::vector<std::string>& faults, const std::string& part) {
    for (const std::string& f : faults)
        if (f.find(part) != std::string::npos) return true;
    return false;
}

std::string refusal(const std::string& text) {
    WaterFile f;
    std::string error;
    CHECK_FALSE(parseWaterFile(text, f, &error));
    CHECK(f.reaches.empty());
    return error;
}

} // namespace

TEST_CASE("water: the file reads, levels by state, a null level dry") {
    const WaterFile f = load();
    CHECK(f.states.size() == 2);
    REQUIRE(f.reaches.size() == 4);
    CHECK(f.reaches[0].downstream == 1);
    CHECK(f.reaches[2].downstream == -1);
    CHECK(waterLevel(f, 0, f.stateIndex("calm")) == doctest::Approx(0.4));
    CHECK(waterLevel(f, 1, f.stateIndex("drained")) == doctest::Approx(-1.5));
    CHECK(std::isnan(waterLevel(f, 2, f.stateIndex("drained"))));
    CHECK(waterLevel(f, 0, 7) == doctest::Approx(0.4)); // out of range: state 0
    CHECK(f.reachOfRow("W2") == 1);
    CHECK(f.reachOfRow("nope") == -1);
    REQUIRE(f.volumes.size() == 2);
    CHECK(f.volumes[1].hasCircle);
    CHECK(f.volumes[1].exits.size() == 1);
}

TEST_CASE("water: a good file has no faults") {
    std::vector<std::string> faults;
    CHECK(checkWaterFile(load(), table(), faults));
    for (const std::string& s : faults) MESSAGE(s);
}

TEST_CASE("water: the level and weir checks") {
    CHECK(has(faultsOf(replaced(kFile, R"("calm": 0.4, "drained": -1 })", R"("calm": 2.0, "drained": -1 })")), "reaches.r1: level"));
    CHECK(has(faultsOf(replaced(kFile, R"("calm": 0.4, "drained": -1 })", R"("calm": -3, "drained": -1 })")), "is not over bedZ"));
    // A downstream reach higher than its upstream one, in one state only.
    CHECK(has(faultsOf(replaced(kFile, R"("calm": 0, "drained": -1.5 })", R"("calm": 0, "drained": -0.5 })")),
              "downstream r2 stands higher in drained"));
    // A dry reach is not compared.
    CHECK_FALSE(has(faultsOf(kFile), "stands higher"));
    // A loop.
    CHECK(has(faultsOf(replaced(kFile, R"("levels": { "calm": -0.2, "drained": null } })",
                                R"("levels": { "calm": -0.2, "drained": null }, "downstream": "r1" })")),
              "loops back"));
    // A downstream reach of another body.
    CHECK(has(faultsOf(replaced(kFile, R"("downstream": "r3" })", R"("downstream": "rp" })")), "of another body"));
}

TEST_CASE("water: rows are partitioned into reaches, and every row is water") {
    CHECK(has(faultsOf(replaced(kFile, R"("rows": ["W2"], "bedZ": -3.5)", R"("rows": ["W1"], "bedZ": -3.5)")), "row W1 lies in 2"));
    CHECK(has(faultsOf(replaced(kFile, R"("rows": ["W2"], "bedZ": -3.5)", R"("rows": ["W1"], "bedZ": -3.5)")), "row W2 lies in 0"));
    CHECK(has(faultsOf(replaced(kFile, R"("rows": ["W3"], "bedZ")", R"("rows": ["P1"], "bedZ")")), "is not a row of body river"));
    std::vector<MassingBox> t = table();
    t[1].kind = "route";
    CHECK(has(faultsOf(kFile, t), "row W2 is of kind route"));
    t = table();
    t.erase(t.begin() + 2);
    CHECK(has(faultsOf(kFile, t), "row W3 is not in the boxes table"));
}

TEST_CASE("water: every dive has its start post, in its rows and its circle, above the water") {
    CHECK(has(faultsOf(replaced(kFile, R"("startPost": [2, 45, 0.5],)", "")), "a dive needs a startPost"));
    CHECK(has(faultsOf(replaced(kFile, R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45, -0.5])")), "under the water in calm"));
    CHECK(has(faultsOf(replaced(kFile, R"("startPost": [2, 45, 0.5])", R"("startPost": [9, 49, 0.5])")), "outside the circle"));
    CHECK(has(faultsOf(replaced(kFile, R"("startPost": [2, 45, 0.5])", R"("startPost": [30, 45, 0.5])")), "in none of its rows"));
    CHECK(has(faultsOf(replaced(kFile, R"("circle": [0, 42, 6])", R"("circle": [0, 42, 12])")), "passes its rows' bounds"));
    CHECK(has(faultsOf(replaced(kFile, R"("kind": "swim", "rows": ["W1", "W2"] })", R"("kind": "swim", "rows": ["W1", "W2"], "startPost": [0, 0, 1] })")),
              "a swim has no startPost"));
    CHECK(has(faultsOf(replaced(kFile, R"("rows": ["W1", "W2"] })", R"("rows": ["W1", "P1"] })")), "more than one body"));
}

TEST_CASE("water: onlyEntry must touch the volume") {
    CHECK_FALSE(has(faultsOf(kFile), "onlyEntry"));
    std::vector<MassingBox> t = table();
    t[4].cy = 90.0;
    CHECK(has(faultsOf(kFile, t), "onlyEntry Q1 does not touch"));
    CHECK(has(faultsOf(replaced(kFile, R"("onlyEntry": "Q1")", R"("onlyEntry": "Q9")")), "Q9 is not in the boxes table"));
}

TEST_CASE("water: the 25 m way out, on a made-up canal with high and low walls") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    // The swim over W1 and W2 (80 x 8 m): high walls get ladders every 30 m; nothing is far from one.
    WaterWayOut w;
    std::string error;
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, w, &error), error);
    CHECK(w.ladders > 0);
    CHECK(w.worst <= kWaterWayOutM);
    // A wide pond with high walls far from its middle fails; its own exit at the middle passes.
    const std::vector<MassingBox> wide = {row("W1", 0, 0, 40, 8), row("W2", 40, 0, 40, 8), row("W3", 80, 0, 40, 8),
                                          row("P1", 0, 40, 120, 120), row("Q1", 0, 101, 4, 2, "stand")};
    const std::string big = replaced(replaced(replaced(kFile, R"("wallTopZ": 0.3)", R"("wallTopZ": 3)"),
                                              R"("circle": [0, 42, 6], "exits": [[0, 50]])", R"("circle": [0, 42, 6])"),
                                     R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45, 0.5])");
    std::vector<std::string> faults;
    checkWaterFile(load(big), wide, faults);
    // The dive reads its whole pond: the pond's high walls have their ladders, but the dive's square in the middle is
    // more than 25 m of swim from every one, and it has no own exit.
    CHECK(has(faults, "volumes.dive1: in calm a swimmer at"));
    CHECK(has(faults, "m from a way out"));
    CHECK_FALSE(has(faults, "reach no way out"));
    const std::string withExit = replaced(big, R"("circle": [0, 42, 6])", R"("circle": [0, 42, 6], "exits": [[0, 40], [-30, 40], [30, 40], [0, 10], [0, 70], [-30, 10], [30, 10], [-30, 70], [30, 70]])");
    faults.clear();
    checkWaterFile(load(withExit), wide, faults);
    CHECK_FALSE(has(faults, "m from a way out"));
    CHECK_FALSE(has(faults, "reach no way out"));
    // A dive's check judges only its circle's square, read on the whole pond: a circle in the wide pond's middle is far
    // from every wall, and one against the low-walled side is near a way out.
    const std::string lowBig = replaced(replaced(big, R"("wallTopZ": 3)", R"("wallTopZ": 0.3)"), R"("rows": ["W1", "W2"] })",
                                        R"("rows": ["W1", "W2"] })");
    const WaterFile mid = load(lowBig);
    WaterWayOut d;
    REQUIRE(waterWayOut(mid, 1, wide, 0, 1.0, d, &error));
    CHECK(d.worst > kWaterWayOutM); // the circle at (0, 42) is 58 m and more from the low walls
    const WaterFile edge = load(replaced(replaced(lowBig, R"("circle": [0, 42, 6])", R"("circle": [0, 94, 6])"),
                                         R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 95, 0.5])"));
    REQUIRE(waterWayOut(edge, 1, wide, 0, 1.0, d, &error));
    CHECK(d.worst <= 12.0 + 1e-6);
    CHECK(d.ladders == 0);
    // The small pond's dive judges its circle's square (x -6..6, y 36..48) on the whole pond (x -10..10, y 30..50),
    // whose low walls are ways out all round: the square's worst cells, (0.5, 40.5) and its mirror (-0.5, 39.5), are
    // 9 cells from the nearest wall's cell, plus the snap from a wall point on a cell corner (half a diagonal).
    WaterWayOut pond;
    REQUIRE(waterWayOut(f, 1, t, 0, 1.0, pond, &error));
    CHECK(pond.bodyWide);
    CHECK(pond.ladders == 0);
    CHECK(pond.exits > 1);
    CHECK(pond.cells == 144);
    CHECK(pond.worst == doctest::Approx(9.0 + std::sqrt(0.5)));
    CHECK(pond.cutOff == 0);
    // A turned row is refused here.
    std::vector<MassingBox> turned = t;
    turned[0].rot = 30.0;
    CHECK_FALSE(waterWayOut(f, 0, turned, 0, 1.0, w, &error));
    CHECK(error.find("turned") != std::string::npos);
}

TEST_CASE("water: the director's rows by state, dry reaches left out, dives from deepAllowed volumes") {
    const WaterFile f = load();
    static WaterBodies set;
    set.reset();
    std::string error;
    REQUIRE_MESSAGE(waterFileBodies(f, table(), f.stateIndex("calm"), set, &error), error);
    CHECK(set.count() == 4);
    // A point in W2 stands at r2's calm level, and wades or swims there by the game's rules.
    float s = 0.f;
    REQUIRE(set.surfaceHeight({40.f, 0.f}, 0.f, s));
    CHECK(s == doctest::Approx(0.f));
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({40.f, 0.f}))).kind == WaterKind::Canal);
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).kind == WaterKind::Lake);
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).divesAt({0.f, 42.f}));
    CHECK_FALSE(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).divesAt({9.f, 49.f}));
    const WaterState st = waterState(set, {{40.f, 0.f}, -2.0f, 1.8f, -3.5f, true, false}, 0.f);
    CHECK(st.mode == WaterMode::Swim);
    static WaterBodies drained;
    drained.reset();
    REQUIRE(waterFileBodies(f, table(), f.stateIndex("drained"), drained, &error));
    CHECK(drained.count() == 3); // r3 is dry
    CHECK(drained.bodyAt({80.f, 0.f}) == -1);
    // More rows than the set holds: refused, nothing added.
    static WaterBodies full;
    full.reset();
    for (std::size_t i = 0; i < kWaterMaxBodies - 2; ++i) full.add(waterSea(1000.f + static_cast<float>(i), 0.f, -5.f));
    CHECK_FALSE(waterFileBodies(f, table(), 0, full, &error));
    CHECK(full.count() == kWaterMaxBodies - 2);
}

TEST_CASE("water: the strict reader refuses with its path") {
    CHECK(refusal(replaced(kFile, R"("world": "testworld",)", R"("world": "testworld", "wind": 1,)")).find("wind: unknown key") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("kind": "flowing")", R"("kind": "fast")")).find("bodies[0].kind") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("body": "pond")", R"("body": "lake")")).find("is not a body") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("downstream": "r3")", R"("downstream": "r9")")).find("is not a reach") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("calm": 0, "drained": 0 })", R"("calm": 0 })")).find("no level for state \"drained\"") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("calm": 0, "drained": 0 })", R"("calm": 0, "drained": 0, "flood": 1 })")).find("not a state") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("id": "pond")", R"("id": "river")")).find("named twice") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("kind": "swim")", R"("kind": "wade")")).find("volumes[0].kind") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("kind": "swim", "rows": ["W1", "W2"] })", R"("kind": "swim", "rows": ["W1", "W2"], "circle": [0, 0, 1] })"))
              .find("only a dive has a circle") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("circle": [0, 42, 6])", R"("circle": [0, 42, 0])")).find("radius") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45])")).find("startPost") != std::string::npos);
    CHECK(refusal(replaced(kFile, R"("bedZ": -3, "wallTopZ": 1.5)", R"("bedZ": "deep", "wallTopZ": 1.5)")).find("reaches[0].bedZ") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s"], "bodies": [], "reaches": []})").find("bodies") != std::string::npos);
    CHECK(refusal("[1]").find("expected an object") != std::string::npos);
}

TEST_CASE("water: a way-out exception keeps exactly its own exits, each meeting the water, and no pocket cut off") {
    // A 100 x 40 m pool with high walls, one ladder at its west end, and a pier (a solid standing out of the water) across
    // most of it.
    const std::vector<MassingBox> t = {row("L1", 0, 0, 100, 40), row("PIER", 20, -5, 2, 30, "pier")};
    std::vector<MassingBox> boxes = t;
    boxes[1].z0 = -3.0;
    boxes[1].z1 = 1.0;
    const std::string kPool = R"({"world": "t", "states": ["hi", "lo"],
      "bodies": [ { "id": "pool", "kind": "still", "rows": ["L1"] } ],
      "reaches": [ { "id": "r", "body": "pool", "rows": ["L1"], "bedZ": -3, "wallTopZ": 3, "levels": { "hi": 0, "lo": -2 } } ],
      "volumes": [ { "id": "open", "kind": "swim", "rows": ["L1"], "exits": [[-50, 0], [50, 15, 0.4]],
                     "wayOutException": "a long swim on purpose" } ]})";
    const WaterFile f = load(kPool);
    CHECK(f.volumes[0].wayOutException == "a long swim on purpose");
    REQUIRE(f.volumes[0].exits.size() == 2);
    CHECK(std::isnan(f.volumes[0].exits[0][2]));
    CHECK(f.volumes[0].exits[1][2] == doctest::Approx(0.4));
    // No ladders on its walls: its ways out are its exits (the edge exit only while it meets the water).
    WaterWayOut w;
    std::string error;
    REQUIRE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error));
    CHECK(w.ladders == 0);
    CHECK(w.exits == 2);
    REQUIRE(waterWayOut(f, 0, boxes, 1, 1.0, w, &error));
    CHECK(w.exits == 1); // at -2 the edge at 0.4 stands 2.4 m over the water
    // The 25 m check is waived; the edge exit is a fault in the low state; nothing is cut off.
    std::vector<std::string> faults;
    checkWaterFile(f, boxes, faults);
    CHECK_FALSE(has(faults, "m from a way out"));
    CHECK(has(faults, "volumes.open: exit 1 stands 2.400000 m over the water in lo"));
    CHECK_FALSE(has(faults, "reach no way out"));
    // The swim goes round the pier's end: from just east of the pier to the west ladder.
    WaterSwimReach sr;
    REQUIRE(waterSwimReach(f, 0, boxes, 1, 1.0, sr, &error));
    CHECK(sr.unreachable == 0);
    CHECK(sr.farthest > 100.0); // the far east corner, by way of the gap at the pier's end
    CHECK(sr.farthest < 130.0);
    // A pier across the whole pool cuts the east part off from the west ladder in the low state.
    boxes[1].cy = 0.0;
    boxes[1].sy = 40.0;
    faults.clear();
    checkWaterFile(f, boxes, faults);
    CHECK(has(faults, "in lo"));
    CHECK(has(faults, "reach no way out by open water"));
    // A solid under the water (its top below the level) blocks nothing.
    boxes[1].z1 = -2.5;
    REQUIRE(waterSwimReach(f, 0, boxes, 1, 1.0, sr, &error));
    CHECK(sr.unreachable == 0);
    // An exception with no exits is a fault.
    faults.clear();
    checkWaterFile(load(replaced(kPool, R"("exits": [[-50, 0], [50, 15, 0.4]],)", "")), t, faults);
    CHECK(has(faults, "needs its own exits"));
    // The reader: an exit of 4 numbers, and an empty reason, are refused.
    CHECK(refusal(replaced(kPool, "[50, 15, 0.4]", "[50, 15, 0.4, 1]")).find("exits[1]") != std::string::npos);
    CHECK(refusal(replaced(kPool, R"("a long swim on purpose")", R"("")")).find("wayOutException") != std::string::npos);
}
TEST_CASE("water: a way out seeds the swim from open water within 5 m, and a dive's air is reached round a roof") {
    const std::vector<MassingBox> t = {row("L1", 0, 0, 40, 20)};
    const std::string kPool = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "pool", "kind": "still", "rows": ["L1"] } ],
      "reaches": [ { "id": "r", "body": "pool", "rows": ["L1"], "bedZ": -10, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "open", "kind": "swim", "rows": ["L1"], "exits": [[-24, 0]], "wayOutException": "test" },
                   { "id": "deep", "kind": "dive", "rows": ["L1"], "deepAllowed": true, "startPost": [0, 0, 1], "exits": [[-24, 0]],
                     "wayOutException": "test" } ]})";
    const WaterFile f = load(kPool);
    WaterSwimReach sr;
    std::string error;
    REQUIRE(waterSwimReach(f, 0, t, 0, 1.0, sr, &error));
    CHECK(sr.exits == 1);
    CHECK(sr.seeded == 1); // 4 m from the pool's west wall
    std::vector<std::string> faults;
    checkWaterFile(f, t, faults);
    CHECK_FALSE(has(faults, "no open water within"));
    const WaterFile far = load(replaced(kPool, R"("exits": [[-24, 0]], "wayOutException": "test" },)", R"("exits": [[-27, 0]], "wayOutException": "test" },)"));
    REQUIRE(waterSwimReach(far, 0, t, 0, 1.0, sr, &error));
    CHECK(sr.seeded == 0);
    faults.clear();
    checkWaterFile(far, t, faults);
    CHECK(has(faults, "volumes.open: in s 1 of its ways out have no open water within"));
    // The dive: open sky everywhere, so the farthest swim to air is the column, 10 m.
    WaterDiveAir da;
    REQUIRE(waterDiveAir(f, 1, t, 0, 1.0, da, &error));
    CHECK(da.noAir == 0);
    CHECK(da.roofed == 0);
    CHECK(da.farthest == doctest::Approx(10.0));
    // A roof through the surface over the east half: its cells swim west to air, so the farthest grows by the roof's width.
    std::vector<MassingBox> roofed = t;
    roofed.push_back(row("ROOF", 10, 0, 20, 20, "deck"));
    roofed.back().z0 = -1.0;
    roofed.back().z1 = 2.0;
    REQUIRE(waterDiveAir(f, 1, roofed, 0, 1.0, da, &error));
    CHECK(da.noAir == 0);
    CHECK(da.roofed > 0);
    CHECK(da.farthest == doctest::Approx(10.0 + 20.0).epsilon(0.05));
    // A roof over everything: no air from any cell, a fault.
    roofed.back().cx = 0.0;
    roofed.back().sx = 40.0;
    REQUIRE(waterDiveAir(f, 1, roofed, 0, 1.0, da, &error));
    CHECK(da.noAir == da.cells);
    faults.clear();
    checkWaterFile(f, roofed, faults);
    CHECK(has(faults, "volumes.deep: in s"));
    CHECK(has(faults, "reach no open air"));
}
TEST_CASE("water: a dive's floor drops a cell only for a built box that fills its column, and a given exit too deep to wade is a fault") {
    // The pool of the test above: 40 x 20 m from (-20, -10), its bed at -10, its level 0; volume 1 is the dive.
    const std::vector<MassingBox> t = {row("L1", 0, 0, 40, 20)};
    const std::string kPool = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "pool", "kind": "still", "rows": ["L1"] } ],
      "reaches": [ { "id": "r", "body": "pool", "rows": ["L1"], "bedZ": -10, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "open", "kind": "swim", "rows": ["L1"], "exits": [[-24, 0]], "wayOutException": "test" },
                   { "id": "deep", "kind": "dive", "rows": ["L1"], "deepAllowed": true, "startPost": [0, 0, 1], "exits": [[-24, 0]],
                     "wayOutException": "test" } ]})";
    const WaterFile f = load(kPool);
    std::string error;
    WaterDiveAir plain;
    REQUIRE(waterDiveAir(f, 1, t, 0, 1.0, plain, &error));
    REQUIRE(plain.cells > 0);
    // 1. A Proxy box over the whole pool, from the bed through the surface: never built, so every cell stays open
    // under open air, as with no box.
    std::vector<MassingBox> boxes = t;
    boxes.push_back(row("PX", 0, 0, 40, 20, "deck"));
    boxes.back().z0 = -10.0;
    boxes.back().z1 = 5.0;
    boxes.back().source = MassingSource::Proxy;
    WaterDiveAir da;
    REQUIRE(waterDiveAir(f, 1, boxes, 0, 1.0, da, &error));
    CHECK(da.cells == plain.cells);
    CHECK(da.noAir == 0);
    CHECK(da.roofed == 0);
    CHECK(da.farthest == doctest::Approx(10.0));
    // 2. The same box built (visible) and ending 2 m under the level: a raised floor. Every cell stays open, and the
    // column over it is 2 m.
    boxes.back().source = MassingSource::Plan;
    boxes.back().z1 = -2.0;
    REQUIRE(waterDiveAir(f, 1, boxes, 0, 1.0, da, &error));
    CHECK(da.cells == plain.cells);
    CHECK(da.noAir == 0);
    CHECK(da.roofed == 0);
    CHECK(da.farthest == doctest::Approx(2.0));
    // Over the east half only: the west keeps the full column, so the farthest is still 10 m.
    boxes.back().cx = 10.0;
    boxes.back().sx = 20.0;
    REQUIRE(waterDiveAir(f, 1, boxes, 0, 1.0, da, &error));
    CHECK(da.cells == plain.cells);
    CHECK(da.farthest == doctest::Approx(10.0));
    // 3. Built and reaching the level (or over it): it fills the column, and its cells drop out of the dive.
    boxes.back().z1 = 0.0;
    REQUIRE(waterDiveAir(f, 1, boxes, 0, 1.0, da, &error));
    CHECK(da.cells < plain.cells);
    CHECK(da.cells > 0);
    const std::size_t westOnly = da.cells;
    boxes.back().z1 = 3.0;
    REQUIRE(waterDiveAir(f, 1, boxes, 0, 1.0, da, &error));
    CHECK(da.cells == westOnly);
    CHECK(da.noAir == 0);
    // 5. A given exit [x, y, topZ] deeper than kWaterSwimExit under the level is a fault; one a swimmer can wade at is
    // not; a ladder exit [x, y] never is.
    const std::string kOpenExit = R"("exits": [[-24, 0]], "wayOutException": "test" },)";
    std::vector<std::string> faults;
    checkWaterFile(load(replaced(kPool, kOpenExit, R"("exits": [[-19, 0, -1.2]], "wayOutException": "test" },)")), t, faults);
    CHECK(has(faults, "volumes.open: exit 0 lies"));
    CHECK(has(faults, "m under the water in s"));
    faults.clear();
    checkWaterFile(load(replaced(kPool, kOpenExit, R"("exits": [[-19, 0, -1.0]], "wayOutException": "test" },)")), t, faults);
    CHECK_FALSE(has(faults, "under the water"));
    faults.clear();
    checkWaterFile(load(replaced(kPool, kOpenExit, R"("exits": [[-19, 0]], "wayOutException": "test" },)")), t, faults);
    CHECK_FALSE(has(faults, "under the water"));
}
TEST_CASE("water: the way out is measured along open water, round solids, not straight through them") {
    // An excepted pond 22 x 10 m from (0, 0), its one own exit at (0, 5): the exception fixes the exits exactly.
    const std::string kPond = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "pond", "kind": "still", "rows": ["P"] } ],
      "reaches": [ { "id": "r", "body": "pond", "rows": ["P"], "bedZ": -3, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "v", "kind": "swim", "rows": ["P"], "exits": [[0, 5]], "wayOutException": "test" } ]})";
    const WaterFile f = load(kPond);
    std::vector<MassingBox> boxes = {row("P", 11, 5, 22, 10)};
    WaterWayOut w;
    std::string error;
    // Without the solid: the exit (0, 5) seeds the cell (0.5, 4.5), the first of the two nearest. The far corner cell
    // (21.5, 9.5) swims to it by 5 diagonal steps and 16 straight, plus the snap from the exit to that cell. Under 25 m.
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    const double snap = std::hypot(0.5, 0.5);
    CHECK(w.worst == doctest::Approx(5.0 * std::sqrt(2.0) + 16.0 + snap));
    CHECK(w.worst <= kWaterWayOutM);
    // A solid from x 10 to 11, y 0 to 9, standing out of the water, leaves a 1 m gap at y 9 to 10. The far corner now
    // swims to (11.5, 9.5) (9 diagonal, 1 straight), through the gap (2 straight, no corner cut), and on to the exit's
    // cell (5 diagonal, 4 straight): about 27.5 m. Over 25 m, though the straight line is 21.4 m.
    boxes.push_back(row("PIER", 10.5, 4.5, 1, 9, "pier"));
    boxes.back().z1 = 1.0;
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    CHECK(w.worst == doctest::Approx(14.0 * std::sqrt(2.0) + 7.0 + snap));
    CHECK(w.worst > kWaterWayOutM);
    CHECK(w.worstX == doctest::Approx(21.5));
    CHECK(w.cutOff == 0);
    // A solid under the water (its top below the level) is swum over.
    boxes.back().z1 = -0.5;
    REQUIRE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error));
    CHECK(w.worst <= kWaterWayOutM);
    // The gap shut: the east part is cut off, worst is infinite and names a cell cut off.
    boxes.back().z1 = 1.0;
    boxes.back().cy = 5.0;
    boxes.back().sy = 10.0;
    REQUIRE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error));
    CHECK(std::isinf(w.worst));
    CHECK(w.cutOff == 11 * 10);
    CHECK(w.worstX > 11.0);
}

TEST_CASE("water: a carved host (source Proxy) shuts no water, and a WALL row still does") {
    // The pond of the case above, its one own exit at (0, 5), and a box from x 10 to 11 across its whole width, standing
    // out of the water: as a plain row it cuts the east part off (the case above, 110 cells).
    const std::string kPond = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "pond", "kind": "still", "rows": ["P"] } ],
      "reaches": [ { "id": "r", "body": "pond", "rows": ["P"], "bedZ": -3, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "v", "kind": "swim", "rows": ["P"], "exits": [[0, 5]], "wayOutException": "test" } ]})";
    const WaterFile f = load(kPond);
    std::vector<MassingBox> boxes = {row("P", 11, 5, 22, 10), row("HOST", 10.5, 5.0, 1, 10, "pier")};
    boxes.back().z1 = 1.0;
    WaterWayOut w;
    std::string error;
    // As the -Rooms step leaves a carved host: its source Proxy, never built. The water is open as with no box at all.
    boxes.back().source = MassingSource::Proxy;
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    CHECK(w.cutOff == 0);
    CHECK(w.worst == doctest::Approx(5.0 * std::sqrt(2.0) + 16.0 + std::hypot(0.5, 0.5)));
    // As a WALL row, built from the walls table as a hidden collider: it still shuts the water.
    boxes.back().source = MassingSource::Wall;
    REQUIRE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error));
    CHECK(w.cutOff == 11 * 10);
    CHECK(std::isinf(w.worst));
}

TEST_CASE("water: checkWaterFile faults a swim whose way out lies round a ring of solids") {
    // A 40 x 40 m pond with high walls (one ladder at each side's middle), and a ring of solids from -8 to 8 with a 2 m
    // gap at its north-east corner. From (-6.5, -6.5) inside the ring, the straight line to the west ladder is under 15
    // m; the swim out through the gap is over 30 m.
    const std::string kRing = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "pond", "kind": "still", "rows": ["P"] } ],
      "reaches": [ { "id": "r", "body": "pond", "rows": ["P"], "bedZ": -3, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "ring", "kind": "swim", "rows": ["P"] } ]})";
    const WaterFile f = load(kRing);
    std::vector<MassingBox> boxes = {row("P", 0, 0, 40, 40), row("RS", 0, -7.5, 16, 1, "pier"), row("RN", -1, 7.5, 14, 1, "pier"),
                                     row("RW", -7.5, 0, 1, 16, "pier"), row("RE", 7.5, -1, 1, 14, "pier")};
    for (std::size_t i = 1; i < boxes.size(); ++i) boxes[i].z1 = 1.0;
    WaterWayOut w;
    std::string error;
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    CHECK(w.ladders == 4);
    CHECK(w.cutOff == 0);
    CHECK(w.worst > 30.0);
    CHECK(w.worstX < 0.0);
    CHECK(w.worstY < 0.0);
    // checkWaterFile raises the fault from that figure (its "m from a way out" line).
    std::vector<std::string> faults;
    CHECK_FALSE(checkWaterFile(f, boxes, faults));
    CHECK(has(faults, "volumes.ring: in s a swimmer at ("));
    CHECK(has(faults, "m from a way out"));
    // The ring shut: its inside is cut off, and the fault names it.
    boxes[2].sx = 16.0;
    boxes[2].cx = 0.0;
    boxes[4].sy = 16.0;
    boxes[4].cy = 0.0;
    faults.clear();
    CHECK_FALSE(checkWaterFile(f, boxes, faults));
    CHECK(has(faults, "volumes.ring: in s 196 of"));
    CHECK(has(faults, "cells reach no way out by open water, the first at ("));
    // No ring: no fault.
    faults.clear();
    CHECK(checkWaterFile(f, {boxes[0]}, faults));
}

TEST_CASE("water: no ladder where the body's own water lies past the edge") {
    // One body of three rows: BIG (-20..20), and A and B side by side south of it. High walls.
    const std::vector<MassingBox> boxes = {row("BIG", 0, 0, 40, 40), row("A", 10, -30, 20, 10), row("B", 30, -30, 20, 10),
                                           row("D1", 0, 0, 10, 10), row("D2", 15, 15, 10, 10)};
    const std::string kBody = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "b", "kind": "still", "rows": ["BIG", "A", "B", "D1", "D2"] } ],
      "reaches": [ { "id": "r", "body": "b", "rows": ["BIG", "A", "B", "D1", "D2"], "bedZ": -6, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "inside", "kind": "swim", "rows": ["D1"] },
                   { "id": "corner", "kind": "swim", "rows": ["D2"] },
                   { "id": "side", "kind": "swim", "rows": ["A"] } ]})";
    const WaterFile f = load(kBody);
    WaterWayOut w;
    std::string error;
    // A swim row inside a larger row of its body: water past every side, so no ladder.
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    CHECK(w.ladders == 0);
    CHECK(w.exits == 0);
    CHECK(std::isinf(w.worst));
    // A swim row in the larger row's corner: its two sides on the real walls get their ladders, the two in open water none.
    REQUIRE(waterWayOut(f, 1, boxes, 0, 1.0, w, &error));
    CHECK(w.ladders == 2);
    // A swim beside a second row of its body: no ladder on the shared side (east), one on each of the other three.
    REQUIRE(waterWayOut(f, 2, boxes, 0, 1.0, w, &error));
    CHECK(w.ladders == 3);
    // A row of another body past the edge is a wall: with B its own body, A's east side gets its ladder.
    const WaterFile two = load(R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "b", "kind": "still", "rows": ["BIG", "A", "D1", "D2"] }, { "id": "c", "kind": "still", "rows": ["B"] } ],
      "reaches": [ { "id": "r", "body": "b", "rows": ["BIG", "A", "D1", "D2"], "bedZ": -6, "wallTopZ": 3, "levels": { "s": 0 } },
                   { "id": "rc", "body": "c", "rows": ["B"], "bedZ": -6, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "side", "kind": "swim", "rows": ["A"] } ]})");
    REQUIRE(waterWayOut(two, 0, boxes, 0, 1.0, w, &error));
    CHECK(w.ladders == 4);
}

TEST_CASE("water: a dive reads its whole body's open water and ways out, and fails when sealed from them") {
    // One body: BIG (-20..20), high walls, one ladder at each side's middle. D1 (-5..5) is a dive in its middle with
    // no own exit; a swimmer who comes up there swims to BIG's ladders.
    std::vector<MassingBox> boxes = {row("BIG", 0, 0, 40, 40), row("D1", 0, 0, 10, 10)};
    const std::string kDive = R"({"world": "t", "states": ["s"],
      "bodies": [ { "id": "b", "kind": "still", "rows": ["BIG", "D1"] } ],
      "reaches": [ { "id": "r", "body": "b", "rows": ["BIG", "D1"], "bedZ": -6, "wallTopZ": 3, "levels": { "s": 0 } } ],
      "volumes": [ { "id": "dive", "kind": "dive", "rows": ["D1"], "startPost": [0, 0, 1] } ]})";
    const WaterFile f = load(kDive);
    WaterWayOut w;
    std::string error;
    REQUIRE_MESSAGE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error), error);
    CHECK(w.bodyWide);
    CHECK(w.ladders == 4);
    CHECK(w.cells == 100);
    CHECK(w.cutOff == 0);
    CHECK(w.worst <= kWaterWayOutM);
    std::vector<std::string> faults;
    checkWaterFile(f, boxes, faults);
    CHECK_FALSE(has(faults, "reach no way out"));
    CHECK_FALSE(has(faults, "m from a way out"));
    // A ring of walls standing out of the water round D1 seals it from BIG's open water: every one of its cells is cut off.
    for (MassingBox ring : {row("RN", 0, 6.5, 14, 1, "wall"), row("RS", 0, -6.5, 14, 1, "wall"), row("RE", 6.5, 0, 1, 14, "wall"),
                            row("RW", -6.5, 0, 1, 14, "wall")}) {
        ring.z1 = 1.0;
        boxes.push_back(ring);
    }
    REQUIRE(waterWayOut(f, 0, boxes, 0, 1.0, w, &error));
    CHECK(w.cells == 100);
    CHECK(w.cutOff == 100);
    CHECK(std::isinf(w.worst));
    faults.clear();
    checkWaterFile(f, boxes, faults);
    CHECK(has(faults, "volumes.dive: in s 100 of 100 cells reach no way out by open water"));
}

TEST_CASE("water: a volume's states are the states it is live in") {
    // The pond rises to 0.2 in "drained", over the dive's start post at 0.1: a fault in drained, unless the dive is live
    // in calm only.
    const std::string under = replaced(replaced(kFile, R"("calm": 0, "drained": 0 })", R"("calm": 0, "drained": 0.2 })"),
                                       R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45, 0.1])");
    CHECK(has(faultsOf(under), "volumes.dive1: the startPost is under the water in drained"));
    const std::string calmOnly = replaced(under, R"("exits": [[0, 50]])", R"("exits": [[0, 50]], "states": ["calm"])");
    const WaterFile f = load(calmOnly);
    CHECK(f.volumes[1].liveIn(0));
    CHECK_FALSE(f.volumes[1].liveIn(1));
    CHECK(f.volumes[0].liveIn(0));
    CHECK(f.volumes[0].liveIn(1));
    CHECK_FALSE(f.volumes[0].liveIn(8));
    CHECK_FALSE(f.volumes[0].liveIn(-1));
    std::vector<std::string> faults;
    CHECK(checkWaterFile(f, table(), faults));
    for (const std::string& s : faults) MESSAGE(s);
    // Not live in drained: it reads as dry there.
    WaterWayOut w;
    std::string error;
    REQUIRE(waterWayOut(f, 1, table(), 1, 1.0, w, &error));
    CHECK(w.cells == 0);
    CHECK(w.exits == 0);
    REQUIRE(waterWayOut(f, 1, table(), 0, 1.0, w, &error));
    CHECK(w.cells > 0);
    WaterSwimReach sr;
    REQUIRE(waterSwimReach(f, 1, table(), 1, 1.0, sr, &error));
    CHECK(sr.cells == 0);
    WaterDiveAir da;
    REQUIRE(waterDiveAir(f, 1, table(), 1, 1.0, da, &error));
    CHECK(da.cells == 0);
    // The director's rows: the pond dives in calm, not in drained.
    static WaterBodies set;
    set.reset();
    REQUIRE(waterFileBodies(f, table(), 0, set, &error));
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).swimDeep);
    set.clear();
    REQUIRE(waterFileBodies(f, table(), 1, set, &error));
    CHECK_FALSE(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).swimDeep);
    // The reader: an unknown state, a state named twice and an empty list are refused.
    CHECK(refusal(replaced(calmOnly, R"("states": ["calm"])", R"("states": ["flood"])")).find("volumes[1].states") != std::string::npos);
    CHECK(refusal(replaced(calmOnly, R"("states": ["calm"])", R"("states": ["flood"])")).find("is not a state") != std::string::npos);
    CHECK(refusal(replaced(calmOnly, R"("states": ["calm"])", R"("states": ["calm", "calm"])")).find("named twice") != std::string::npos);
    CHECK(refusal(replaced(calmOnly, R"("states": ["calm"])", R"("states": [])")).find("volumes[1].states") != std::string::npos);
    CHECK(refusal(replaced(calmOnly, R"("states": ["calm"])", R"("states": "calm")")).find("volumes[1].states") != std::string::npos);
}

TEST_CASE("water: the set's caps, and clearExits") {
    static WaterBodies set; // 143 KB: held as a static, as the owners hold it, not on the test's stack
    set.reset();
    for (std::size_t i = 0; i < kWaterMaxBodies; ++i) REQUIRE(set.add(waterSea(static_cast<float>(i) * 10.f, 0.f, -5.f)));
    CHECK_FALSE(set.add(waterSea(-10.f, 0.f, -5.f)));
    CHECK(set.count() == 512);
    set.clear();
    CHECK(set.count() == 0);
    CHECK(kWaterMaxExits == 2048);
}

namespace {

// A made-up solid: an unturned box over x0..x1, y0..y1, from bottom to top.
WaterSolid solidBox(double x0, double x1, double y0, double y1, double bottom, double top) {
    WaterSolid s;
    s.cx = (x0 + x1) / 2;
    s.cy = (y0 + y1) / 2;
    s.halfU = (x1 - x0) / 2;
    s.halfW = (y1 - y0) / 2;
    s.bottom = {bottom, bottom, bottom, bottom};
    s.top = {top, top, top, top};
    return s;
}

double groundOutsideCanal(const void*, double x, double y) {
    // The made-up canal (W1 to W3) is water; the bank round it stands at +1.0.
    if (x >= -20.0 && x <= 100.0 && std::abs(y) <= 4.0) return std::nan("");
    return 1.0;
}

double groundEast(const void*, double x, double) { return x > 2.0 ? 0.5 : std::nan(""); }

// The canal's bank, less a 12 m gap north of W1's middle (x -6 to 6): no ground there.
double groundNorthGap(const void*, double x, double y) {
    if (y > 4.0 && std::abs(x) < 6.0) return std::nan("");
    return groundOutsideCanal(nullptr, x, y);
}

} // namespace

TEST_CASE("water: the ladder rule takes the wall's top, pushed on from the foot") {
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0)};
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    REQUIRE(waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.0));
    CHECK(top.x == doctest::Approx(kWaterLadderPushM));
    CHECK(top.y == doctest::Approx(0.0));
}

TEST_CASE("water: the ladder rule caps the climb, and a top past the cap is no top") {
    const std::vector<WaterSolid> low = {solidBox(0, 2, -5, 5, -3, 9.4)};
    const std::vector<WaterSolid> high = {solidBox(0, 2, -5, 5, -3, 9.6)};
    WaterLadderTop top;
    CHECK(waterLadderTop(WaterLadderWorld{&low, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&high, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(kWaterLadderCapM == doctest::Approx(9.5));
    // The world sets the cap: none.
    WaterLadderWorld uncapped{&high, nullptr, nullptr};
    uncapped.cap = std::numeric_limits<double>::infinity();
    REQUIRE(waterLadderTop(uncapped, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.z == doctest::Approx(9.6));
}

TEST_CASE("water: the ladder rule's solids come from the boxes table as the build stands it") {
    std::vector<MassingBox> boxes = {row("S1", 10, 0, 4, 2, "deck", 90.0), row("S2", 0, 0, 4, 4), row("S3", 20, 0, 6, 2, "skiff")};
    boxes[0].z1 = 1.0;
    std::vector<WaterSolid> solids;
    waterSolidsFromBoxes(boxes, {0.25, 0.0, 0.0}, solids);
    REQUIRE(solids.size() == 2); // the water row is left out
    CHECK(solids[0].solid);
    CHECK(solids[0].halfU == doctest::Approx(2.0));
    CHECK(solids[0].halfW == doctest::Approx(1.0));
    CHECK(solids[0].cosR == doctest::Approx(0.0).epsilon(1e-9));
    CHECK(solids[0].sinR == doctest::Approx(1.0));
    CHECK(solids[0].top[2] == doctest::Approx(1.25)); // its top nudge
    CHECK(solids[0].bottom[0] == doctest::Approx(-3.0));
    CHECK_FALSE(solids[1].solid); // the skiff only covers
    // Turned 90 degrees, the deck's 4 m side runs north (y -2 to 2): a foot on its south end, the water to the south,
    // facing north out of the water, climbs onto its nudged top.
    WaterLadderTop top;
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    REQUIRE(waterLadderTop(world, 0.0, 10.0, -2.0, 0.0, 1.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.25));
    CHECK(top.y == doctest::Approx(-2.0 + kWaterLadderPushM));
}

TEST_CASE("water: a solid that holds no top is still a wall, and never a top") {
    std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0)};
    solids[0].holdsTop = false;
    WaterLadderTop top;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    // A row behind it that may hold one serves, read from the wall's push.
    solids.push_back(solidBox(0.4, 3, -5, 5, -3, 1.2));
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 1);
}

TEST_CASE("water: the ladder rule refuses a climb under an overhang, and reads the next row") {
    // A deck over the water 0.2 m back from the wall's face, its bottom over the level and under the wall's top.
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(-1.0, -0.2, -5, 5, 0.5, 0.8)};
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    REQUIRE(waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 1); // the wall's climb is not clear; the deck, the next row out, serves
    CHECK(top.z == doctest::Approx(0.8));
    // A deck standing from the bed is a face, not an overhang: the wall serves.
    const std::vector<WaterSolid> face = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(-1.0, -0.2, -5, 5, -3.0, 0.8)};
    REQUIRE(waterLadderTop(WaterLadderWorld{&face, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
}

TEST_CASE("water: the ladder rule's wall counts over the foot: no ladder rises through its own underside") {
    // A deck hung over the water: its bottom 0.5 m over the level, its top 0.8. No other row, no ground.
    const std::vector<WaterSolid> solids = {solidBox(0, 4, -2, 2, 0.5, 0.8)};
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    // An own exit inside its plan stands under it: the climb would rise through the deck. Refused.
    CHECK_FALSE(waterLadderTop(world, 0.0, 1.0, 0.0, 0.0, 0.0, top));
    // Just off its edge the ladder hangs from the deck's edge into the water: kept.
    REQUIRE(waterLadderTop(world, 0.0, -0.02, 0.0, 0.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(0.8));
    // A wall standing in the water (its bottom under the level) is a face: a foot on its edge climbs it.
    const std::vector<WaterSolid> wall = {solidBox(0, 4, -2, 2, -3.0, 0.8)};
    REQUIRE(waterLadderTop(WaterLadderWorld{&wall, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
}

TEST_CASE("water: the ladder rule moves a foot under a deck out to the deck's edge, and keeps it there") {
    // A wall through the surface (x 0 to 2) and a deck over the water past its face (x -1 to 2, bottom +0.5, top +1.1).
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(-1.0, 2, -5, 5, 0.5, 1.1)};
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    // Core's foot under the deck, facing out of the water (+x): it moves to the deck's edge and hangs from it.
    REQUIRE(waterLadderTop(world, 0.0, -0.5, 0.0, 1.0, 0.0, top));
    CHECK(top.footX == doctest::Approx(-1.0 - kWaterLadderOutM));
    CHECK(top.footY == doctest::Approx(0.0));
    CHECK(top.moves == 1);
    CHECK_FALSE(top.atMoveLimit);
    CHECK(top.row == 1);
    CHECK(top.z == doctest::Approx(1.1));
    CHECK(top.x == doctest::Approx(-1.0 + kWaterLadderPushM));
    // An own exit there is not moved: it stands under the deck, and the climb would rise through it.
    CHECK_FALSE(waterLadderTop(world, 0.0, -0.5, 0.0, 0.0, 0.0, top));
    CHECK(top.footX == doctest::Approx(-0.5));
    CHECK(top.moves == 0);
}

TEST_CASE("water: a deck past a wall's face moves a foot inside the wall to the deck's edge, never up through the deck") {
    // The wall stands through the surface (x 0 to 2); the deck lies on its face and over the water (x -1 to 0.3).
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(-1.0, 0.3, -5, 5, 0.5, 1.1)};
    const WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    // Core's foot 1 m inside the wall, under no deck: it steps out of the wall, finds the deck over the water past the
    // face, and moves on to the deck's edge.
    REQUIRE(waterLadderTop(world, 0.0, 1.0, 0.0, 1.0, 0.0, top));
    CHECK(top.footX == doctest::Approx(-1.0 - kWaterLadderOutM));
    CHECK(top.moves == 2);
    CHECK(top.row == 1);
    CHECK(top.z == doctest::Approx(1.1));
    // Without the deck the face step leads to no overhang and is not kept: the foot stays in the wall, whose reads
    // stand inside a face, and it climbs the wall.
    const std::vector<WaterSolid> wall = {solidBox(0, 2, -5, 5, -3, 1.0)};
    REQUIRE(waterLadderTop(WaterLadderWorld{&wall, nullptr, nullptr}, 0.0, 1.0, 0.0, 1.0, 0.0, top));
    CHECK(top.footX == doctest::Approx(1.0));
    CHECK(top.moves == 0);
    CHECK(top.row == 0);
}

TEST_CASE("water: a read inside a wall refuses nothing, so a kerb stacked on the wall is a top") {
    // A wall through the surface and a kerb stacked on it from +0.5: an own exit inside both (not moved). Both reads
    // stand inside the wall, so the kerb's underside refuses nothing there, and the kerb's top serves.
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(0, 2, -5, 5, 0.5, 1.2)};
    WaterLadderTop top;
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 1.0, 0.0, 0.0, 0.0, top));
    CHECK(top.row == 1);
    CHECK(top.z == doctest::Approx(1.2));
}

TEST_CASE("water: a foot still under a deck after the last move is at the move limit") {
    // Five decks end to end along the way out (each 2 m, x -10 to 0), their bottoms over the level.
    std::vector<WaterSolid> solids;
    for (int k = 0; k < 5; ++k) solids.push_back(solidBox(-2.0 * (k + 1), -2.0 * k, -1, 1, 0.5, 1.1));
    WaterLadderTop top;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, -1.0, 0.0, 1.0, 0.0, top));
    CHECK(top.moves == kWaterLadderMovesMax);
    CHECK(top.atMoveLimit);
    CHECK(top.footX == doctest::Approx(-8.0 - kWaterLadderOutM));
    // Four decks: the fourth move ends in open water, short of the limit.
    solids.pop_back();
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, -1.0, 0.0, 1.0, 0.0, top));
    CHECK(top.moves == 4);
    CHECK_FALSE(top.atMoveLimit);
    CHECK(top.footX == doctest::Approx(-8.0 - kWaterLadderOutM));
}

TEST_CASE("water: the ladder rule wants headroom over the top") {
    // A block whose underside stands 1.0 m over the wall's top at the top point leaves no room to stand, and its own
    // top is past the cap.
    const std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(0.3, 2, -5, 5, 2.0, 12.0)};
    WaterLadderTop top;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
}

TEST_CASE("water: a ladder wants the standing height clear over the climb at its foot") {
    // A roof over the foot, the ground east of x 2.0 at +0.5. The foot's water ends at x 1.0, so the foot may not move
    // out from under the roof (guarded). Its underside at the ground's top, or 1.7 m over it: no room to stand at the
    // top of the climb. 1.8 m over it: room.
    const auto waterEastOf1 = +[](const void*, double x, double) { return x > 1.0; };
    WaterLadderTop top;
    const std::vector<WaterSolid> flush = {solidBox(0, 2, -5, 5, 0.5, 1.0)};
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&flush, groundEast, nullptr, kWaterLadderCapM, waterEastOf1, nullptr}, 0.0, 1.5,
                               0.0, 1.0, 0.0, top));
    const std::vector<WaterSolid> low = {solidBox(0, 2, -5, 5, 2.2, 2.7)};
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&low, groundEast, nullptr, kWaterLadderCapM, waterEastOf1, nullptr}, 0.0, 1.5,
                               0.0, 1.0, 0.0, top));
    const std::vector<WaterSolid> high = {solidBox(0, 2, -5, 5, 2.3, 2.8)};
    REQUIRE(waterLadderTop(WaterLadderWorld{&high, groundEast, nullptr, kWaterLadderCapM, waterEastOf1, nullptr}, 0.0, 1.5, 0.0,
                           1.0, 0.0, top));
    CHECK(top.row == -1);
    CHECK(top.z == doctest::Approx(0.5));
    CHECK(top.guarded);
    CHECK(top.moves == 0);
}

TEST_CASE("water: a ladder wants the standing height clear over its top point") {
    // A wall to x 2, top +1.0, and a beam that holds no top from x 0.5, its underside 1.6 m over the top: over the top
    // point T (0.53 m past the face) but clear of the first landing point (0.46). A laid ladder stands the player at T,
    // so refused (the beam's own nearest point gives a top point under it too).
    std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(0.5, 2.5, -5, 5, 2.6, 3.0)};
    solids[1].holdsTop = false;
    WaterLadderTop top;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    // Its underside 1.8 m over the top: room to stand at T.
    solids[1] = solidBox(0.5, 2.5, -5, 5, 2.8, 3.0);
    solids[1].holdsTop = false;
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.0));
}

TEST_CASE("water: a ladder wants the standing height clear over one of the climb's landing points") {
    // A wall to x 2, top +1.0, and a beam that holds no top from x 0.4 over every landing point, its underside 1.6 m
    // over the wall's top: no room to stand at the top point or where the climb lands.
    std::vector<WaterSolid> solids = {solidBox(0, 2, -5, 5, -3, 1.0), solidBox(0.4, 2.5, -5, 5, 2.6, 3.0)};
    solids[1].holdsTop = false;
    WaterLadderTop top;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    // Its underside 1.8 m over the top: room to stand.
    solids[1] = solidBox(0.4, 2.5, -5, 5, 2.8, 3.0);
    solids[1].holdsTop = false;
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.0));
    // A low beam over the first landing point only, clear of the top point: the second fits.
    solids[1] = solidBox(0.4, 0.5, -5, 5, 2.6, 3.0);
    solids[1].holdsTop = false;
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.0));
}

TEST_CASE("water: in a tie, the ladder rule takes the lower top") {
    // Two rows 1 m from an own exit (no facing known): east, top +1.0; north, top +4.0.
    const std::vector<WaterSolid> solids = {solidBox(1, 3, -1, 1, -3, 1.0), solidBox(-1, 1, 1, 3, -3, 4.0)};
    WaterLadderTop top;
    REQUIRE(waterLadderTop(WaterLadderWorld{&solids, nullptr, nullptr}, 0.0, 0.0, 0.0, 0.0, 0.0, top));
    CHECK(top.row == 0);
    CHECK(top.z == doctest::Approx(1.0));
}

TEST_CASE("water: the ladder rule falls back to the ground, and a covered point is not ground") {
    const std::vector<WaterSolid> none;
    WaterLadderTop top;
    REQUIRE(waterLadderTop(WaterLadderWorld{&none, groundEast, nullptr}, 0.0, 2.0, 0.0, 1.0, 0.0, top));
    CHECK(top.row == -1);
    CHECK(top.z == doctest::Approx(0.5));
    CHECK(top.x > 2.0);
    // A moored skiff (no solid) over all the ground near the foot: it is no top, and the ground under it is covered.
    std::vector<WaterSolid> skiff = {solidBox(-10, 10, -10, 10, -0.1, 0.1)};
    skiff[0].solid = false;
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&skiff, groundEast, nullptr}, 0.0, 2.0, 0.0, 1.0, 0.0, top));
    CHECK_FALSE(waterLadderTop(WaterLadderWorld{&none, nullptr, nullptr}, 0.0, 2.0, 0.0, 1.0, 0.0, top));
}

TEST_CASE("water: with the ladder rule's world, ladders are laid only where they get a top") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    std::string error;
    WaterWayOut plain, ground, bare;
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, plain, &error), error);
    REQUIRE(plain.ladders > 0);
    CHECK(plain.laddersDropped == 0);
    // The bank all round at +1.0: every slot finds a top, at the same count.
    const std::vector<WaterSolid> none;
    const WaterLadderWorld banked{&none, groundOutsideCanal, nullptr};
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, ground, &error, &banked), error);
    CHECK(ground.ladders == plain.ladders);
    CHECK(ground.laddersDropped == 0);
    // No row and no ground: every slot drops, and the swim has no ladder.
    const WaterLadderWorld empty{&none, nullptr, nullptr};
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, bare, &error, &empty), error);
    CHECK(bare.ladders == 0);
    CHECK(bare.laddersDropped == plain.ladders);
    // An own exit [x, y] with no top is a fault under the ladder rule, and not without it.
    std::vector<std::string> faults;
    checkWaterFile(f, t, faults, &empty);
    CHECK(has(faults, "have no top under the ladder rule"));
    faults.clear();
    checkWaterFile(f, t, faults);
    CHECK_FALSE(has(faults, "have no top under the ladder rule"));
}

// Own water east of x -5 (a made-up ladder's).
bool waterEastOfMinus5(const void*, double x, double) { return x > -5.0; }

TEST_CASE("water: a move that would end outside the ladder's own water is not taken, nor any after it") {
    // Two decks end to end along the way out: the first move ends at x -3.05, in the water; the second would end at
    // x -8.05, past the water's west end (x -5).
    const std::vector<WaterSolid> solids = {solidBox(-3, 1, -1, 1, 0.5, 1.1), solidBox(-8, -3, -1, 1, 0.5, 1.1)};
    WaterLadderWorld world{&solids, nullptr, nullptr};
    WaterLadderTop top;
    waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top);
    CHECK(top.footX == doctest::Approx(-8.0 - kWaterLadderOutM)); // no own water given: both moves
    CHECK(top.moves == 2);
    CHECK_FALSE(top.guarded);
    world.water = waterEastOfMinus5;
    waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top);
    CHECK(top.footX == doctest::Approx(-3.0 - kWaterLadderOutM)); // the last overhang move taken
    CHECK(top.moves == 1);
    CHECK(top.guarded);
    CHECK_FALSE(top.atMoveLimit);
}

TEST_CASE("water: a face step that would end outside the ladder's own water is not taken") {
    // A wall through the surface from x -3 to 1 round the foot, then a deck to x -8: the face step ends at x -3.05.
    const std::vector<WaterSolid> solids = {solidBox(-3, 1, -1, 1, -3.0, 1.0), solidBox(-8, -3, -1, 1, 0.5, 1.1)};
    WaterLadderWorld world{&solids, nullptr, nullptr};
    world.water = waterEastOfMinus5;
    WaterLadderTop top;
    waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top); // the step out of the wall is taken; the deck's move is not
    CHECK(top.footX == doctest::Approx(0.0));
    CHECK(top.moves == 0);
    CHECK(top.guarded);
    const std::vector<WaterSolid> wide = {solidBox(-6, 1, -1, 1, -3.0, 1.0)};
    world.solids = &wide;
    waterLadderTop(world, 0.0, 0.0, 0.0, 1.0, 0.0, top); // the step out of the wall would end at x -6.05
    CHECK(top.footX == doctest::Approx(0.0));
    CHECK(top.moves == 0);
    CHECK(top.guarded);
}

TEST_CASE("water: a laid ladder under a roof past the far bank stays at the wall") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    // A roof over all of W1 and past both its banks (y -5 to 5), its underside at +3.0: a move from either bank would
    // end past the other, outside the volume's water. The north slot's ladder stays at the wall and takes the bank.
    const std::vector<WaterSolid> roof = {solidBox(-20, 20, -5, 5, 3.0, 3.5)};
    const WaterLadderWorld world{&roof, groundOutsideCanal, nullptr};
    std::vector<WaterLaidLadder> laid;
    std::string error;
    REQUIRE_MESSAGE(waterLaidLadders(f, 0, t, 0, 1.0, world, laid, &error), error);
    int north = 0;
    for (const WaterLaidLadder& l : laid) {
        if (l.own || l.outY < 0.5 || l.footX < -20.0 || l.footX > 20.0) continue;
        ++north;
        CHECK(l.footX == doctest::Approx(0.0));
        CHECK(l.footY == doctest::Approx(4.0));
        CHECK(l.top.moves == 0);
        CHECK(l.top.guarded);
        CHECK(l.top.row == -1);
        CHECK(l.top.z == doctest::Approx(1.0));
    }
    CHECK(north == 1);
}

TEST_CASE("water: the way-out count takes the guarded foot") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    const std::vector<WaterSolid> roof = {solidBox(-20, 20, -5, 5, 3.0, 3.5)};
    const WaterLadderWorld world{&roof, groundOutsideCanal, nullptr};
    std::vector<WaterLaidLadder> laid;
    std::string error;
    REQUIRE_MESSAGE(waterLaidLadders(f, 0, t, 0, 1.0, world, laid, &error), error);
    WaterWayOut w;
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, w, &error, &world), error);
    std::size_t walls = 0;
    for (const WaterLaidLadder& l : laid)
        if (!l.own) ++walls;
    CHECK(w.ladders == walls);
    for (const WaterLaidLadder& l : laid) CHECK(std::abs(l.footY) <= 4.0 + 1e-9); // every foot in the water's rows
}

TEST_CASE("water: a ladder is laid at the rule's foot, moved out from under a deck") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    // A deck along W1's north edge (y 4), over the water 1 m past it (y 3 to 5), its bottom over the level.
    const std::vector<WaterSolid> deck = {solidBox(-20, 20, 3, 5, 0.5, 1.1)};
    const WaterLadderWorld world{&deck, groundOutsideCanal, nullptr};
    std::vector<WaterLaidLadder> laid;
    std::string error;
    REQUIRE_MESSAGE(waterLaidLadders(f, 0, t, 0, 1.0, world, laid, &error), error);
    // The north slot's ladder at x 0 moves from the edge (y 4) to the deck's edge in the water, and hangs from the deck.
    int north = 0;
    for (const WaterLaidLadder& l : laid) {
        if (l.own || l.outY < 0.5 || l.footX < -20.0 || l.footX > 20.0) continue;
        ++north;
        CHECK(l.footX == doctest::Approx(0.0));
        CHECK(l.footY == doctest::Approx(3.0 - kWaterLadderOutM));
        CHECK(l.top.footY == doctest::Approx(l.footY));
        CHECK(l.top.moves == 1);
        CHECK(l.top.row == 0);
        CHECK(l.top.z == doctest::Approx(1.1));
    }
    CHECK(north == 1);
}

TEST_CASE("water: a ladder slot whose middle gets no top takes the nearest wall sample that does") {
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    const std::vector<WaterSolid> none;
    const WaterLadderWorld gap{&none, groundNorthGap, nullptr};
    std::vector<WaterLaidLadder> laid;
    std::string error;
    REQUIRE_MESSAGE(waterLaidLadders(f, 0, t, 0, 1.0, gap, laid, &error), error);
    // W1's north edge (x 20 to -20, y 4) is one run with one slot, its middle at x 0. x 0, -1 and 1 reach no ground
    // within the rule's reach; x -2 is the first sample that does (the edge runs from +x to -x).
    int north = 0;
    for (const WaterLaidLadder& l : laid) {
        if (l.own || std::abs(l.footY - 4.0) > 1e-6 || l.footX < -20.0 || l.footX > 20.0) continue;
        ++north;
        CHECK(l.footX == doctest::Approx(-2.0));
        CHECK(l.outY == doctest::Approx(1.0));
        CHECK(l.top.row == -1);
        CHECK(l.top.y > 4.0);
    }
    CHECK(north == 1);
    WaterWayOut w;
    REQUIRE_MESSAGE(waterWayOut(f, 0, t, 0, 1.0, w, &error, &gap), error);
    CHECK(w.laddersDropped == 0);
    CHECK(w.ladders == laid.size());
}

// The build's water (waterBuildRows), on the made-up river and pond above.

TEST_CASE("water build: a clean file in one state gives the director's bodies, and no way out without the ladder world") {
    const WaterFile f = load();
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    WaterBuildCount c;
    const bool ok = waterBuildRows(f, table(), "calm", nullptr, set, faults, &c);
    for (const std::string& s : faults) MESSAGE(s);
    REQUIRE(ok);
    CHECK(faults.empty());
    CHECK(set.count() == 4);
    CHECK(c.bodies == 4);
    CHECK(set.exitCount() == 0);
    CHECK(c.ladders == 0);
    CHECK(c.own == 0);
    // The same rows as waterFileBodies gives the state, at its levels.
    float s = 0.f;
    REQUIRE(set.surfaceHeight({0.f, 0.f}, 0.f, s));
    CHECK(s == doctest::Approx(0.4f));
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({40.f, 0.f}))).kind == WaterKind::Canal);
    // The pond's dive area: its deepAllowed dive's circle, by its bounding square.
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).divesAt({0.f, 42.f}));
    CHECK_FALSE(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).divesAt({9.f, 49.f}));
}

TEST_CASE("water build: a reach dry in the state gives no body") {
    const WaterFile f = load();
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    WaterBuildCount c;
    REQUIRE(waterBuildRows(f, table(), "drained", nullptr, set, faults, &c));
    CHECK(c.bodies == 3);
    CHECK(set.count() == 3);
    CHECK(set.bodyAt({80.f, 0.f}) == -1); // r3 is dry in drained
    CHECK(set.bodyAt({40.f, 0.f}) >= 0);
}

TEST_CASE("water build: a state not in the file, or any fault in the file, refuses it with nothing added") {
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    CHECK_FALSE(waterBuildRows(load(), table(), "flood", nullptr, set, faults));
    CHECK(has(faults, "state: flood is not one of the file's states"));
    CHECK(set.count() == 0);
    // A fault in another state than the one built still refuses: the whole file is checked.
    const std::string under = replaced(replaced(kFile, R"("calm": 0, "drained": 0 })", R"("calm": 0, "drained": 0.2 })"),
                                       R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45, 0.1])");
    faults.clear();
    CHECK_FALSE(waterBuildRows(load(under), table(), "calm", nullptr, set, faults));
    CHECK(has(faults, "volumes.dive1: the startPost is under the water in drained"));
    CHECK(set.count() == 0);
    CHECK(set.exitCount() == 0);
    // A row named in the file and missing from the table.
    std::vector<MassingBox> short3 = table();
    short3.erase(short3.begin() + 2); // W3
    faults.clear();
    CHECK_FALSE(waterBuildRows(load(), short3, "calm", nullptr, set, faults));
    CHECK(has(faults, "row W3 is not in the boxes table"));
    CHECK(set.count() == 0);
}

TEST_CASE("water build: a volume live in one state dives in that state only") {
    const std::string under = replaced(replaced(kFile, R"("calm": 0, "drained": 0 })", R"("calm": 0, "drained": 0.2 })"),
                                       R"("startPost": [2, 45, 0.5])", R"("startPost": [2, 45, 0.1])");
    const WaterFile f = load(replaced(under, R"("exits": [[0, 50]])", R"("exits": [[0, 50]], "states": ["calm"])"));
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    REQUIRE(waterBuildRows(f, table(), "calm", nullptr, set, faults));
    CHECK(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).swimDeep);
    set.reset();
    REQUIRE(waterBuildRows(f, table(), "drained", nullptr, set, faults));
    CHECK_FALSE(set.body(static_cast<std::size_t>(set.bodyAt({0.f, 40.f}))).swimDeep);
    CHECK(faults.empty());
}

TEST_CASE("water build: with the ladder world, the ways out are the laid ladders, each facing out to its top") {
    // The dive's own exit is taken out, so every way out here is a ladder laid on a wall.
    const WaterFile f = load(replaced(kFile, R"("circle": [0, 42, 6], "exits": [[0, 50]])", R"("circle": [0, 42, 6])"));
    const std::vector<MassingBox> t = table();
    const std::vector<WaterSolid> none;
    const WaterLadderWorld banked{&none, groundOutsideCanal, nullptr};
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    WaterBuildCount c;
    const bool ok = waterBuildRows(f, t, "calm", &banked, set, faults, &c);
    for (const std::string& s : faults) MESSAGE(s);
    REQUIRE(ok);
    CHECK(c.bodies == 4);
    // What waterLaidLadders lays for each volume live in calm, a foot within kWaterTouchM of one already taken left out.
    std::vector<WaterLaidLadder> all, laid;
    std::string error;
    for (std::size_t vi = 0; vi < f.volumes.size(); ++vi) {
        REQUIRE_MESSAGE(waterLaidLadders(f, static_cast<int>(vi), t, 0, kWaterBuildCellM, banked, laid, &error), error);
        for (const WaterLaidLadder& l : laid) {
            bool taken = false;
            for (const WaterLaidLadder& a : all)
                if (std::hypot(a.footX - l.footX, a.footY - l.footY) <= kWaterTouchM) taken = true;
            if (!taken) all.push_back(l);
        }
    }
    REQUIRE(!all.empty());
    CHECK(set.exitCount() == all.size());
    CHECK(c.ladders == all.size());
    CHECK(c.own == 0);
    for (std::size_t i = 0; i < set.exitCount() && i < all.size(); ++i) {
        const WaterExit& e = set.exit(i);
        CHECK(e.kind == WaterExitKind::Ladder);
        CHECK(e.foot.x == doctest::Approx(all[i].footX));
        CHECK(e.foot.y == doctest::Approx(all[i].footY));
        CHECK(e.topZ == doctest::Approx(all[i].top.z));
        CHECK(e.topZ == doctest::Approx(1.0f)); // the made-up bank
        CHECK(std::hypot(e.out.x, e.out.y) == doctest::Approx(1.0f));
        CHECK(e.out.x == doctest::Approx(all[i].outX));
        CHECK(e.out.y == doctest::Approx(all[i].outY));
    }
    // Built again into the same set, every way out and every body is laid a second time: the set is the caller's, it
    // holds both builds, and the touch rule reads only the ways out of the build in hand.
    faults.clear();
    REQUIRE(waterBuildRows(f, t, "calm", &banked, set, faults));
    CHECK(set.exitCount() == 2 * all.size());
    CHECK(set.count() == 8);
}

TEST_CASE("water build: the fixture's own exit, kept, through the ladder world: each own exit's top lies off its foot and its out is a unit") {
    // The unchanged fixture: the dive keeps its own exit [0, 50]. The same made-up bank as above.
    const WaterFile f = load();
    const std::vector<MassingBox> t = table();
    const std::vector<WaterSolid> none;
    const WaterLadderWorld banked{&none, groundOutsideCanal, nullptr};
    static WaterBodies set;
    set.reset();
    std::vector<std::string> faults;
    WaterBuildCount c;
    const bool ok = waterBuildRows(f, t, "calm", &banked, set, faults, &c);
    for (const std::string& s : faults) MESSAGE(s);
    MESSAGE("own " << c.own << ", ladders " << c.ladders << ", shared " << c.shared << ", bodies " << c.bodies);
    REQUIRE(ok);
    // What waterBuildRows lays, in its order (volumes live in calm, a foot within kWaterTouchM of one taken left out),
    // to tell each own exit from the ladders.
    std::vector<WaterLaidLadder> all, laid;
    std::string error;
    for (std::size_t vi = 0; vi < f.volumes.size(); ++vi) {
        if (!f.volumes[vi].liveIn(0)) continue;
        REQUIRE_MESSAGE(waterLaidLadders(f, static_cast<int>(vi), t, 0, kWaterBuildCellM, banked, laid, &error), error);
        for (const WaterLaidLadder& l : laid) {
            bool taken = false;
            for (const WaterLaidLadder& a : all)
                if (std::hypot(a.footX - l.footX, a.footY - l.footY) <= kWaterTouchM) taken = true;
            if (!taken) all.push_back(l);
        }
    }
    REQUIRE(set.exitCount() == all.size());
    std::size_t own = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (!all[i].own) continue;
        ++own;
        const WaterExit& e = set.exit(i);
        MESSAGE("own exit " << own << ": foot (" << e.foot.x << ", " << e.foot.y << "), top (" << e.top.x << ", " << e.top.y << ", "
                            << e.topZ << "), out (" << e.out.x << ", " << e.out.y << ")");
        CHECK(std::hypot(e.out.x, e.out.y) == doctest::Approx(1.0f));
        CHECK(std::hypot(e.top.x - e.foot.x, e.top.y - e.foot.y) > 1e-6f);
    }
    CHECK(own == c.own);
}

TEST_CASE("water build: past the set's room for bodies or ways out, refused with nothing added") {
    const WaterFile f = load(replaced(kFile, R"("circle": [0, 42, 6], "exits": [[0, 50]])", R"("circle": [0, 42, 6])"));
    static WaterBodies set;
    set.reset();
    for (std::size_t i = 0; i < kWaterMaxBodies - 2; ++i) REQUIRE(set.add(waterSea(1000.f + static_cast<float>(i), 0.f, -5.f)));
    std::vector<std::string> faults;
    CHECK_FALSE(waterBuildRows(f, table(), "calm", nullptr, set, faults));
    CHECK(has(faults, "bodies: 4 water rows in this state; the set holds 2 more"));
    CHECK(set.count() == kWaterMaxBodies - 2);
    // The ways out: a set already full of them takes no more, and no body is added either.
    set.reset();
    WaterExit e;
    e.foot = {500.f, 500.f};
    e.top = {501.f, 500.f};
    e.out = {1.f, 0.f};
    for (std::size_t i = 0; i < kWaterMaxExits; ++i) REQUIRE(set.addExit(e));
    const std::vector<WaterSolid> none;
    const WaterLadderWorld banked{&none, groundOutsideCanal, nullptr};
    faults.clear();
    CHECK_FALSE(waterBuildRows(f, table(), "calm", &banked, set, faults));
    CHECK(has(faults, "ways out in calm; the set holds 0 more"));
    CHECK(set.count() == 0);
    CHECK(set.exitCount() == kWaterMaxExits);
}
