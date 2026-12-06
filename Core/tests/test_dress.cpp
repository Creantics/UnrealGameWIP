#include <doctest/doctest.h>

#include "AllocCounter.h"
#include "ftcore/Dress.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ostream>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

bool contains(const std::string& text, const char* word) { return text.find(word) != std::string::npos; }

// The rules the block tests use: the defaults, with two classes.
const char* kRules = R"({
  "version": 1, "_note": "made up for the tests",
  "storeyM": 3.0, "shopStoreyM": 3.6, "parapetM": 0.9, "plinthM": 0.6, "bandM": 0.15,
  "bays": {"defaultM": 3, "shortFaceM": 6, "shortM": 2},
  "window": {"wM": 1.2, "hM": 1.5, "sillM": 0.9, "narrowWM": 0.8, "revealM": 0.15},
  "dayStates": {"clear": 0.4, "blind": 0.35, "curtain": 0.25}, "nightLitShare": 0.35,
  "shop": {"glassM": 2.6, "shutterBoxM": 0.4, "shutterDayOpen": 0.7, "shutterNightOpenLit": 0.5},
  "deepDoor": {"wM": 1.6, "hM": 2.4, "depthM": 0.6},
  "walkway": {"minFloors": 3, "depthM": 1.2, "railM": 1.1},
  "classes": {"lane": {"bayM": 3, "walkways": true, "signsPerShop": 1, "wall": "tile"},
              "road": {"bayM": 4, "signsPerShop": 2, "wall": "concrete"}},
  "meshByKind": {"Window": "/Game/Made/Up/Window"}
})";

DressRules rules() {
    DressRules r;
    std::string error;
    REQUIRE(parseDressRules(kRules, r, &error));
    return r;
}

struct Lot {
    MassingBox box;
    DressFacts facts;
};

// A made-up block over ground at 10 m, each box sunk 1 m under it:
// - a terrace of five lots along x, 6 m wide and 11 m deep, touching on their x faces: 6, 2, 1, 3 and 2 floors;
// - a long 45 m lot with the deep doorway, standing alone;
// - a small 5 m lot (its faces take short bays);
// - a lot turned 30 degrees.
std::vector<Lot> block() {
    std::vector<Lot> lots;
    auto add = [&lots](const char* id, double cx, double cy, double sx, double sy, double rot, int floors, int shop, int door,
                       const char* cls, double height) {
        Lot l;
        l.box.id = id;
        l.box.kind = "kit";
        l.box.cx = cx;
        l.box.cy = cy;
        l.box.sx = sx;
        l.box.sy = sy;
        l.box.rot = rot;
        l.box.z0 = 9.0;
        l.box.z1 = 10.0 + height;
        dressFactSet(l.facts, "floors", std::to_string(floors), true);
        dressFactSet(l.facts, "shop", shop ? "1" : "0", true);
        dressFactSet(l.facts, "door", door ? "1" : "0", true);
        dressFactSet(l.facts, "class", cls, true);
        dressFactSet(l.facts, "ground", "10", true);
        lots.push_back(l);
    };
    add("T1", 3.0, 0.0, 6.0, 11.0, 0.0, 6, 0, 0, "lane", 18.0);
    add("T2", 9.0, 0.0, 6.0, 11.0, 0.0, 2, 1, 0, "lane", 6.0);
    add("T3", 15.0, 0.0, 6.0, 11.0, 0.0, 1, 1, 0, "road", 3.6);
    add("T4", 21.0, 0.0, 6.0, 11.0, 0.0, 3, 0, 0, "lane", 9.0);
    add("T5", 27.0, 0.0, 6.0, 11.0, 0.0, 2, 0, 0, "road", 6.0);
    add("LONG", 30.0, 40.0, 45.0, 12.0, 0.0, 4, 1, 1, "road", 12.6);
    add("SMALL", -20.0, 30.0, 5.0, 5.0, 0.0, 3, 0, 0, "lane", 9.0);
    add("TURN", -40.0, -30.0, 14.0, 9.0, 30.0, 4, 1, 0, "lane", 12.6);
    return lots;
}

std::vector<MassingBox> boxesOf(const std::vector<Lot>& lots) {
    std::vector<MassingBox> out;
    for (const Lot& l : lots) out.push_back(l.box);
    return out;
}

struct Dressed {
    std::vector<DressSpan> spans;
    std::vector<DressPiece> pieces;
    std::size_t bound = 0;
    bool fits = false;
};

Dressed dress(const Lot& l, const std::vector<MassingBox>& all, const DressRules& r, std::uint32_t seed) {
    Dressed d;
    dressFrontage(l.box, l.facts.groundZ, all, r, d.spans);
    d.bound = dressPieceBound(l.box, l.facts, d.spans, r);
    d.pieces.reserve(d.bound);
    DressCarry carry;
    d.fits = dressBox(l.box, l.facts, d.spans, r, seed, carry, d.pieces);
    return d;
}

bool isOpening(DressKind k) {
    return k == DressKind::Window || k == DressKind::ShopFront || k == DressKind::Door || k == DressKind::HighWindow ||
           k == DressKind::DeepDoor;
}

} // namespace

