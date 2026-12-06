#include <doctest/doctest.h>

#include "ftcore/GreyNight.h"
#include "ftcore/LookTable.h"
#include "ftcore/StillCam.h"

#include <cmath>
#include <ostream>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

bool contains(const std::string& text, const char* word) { return text.find(word) != std::string::npos; }

// A one-world table around a grey_night block.
std::string table(const std::string& block) {
    return R"({"version": 1, "worlds": {"town": {"sunLux": 1, "grey_night": )" + block + "}}}";
}

bool load(const std::string& block, LookTable& t, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr) {
    return importLookTable(table(block), t, error, warnings);
}

GreyNight::Windows windows() {
    GreyNight::Windows w;
    w.on = true;
    w.cellW = 1.5f;
    w.cellH = 3.2f;
    w.pitchW = 4.f;
    w.pitchH = 3.5f;
    w.litShare = 1.f;
    return w;
}

} // namespace

TEST_CASE("grey_night: class names round-trip, and only drawn classes are taken") {
    for (int i = 0; i < kGreyClassCount; ++i) {
        const GreyClass c = static_cast<GreyClass>(i);
        GreyClass back = GreyClass::Skip;
        REQUIRE(greyClassFromName(greyClassName(c), back));
        CHECK(back == c);
    }
    GreyClass c = GreyClass::Building;
    CHECK_FALSE(greyClassFromName("deck", c));
    CHECK_FALSE(greyClassFromName("Building", c));
    CHECK_FALSE(greyClassFromName("", c));
    CHECK(greyClassName(GreyClass::Skip) == "skip");
    const unsigned all = (1u << kGreyClassCount) - 1u;
    CHECK_FALSE(greyNightTakes(all, GreyClass::Skip));
    CHECK(greyNightTakes(1u << static_cast<unsigned>(GreyClass::Route), GreyClass::Route));
    CHECK_FALSE(greyNightTakes(1u << static_cast<unsigned>(GreyClass::Route), GreyClass::Enterable));
}

TEST_CASE("grey_night: a full block parses with its values, and no block means none") {
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(load(R"({
        "about": "a note",
        "windows": {"classes": ["building", "landmark"], "cellW": 1.2, "cellH": 2.5, "pitchW": 3, "pitchH": 3, "litShare": 0.5,
                    "r": 0.8, "g": 0.85, "b": 0.9, "nits": 40},
        "lamps": {"classes": ["route"], "pitchM": 12, "dotM": 0.4, "heightM": 4, "insetM": 1, "twoRowsFromM": 8,
                  "r": 1, "g": 0.9, "b": 0.8, "nits": 150},
        "edges": {"classes": ["enterable", "ground"], "widthM": 0.2, "thickM": 0.05, "r": 0.7, "g": 0.8, "b": 1, "nits": 12},
        "sky": {"night": {"fogR": 0.5, "fogG": 0.6, "fogB": 0.7, "fogDensity": 0.02}, "overcast": {"r": 0.6, "g": 0.6, "b": 0.7}},
        "water": {"r": 0.2, "g": 0.21, "b": 0.22, "roughness": 0.1}})",
                         t, &error, &warnings),
                    error);
    CHECK(warnings.empty());
    const GreyNight* g = t.findGreyNight("TOWN");
    REQUIRE(g != nullptr);
    CHECK(g->on);
    CHECK(g->windows.on);
    CHECK(g->windows.classes == ((1u << static_cast<unsigned>(GreyClass::Building)) | (1u << static_cast<unsigned>(GreyClass::Landmark))));
    CHECK(g->windows.cellW == doctest::Approx(1.2f));
    CHECK(g->windows.litShare == doctest::Approx(0.5f));
    CHECK(g->windows.nits == doctest::Approx(40.f));
    CHECK(g->lamps.pitchM == doctest::Approx(12.f));
    CHECK(g->lamps.twoRowsFromM == doctest::Approx(8.f));
    CHECK(g->lamps.rgb.b == doctest::Approx(0.8f));
    CHECK(greyNightTakes(g->edges.classes, GreyClass::Ground));
    CHECK(greyNightTakes(g->edges.classes, GreyClass::Enterable));
    CHECK_FALSE(greyNightTakes(g->edges.classes, GreyClass::Building));
    CHECK(g->edges.thickM == doctest::Approx(0.05f));
    CHECK(g->skyNight.on);
    CHECK(g->skyNight.fogDensity == doctest::Approx(0.02f));
    CHECK(g->skyOvercast.on);
    CHECK(g->skyOvercast.flat.b == doctest::Approx(0.7f));
    CHECK(g->water.roughness == doctest::Approx(0.1f));

    LookTable none;
    REQUIRE(importLookTable(R"({"version": 1, "worlds": {"town": {"sunLux": 1}}})", none));
    CHECK(none.findGreyNight("town") == nullptr);
    CHECK(none.findGreyNight("elsewhere") == nullptr);
}

