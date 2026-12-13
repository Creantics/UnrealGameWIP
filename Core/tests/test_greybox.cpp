// Greybox: a slice's layout rows as plain boxes by role (written before the code; invented rows and ids only).
#include "ftcore/Greybox.h"

#include "AllocCounter.h"

#include <ostream>  // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

MassingBox row(const char* id, const char* kind, double cx = 0.0, double cy = 0.0, double rot = 0.0) {
    MassingBox b;
    b.id = id;
    b.kind = kind;
    b.cx = cx;
    b.cy = cy;
    b.sx = 4.0;
    b.sy = 6.0;
    b.rot = rot;
    b.z0 = 1.0;
    b.z1 = 7.0;
    return b;
}

const std::vector<std::string> kLandmarks{"LM-A", "LM-B"};   // sorted
const std::vector<std::string> kEnterables{"EN-A", "LM-B"};  // sorted; LM-B is both

GreyMarks marks() { return GreyMarks{&kLandmarks, &kEnterables}; }

} // namespace

TEST_CASE("greybox: a built box is a building and a reference box is skipped") {
    CHECK(greyClassOf(row("K1", "kit"), marks()) == GreyClass::Building);
    MassingBox zone = row("Z1", "kit");
    zone.source = MassingSource::Zone;
    CHECK(greyClassOf(zone, marks()) == GreyClass::Skip);
    CHECK(greyClassOf(row("H1", "interior"), marks()) == GreyClass::Skip);
    MassingBox wall = row("W1", "kit");
    wall.source = MassingSource::Wall;  // a walls-table row: built as a hidden wall, not drawn
    CHECK(greyClassOf(wall, marks()) == GreyClass::Skip);
}

TEST_CASE("greybox: a landmark id beats its kind, and an enterable id beats a building") {
    CHECK(greyClassOf(row("LM-A", "kit"), marks()) == GreyClass::Landmark);
    CHECK(greyClassOf(row("LM-A", "patch"), marks()) == GreyClass::Landmark);
    CHECK(greyClassOf(row("LM-B", "kit"), marks()) == GreyClass::Landmark);  // on both lists: the landmark wins
    CHECK(greyClassOf(row("EN-A", "kit"), marks()) == GreyClass::Enterable);
    CHECK(greyClassOf(row("EN-B", "kit"), marks()) == GreyClass::Building);  // not on the list
    CHECK(greyClassOf(row("LM-A", "kit"), GreyMarks{}) == GreyClass::Building);  // no lists given
}

TEST_CASE("greybox: kinds laid on the ground are ground, kinds the player climbs are enterable, others are buildings") {
    for (const char* k : {"patch", "gutter", "kerb"}) CHECK(greyClassOf(row("X", k), marks()) == GreyClass::Ground);
    for (const char* k : {"ramp", "landing", "stand", "deck", "grey_room_floor"}) CHECK(greyClassOf(row("X", k), marks()) == GreyClass::Enterable);
    CHECK(greyClassOf(row("X", "grey_room"), marks()) == GreyClass::Building); // a grey room's walls and slabs
    for (const char* k : {"kit", "wall", "cliff", "pier", "unknown-kind", ""}) CHECK(greyClassOf(row("X", k), marks()) == GreyClass::Building);
}

TEST_CASE("greybox: a room is a grey room's floor or a listed enterable, never a climbed piece") {
    CHECK(greyIsRoom(row("X", "grey_room_floor"), marks()));
    CHECK(greyIsRoom(row("EN-A", "kit"), marks()));
    for (const char* k : {"ramp", "landing", "stand", "deck"}) {
        CHECK_FALSE(greyIsRoom(row("X", k), marks()));
        CHECK_FALSE(greyIsRoom(row("EN-A", k), marks())); // listed, but climbed
    }
    CHECK_FALSE(greyIsRoom(row("LM-B", "kit"), marks()));  // a landmark first
    CHECK_FALSE(greyIsRoom(row("EN-B", "kit"), marks()));  // a building
    CHECK_FALSE(greyIsRoom(row("X", "grey_room"), marks())); // a room's walls and slabs are building
}