TEST_CASE("dress: a note's key=value tokens fill the facts the columns left unset") {
    DressFacts f;
    CHECK(f.floors < 0);
    CHECK(f.clsName().empty());
    CHECK(std::isnan(f.groundZ));
    // A column set first wins over the note.
    CHECK(dressFactSet(f, "floors", "4", true));
    CHECK(parseDressNote("Q7 class=lane floors=3 shop=1 yard=0 district=west ground=12.5", f) == 3);
    CHECK(f.floors == 4);
    CHECK(f.clsName() == "lane");
    CHECK(f.shop == 1);
    CHECK(f.door < 0);
    CHECK(f.groundZ == doctest::Approx(12.5));
    // Values it can't read leave the fact as it was.
    DressFacts g;
    CHECK_FALSE(dressFactSet(g, "floors", "0", false));
    CHECK_FALSE(dressFactSet(g, "floors", "3x", false));
    CHECK_FALSE(dressFactSet(g, "shop", "2", false));
    CHECK_FALSE(dressFactSet(g, "class", "a b", false));
    CHECK_FALSE(dressFactSet(g, "ground", "high", false));
    CHECK_FALSE(dressFactSet(g, "colour", "red", false));
    CHECK(parseDressNote("  floors=x   =3 shop= door=1\t", g) == 1);
    CHECK(g.floors < 0);
    CHECK(g.shop < 0);
    CHECK(g.door == 1);
    // A set fact is kept unless overwritten.
    CHECK(dressFactSet(g, "door", "0", false));
    CHECK(g.door == 1);
    CHECK(dressFactSet(g, "door", "0", true));
    CHECK(g.door == 0);
}

TEST_CASE("dress: the rules read, and every value out of range is refused (test 9)") {
    DressRules r;
    std::string error;
    CHECK(parseDressRules("{}", r, &error));
    CHECK(r.storeyM == doctest::Approx(3.0));
    const DressRules full = rules();
    REQUIRE(full.classes.size() == 2);
    CHECK(full.classRule("road")->bayM == doctest::Approx(4.0));
    CHECK(full.classRule("road")->signsPerShop == 2);
    CHECK(full.classRule("lane")->walkways);
    CHECK(full.classRule("yard") == nullptr);
    CHECK(full.meshByKind[static_cast<std::size_t>(DressKind::Window)] == "/Game/Made/Up/Window");

    struct Bad {
        const char* json;
        const char* says;
    };
    const Bad bad[] = {
        {R"({"version": 2})", "version"},
        {R"({"storeyM": 2.5})", "storeyM"},
        {R"({"storeyM": 4.5})", "storeyM"},
        {R"({"storyM": 3})", "unknown key storyM"},
        {R"({"bays": {"shortM": 1}})", "bays.shortM"},
        {R"({"window": {"revealM": 0}})", "window.revealM"},
        {R"({"window": {"revealM": 1.5}})", "window.revealM"},
        {R"({"window": {"sillM": 1.5}})", "fit a storey"},
        {R"({"window": {"wM": 2.5}})", "2.5 m bay"},
        {R"({"dayStates": {"clear": 0.5, "blind": 0.35, "curtain": 0.25}})", "sum to 1"},
        {R"({"dayStates": {"clear": -0.1}})", "dayStates.clear"},
        {R"({"nightLitShare": 1.2})", "nightLitShare"},
        {R"({"shop": {"shutterDayOpen": 2}})", "shop.shutterDayOpen"},
        {R"({"shop": {"glassM": 3.5}})", "shop storey"},
        {R"({"sign": {"hM": [4, 2]}})", "min <= max"},
        {R"({"sign": {"fromStorey": 0}})", "sign.fromStorey"},
        {R"({"unit": {"sizeM": [0.8, 0.3]}})", "unit.sizeM"},
        {R"({"walkway": {"minFloors": 2.5}})", "walkway.minFloors"},
        {R"({"classes": {"lane": {"bayM": 9}}})", "classes.lane.bayM"},
        {R"({"classes": {"lane": {"porch": 1}}})", "unknown key classes.lane.porch"},
        {R"({"classes": {"a b": {}}})", "class name"},
        {R"({"meshByKind": {"Gargoyle": "x"}})", "Gargoyle"},
        {R"({"deepDoor": {"depthM": 0.1}})", "deepDoor.depthM"},
        {R"([1])", "object"},
        {R"({"storeyM": )", "bad JSON"},
    };
    for (const Bad& b : bad) {
        CAPTURE(b.json);
        DressRules keep = full;
        error.clear();
        CHECK_FALSE(parseDressRules(b.json, keep, &error));
        CHECK(contains(error, b.says));
        CHECK(keep.storeyM == doctest::Approx(full.storeyM));
        CHECK(keep.classes.size() == full.classes.size()); // left as it was
    }
}

