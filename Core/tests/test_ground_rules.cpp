#include <doctest/doctest.h>

#include "AllocCounter.h"
#include "ftcore/GroundRules.h"
#include "ftcore/SurfaceTable.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

// Made-up layers, districts and states only.
const char* kRules = R"({
  "_note": "a made-up world",
  "world": "testworld",
  "states": ["calm", "flood"],
  "baseZ": 10,
  "layers": ["grass_a", "rock_b", "sand_c", "paving_d"],
  "fallback": 0,
  "road": 3,
  "districts": ["docks", "hill"],
  "rules": [
    { "district": "*", "heightM": [-1000, 1000], "slopeDeg": [0, 90], "layer": 0, "blendM": 0, "blendDeg": 0 },
    { "district": "*", "heightM": [0, 20], "slopeDeg": [35, 90], "layer": 1, "blendM": 0, "blendDeg": 10 },
    { "district": "docks", "heightM": [-5, 2], "slopeDeg": [0, 90], "layer": 2, "blendM": 2, "blendDeg": 0 },
    { "district": "hill", "heightM": [0, 50], "slopeDeg": [0, 30], "layer": 1, "blendM": 0, "blendDeg": 0, "states": ["flood"] }
  ]
})";

GroundRules load(const char* text = kRules) {
    GroundRules g;
    std::string error;
    REQUIRE_MESSAGE(parseGroundRules(text, nullptr, g, &error), error);
    return g;
}

float weightOf(const GroundWeights& w, int layer) {
    for (std::size_t k = 0; k < w.n; ++k)
        if (w.layer[k] == layer) return w.weight[k];
    return 0.f;
}

float sum(const GroundWeights& w) {
    float s = 0.f;
    for (std::size_t k = 0; k < w.n; ++k) s += w.weight[k];
    return s;
}

std::string refusal(const std::string& text) {
    GroundRules g;
    std::string error;
    CHECK_FALSE(parseGroundRules(text, nullptr, g, &error));
    CHECK(g.rules.empty());
    return error;
}

} // namespace

TEST_CASE("ground: the rules read, with names resolved to indices") {
    const GroundRules g = load();
    CHECK(g.world == "testworld");
    CHECK(g.states.size() == 2);
    CHECK(g.stateIndex("flood") == 1);
    CHECK(g.stateIndex("nope") == -1);
    CHECK(g.layers.size() == 4);
    CHECK(g.road == 3);
    CHECK(g.baseZ == 10.0);
    REQUIRE(g.rules.size() == 4);
    CHECK(g.rules[0].district == GroundRule::kAnyDistrict);
    CHECK(g.rules[2].district == 1);
    CHECK(g.rules[3].district == 2);
    CHECK(g.rules[3].states == 0x02);
    CHECK(g.rules[0].states == 0xFF);
}

TEST_CASE("ground: band edges are 0.5 at the edge, 1 inside the blend, 0 outside, and hard with no blend") {
    CHECK(groundRamp(0.0, 0.0, 10.0, 2.0) == doctest::Approx(0.5));
    CHECK(groundRamp(10.0, 0.0, 10.0, 2.0) == doctest::Approx(0.5));
    CHECK(groundRamp(1.0, 0.0, 10.0, 2.0) == doctest::Approx(1.0));
    CHECK(groundRamp(-1.0, 0.0, 10.0, 2.0) == doctest::Approx(0.0));
    CHECK(groundRamp(-0.5, 0.0, 10.0, 2.0) == doctest::Approx(0.25));
    CHECK(groundRamp(0.0, 0.0, 10.0, 0.0) == 1.0);
    CHECK(groundRamp(10.0, 0.0, 10.0, 0.0) == 1.0);
    CHECK(groundRamp(10.0001, 0.0, 10.0, 0.0) == 0.0);
    // Two bands that meet cross-fade with no gap: their ramps sum to 1 across the seam.
    for (double x = 8.0; x <= 12.0; x += 0.25)
        CHECK(groundRamp(x, 0.0, 10.0, 2.0) + groundRamp(x, 10.0, 20.0, 2.0) == doctest::Approx(1.0));
    // The docks band, its lower edge at baseZ - 5: half sand at the edge, all sand a metre inside.
    const GroundRules g = load();
    const GroundWeights edge = groundWeights(g, {5.0, 5.0, 1}, 0);
    CHECK(weightOf(edge, 2) == doctest::Approx(1.0 / 3.0)); // sand 0.5 against the catch-all's 1
    const GroundWeights in = groundWeights(g, {6.0, 5.0, 1}, 0);
    CHECK(weightOf(in, 2) == doctest::Approx(0.5));
}