TEST_CASE("grey_night: a sub-block left out is off; classes left out take the defaults") {
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(load(R"({"windows": {}, "lamps": {}, "edges": {}})", t, &error), error);
    const GreyNight* g = t.findGreyNight("town");
    REQUIRE(g != nullptr);
    CHECK(greyNightTakes(g->windows.classes, GreyClass::Building));
    CHECK(greyNightTakes(g->windows.classes, GreyClass::Landmark));
    CHECK_FALSE(greyNightTakes(g->windows.classes, GreyClass::Enterable));
    CHECK(g->lamps.classes == (1u << static_cast<unsigned>(GreyClass::Route)));
    CHECK(g->edges.classes == (1u << static_cast<unsigned>(GreyClass::Enterable)));
    CHECK_FALSE(g->skyNight.on);
    CHECK_FALSE(g->skyOvercast.on);
    CHECK_FALSE(g->water.on);
    CHECK(g->windows.pitchW == doctest::Approx(4.f));
    CHECK(g->skyNight.fogDensity < 0.f); // keeps the look's when on without one

    REQUIRE_MESSAGE(load(R"({"water": {"r": 0.1}})", t, &error), error);
    g = t.findGreyNight("town");
    REQUIRE(g != nullptr);
    CHECK(g->water.on);
    CHECK_FALSE(g->windows.on);
    CHECK(g->water.rgb.r == doctest::Approx(0.1f));
    CHECK(g->water.sea == 0.f); // the water class only, unless it says so

    REQUIRE_MESSAGE(load(R"({"water": {"r": 0.01, "g": 0.01, "b": 0.012, "sea": 1}})", t, &error), error);
    g = t.findGreyNight("town");
    REQUIRE(g != nullptr);
    CHECK(g->water.sea == 1.f);
    CHECK(g->water.rgb.b == doctest::Approx(0.012f));
    CHECK(g->water.roughness == doctest::Approx(0.05f));
}

TEST_CASE("grey_night: unknown keys warn and load") {
    LookTable t;
    std::string error;
    std::vector<std::string> warnings;
    REQUIRE_MESSAGE(load(R"({"windows": {"cellSize": 2}, "glare": 1, "sky": {"dawn": {}}})", t, &error, &warnings), error);
    REQUIRE(warnings.size() == 3);
    CHECK(contains(warnings[0], "worlds.town.grey_night.windows: unknown key: cellSize"));
    CHECK(contains(warnings[1], "worlds.town.grey_night: unknown key: glare"));
    CHECK(contains(warnings[2], "worlds.town.grey_night.sky: unknown key: dawn"));
}

TEST_CASE("grey_night: a bad block refuses the whole table, naming each fault") {
    const struct {
        const char* block;
        const char* says;
    } bad[] = {
        {R"([])", "worlds.town.grey_night: expected an object"},
        {R"({})", "expected at least one of"},
        {R"({"about": "only a note"})", "expected at least one of"},
        {R"({"windows": {"nits": "bright"}})", "worlds.town.grey_night.windows.nits: \"bright\" is not a number"},
        {R"({"windows": {"litShare": 1.5}})", "windows.litShare: 1.5 is out of range (expected 0..1)"},
        {R"({"windows": {"cellW": 5, "pitchW": 4}})", "expected a cell no larger than its pitch"},
        {R"({"windows": {"cellH": 4, "pitchH": 3.5}})", "expected a cell no larger than its pitch"},
        {R"({"lamps": {"classes": ["deck"]}})", "lamps.classes[0]: expected one of ground"},
        {R"({"lamps": {"classes": []}})", "lamps.classes: expected a non-empty array"},
        {R"({"lamps": {"classes": "route"}})", "lamps.classes: expected a non-empty array"},
        {R"({"edges": {"classes": ["route", "route"]}})", "edges.classes[1]: route is named twice"},
        {R"({"edges": {"widthM": 0}})", "edges.widthM: 0 is out of range"},
        {R"({"lamps": {"pitchM": 0.5}})", "lamps.pitchM: 0.5 is out of range"},
        {R"({"sky": 3})", "grey_night.sky: expected an object"},
        {R"({"sky": {"night": {"fogDensity": 2}}})", "sky.night.fogDensity: 2 is out of range"},
        {R"({"sky": {"overcast": []}})", "sky.overcast: expected an object"},
        {R"({"water": {"roughness": -0.1}})", "water.roughness: -0.1 is out of range"},
        {R"({"water": {"r": 2}})", "water.r: 2 is out of range"},
        {R"({"water": {"sea": 0.5}})", "water.sea: expected 0 or 1"},
        {R"({"water": {"sea": 2}})", "water.sea: 2 is out of range"},
        {R"({"lamps": {"alongX": 0.5}})", "lamps.alongX: expected 0 or 1"},
        {R"({"lamps": {"alongX": 2}})", "lamps.alongX: 2 is out of range"},
        {R"({"lamps": {"minGapM": -1}})", "lamps.minGapM: -1 is out of range"},
        {R"({"windows": 1})", "grey_night.windows: expected an object"},
    };
    for (const auto& b : bad) {
        CAPTURE(b.block);
        LookTable t;
        std::string error;
        CHECK_FALSE(load(b.block, t, &error));
        CHECK_MESSAGE(contains(error, b.says), error);
        CHECK(t.worlds.empty());
    }
}