TEST_CASE("dress: the frontage is the open face, plus a party wall's band over a lower neighbour") {
    const DressRules r = rules();
    const std::vector<Lot> lots = block();
    const std::vector<MassingBox> all = boxesOf(lots);
    auto spansOf = [&](std::size_t i) {
        std::vector<DressSpan> s;
        dressFrontage(lots[i].box, lots[i].facts.groundZ, all, r, s);
        return s;
    };
    auto onSide = [](const std::vector<DressSpan>& s, DressSide side) {
        std::vector<DressSpan> out;
        for (const DressSpan& x : s)
            if (x.side == side) out.push_back(x);
        return out;
    };
    // T2 (16 m) between T1 (28 m) and T3 (13.6 m): its -x face is under a taller neighbour (none), its +x face shows
    // 2.4 m over T3's roof (a window's 1.5 m + 0.3 m clears it: a party band); its y faces are open from the ground.
    {
        const std::vector<DressSpan> s = spansOf(1);
        CHECK(onSide(s, DressSide::NegX).empty());
        REQUIRE(onSide(s, DressSide::PosX).size() == 1);
        CHECK(onSide(s, DressSide::PosX)[0].party);
        CHECK(onSide(s, DressSide::PosX)[0].zFrom == doctest::Approx(13.6));
        REQUIRE(onSide(s, DressSide::NegY).size() == 1);
        const DressSpan y = onSide(s, DressSide::NegY)[0];
        CHECK_FALSE(y.party);
        CHECK(y.u0 == doctest::Approx(0.0));
        CHECK(y.u1 == doctest::Approx(6.0));
        CHECK(y.zFrom == doctest::Approx(10.0)); // the ground, not the sunk z0
        CHECK(y.zTo == doctest::Approx(16.0));
    }
    // T1's +x face stands 12 m over T2's roof: a party band from 16 m up.
    {
        const std::vector<DressSpan> s = spansOf(0);
        REQUIRE(onSide(s, DressSide::PosX).size() == 1);
        const DressSpan p = onSide(s, DressSide::PosX)[0];
        CHECK(p.party);
        CHECK(p.zFrom == doctest::Approx(16.0));
        CHECK(p.zTo == doctest::Approx(28.0));
        CHECK(p.u1 - p.u0 == doctest::Approx(11.0));
        REQUIRE(onSide(s, DressSide::NegX).size() == 1); // the terrace's open end
        CHECK_FALSE(onSide(s, DressSide::NegX)[0].party);
    }
    // A neighbour along half a face: the face splits into an open span and a party band.
    {
        MassingBox tall;
        tall.id = "A";
        tall.cx = 0.0;
        tall.cy = 0.0;
        tall.sx = 10.0;
        tall.sy = 10.0;
        tall.z0 = 0.0;
        tall.z1 = 15.0;
        MassingBox low = tall;
        low.id = "B";
        low.cx = 0.0;
        low.cy = 7.5; // its footprint y 5..10 meets A's +y face along x -5..5 ...
        low.sx = 5.0; // ... but only from x -2.5 to 2.5
        low.sy = 5.0;
        low.z1 = 6.0;
        MassingBox skew = tall;
        skew.id = "C";
        skew.cx = 12.0;
        skew.rot = 20.0;
        const std::vector<MassingBox> pair{tall, low, skew};
        std::vector<DressSpan> s;
        std::uint32_t skewed = 0;
        dressFrontage(tall, 0.0, pair, r, s, &skewed);
        CHECK(skewed == 1);
        const std::vector<DressSpan> py = onSide(s, DressSide::PosY);
        REQUIRE(py.size() == 3);
        CHECK_FALSE(py[0].party);
        CHECK(py[0].u1 == doctest::Approx(2.5));
        CHECK(py[1].party);
        CHECK(py[1].u0 == doctest::Approx(2.5));
        CHECK(py[1].u1 == doctest::Approx(7.5));
        CHECK(py[1].zFrom == doctest::Approx(6.0));
        CHECK_FALSE(py[2].party);
        CHECK(py[2].u0 == doctest::Approx(7.5));
    }
    // Turned together, a terrace still meets: two boxes turned 90 degrees apart and side by side in the turned frame.
    {
        MassingBox a;
        a.id = "P";
        a.sx = 8.0;
        a.sy = 4.0;
        a.rot = 45.0;
        a.z1 = 12.0;
        MassingBox b = a;
        b.id = "Q";
        b.rot = 135.0; // its own x along a's y: footprint 4 along a's x, 8 along a's y
        b.z1 = 3.0;
        const double c = std::cos(45.0 * 3.14159265358979 / 180.0), s = std::sin(45.0 * 3.14159265358979 / 180.0);
        b.cx = 6.0 * c; // 6 m along a's x: a's +x face at 4, b's half width 2
        b.cy = 6.0 * s;
        std::vector<DressSpan> spans;
        dressFrontage(a, 0.0, {a, b}, r, spans);
        const std::vector<DressSpan> px = onSide(spans, DressSide::PosX);
        REQUIRE(px.size() == 1);
        CHECK(px[0].party);
        CHECK(px[0].zFrom == doctest::Approx(3.0));
    }
}