TEST_CASE("ground: one height and two slopes give two layers") {
    const GroundRules g = load();
    const GroundWeights flat = groundWeights(g, {15.0, 10.0, 0}, 0);
    REQUIRE(flat.n == 1);
    CHECK(flat.layer[0] == 0);
    const GroundWeights steep = groundWeights(g, {15.0, 60.0, 0}, 0);
    CHECK(weightOf(steep, 1) == doctest::Approx(0.5));
    CHECK(weightOf(steep, 0) == doctest::Approx(0.5));
    // At the slope edge the rock is half in.
    const GroundWeights edge = groundWeights(g, {15.0, 35.0, 0}, 0);
    CHECK(weightOf(edge, 1) == doctest::Approx(0.5 / 1.5));
}

TEST_CASE("ground: the weights sum to 1 at every sample of a made-up field") {
    const GroundRules g = load();
    std::vector<float> heights;
    std::vector<std::uint8_t> districts;
    const int w = 37, h = 29;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            heights.push_back(static_cast<float>(10.0 + 30.0 * std::sin(x * 0.4) * std::cos(y * 0.3) - 6.0));
            districts.push_back(static_cast<std::uint8_t>((x + y) % 3));
        }
    for (int state = 0; state < 2; ++state)
        for (std::size_t i = 0; i < heights.size(); ++i)
            for (double slope = 0.0; slope <= 90.0; slope += 7.5) {
                const GroundWeights wt = groundWeights(g, {heights[i], slope, districts[i]}, state);
                REQUIRE(wt.n >= 1);
                CHECK(sum(wt) == doctest::Approx(1.0).epsilon(1e-5));
                for (std::size_t k = 1; k < wt.n; ++k) CHECK(wt.weight[k] <= wt.weight[k - 1]);
            }
    // The masks: every sample's bytes sum to 255, and a road alpha of 1 paints the road layer whole.
    std::vector<std::uint8_t> road(heights.size(), 0), a(heights.size() * 4), b(heights.size() * 4);
    road[5] = 255;
    groundMasks(g, heights.data(), w, h, 2.0, districts.data(), road.data(), 0, a.data(), b.data());
    for (std::size_t i = 0; i < heights.size(); ++i) {
        int s = 0;
        for (int c = 0; c < 4; ++c) s += a[i * 4 + c] + b[i * 4 + c];
        CHECK(s == 255);
    }
    CHECK(a[5 * 4 + 3] == 255);
}

TEST_CASE("ground: a sample no rule reaches wears the named fallback whole, and covered ground takes none of it") {
    // OR:49093 A.2: the fallback is named, it is not rule 0, and it never mixes into ground a rule covers whole.
    const char* kGap = R"({"world": "t", "states": ["s"], "layers": ["a", "b", "c"], "fallback": 2,
      "rules": [ { "district": "*", "heightM": [0, 10], "slopeDeg": [0, 90], "layer": 1, "blendM": 2 },
                 { "district": "*", "heightM": [20, 30], "slopeDeg": [0, 90], "layer": 0 } ]})";
    const GroundRules g = load(kGap);
    CHECK(g.fallback == 2);
    const GroundWeights out = groundWeights(g, {50.0, 0.0, 0}, 0);
    REQUIRE(out.n == 1);
    CHECK(out.layer[0] == 2);
    CHECK(out.weight[0] == 1.f);
    CHECK(out.uncovered);
    // Covered whole: rule 0's layer is not special, and the fallback takes nothing.
    const GroundWeights in = groundWeights(g, {5.0, 0.0, 0}, 0);
    REQUIRE(in.n == 1);
    CHECK(in.layer[0] == 1);
    CHECK_FALSE(in.uncovered);
    const GroundWeights other = groundWeights(g, {25.0, 0.0, 0}, 0);
    REQUIRE(other.n == 1);
    CHECK(other.layer[0] == 0);
    // A band's edge with nothing beyond it fades into the fallback: half and half at the edge.
    const GroundWeights edge = groundWeights(g, {10.0, 0.0, 0}, 0);
    CHECK(weightOf(edge, 1) == doctest::Approx(0.5));
    CHECK(weightOf(edge, 2) == doctest::Approx(0.5));
    CHECK_FALSE(edge.uncovered);
    // The masks count the samples no rule reached: a 4 x 1 field at 5, 10, 25 and 50 m has one.
    const float heights[4] = {5.f, 10.f, 25.f, 50.f};
    std::uint8_t a[16] = {}, b[16] = {};
    std::size_t uncovered = 99;
    groundMasks(g, heights, 4, 1, 100.0, nullptr, nullptr, 0, a, b, &uncovered);
    CHECK(uncovered == 1);
    CHECK(a[3 * 4 + 2] == 255);
}

