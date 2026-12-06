#include <doctest/doctest.h>

#include "ftcore/MassingPlan.h"
#include "ftcore/WaterBodies.h"
#include "ftcore/WaterLevels.h"

#include <cmath>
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
    CHECK(has(faults, "m from a way out"));
    const std::string withExit = replaced(big, R"("circle": [0, 42, 6])", R"("circle": [0, 42, 6], "exits": [[0, 40], [-30, 40], [30, 40], [0, 10], [0, 70], [-30, 10], [30, 10], [-30, 70], [30, 70]])");
    faults.clear();
    checkWaterFile(load(withExit), wide, faults);
    CHECK_FALSE(has(faults, "m from a way out"));
    // A dive's check reads only its circle's square: a circle in the wide pond's middle is far from every wall (the
    // square's own sides in open water are no walls), and one against the low-walled side is near a way out.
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
    // The small pond's dive reads its circle's square (36..48 in y, inside the pond's walls): its one own exit at the
    // pond's edge is the way out, about 15 m from the square's far corners.
    WaterWayOut pond;
    REQUIRE(waterWayOut(f, 1, t, 0, 1.0, pond, &error));
    CHECK(pond.ladders == 0);
    CHECK(pond.exits == 1);
    CHECK(pond.worst == doctest::Approx(std::hypot(5.5, 13.5)).epsilon(0.02));
    // A turned row is refused here.
    std::vector<MassingBox> turned = t;
    turned[0].rot = 30.0;
    CHECK_FALSE(waterWayOut(f, 0, turned, 0, 1.0, w, &error));
    CHECK(error.find("turned") != std::string::npos);
}

TEST_CASE("water: the director's rows by state, dry reaches left out, dives from deepAllowed volumes") {
    const WaterFile f = load();
    WaterBodies set;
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
    WaterBodies drained;
    REQUIRE(waterFileBodies(f, table(), f.stateIndex("drained"), drained, &error));
    CHECK(drained.count() == 3); // r3 is dry
    CHECK(drained.bodyAt({80.f, 0.f}) == -1);
    // More rows than the set holds: refused, nothing added.
    WaterBodies full;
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