TEST_CASE("dress: the block meets the done-when (tests 1 to 8 and 10)") {
    const DressRules r = rules();
    const std::vector<Lot> lots = block();
    const std::vector<MassingBox> all = boxesOf(lots);
    std::uint32_t litWindows = 0, windows = 0;
    for (const Lot& l : lots) {
        CAPTURE(l.box.id);
        const std::uint32_t seed = dressSeed(l.box);
        const Dressed d = dress(l, all, r, seed);
        REQUIRE_FALSE(d.spans.empty());
        CHECK(d.fits);
        // 10: no more than the bound.
        CHECK(d.pieces.size() <= d.bound);
        const DressStoreys st = dressStoreys(l.box, l.facts, r);
        // 4: the storeys are the floors.
        CHECK(st.n == l.facts.floors);
        CHECK(st.top(st.n - 1) == doctest::Approx(l.box.z1));
        for (std::size_t si = 0; si < d.spans.size(); ++si) {
            const DressSpan& s = d.spans[si];
            CAPTURE(si);
            const std::uint16_t span = static_cast<std::uint16_t>(si);
            int pieces = 0, maxBay = -1;
            std::array<int, 64> rowsSeen{};
            for (const DressPiece& p : d.pieces) {
                if (p.span != span) continue;
                ++pieces;
                maxBay = std::max<int>(maxBay, p.bay);
                if (p.storey >= 0 && p.storey < 64) rowsSeen[static_cast<std::size_t>(p.storey)] = 1;
                // 3: no flat window card.
                if (isOpening(p.kind)) {
                    CHECK(p.depth > 0.f);
                    CHECK(p.depth >= static_cast<float>(r.revealM) - 1e-6f);
                }
                if (p.kind == DressKind::DeepDoor) CHECK(p.depth == doctest::Approx(r.deepDoorDepthM));
            }
            // 2: no stand-in: every frontage span is dressed.
            CHECK(pieces > 0);
            // 4: a span from the ground shows every storey.
            if (!s.party) {
                int rows = 0;
                for (int x : rowsSeen) rows += x;
                CHECK(rows == l.facts.floors);
            }
            // 5: the bays fill the span to within a bay.
            const double len = s.u1 - s.u0;
            const DressClassRule* cr = r.classRule(l.facts.clsName());
            const double bay = len < r.shortFaceM ? r.shortBayM : (cr ? cr->bayM : r.defaultBayM);
            CHECK(std::fabs((maxBay + 1) * bay - len) <= bay / 2 + 1e-9);
            // 1: no blank run over 8 m along or up.
            CHECK(dressLongestBlankRunM(l.box, s, span, d.pieces) <= 8.0);
        }
        // 6: three day states on each face of 3 storeys or more with 6 windows or more; two with fewer (2 or more).
        for (int side = 0; side < 4; ++side) {
            std::array<int, 3> states{};
            int n = 0;
            for (const DressPiece& p : d.pieces) {
                if (p.kind != DressKind::Window || p.span == kDressRoofSpan) continue;
                if (static_cast<int>(d.spans[p.span].side) != side) continue;
                ++states[p.state & 3];
                ++n;
            }
            const int shown = (states[0] > 0) + (states[1] > 0) + (states[2] > 0);
            if (st.n >= 3 && n >= 6) CHECK(shown == 3);
            else if (n >= 2) CHECK(shown >= 2);
        }
        for (const DressPiece& p : d.pieces) {
            if (p.kind != DressKind::Window) continue;
            ++windows;
            if (p.state & 4) ++litWindows;
        }
        // 8: the same seed gives the same pieces.
        const Dressed again = dress(l, all, r, seed);
        REQUIRE(again.pieces.size() == d.pieces.size());
        CHECK(std::memcmp(again.pieces.data(), d.pieces.data(), d.pieces.size() * sizeof(DressPiece)) == 0);
    }
    // 7: the night lit share over the block's windows.
    REQUIRE(windows > 40);
    const double share = static_cast<double>(litWindows) / windows;
    CHECK(share >= 0.30);
    CHECK(share <= 0.40);
}

TEST_CASE("dress: the ground storey, the deep doorway, walkways and signs go where the rules say") {
    const DressRules r = rules();
    const std::vector<Lot> lots = block();
    const std::vector<MassingBox> all = boxesOf(lots);
    auto count = [](const Dressed& d, DressKind k) {
        return static_cast<int>(std::count_if(d.pieces.begin(), d.pieces.end(), [k](const DressPiece& p) { return p.kind == k; }));
    };
    // LONG: a road shop with the doorway: one deep doorway, shop fronts with shutters, two signs, no walkway.
    const Dressed lng = dress(lots[5], all, r, dressSeed(lots[5].box));
    CHECK(count(lng, DressKind::DeepDoor) == 1);
    CHECK(count(lng, DressKind::ShopFront) > 10);
    CHECK(count(lng, DressKind::Shutter) == count(lng, DressKind::ShopFront));
    CHECK(count(lng, DressKind::Sign) == 2);
    CHECK(count(lng, DressKind::WalkwaySlab) == 0);
    CHECK(count(lng, DressKind::Door) == 0);
    // The deep doorway is on its longest face (a 45 m y face).
    for (const DressPiece& p : lng.pieces)
        if (p.kind == DressKind::DeepDoor) CHECK((lng.spans[p.span].side == DressSide::NegY || lng.spans[p.span].side == DressSide::PosY));
    // Shutters: 0.7 open by day, 0.5 open and lit at night, per box.
    int open = 0, lit = 0, shutters = 0;
    for (const DressPiece& p : lng.pieces) {
        if (p.kind != DressKind::Shutter) continue;
        ++shutters;
        open += (p.state & 1) ? 1 : 0;
        lit += (p.state & 2) ? 1 : 0;
    }
    CHECK(std::abs(open - static_cast<int>(std::lround(0.7 * shutters))) <= 0);
    CHECK(std::abs(lit - static_cast<int>(std::lround(0.5 * shutters))) <= 0);
    // T4: a 3-floor lane box with no shop: a door per open face from the ground, walkways at its 2 upper floor lines.
    const Dressed t4 = dress(lots[3], all, r, dressSeed(lots[3].box));
    CHECK(count(t4, DressKind::WalkwaySlab) == 2);
    CHECK(count(t4, DressKind::WalkwayRail) == 2);
    CHECK(count(t4, DressKind::Sign) == 0);
    CHECK(count(t4, DressKind::ShopFront) == 0);
    CHECK(count(t4, DressKind::Door) >= 1);
    // T5: a 2-floor box: under walkwayMinFloors, and a road class: no walkways.
    const Dressed t5 = dress(lots[4], all, r, dressSeed(lots[4].box));
    CHECK(count(t5, DressKind::WalkwaySlab) == 0);
    // SMALL: 5 m faces take 2 m short bays and narrow windows.
    const Dressed small = dress(lots[6], all, r, dressSeed(lots[6].box));
    for (const DressPiece& p : small.pieces)
        if (p.kind == DressKind::Window) CHECK(2.f * std::max(p.hx, p.hy) == doctest::Approx(r.narrowWindowWM));
    // Every box gets its parapet.
    for (const Lot& l : lots) CHECK(count(dress(l, all, r, 1u), DressKind::Parapet) == 4);
}