TEST_CASE("greybox: the slice keeps a centre inside or on its edge and drops one outside") {
    const std::vector<MassingBox> boxes{row("IN", "kit", 5, 5), row("EDGE", "kit", 10, 0), row("OUT", "kit", 10.01, 5)};
    const GreyBounds slice{0.0, 0.0, 10.0, 10.0};
    std::vector<GreyBox> out;
    CHECK(greyboxList(boxes, marks(), &slice, out) == 2);
    REQUIRE(out.size() == 2);
    CHECK(out[0].id == "IN");
    CHECK(out[1].id == "EDGE");
    CHECK(greyboxList(boxes, marks(), nullptr, out) == 3);  // no slice: every box
}

TEST_CASE("greybox: the list keeps table order, drops skipped rows, and a second call leaves nothing stale") {
    MassingBox zone = row("Z", "kit");
    zone.source = MassingSource::Zone;
    const std::vector<MassingBox> big{row("A", "kit"), zone, row("B", "patch"), row("C", "ramp")};
    std::vector<GreyBox> out;
    REQUIRE(greyboxList(big, marks(), nullptr, out) == 3);
    CHECK(out[0].id == "A");
    CHECK(out[0].cls == GreyClass::Building);
    CHECK(out[1].id == "B");
    CHECK(out[1].cls == GreyClass::Ground);
    CHECK(out[2].id == "C");
    CHECK(out[2].cls == GreyClass::Enterable);
    const std::vector<MassingBox> small{row("D", "kit")};
    CHECK(greyboxList(small, marks(), nullptr, out) == 1);
    CHECK(out.size() == 1);
    CHECK(out[0].id == "D");
}

TEST_CASE("greybox: a box's centre, size and engine yaw come from its row") {
    for (const double rot : {0.0, 90.0, -30.0, 270.0}) {
        const std::vector<MassingBox> boxes{row("A", "kit", 3, 4, rot)};
        std::vector<GreyBox> out;
        REQUIRE(greyboxList(boxes, marks(), nullptr, out) == 1);
        CHECK(out[0].yaw == massingEngineYaw(rot));
        CHECK(out[0].cx == 3.0);
        CHECK(out[0].cy == 4.0);
        CHECK(out[0].sx == 4.0);
        CHECK(out[0].sy == 6.0);
        CHECK(out[0].z0 == 1.0);
        CHECK(out[0].z1 == 7.0);
    }
}

TEST_CASE("greybox: a sloped row is listed flagged sloped, for the wrapper to build as its own mesh") {
    MassingBox ramp = row("R", "ramp");
    ramp.sloped = true;
    std::vector<GreyBox> out;
    REQUIRE(greyboxList(std::vector<MassingBox>{ramp, row("F", "kit")}, marks(), nullptr, out) == 2);
    CHECK(out[0].sloped);
    CHECK_FALSE(out[1].sloped);
}

TEST_CASE("greybox: only World_Grey_* and World_Sol_Still_* maps may be written, never the strip") {
    for (const char* ok : {"World_Grey_Sol_S1", "World_Grey_a", "World_Sol_Still_35322", "World_Sol_Still_x_2"})
        CHECK(greyMapNameOk(ok));
    for (const char* bad : {"World_Solhaven_Strip", "World_Grey_", "World_Sol_Still_", "", "World_Massing", "Demo_x",
                            "World_Grey_a/b", "World_Grey_a b", "../World_Grey_a", "world_grey_a", "World_Grey_a.umap",
                            "XWorld_Grey_a"})
        CHECK_FALSE(greyMapNameOk(bad));
}

TEST_CASE("greybox: one 1.8 m figure stands 0.5 m outside each entry along its facing") {
    const std::vector<GreyEntry> entries{{"E0", 10.0, 20.0, 2.0, 0.0}, {"E90", 0.0, 0.0, 0.0, 90.0}, {"E225", 0.0, 0.0, 0.0, 225.0}};
    std::vector<GreyFigure> out;
    REQUIRE(greyFigures(entries, out) == 3);
    CHECK(out[0].id == "E0");
    CHECK(std::fabs(out[0].x - 10.5) < 1e-9);
    CHECK(std::fabs(out[0].y - 20.0) < 1e-9);
    CHECK(out[0].z == 2.0);
    CHECK(out[0].height == kGreyFigureHeight);
    CHECK(kGreyFigureHeight == 1.8);
    CHECK(std::fabs(out[1].x - 0.0) < 1e-9);
    CHECK(std::fabs(out[1].y - 0.5) < 1e-9);
    const double h = 0.5 / std::sqrt(2.0);
    CHECK(std::fabs(out[2].x + h) < 1e-9);
    CHECK(std::fabs(out[2].y + h) < 1e-9);
    CHECK(greyFigures({}, out) == 0);
    CHECK(out.empty());
}