TEST_CASE("ground: a slope edge at 0 or 90 has no ramp, so a band from slope 0 holds whole on flat ground") {
    // OR:49093 A.1, the failing case's shape: flat paving with a slope-0 band of sand over it. The sand held 0.5 on
    // flat ground and 1 from 4 degrees, so flat streets took less sand than a gentle slope; now it is even.
    const char* kFlat = R"({"world": "t", "states": ["s"], "layers": ["paving", "sand", "rock"], "fallback": 0,
      "rules": [ { "district": "*", "heightM": [-100, 100], "slopeDeg": [0, 90], "layer": 0 },
                 { "district": "*", "heightM": [-100, 100], "slopeDeg": [0, 30], "layer": 1, "blendDeg": 8 },
                 { "district": "*", "heightM": [-100, 100], "slopeDeg": [60, 90], "layer": 2, "blendDeg": 10 } ]})";
    const GroundRules g = load(kFlat);
    const GroundWeights flat = groundWeights(g, {0.0, 0.0, 0}, 0);
    CHECK(weightOf(flat, 1) == doctest::Approx(0.5));
    const GroundWeights gentle = groundWeights(g, {0.0, 4.0, 0}, 0);
    CHECK(weightOf(gentle, 1) == doctest::Approx(weightOf(flat, 1)));
    // The upper edge at 30 still ramps: half in at 30, gone from 34.
    CHECK(weightOf(groundWeights(g, {0.0, 30.0, 0}, 0), 1) == doctest::Approx(0.5 / 1.5));
    CHECK(weightOf(groundWeights(g, {0.0, 34.0, 0}, 0), 1) == 0.f);
    // The rock band to 90 holds whole at 90; its lower edge at 60 still ramps.
    CHECK(weightOf(groundWeights(g, {0.0, 90.0, 0}, 0), 2) == doctest::Approx(0.5));
    CHECK(weightOf(groundWeights(g, {0.0, 60.0, 0}, 0), 2) == doctest::Approx(0.5 / 1.5));
    // Alone, a band from slope 0 weighs 1 at slope 0 (the ramp itself).
    CHECK(groundRamp(0.0, 0.0, 30.0, 8.0, true, false) == 1.0);
    CHECK(groundRamp(0.0, 0.0, 30.0, 8.0) == doctest::Approx(0.5));
    CHECK(groundRamp(90.0, 60.0, 90.0, 10.0, false, true) == 1.0);
    CHECK(groundRamp(-5.0, 0.0, 30.0, 0.0, true, false) == 1.0);
    // Heights have no limit: both height edges ramp.
    const char* kHeight = R"({"world": "t", "states": ["s"], "layers": ["a", "b"], "fallback": 0,
      "rules": [ { "district": "*", "heightM": [0, 10], "slopeDeg": [0, 90], "layer": 1, "blendM": 2 } ]})";
    const GroundRules gh = load(kHeight);
    CHECK(weightOf(groundWeights(gh, {0.0, 0.0, 0}, 0), 1) == doctest::Approx(0.5));
}

TEST_CASE("ground: a state-limited rule is off in other states, and a district rule off elsewhere") {
    const GroundRules g = load();
    const GroundWeights calm = groundWeights(g, {20.0, 10.0, 2}, g.stateIndex("calm"));
    CHECK(weightOf(calm, 1) == 0.f);
    const GroundWeights flood = groundWeights(g, {20.0, 10.0, 2}, g.stateIndex("flood"));
    CHECK(weightOf(flood, 1) == doctest::Approx(0.5));
    const GroundWeights noState = groundWeights(g, {20.0, 10.0, 2}, -1);
    CHECK(weightOf(noState, 1) == 0.f);
    const GroundWeights elsewhere = groundWeights(g, {7.0, 5.0, 2}, 0); // the docks band, but on the hill
    CHECK(weightOf(elsewhere, 2) == 0.f);
}

TEST_CASE("ground: the road alpha takes its share, and the rest keep theirs") {
    const GroundRules g = load();
    GroundWeights w = groundWeights(g, {15.0, 60.0, 0}, 0); // grass 0.5, rock 0.5
    groundApplyRoad(g, 0.5f, w);
    CHECK(weightOf(w, 3) == doctest::Approx(0.5));
    CHECK(weightOf(w, 0) == doctest::Approx(0.25));
    CHECK(weightOf(w, 1) == doctest::Approx(0.25));
    CHECK(sum(w) == doctest::Approx(1.0));
    GroundRules none = g;
    none.road = -1;
    GroundWeights v = groundWeights(none, {15.0, 60.0, 0}, 0);
    groundApplyRoad(none, 1.f, v);
    CHECK(weightOf(v, 3) == 0.f);
}