TEST_CASE("dress: dressBox allocates nothing once the bound is reserved (test 10)") {
    const DressRules r = rules();
    const std::vector<Lot> lots = block();
    const std::vector<MassingBox> all = boxesOf(lots);
    for (const Lot& l : lots) {
        std::vector<DressSpan> spans;
        dressFrontage(l.box, l.facts.groundZ, all, r, spans);
        std::vector<DressPiece> out;
        out.reserve(dressPieceBound(l.box, l.facts, spans, r));
        DressCarry carry;
        const auto before = ftcore_test::allocStats().count;
        CHECK(dressBox(l.box, l.facts, spans, r, dressSeed(l.box), carry, out));
        const auto after = ftcore_test::allocStats().count;
        if (ftcore_test::allocHookInstalled()) CHECK(after == before);
        CHECK(out.size() <= out.capacity());
    }
}

TEST_CASE("dress: pieces sit on their face, the glass a reveal behind the panels") {
    const DressRules r = rules();
    const std::vector<Lot> lots = block();
    const std::vector<MassingBox> all = boxesOf(lots);
    const Lot& l = lots[7]; // turned 30 degrees: the frame is the box's own
    const Dressed d = dress(l, all, r, dressSeed(l.box));
    for (const DressPiece& p : d.pieces) {
        if (p.span == kDressRoofSpan) continue;
        const DressSide side = d.spans[p.span].side;
        const double half = (side == DressSide::NegX || side == DressSide::PosX) ? l.box.sx / 2 : l.box.sy / 2;
        const double at = (side == DressSide::NegX || side == DressSide::PosX) ? p.cx : p.cy;
        const double thick = (side == DressSide::NegX || side == DressSide::PosX) ? p.hx : p.hy;
        const double sign = (side == DressSide::NegX || side == DressSide::NegY) ? -1.0 : 1.0;
        const double inner = sign * at - thick; // the piece's face nearest the box, out from its centre
        CHECK(inner >= half - 1e-4);            // nothing sinks into the box
        if (p.kind == DressKind::Window) CHECK(inner == doctest::Approx(half));
        if (p.kind == DressKind::WallPanel) CHECK(2 * thick == doctest::Approx(r.revealM));
        const DressFaceRect fr = dressFaceRect(l.box, side, p);
        CHECK(fr.u0 >= d.spans[p.span].u0 - 1e-4);
        CHECK(fr.u1 <= d.spans[p.span].u1 + 1e-4);
    }
}

// ---- The fix list of the first read (each case failed on the first staged Dress.cpp) ----

namespace {

MassingBox plainBox(const char* id, double cx, double cy, double sx, double sy, double z0, double z1) {
    MassingBox b;
    b.id = id;
    b.kind = "kit";
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.z0 = z0;
    b.z1 = z1;
    return b;
}

int countKind(const std::vector<DressPiece>& pieces, DressKind k) {
    return static_cast<int>(std::count_if(pieces.begin(), pieces.end(), [k](const DressPiece& p) { return p.kind == k; }));
}

int piecesOn(const std::vector<DressPiece>& pieces, std::size_t span) {
    return static_cast<int>(std::count_if(pieces.begin(), pieces.end(), [span](const DressPiece& p) { return p.span == span; }));
}

bool overlap(const DressFaceRect& a, const DressFaceRect& b) {
    return a.u0 < b.u1 - 1e-6 && b.u0 < a.u1 - 1e-6 && a.z0 < b.z1 - 1e-6 && b.z0 < a.z1 - 1e-6;
}

} // namespace

TEST_CASE("dress fix 1: a box with no ground fact is frontage from its z0, and its ground storey is laid") {
    const DressRules r = rules();
    const MassingBox b = plainBox("NG", 0.0, 0.0, 9.0, 9.0, 2.0, 8.0);
    DressFacts f; // no ground fact
    dressFactSet(f, "floors", "2", true);
    std::vector<DressSpan> spans;
    dressFrontage(b, f.groundZ, {b}, r, spans);
    REQUIRE(spans.size() == 4);
    for (const DressSpan& s : spans) {
        CHECK_FALSE(s.party);
        CHECK(s.zFrom == doctest::Approx(2.0));
    }
    std::vector<DressPiece> out;
    out.reserve(dressPieceBound(b, f, spans, r));
    DressCarry carry;
    CHECK(dressBox(b, f, spans, r, 1u, carry, out));
    CHECK(countKind(out, DressKind::Door) == 4);
    CHECK(countKind(out, DressKind::HighWindow) > 0);
}