TEST_CASE("grey_night: the window grid is centred on each face, a cell per pitch, standing just proud of it") {
    GreyNight::Windows w = windows();
    // 10 m by 6 m, 7 m tall: 2 rows; 2 columns along x (10 m: 2 of 4 m), 1 along y (6 m: 1 of 4 m).
    CHECK(greyNightWindowCells(w, 5.f, 3.f, 3.5f) == 2 * 2 * (1 + 2));
    std::vector<GreyNightPiece> out;
    CHECK(greyNightWindows(w, 5.f, 3.f, 3.5f, 7u, out) == 12);
    REQUIRE(out.size() == 12u);
    int onPlusX = 0, onMinusY = 0;
    for (const GreyNightPiece& p : out) {
        // Every cell lies on one face, inside the face's span, within the height.
        const bool xFace = std::fabs(std::fabs(p.x) - (5.f + 0.01f + 0.5f * w.depthM)) < 1e-4f;
        const bool yFace = std::fabs(std::fabs(p.y) - (3.f + 0.01f + 0.5f * w.depthM)) < 1e-4f;
        CHECK(xFace != yFace);
        if (xFace) {
            CHECK(p.sx == doctest::Approx(w.depthM));
            CHECK(p.sy == doctest::Approx(1.5f));
            CHECK(std::fabs(p.y) + 0.5f * p.sy <= 3.f);
            onPlusX += p.x > 0.f ? 1 : 0;
        } else {
            CHECK(p.sy == doctest::Approx(w.depthM));
            CHECK(p.sx == doctest::Approx(1.5f));
            CHECK(std::fabs(p.x) + 0.5f * p.sx <= 5.f);
            onMinusY += p.y < 0.f ? 1 : 0;
        }
        CHECK(p.sz == doctest::Approx(3.2f));
        CHECK(std::fabs(p.z) + 0.5f * p.sz <= 3.5f);
    }
    CHECK(onPlusX == 2);  // 1 column x 2 rows
    CHECK(onMinusY == 4); // 2 columns x 2 rows
    // The rows sit at -1.75 and +1.75 (centred in 7 m); the +x face's one column at y 0.
    bool low = false, high = false;
    for (const GreyNightPiece& p : out) {
        low = low || std::fabs(p.z + 1.75f) < 1e-4f;
        high = high || std::fabs(p.z - 1.75f) < 1e-4f;
        if (p.x > 5.f) CHECK(std::fabs(p.y) < 1e-4f);
    }
    CHECK(low);
    CHECK(high);
}

TEST_CASE("grey_night: a box too low or too narrow for a cell has none on that side") {
    const GreyNight::Windows w = windows();
    std::vector<GreyNightPiece> out;
    CHECK(greyNightWindowCells(w, 20.f, 20.f, 1.7f) == 0); // 3.4 m tall: no storey of 3.5 m
    CHECK(greyNightWindows(w, 20.f, 20.f, 1.7f, 1u, out) == 0);
    CHECK(out.empty());
    // 3 m wide along y: no cell on the x faces; 8 m along x: 2 on each y face.
    CHECK(greyNightWindowCells(w, 4.f, 1.5f, 1.75f) == 2 * 2);
}