TEST_CASE("greybox: listing into a reserved vector allocates nothing") {
    const std::vector<MassingBox> boxes{row("A", "kit"), row("LM-A", "kit"), row("B", "patch")};
    std::vector<GreyBox> out;
    out.reserve(8);
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    const std::size_t n = greyboxList(boxes, marks(), nullptr, out);
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(n == 3);
    CHECK(after.count == before.count);
}

TEST_CASE("greybox: three greys by role, ground darkest and landmark lightest, and enterable one colour") {
    const GreyTint ground = greyTint(GreyClass::Ground);
    const GreyTint building = greyTint(GreyClass::Building);
    const GreyTint landmark = greyTint(GreyClass::Landmark);
    const GreyTint enter = greyTint(GreyClass::Enterable);
    for (const GreyTint& t : {ground, building, landmark}) {
        CHECK(t.r == t.g);
        CHECK(t.g == t.b);
    }
    CHECK(ground.r == doctest::Approx(0.22f));
    CHECK(building.r == doctest::Approx(0.42f));
    CHECK(landmark.r == doctest::Approx(0.62f));
    CHECK(ground.r < building.r);
    CHECK(building.r < landmark.r);
    CHECK_FALSE(enter.r == enter.g);  // a colour, not a grey
    CHECK(enter.r > enter.b);
    const GreyTint none = greyTint(GreyClass::Skip);
    CHECK(none.r + none.g + none.b == 0.f);
}

TEST_CASE("greybox: the list's per-class counts, and a build's counts agree only when every class matches") {
    const std::vector<MassingBox> boxes{row("G1", "patch"), row("B1", "kit"), row("B2", "kit"), row("LM-A", "kit"), row("R1", "ramp")};
    std::vector<GreyBox> out;
    greyboxList(boxes, marks(), nullptr, out);
    const GreyCounts c = greyCounts(out);
    CHECK(c.n[static_cast<int>(GreyClass::Ground)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Building)] == 2);
    CHECK(c.n[static_cast<int>(GreyClass::Landmark)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Enterable)] == 1);
    CHECK(greyCountsAgree(c, c));
    for (int i = 0; i < kGreyClassCount; ++i) {
        GreyCounts d = c;
        ++d.n[i];
        CHECK_FALSE(greyCountsAgree(c, d));
    }
}

TEST_CASE("greybox: route, skiff and water are classes by exact kind, after the two lists and before the other kinds") {
    CHECK(greyClassOf(row("X", "route"), marks()) == GreyClass::Route);
    CHECK(greyClassOf(row("X", "skiff"), marks()) == GreyClass::Skiff);
    CHECK(greyClassOf(row("X", "water"), marks()) == GreyClass::Water);
    for (const char* k : {"Route", "SKIFF", "Water", " water", "water ", "routes", "skiffs", "waterway", "sea"})
        CHECK(greyClassOf(row("X", k), marks()) == GreyClass::Building);  // exact kinds only
    CHECK(greyClassOf(row("LM-A", "water"), marks()) == GreyClass::Landmark);   // the landmarks list wins
    CHECK(greyClassOf(row("EN-A", "route"), marks()) == GreyClass::Enterable);  // so does the enterables list
    MassingBox proxy = row("P", "skiff");
    proxy.source = MassingSource::Proxy;  // not built: skipped whatever its kind
    CHECK(greyClassOf(proxy, marks()) == GreyClass::Skip);
    MassingBox wall = row("W", "water");
    wall.source = MassingSource::Wall;
    CHECK(greyClassOf(wall, marks()) == GreyClass::Skip);
    CHECK(kGreyClassCount == 8);
    CHECK(static_cast<int>(GreyClass::Skip) == kGreyClassCount);
}