TEST_CASE("dress fix 2: every party band returned holds at least one storey and lays pieces") {
    const DressRules r = rules();
    auto check = [&](const MassingBox& b, const DressFacts& f, const MassingBox& n) {
        std::vector<DressSpan> spans;
        dressFrontage(b, f.groundZ, {b, n}, r, spans);
        int party = 0;
        std::vector<DressPiece> out;
        out.reserve(dressPieceBound(b, f, spans, r));
        DressCarry carry;
        REQUIRE(dressBox(b, f, spans, r, 7u, carry, out));
        for (std::size_t i = 0; i < spans.size(); ++i) {
            CAPTURE(i);
            CHECK(piecesOn(out, i) > 0);
            if (spans[i].party) {
                ++party;
                bool window = false;
                for (const DressPiece& p : out)
                    if (p.span == i && p.kind == DressKind::Window) {
                        window = true;
                        CHECK(dressFaceRect(b, spans[i].side, p).z0 >= spans[i].zFrom + 0.1 - 1e-6); // clear of the roof
                    }
                CHECK(window);
            }
        }
        CHECK(party == 1);
    };
    // Ground 0, top 9, two storeys of 4.5 m; a neighbour's top at 5.5 along the +x face.
    {
        const MassingBox b = plainBox("A", 0.0, 0.0, 6.0, 6.0, 0.0, 9.0);
        DressFacts f;
        dressFactSet(f, "floors", "2", true);
        dressFactSet(f, "ground", "0", true);
        check(b, f, plainBox("N", 6.0, 0.0, 6.0, 6.0, 0.0, 5.5));
    }
    // A 4.4 m box (one storey) against a 1 m wall along its +x face.
    {
        const MassingBox b = plainBox("B", 0.0, 0.0, 6.0, 6.0, 0.0, 4.4);
        DressFacts f;
        dressFactSet(f, "ground", "0", true);
        check(b, f, plainBox("W", 3.15, 0.0, 0.3, 6.0, 0.0, 1.0));
    }
}

TEST_CASE("dress fix 3: a block of small lots meets the rules' shares through the carry") {
    const DressRules r = rules();
    // 20 terrace lots of 2 floors, 6 m wide: each has 4 upper windows (2 on each open y face).
    {
        std::vector<MassingBox> boxes;
        for (int i = 0; i < 20; ++i) boxes.push_back(plainBox(("L" + std::to_string(i)).c_str(), 6.0 * i, 0.0, 6.0, 11.0, 0.0, 6.0));
        DressFacts f;
        dressFactSet(f, "floors", "2", true);
        dressFactSet(f, "ground", "0", true);
        dressFactSet(f, "class", "lane", true);
        DressCarry carry;
        int windows = 0, lit = 0;
        for (const MassingBox& b : boxes) {
            std::vector<DressSpan> spans;
            dressFrontage(b, f.groundZ, boxes, r, spans);
            std::vector<DressPiece> out;
            out.reserve(dressPieceBound(b, f, spans, r));
            REQUIRE(dressBox(b, f, spans, r, dressSeed(b), carry, out));
            for (const DressPiece& p : out)
                if (p.kind == DressKind::Window) {
                    ++windows;
                    lit += (p.state & 4) ? 1 : 0;
                }
        }
        CAPTURE(windows);
        CAPTURE(lit);
        REQUIRE(windows >= 80);
        CHECK(std::fabs(static_cast<double>(lit) / windows - r.nightLitShare) <= 0.05);
    }
    // 20 one-bay shops, 2.4 m wide, backing on a tall wall: each has one shop front.
    {
        std::vector<MassingBox> boxes;
        for (int i = 0; i < 20; ++i) boxes.push_back(plainBox(("S" + std::to_string(i)).c_str(), 2.4 * i, 0.0, 2.4, 10.0, 0.0, 3.6));
        boxes.push_back(plainBox("BACK", 2.4 * 9.5, 7.5, 2.4 * 22, 5.0, 0.0, 20.0));
        DressFacts f;
        dressFactSet(f, "floors", "1", true);
        dressFactSet(f, "shop", "1", true);
        dressFactSet(f, "ground", "0", true);
        DressCarry carry;
        int shutters = 0, open = 0, openLit = 0;
        for (int i = 0; i < 20; ++i) {
            const MassingBox& b = boxes[static_cast<std::size_t>(i)];
            std::vector<DressSpan> spans;
            dressFrontage(b, f.groundZ, boxes, r, spans);
            std::vector<DressPiece> out;
            out.reserve(dressPieceBound(b, f, spans, r));
            REQUIRE(dressBox(b, f, spans, r, dressSeed(b), carry, out));
            for (const DressPiece& p : out)
                if (p.kind == DressKind::Shutter) {
                    ++shutters;
                    open += (p.state & 1) ? 1 : 0;
                    openLit += (p.state & 2) ? 1 : 0;
                }
        }
        REQUIRE(shutters >= 20);
        CHECK(std::fabs(static_cast<double>(open) / shutters - r.shutterDayOpen) <= 0.05);
        CHECK(std::fabs(static_cast<double>(openLit) / shutters - r.shutterNightOpenLit) <= 0.05);
    }
}