TEST_CASE("ground: the strict reader refuses with its path") {
    const std::string head = R"({"world": "t", "states": ["s"], "layers": ["a", "b"], "fallback": 0, )";
    const std::string ok = R"("rules": [ { "district": "*", "heightM": [0, 1], "slopeDeg": [0, 90], "layer": 0 } ]})";
    GroundRules g;
    std::string error;
    CHECK(parseGroundRules(head + ok, nullptr, g, &error));
    CHECK(refusal(head + R"("colour": 1, )" + ok).find("colour: unknown key") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [0, 1], "slopeDeg": [0, 90], "layer": 2 } ]})")
              .find("rules[0].layer") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [5, 1], "slopeDeg": [0, 90], "layer": 0 } ]})")
              .find("lo is above hi") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [0, 1], "slopeDeg": [0, 95], "layer": 0 } ]})")
              .find("rules[0].slopeDeg[1]") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "port", "heightM": [0, 1], "slopeDeg": [0, 90], "layer": 0 } ]})")
              .find("not in districts") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [0, 1], "slopeDeg": [0, 90], "layer": 0, "states": ["x"] } ]})")
              .find("not in states") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [0, 1], "layer": 0 } ]})").find("no slopeDeg") != std::string::npos);
    CHECK(refusal(head + R"("rules": [ { "district": "*", "heightM": [0, 1], "slopeDeg": [0, 90], "layer": 0, "blend": 1 } ]})")
              .find("rules[0].blend: unknown key") != std::string::npos);
    CHECK(refusal(head + R"("road": 2, )" + ok).find("road") != std::string::npos);
    CHECK(refusal(head + R"("rules": []})").find("rules") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s", "s"], "layers": ["a"], "fallback": 0, )" + ok).find("named twice") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": [], "layers": ["a"], "fallback": 0, )" + ok).find("states") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s"], "layers": ["a","b","c","d","e","f","g","h","i"], "fallback": 0, )" + ok).find("layers") != std::string::npos);
    CHECK(refusal(R"({"states": ["s"], "layers": ["a"], "fallback": 0, )" + ok).find("world: missing") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s"], "layers": ["a"], "fallback": 0, "districts": ["*"], )" + ok).find("districts") != std::string::npos);
    // The fallback is required and must name a layer (OR:49093 A.2).
    CHECK(refusal(R"({"world": "t", "states": ["s"], "layers": ["a", "b"], )" + ok).find("fallback: missing") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s"], "layers": ["a", "b"], "fallback": 2, )" + ok).find("fallback") != std::string::npos);
    CHECK(refusal(R"({"world": "t", "states": ["s"], "layers": ["a", "b"], "fallback": -1, )" + ok).find("fallback") != std::string::npos);
    CHECK(refusal("{ not json").find("bad JSON") != std::string::npos);
    // A surface table, when given, must hold every layer.
    SurfaceTable table;
    REQUIRE(importSurfaceTable(R"({"version": 1, "surfaces": [ {"id": "a", "tileCm": 200, "license": "project"} ], "kinds": {}})", table, &error));
    CHECK_FALSE(parseGroundRules(head + ok, &table, g, &error));
    CHECK(error.find("layers[1]") != std::string::npos);
}

TEST_CASE("ground: a binary PGM reads, and anything else is refused") {
    std::string pgm = "P5\n# a comment\n3 2\n255\n";
    pgm += std::string("\x00\x01\x02\x03\x04\x05", 6);
    int w = 0, h = 0;
    std::vector<std::uint8_t> px;
    std::string error;
    REQUIRE(parsePgm(pgm, w, h, px, &error));
    CHECK(w == 3);
    CHECK(h == 2);
    REQUIRE(px.size() == 6);
    CHECK(px[5] == 5);
    CHECK_FALSE(parsePgm("P2\n3 2\n255\n0 1 2 3 4 5", w, h, px, &error));
    CHECK_FALSE(parsePgm("P5\n3 2\n65535\n" + std::string(12, '\0'), w, h, px, &error));
    CHECK_FALSE(parsePgm("P5\n3 2\n255\n" + std::string(5, '\0'), w, h, px, &error));
    CHECK(px.empty());
}

TEST_CASE("ground: weights and the masks allocate nothing") {
    const GroundRules g = load();
    std::vector<float> heights(64, 12.f);
    std::vector<std::uint8_t> a(256), b(256);
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    float s = 0.f;
    for (int i = 0; i < 100; ++i) {
        GroundWeights w = groundWeights(g, {10.0 + i * 0.3, i * 0.9, static_cast<std::uint8_t>(i % 3)}, i % 2);
        groundApplyRoad(g, 0.3f, w);
        s += w.weight[0];
    }
    groundMasks(g, heights.data(), 8, 8, 1.0, nullptr, nullptr, 0, a.data(), b.data());
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(s > 0.f);
    if (ftcore_test::allocHookInstalled()) CHECK(after.count == before.count);
}