TEST_CASE("greybox: route a muted warm tone, skiff blue, water dark blue; each its own colour, none a grey") {
    const GreyTint route = greyTint(GreyClass::Route);
    const GreyTint skiff = greyTint(GreyClass::Skiff);
    const GreyTint water = greyTint(GreyClass::Water);
    CHECK(route.r == doctest::Approx(0.55f));
    CHECK(route.g == doctest::Approx(0.50f));
    CHECK(route.b == doctest::Approx(0.35f));
    // Warm (red over blue), and lighter than a building by at least 0.07 in luma (Rec. 709), so it reads apart from the
    // building grey without being darker than it.
    const auto luma = [](const GreyTint& t) { return 0.2126f * t.r + 0.7152f * t.g + 0.0722f * t.b; };
    CHECK(route.r > route.b);
    CHECK(luma(route) - luma(greyTint(GreyClass::Building)) >= 0.07f);
    CHECK(skiff.r == doctest::Approx(0.10f));
    CHECK(skiff.g == doctest::Approx(0.55f));
    CHECK(skiff.b == doctest::Approx(0.75f));
    CHECK(water.r == doctest::Approx(0.10f));
    CHECK(water.g == doctest::Approx(0.16f));
    CHECK(water.b == doctest::Approx(0.24f));
    // No two drawn classes share a colour, so a still tells them apart; but the skyline, which wears the building grey
    // under its own name.
    const int building = static_cast<int>(GreyClass::Building), skyline = static_cast<int>(GreyClass::Skyline);
    for (int a = 0; a < kGreyClassCount; ++a)
        for (int b = a + 1; b < kGreyClassCount; ++b) {
            if (a == building && b == skyline) continue;
            const GreyTint ta = greyTint(static_cast<GreyClass>(a));
            const GreyTint tb = greyTint(static_cast<GreyClass>(b));
            CHECK_FALSE((ta.r == tb.r && ta.g == tb.g && ta.b == tb.b));
        }
}

TEST_CASE("greybox: water draws with no collision; a skiff collides but cuts no navmesh; every other drawn class both") {
    CHECK_FALSE(greyCollides(GreyClass::Water));
    CHECK_FALSE(greyCollides(GreyClass::Skip));
    CHECK(greyCollides(GreyClass::Skiff)); // a solid to a swimmer, as the water check counts it
    CHECK_FALSE(greyAffectsNav(GreyClass::Skiff));
    CHECK_FALSE(greyAffectsNav(GreyClass::Water));
    CHECK_FALSE(greyAffectsNav(GreyClass::Skip));
    for (const GreyClass c : {GreyClass::Ground, GreyClass::Building, GreyClass::Landmark, GreyClass::Enterable, GreyClass::Route}) {
        CHECK(greyCollides(c));
        CHECK(greyAffectsNav(c));
    }
    CHECK(greyCollides(GreyClass::Route) == greyCollides(GreyClass::Enterable));
}

TEST_CASE("greybox: the counts hold all seven drawn classes, and a mismatch in any of the three new ones disagrees") {
    const std::vector<MassingBox> boxes{row("G1", "patch"), row("B1", "kit"),   row("R1", "route"), row("R2", "route"),
                                        row("S1", "skiff"), row("W1", "water"), row("W2", "water"), row("W3", "water")};
    std::vector<GreyBox> out;
    REQUIRE(greyboxList(boxes, marks(), nullptr, out) == 8);
    const GreyCounts c = greyCounts(out);
    CHECK(c.n[static_cast<int>(GreyClass::Ground)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Building)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Landmark)] == 0);
    CHECK(c.n[static_cast<int>(GreyClass::Enterable)] == 0);
    CHECK(c.n[static_cast<int>(GreyClass::Route)] == 2);
    CHECK(c.n[static_cast<int>(GreyClass::Skiff)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Water)] == 3);
    int total = 0;
    for (const int n : c.n) total += n;
    CHECK(total == 8);
    for (const GreyClass k : {GreyClass::Route, GreyClass::Skiff, GreyClass::Water}) {
        GreyCounts d = c;
        --d.n[static_cast<int>(k)];
        CHECK_FALSE(greyCountsAgree(c, d));
    }
}