TEST_CASE("dress fix 4-6: the rules read the same in any key order, from the defaults, and refuse what can't fit") {
    // 4: a class with no bayM takes bays.defaultM wherever "bays" stands; parsing never starts from `out`.
    DressRules a, b;
    std::string error;
    REQUIRE(parseDressRules(R"({"classes": {"yard": {}}, "bays": {"defaultM": 4.5}})", a, &error));
    REQUIRE(parseDressRules(R"({"bays": {"defaultM": 4.5}, "classes": {"yard": {}}})", b, &error));
    CHECK(a.classRule("yard")->bayM == doctest::Approx(4.5));
    CHECK(b.classRule("yard")->bayM == doctest::Approx(4.5));
    DressRules c;
    REQUIRE(parseDressRules(R"({"storeyM": 3.8})", c, &error));
    REQUIRE(parseDressRules("{}", c, &error));
    CHECK(c.storeyM == doctest::Approx(3.0));
    // 5 and 6: refusals.
    struct Bad {
        const char* json;
        const char* says;
    };
    const Bad bad[] = {
        {R"({"classes": {"lane": {"signsPerShop": 3}}})", "classes.lane.signsPerShop"},
        {R"({"classes": {"lane": {"bayM": 1.6}}})", "classes.lane.bayM"},
        {R"({"bays": {"defaultM": 1.6}})", "bays.defaultM"},
        {R"({"deepDoor": {"hM": 2.5}})", "deepDoor.hM"},
        {R"({"window": {"hM": 1.2}, "door": {"hM": 2.2}})", "door.hM"},
        {R"({"window": {"hM": 1.0}, "door": {"hM": 1.8}, "highWindow": {"sillM": 1.6, "hM": 0.6}})", "high window"},
    };
    for (const Bad& x : bad) {
        CAPTURE(x.json);
        DressRules keep;
        error.clear();
        CHECK_FALSE(parseDressRules(x.json, keep, &error));
        CHECK(contains(error, x.says));
    }
    // 6: a face span shorter than 2/3 of shortM (1.33 m here) is left out, so no bay is under its narrow window.
    const DressRules r = rules();
    const MassingBox thin = plainBox("THIN", 0.0, 0.0, 1.2, 8.0, 0.0, 6.0);
    std::vector<DressSpan> spans;
    dressFrontage(thin, 0.0, {thin}, r, spans);
    for (const DressSpan& s : spans) CHECK((s.side == DressSide::NegX || s.side == DressSide::PosX));
}

TEST_CASE("dress fix 7: a box whose storeys fall outside the range is reported and not dressed") {
    const DressRules r = rules();
    auto tryBox = [&](double height, const char* floors) {
        const MassingBox b = plainBox("R", 0.0, 0.0, 8.0, 8.0, 0.0, height);
        DressFacts f;
        dressFactSet(f, "ground", "0", true);
        if (floors) dressFactSet(f, "floors", floors, true);
        std::vector<DressSpan> spans;
        dressFrontage(b, f.groundZ, {b}, r, spans);
        std::vector<DressPiece> out;
        DressCarry carry;
        const bool ok = dressBox(b, f, spans, r, 3u, carry, out);
        CHECK(ok == dressStoreys(b, f, r).fits);
        if (!ok) CHECK(out.empty());
        for (const DressPiece& p : out) CHECK(p.hz >= 0.f);
        return ok;
    };
    CHECK_FALSE(tryBox(20.0, "1"));   // one 20 m storey
    CHECK_FALSE(tryBox(20.0, "200")); // 0.1 m storeys
    CHECK_FALSE(tryBox(2.0, nullptr)); // a 2 m kiosk
    CHECK(tryBox(20.0, "6"));
    CHECK(tryBox(5.0, nullptr)); // 5 m with no floors: one storey, not two too-low ones
    CHECK(dressStoreys(plainBox("F", 0, 0, 8, 8, 0, 5.0), DressFacts{}, r).n == 1);
}

TEST_CASE("dress fix 8: from 2 windows a side shows two day states whenever the rules give two; a 0 share never shows") {
    DressRules r = rules();
    r.dayStates = {0.9, 0.05, 0.05};
    for (int bays = 1; bays <= 5; ++bays) {
        CAPTURE(bays);
        // A 2-floor box 3 m a bay along x, 4 m deep: each y face has `bays` upper windows.
        const MassingBox b = plainBox("D", 0.0, 0.0, 3.0 * bays + 0.01, 4.0, 0.0, 6.0);
        DressFacts f;
        dressFactSet(f, "ground", "0", true);
        dressFactSet(f, "floors", "2", true);
        std::vector<DressSpan> spans;
        dressFrontage(b, 0.0, {b}, r, spans);
        std::vector<DressPiece> out;
        DressCarry carry;
        REQUIRE(dressBox(b, f, spans, r, 11u, carry, out));
        for (int side = 0; side < 4; ++side) {
            std::array<int, 3> states{};
            int n = 0;
            for (const DressPiece& p : out)
                if (p.kind == DressKind::Window && static_cast<int>(spans[p.span].side) == side) {
                    ++states[p.state & 3];
                    ++n;
                }
            if (n >= 2) CHECK((states[0] > 0) + (states[1] > 0) + (states[2] > 0) >= 2);
        }
    }
    r.dayStates = {0.5, 0.5, 0.0};
    const MassingBox big = plainBox("Z", 0.0, 0.0, 18.01, 18.01, 0.0, 12.0);
    DressFacts f;
    dressFactSet(f, "ground", "0", true);
    std::vector<DressSpan> spans;
    dressFrontage(big, 0.0, {big}, r, spans);
    std::vector<DressPiece> out;
    DressCarry carry;
    REQUIRE(dressBox(big, f, spans, r, 5u, carry, out));
    for (const DressPiece& p : out)
        if (p.kind == DressKind::Window) CHECK((p.state & 3) != 2);
}