TEST_CASE("grey_night: the lit share is a stable hash, near the share asked for, and moves with the seed") {
    GreyNight::Windows w = windows();
    w.litShare = 0.35f;
    std::vector<GreyNightPiece> a, b, c;
    const std::uint32_t seed = greyNightSeed(1234.5, -77.25, 3.0);
    CHECK(seed == greyNightSeed(1234.54, -77.2499, 3.04)); // the same to 0.1 m
    CHECK(seed != greyNightSeed(1234.5, -77.25, 6.0));
    const int cells = greyNightWindowCells(w, 30.f, 30.f, 50.f);
    const int lit = greyNightWindows(w, 30.f, 30.f, 50.f, seed, a);
    CHECK(greyNightWindows(w, 30.f, 30.f, 50.f, seed, b) == lit);
    REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        CHECK(a[i].x == b[i].x);
        CHECK(a[i].y == b[i].y);
        CHECK(a[i].z == b[i].z);
    }
    REQUIRE(cells == 28 * 2 * (15 + 15));
    const float share = static_cast<float>(lit) / static_cast<float>(cells);
    CHECK(share > 0.30f);
    CHECK(share < 0.40f);
    greyNightWindows(w, 30.f, 30.f, 50.f, seed + 1u, c);
    bool differs = c.size() != a.size();
    for (std::size_t i = 0; !differs && i < a.size(); ++i) differs = a[i].z != c[i].z || a[i].x != c[i].x || a[i].y != c[i].y;
    CHECK(differs);
    // None lit and all lit.
    w.litShare = 0.f;
    std::vector<GreyNightPiece> none;
    CHECK(greyNightWindows(w, 30.f, 30.f, 50.f, seed, none) == 0);
    w.litShare = 1.f;
    std::vector<GreyNightPiece> all;
    CHECK(greyNightWindows(w, 30.f, 30.f, 50.f, seed, all) == cells);
}

TEST_CASE("grey_night: lamps run along the long side at the pitch, centred, two rows on a wide box") {
    GreyNight::Lamps l;
    l.on = true;
    l.pitchM = 20.f;
    l.dotM = 0.6f;
    l.heightM = 5.f;
    l.insetM = 0.5f;
    l.twoRowsFromM = 6.f;
    std::vector<GreyNightPiece> out;
    // 100 m by 10 m along x: 5 a row, at -40..40; two rows at y = +-4.5; 5 m over a top at z = 0.5.
    CHECK(greyNightLamps(l, 50.f, 5.f, 0.5f, out) == 10);
    REQUIRE(out.size() == 10u);
    for (const GreyNightPiece& p : out) {
        CHECK(std::fabs(p.y) == doctest::Approx(4.5f));
        CHECK(p.z == doctest::Approx(5.5f));
        CHECK(p.sx == doctest::Approx(0.6f));
        CHECK(p.sy == doctest::Approx(0.6f));
        CHECK(p.sz == doctest::Approx(0.6f));
        CHECK(std::fabs(p.x) <= 40.f + 1e-4f);
    }
    CHECK(out.front().x == doctest::Approx(-40.f));
    CHECK(out[4].x == doctest::Approx(40.f));
    // Long side along y, narrow: one row down the middle.
    out.clear();
    CHECK(greyNightLamps(l, 2.f, 30.f, 0.f, out) == 3);
    for (const GreyNightPiece& p : out) CHECK(p.x == doctest::Approx(0.f));
    CHECK(out[0].y == doctest::Approx(-20.f));
    CHECK(out[2].y == doctest::Approx(20.f));
    // Shorter than a pitch: one lamp at the middle.
    out.clear();
    CHECK(greyNightLamps(l, 4.f, 2.f, 0.f, out) == 1);
    CHECK(out[0].x == doctest::Approx(0.f));
    CHECK(out[0].y == doctest::Approx(0.f));
    // A flat nothing has none.
    out.clear();
    CHECK(greyNightLamps(l, 0.f, 2.f, 0.f, out) == 0);
}