TEST_CASE("greybox: a silhouette row is the skyline by exact kind, after the two lists; every other kind keeps its class") {
    CHECK(greyClassOf(row("X", "silhouette"), marks()) == GreyClass::Skyline);
    for (const char* k : {"Silhouette", "silhouettes", " silhouette", "silhouette ", "skyline", "Skyline"})
        CHECK(greyClassOf(row("X", k), marks()) == GreyClass::Building);  // exact kind only
    CHECK(greyClassOf(row("LM-A", "silhouette"), marks()) == GreyClass::Landmark);   // the landmarks list wins
    CHECK(greyClassOf(row("EN-A", "silhouette"), marks()) == GreyClass::Enterable);  // so does the enterables list
    MassingBox proxy = row("P", "silhouette");
    proxy.source = MassingSource::Proxy;  // not built: skipped whatever its kind
    CHECK(greyClassOf(proxy, marks()) == GreyClass::Skip);
    MassingBox covered = row("C", "silhouette");
    covered.cover = true;  // a named row is still built: its kind decides
    CHECK(greyClassOf(covered, marks()) == GreyClass::Skyline);

    // Every other kind keeps the class it had.
    struct Kept {
        const char* kind;
        GreyClass cls;
    };
    const Kept others[] = {
        {"patch", GreyClass::Ground},        {"gutter", GreyClass::Ground},       {"kerb", GreyClass::Ground},
        {"ramp", GreyClass::Enterable},      {"landing", GreyClass::Enterable},   {"stand", GreyClass::Enterable},
        {"deck", GreyClass::Enterable},      {"grey_room_floor", GreyClass::Enterable},
        {"route", GreyClass::Route},         {"skiff", GreyClass::Skiff},         {"water", GreyClass::Water},
        {"kit", GreyClass::Building},        {"wall", GreyClass::Building},       {"cliff", GreyClass::Building},
        {"pier", GreyClass::Building},       {"grey_room", GreyClass::Building},  {"", GreyClass::Building},
        {"interior", GreyClass::Skip},       {"trigger", GreyClass::Skip},        {"underpass", GreyClass::Skip},
    };
    for (const Kept& k : others) CHECK(greyClassOf(row("X", k.kind), marks()) == k.cls);

    // Drawn in the building grey, colliding and cutting the navmesh as a building does; listed and counted as its own.
    const GreyTint sky = greyTint(GreyClass::Skyline), bld = greyTint(GreyClass::Building);
    CHECK(sky.r == bld.r);
    CHECK(sky.g == bld.g);
    CHECK(sky.b == bld.b);
    CHECK(greyCollides(GreyClass::Skyline));
    CHECK(greyAffectsNav(GreyClass::Skyline));
    CHECK(static_cast<int>(GreyClass::Skyline) == static_cast<int>(GreyClass::Water) + 1);  // after the old ones
    const std::vector<MassingBox> boxes{row("B1", "kit"), row("K1", "silhouette"), row("K2", "silhouette")};
    std::vector<GreyBox> out;
    REQUIRE(greyboxList(boxes, marks(), nullptr, out) == 3);
    CHECK(out[1].cls == GreyClass::Skyline);
    const GreyCounts c = greyCounts(out);
    CHECK(c.n[static_cast<int>(GreyClass::Building)] == 1);
    CHECK(c.n[static_cast<int>(GreyClass::Skyline)] == 2);
    GreyCounts d = c;
    --d.n[static_cast<int>(GreyClass::Skyline)];
    CHECK_FALSE(greyCountsAgree(c, d));
}

TEST_CASE("greybox: the slice test the build uses is the list's (edge inside, null keeps all)") {
    const GreyBounds s{0.0, 0.0, 10.0, 10.0};
    CHECK(greyInSlice(row("A", "kit", 10.0, 0.0), &s));
    CHECK_FALSE(greyInSlice(row("B", "kit", 10.001, 5.0), &s));
    CHECK_FALSE(greyInSlice(row("C", "kit", 5.0, -0.001), &s));
    CHECK(greyInSlice(row("D", "kit", 1e6, -1e6), nullptr));
}