TEST_CASE("dress fix 9: on a 6 x 6 face no row or column holds one state") {
    // One open face (-y): 6 bays of 3 m, 7 storeys (6 window rows over the ground storey); the other faces meet taller
    // neighbours.
    const MassingBox b = plainBox("F", 0.0, 0.0, 18.0, 10.0, 0.0, 21.0);
    const std::vector<MassingBox> all{b, plainBox("W", -14.0, 0.0, 10.0, 30.0, 0.0, 40.0), plainBox("E", 14.0, 0.0, 10.0, 30.0, 0.0, 40.0),
                                      plainBox("N", 0.0, 10.0, 18.0, 10.0, 0.0, 40.0)};
    DressFacts f;
    dressFactSet(f, "ground", "0", true);
    dressFactSet(f, "floors", "7", true);
    for (const double share : {0.2, 0.35, 0.5, 0.65, 0.8}) {
        DressRules r = rules();
        r.nightLitShare = share;
        std::vector<DressSpan> spans;
        dressFrontage(b, 0.0, all, r, spans);
        REQUIRE(spans.size() == 1);
        for (std::uint32_t seed = 1; seed <= 200; ++seed) {
            CAPTURE(share);
            CAPTURE(seed);
            std::vector<DressPiece> out;
            DressCarry carry;
            REQUIRE(dressBox(b, f, spans, r, seed * 2654435761u, carry, out));
            std::array<std::array<int, 6>, 6> lit{}, day{};
            int n = 0;
            for (const DressPiece& p : out)
                if (p.kind == DressKind::Window) {
                    lit[static_cast<std::size_t>(p.storey - 1)][static_cast<std::size_t>(p.bay)] = (p.state & 4) ? 1 : 0;
                    day[static_cast<std::size_t>(p.storey - 1)][static_cast<std::size_t>(p.bay)] = p.state & 3;
                    ++n;
                }
            REQUIRE(n == 36);
            for (int i = 0; i < 6; ++i) {
                bool litRow = true, litCol = true, dayRow = true, dayCol = true;
                for (int j = 1; j < 6; ++j) {
                    litRow = litRow && lit[i][j] == lit[i][0];
                    litCol = litCol && lit[j][i] == lit[0][i];
                    dayRow = dayRow && day[i][j] == day[i][0];
                    dayCol = dayCol && day[j][i] == day[0][i];
                }
                CHECK_FALSE(litRow);
                CHECK_FALSE(litCol);
                CHECK_FALSE(dayRow);
                CHECK_FALSE(dayCol);
            }
        }
    }
}

TEST_CASE("dress fix 10: signs never cover a window, and plant and tank never meet") {
    const char* kNarrow = R"({"classes": {"tight": {"bayM": 2.0, "signsPerShop": 2}, "wide": {"bayM": 3.0, "signsPerShop": 2}},
                              "bays": {"shortFaceM": 0}, "sign": {"fromStorey": 2}})";
    DressRules r;
    std::string error;
    REQUIRE(parseDressRules(kNarrow, r, &error));
    for (const char* cls : {"tight", "wide"}) {
        for (const double len : {4.0, 5.4, 6.0, 8.1, 12.0}) {
            CAPTURE(cls);
            CAPTURE(len);
            const MassingBox b = plainBox("S", 0.0, 0.0, len, 3.0, 0.0, 12.0);
            DressFacts f;
            dressFactSet(f, "ground", "0", true);
            dressFactSet(f, "floors", "4", true);
            dressFactSet(f, "shop", "1", true);
            dressFactSet(f, "class", cls, true);
            std::vector<DressSpan> spans;
            dressFrontage(b, 0.0, {b}, r, spans);
            std::vector<DressPiece> out;
            DressCarry carry;
            REQUIRE(dressBox(b, f, spans, r, 9u, carry, out));
            for (const DressPiece& s : out) {
                if (s.kind != DressKind::Sign) continue;
                const DressFaceRect sr = dressFaceRect(b, spans[s.span].side, s);
                for (const DressPiece& w : out)
                    if (w.span == s.span && (isOpening(w.kind) || w.kind == DressKind::Shutter))
                        CHECK_FALSE(overlap(sr, dressFaceRect(b, spans[w.span].side, w)));
            }
        }
    }
    DressRules all = rules();
    all.plantShare = 1.0;
    all.tankShare = 1.0;
    for (double sx = 4.0; sx <= 6.01; sx += 0.25) {
        for (double sy = 4.0; sy <= 6.01; sy += 0.2) {
            const MassingBox b = plainBox("R", 0.0, 0.0, sx, sy, 0.0, 6.0);
            DressFacts f;
            dressFactSet(f, "ground", "0", true);
            std::vector<DressSpan> spans;
            dressFrontage(b, 0.0, {b}, all, spans);
            std::vector<DressPiece> out;
            DressCarry carry;
            REQUIRE(dressBox(b, f, spans, all, 1u, carry, out));
            const DressPiece* plant = nullptr;
            const DressPiece* tank = nullptr;
            for (const DressPiece& p : out) {
                if (p.kind == DressKind::Plant) plant = &p;
                if (p.kind == DressKind::Tank) tank = &p;
            }
            REQUIRE(plant);
            REQUIRE(tank);
            const bool apart = std::fabs(plant->cx - tank->cx) >= plant->hx + tank->hx || std::fabs(plant->cy - tank->cy) >= plant->hy + tank->hy;
            CHECK(apart);
            CHECK(std::fabs(plant->cx) + plant->hx <= sx / 2 - 0.2f);
            CHECK(std::fabs(tank->cy) + tank->hy <= sy / 2 - 0.2f);
        }
    }
}