TEST_CASE("grey_night: lamps with alongX run along the box's own x, even on a box wider than long") {
    LookTable t;
    std::string error;
    REQUIRE_MESSAGE(load(R"({"lamps": {"alongX": 1, "minGapM": 2}})", t, &error), error);
    REQUIRE(t.findGreyNight("town") != nullptr);
    const GreyNight::Lamps& parsed = t.findGreyNight("town")->lamps;
    CHECK(parsed.alongX == 1.f);
    CHECK(parsed.minGapM == 2.f);
    CHECK(GreyNight::Lamps{}.alongX == 0.f);
    CHECK(GreyNight::Lamps{}.minGapM == 0.f);
    GreyNight::Lamps l;
    l.on = true;
    l.pitchM = 20.f;
    l.insetM = 0.5f;
    l.twoRowsFromM = 6.f;
    std::vector<GreyNightPiece> out;
    // 25 m along x by 28 m across: by the long side the rows would run along y, at the box's two x ends.
    CHECK(greyNightLamps(l, 12.5f, 14.f, 0.f, out) == 2);
    for (const GreyNightPiece& p : out) CHECK(std::fabs(p.x) == doctest::Approx(12.f));
    // With alongX the rows run along x, one at each side (y = +-13.5), one dot each at the middle.
    out.clear();
    l.alongX = 1.f;
    CHECK(greyNightLamps(l, 12.5f, 14.f, 0.f, out) == 2);
    for (const GreyNightPiece& p : out) {
        CHECK(p.x == doctest::Approx(0.f));
        CHECK(std::fabs(p.y) == doctest::Approx(13.5f));
    }
    // A box longer along x lays as before.
    out.clear();
    CHECK(greyNightLamps(l, 50.f, 5.f, 0.f, out) == 10);
    for (const GreyNightPiece& p : out) CHECK(std::fabs(p.y) == doctest::Approx(4.5f));
}

TEST_CASE("grey_night: a lamp dot within minGapM of one already laid is dropped") {
    // Three dots: the second 0.4 m from the first, the third 5 m away.
    const std::vector<float> xyz{0.f, 0.f, 5.f, 0.4f, 0.f, 5.f, 5.f, 0.f, 5.f};
    std::vector<unsigned char> keep;
    CHECK(greyNightDropNear(xyz, 2.f, keep) == 1);
    REQUIRE(keep.size() == 3u);
    CHECK(keep[0] == 1);
    CHECK(keep[1] == 0);
    CHECK(keep[2] == 1);
    // A dropped dot holds nothing back: the third (1.9 m from the first) goes for the first, and the fourth (2.1 m
    // from the first) stays, though it stands within 2 m of both dropped ones.
    const std::vector<float> chain{0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.9f, 0.f, 0.f, 2.1f, 0.f, 0.f};
    CHECK(greyNightDropNear(chain, 2.f, keep) == 2);
    CHECK(keep[0] == 1);
    CHECK(keep[1] == 0);
    CHECK(keep[2] == 0);
    CHECK(keep[3] == 1);
    // A gap of 0 drops none; no dots, none.
    CHECK(greyNightDropNear(xyz, 0.f, keep) == 0);
    CHECK(keep.size() == 3u);
    CHECK((keep[0] == 1 && keep[1] == 1 && keep[2] == 1));
    CHECK(greyNightDropNear(std::vector<float>{}, 2.f, keep) == 0);
    CHECK(keep.empty());
}

TEST_CASE("grey_night: edges ring the top without overlapping, and a box narrower than two strips has none") {
    GreyNight::Edges e;
    e.on = true;
    e.widthM = 0.15f;
    e.thickM = 0.03f;
    std::vector<GreyNightPiece> out;
    CHECK(greyNightEdges(e, 10.f, 2.f, 0.25f, out) == 4);
    REQUIRE(out.size() == 4u);
    float area = 0.f;
    for (const GreyNightPiece& p : out) {
        CHECK(p.z == doctest::Approx(0.25f + 0.015f));
        CHECK(p.sz == doctest::Approx(0.03f));
        CHECK(std::fabs(p.x) + 0.5f * p.sx <= 10.f + 1e-4f);
        CHECK(std::fabs(p.y) + 0.5f * p.sy <= 2.f + 1e-4f);
        area += p.sx * p.sy;
    }
    // The ring's area is the top's less its inner rectangle.
    CHECK(area == doctest::Approx(20.f * 4.f - (20.f - 0.3f) * (4.f - 0.3f)).epsilon(1e-4));
    out.clear();
    CHECK(greyNightEdges(e, 10.f, 0.1f, 0.25f, out) == 0);
    CHECK(out.empty());
    // Exactly two strips wide: the long ones only.
    CHECK(greyNightEdges(e, 10.f, 0.15f, 0.25f, out) == 2);
}

TEST_CASE("grey_night: a rain look's dry form leaves the overcast entry as it is") {
    CHECK(dryLookFor("lattice_overcast") == "lattice_overcast");
    CHECK(dryLookFor("lattice") == "lattice");
    CHECK(dryLookFor("solhaven_rain") == "solhaven");
}
