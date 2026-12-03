#include "ftcore/PartyFooting.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>

using namespace ftcore;

namespace {

constexpr double kStart = 145.0; // where a step-up look starts in these worlds (placed, wasZ 100, step 45)
const double kNaN = std::numeric_limits<double>::quiet_NaN();

// A world along x: a point is in a solid when solid(p, edge) says so; otherwise its floor is floorZ.
struct World {
    bool (*solid)(Vec2, float) = nullptr;
    float edge = 0.f;
    double floorZ = 90.0;
    int calls = 0;
    float maxX = -1e9f;
    double lastStart = kStart;
    FootLook operator()(Vec2 p) {
        ++calls;
        maxX = std::max(maxX, p.x);
        if (solid(p, edge)) return {true, true, lastStart}; // a look begun in a solid stops where it began
        return {true, false, floorZ};
    }
};
World world(bool (*solid)(Vec2, float), float edge = 0.f, double floorZ = 90.0) {
    World w;
    w.solid = solid;
    w.edge = edge;
    w.floorZ = floorZ;
    return w;
}

const FootLook kFirstInSolid{true, true, 250.0}; // the first look, begun in a solid, stops at its own start

bool same(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }

} // namespace

TEST_CASE("party footing: the float reproduced; placed with nowhere clear it holds where it stood, never at the slot") {
    auto w = world([](Vec2, float) { return true; });
    const Vec2 spot{2.f, 0.f}, trail{1.f, 0.f}, was{1.5f, 0.5f};
    const FootingStand s = standOnFooting(kFirstInSolid, spot, trail, was, 100.0, 100.0, true, false, w);
    CHECK(s.way == FootingWay::Held);
    CHECK(s.z == 100.0);
    CHECK(same(s.at, was));
    CHECK_FALSE(same(s.at, spot)); // today's rule kept (spot, Was.Z): the float
}

TEST_CASE("party footing: a start with nowhere clear starts at the lead's spot at the lead's feet, not its centre") {
    auto w = world([](Vec2, float) { return true; });
    const Vec2 spot{2.f, 0.f}, trail{1.f, 0.f}, lead{0.f, 0.f};
    const FootingStand s = standOnFooting(kFirstInSolid, spot, trail, lead, 190.0, 100.0, false, false, w);
    CHECK(s.way == FootingWay::StartAtLead);
    CHECK(same(s.at, lead));
    CHECK(s.z == 100.0);
    CHECK(footingHidden(false, s.way, 0.0));
}

TEST_CASE("party footing: at a start the seeded trail point is in a solid; a floor between it and the lead's spot") {
    // Solid for x > 0.5: the slot at 2, the trail point at 1, the lead at 0.
    auto w = world([](Vec2 p, float) { return p.x > 0.5f; }, 0.f, 80.0);
    const FootingStand s = standOnFooting(kFirstInSolid, {2.f, 0.f}, {1.f, 0.f}, {0.f, 0.f}, 190.0, 100.0, false, false, w);
    CHECK(s.way == FootingWay::ClearTowardTrail);
    CHECK(s.z == 80.0);
    CHECK(s.at.x <= 0.5f);
    CHECK(s.at.x >= 0.f);
}

TEST_CASE("party footing: at a start only the lead's spot is clear: it stands there, hidden") {
    auto w = world([](Vec2 p, float) { return p.x > 0.001f; }, 0.f, 100.0);
    const FootingStand s = standOnFooting(kFirstInSolid, {2.f, 0.f}, {1.f, 0.f}, {0.f, 0.f}, 190.0, 100.0, false, false, w);
    CHECK(s.way == FootingWay::ClearTowardTrail);
    CHECK(same(s.at, Vec2{0.f, 0.f}));
    CHECK(footingHidden(false, s.way, 0.0));
}

TEST_CASE("party footing: the step-up look finds a floor at the slot") {
    auto w = world([](Vec2, float) { return false; }, 0.f, 120.0);
    const FootingStand s = standOnFooting(kFirstInSolid, {2.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 100.0, true, false, w);
    CHECK(s.way == FootingWay::StepUp);
    CHECK(s.z == 120.0);
    CHECK(same(s.at, Vec2{2.f, 0.f}));
    CHECK(s.looks == 1);
}

TEST_CASE("party footing: clear toward the trail finds the edge and stands a body's width past it") {
    auto w = world([](Vec2 p, float) { return p.x < 0.6f; }, 0.f, 90.0);
    const FootingStand s = standOnFooting(kFirstInSolid, {0.f, 0.f}, {1.f, 0.f}, {0.f, 0.5f}, 100.0, 100.0, true, false, w);
    CHECK(s.way == FootingWay::ClearTowardTrail);
    CHECK(s.z == 90.0);
    CHECK(std::fabs(s.at.x - (0.6f + 0.34f)) <= 0.25f / 16.f + 1e-5f);
    CHECK(s.at.y == 0.f);
}

TEST_CASE("party footing: the inset point in a solid: it stands at the edge") {
    // A floor only on [0.6, 0.8): solid before and after.
    auto w = world([](Vec2 p, float) { return p.x < 0.6f || p.x >= 0.8f; }, 0.f, 90.0);
    const FootingStand s = standOnFooting(kFirstInSolid, {0.f, 0.f}, {1.f, 0.f}, {0.f, 0.5f}, 100.0, 100.0, true, false, w);
    CHECK(s.way == FootingWay::ClearTowardTrail);
    CHECK(s.z == 90.0);
    CHECK(s.at.x >= 0.6f);
    CHECK(s.at.x <= 0.6f + 0.25f / 16.f + 1e-5f);
}

TEST_CASE("party footing: the inset never goes past the trail point, nor does any look") {
    SUBCASE("way 0.4 m, edge at 0.3 m") {
        auto w = world([](Vec2 p, float) { return p.x < 0.3f; });
        const FootingStand s = standOnFooting(kFirstInSolid, {0.f, 0.f}, {0.4f, 0.f}, {0.f, 0.5f}, 100.0, 100.0, true, false, w);
        CHECK(s.way == FootingWay::ClearTowardTrail);
        CHECK(s.at.x == 0.4f);
        CHECK(w.maxX <= 0.4f);
    }
    SUBCASE("way 0.3 m, not a step multiple") {
        auto w = world([](Vec2 p, float) { return p.x < 0.29f; });
        const FootingStand s = standOnFooting(kFirstInSolid, {0.f, 0.f}, {0.3f, 0.f}, {0.f, 0.5f}, 100.0, 100.0, true, false, w);
        CHECK(s.way == FootingWay::ClearTowardTrail);
        CHECK(s.at.x <= 0.3f);
        CHECK(w.maxX <= 0.3f);
    }
}

TEST_CASE("party footing: 200 frames of a hold in a solid never rise") {
    auto w = world([](Vec2, float) { return true; });
    double z = 100.0;
    Vec2 at{1.5f, 0.5f};
    for (int f = 0; f < 200; ++f) {
        w.lastStart = stepUpFrom(true, z, 100.0, {});
        const FootingStand s = standOnFooting(kFirstInSolid, {2.f, 0.f}, {1.f, 0.f}, at, z, 100.0, true, false, w);
        REQUIRE(s.z <= z);
        z = s.z;
        at = s.at;
    }
    CHECK(z == 100.0);
}

TEST_CASE("party footing: no result height is ever the start of a look begun in a solid") {
    for (int n = 0; n < 40; ++n) {
        const float edge = 0.05f * static_cast<float>(n);
        auto w = world([](Vec2 p, float e) { return p.x < e; }, edge, 70.0);
        w.lastStart = 333.0;
        const FootingStand s = standOnFooting(kFirstInSolid, {0.f, 0.f}, {1.f, 0.f}, {0.f, 0.5f}, 100.0, 100.0, true, false, w);
        CHECK(s.z != 333.0);
        CHECK(s.z != kFirstInSolid.z);
    }
}

TEST_CASE("party footing: the no-traversal switch keeps the first look's height and looks no more") {
    auto w = world([](Vec2, float) { return true; });
    const FootLook first{true, true, 100.0 + 150.0};
    const FootingStand s = standOnFooting(first, {2.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 100.0, true, true, w);
    CHECK(s.way == FootingWay::Legacy);
    CHECK(s.z == 250.0);
    CHECK(w.calls == 0);
}

TEST_CASE("party footing: a first look not begun in a solid, or meeting nothing, is as before") {
    auto w = world([](Vec2, float) { return true; });
    const FootingStand a = standOnFooting(FootLook{true, false, 42.0}, {2.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 90.0, true, false, w);
    CHECK(a.way == FootingWay::First);
    CHECK(a.z == 42.0);
    const FootingStand b = standOnFooting(FootLook{}, {2.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 90.0, true, false, w);
    CHECK(b.way == FootingWay::First);
    CHECK(b.z == 90.0);
    CHECK(w.calls == 0);
    CHECK(stepUpFrom(true, 100.0, 60.0, {}) == 145.0);
    CHECK(stepUpFrom(false, 190.0, 100.0, {}) == 145.0);
}

namespace {

// A 1 m grid of solid and floor cells, fixed seed.
struct Grid {
    static constexpr int N = 12;
    bool solid[N][N]{};
    double floor[N][N]{};
    int calls = 0;
    std::uint32_t seed = 12345u;
    std::uint32_t next() {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    }
    float unit() { return static_cast<float>(next() & 0xFFFF) / 65536.f; }
    static int cell(float v) { return std::clamp(static_cast<int>(std::floor(v)), 0, N - 1); }
    bool solidAt(Vec2 p) const { return solid[cell(p.x)][cell(p.y)]; }
    double floorAt(Vec2 p) const { return floor[cell(p.x)][cell(p.y)]; }
    FootLook operator()(Vec2 p) {
        ++calls;
        if (solidAt(p)) return {true, true, 999.0};
        return {true, false, floorAt(p)};
    }
};

} // namespace

TEST_CASE("party footing: a random grid: a floor or a hold, within the look bound, with no heap") {
    Grid g;
    for (int i = 0; i < Grid::N; ++i)
        for (int j = 0; j < Grid::N; ++j) {
            g.solid[i][j] = (g.next() % 100u) < 45u;
            g.floor[i][j] = 50.0 + static_cast<double>(g.next() % 100u);
        }
    int maxPlaced = 0, maxStart = 0, held = 0, cleared = 0, started = 0;
    bool bad = false;
    const std::uint64_t before = ftcore_test::allocStats().count;
    for (int n = 0; n < 10000; ++n) {
        const Vec2 spot{1.f + 10.f * g.unit(), 1.f + 10.f * g.unit()};
        const Vec2 trail{spot.x + 2.f * (g.unit() - 0.5f), spot.y + 2.f * (g.unit() - 0.5f)};
        const Vec2 was{trail.x + 0.6f * (g.unit() - 0.5f), trail.y + 0.6f * (g.unit() - 0.5f)};
        const bool placed = (g.next() & 1u) != 0u;
        const FootLook first{true, g.solidAt(spot), g.solidAt(spot) ? 999.0 : g.floorAt(spot)};
        g.calls = 0;
        const FootingStand s = standOnFooting(first, spot, trail, was, 100.0, 60.0, placed, false, g);
        bad |= s.looks != g.calls;
        bad |= !std::isfinite(s.z) || s.z == 999.0;
        switch (s.way) {
        case FootingWay::First:
        case FootingWay::StepUp:
        case FootingWay::ClearTowardTrail:
            bad |= g.solidAt(s.at) || s.z != g.floorAt(s.at);
            cleared += s.way == FootingWay::ClearTowardTrail;
            break;
        case FootingWay::Held:
            bad |= !placed || !same(s.at, was) || s.z != 100.0;
            ++held;
            break;
        case FootingWay::StartAtLead:
            bad |= placed || !same(s.at, was) || s.z != 60.0;
            ++started;
            break;
        case FootingWay::Legacy:
            bad = true;
            break;
        }
        bad |= first.inSolid && same(s.at, spot) && s.z == 100.0; // the float
        (placed ? maxPlaced : maxStart) = std::max(placed ? maxPlaced : maxStart, s.looks);
    }
    const std::uint64_t allocs = ftcore_test::allocStats().count - before;
    CHECK_FALSE(bad);
    CHECK(cleared > 0);
    CHECK(held > 0);
    CHECK(maxPlaced <= 22);
    CHECK(maxStart <= 38);
    CHECK(allocs == 0);
    MESSAGE("grid: cleared " << cleared << ", held " << held << ", started at the lead " << started << ", looks placed max "
                             << maxPlaced << ", at a start max " << maxStart);
}

TEST_CASE("party footing: NaN in, or a slot on its trail point") {
    auto w = world([](Vec2 p, float) { return p.x > 0.5f; });
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const FootingStand a = standOnFooting(kFirstInSolid, {nan, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 100.0, true, false, w);
    CHECK(a.way == FootingWay::Held);
    CHECK(same(a.at, Vec2{1.5f, 0.f}));
    CHECK(std::isfinite(a.z));
    const FootingStand b = standOnFooting(kFirstInSolid, {1.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 100.0, true, false, w);
    CHECK(b.way == FootingWay::Held);
    // Not placed: the second leg runs from the trail point to the lead's spot.
    const FootingStand c = standOnFooting(kFirstInSolid, {1.f, 0.f}, {1.f, 0.f}, {0.f, 0.f}, 190.0, 100.0, false, false, w);
    CHECK(c.way == FootingWay::ClearTowardTrail);
    CHECK(std::isfinite(c.z));
    auto all = world([](Vec2, float) { return true; });
    const FootingStand d = standOnFooting(kFirstInSolid, {nan, nan}, {nan, nan}, {0.f, 0.f}, 190.0, 100.0, false, false, all);
    CHECK(d.way == FootingWay::StartAtLead);
    CHECK(same(d.at, Vec2{0.f, 0.f}));
    CHECK(d.z == 100.0);
    const FootingStand e = standOnFooting(FootLook{true, true, kNaN}, {2.f, 0.f}, {1.f, 0.f}, {1.5f, 0.f}, 100.0, 100.0, true, false, all);
    CHECK(std::isfinite(e.z));
}

TEST_CASE("party footing: no visible frame stands the follower's disc in the lead's") {
    const PartyFootingTuning t;
    SUBCASE("a start at the lead's spot hides it; it walks out and shows only past two capsule radii") {
        bool hidden = footingHidden(false, FootingWay::StartAtLead, 0.0, t);
        CHECK(hidden);
        bool shown = false;
        for (int f = 0; f <= 100; ++f) {
            const double d = 0.01 * f; // the follower eases out of the lead along its slot
            const FootingWay way = f < 10 ? FootingWay::StartAtLead : FootingWay::First;
            hidden = footingHidden(hidden, way, d, t);
            if (!hidden) {
                CHECK(d >= 0.68);
                shown = true;
            }
        }
        CHECK(shown); // it shows again once clear: never hidden for good
    }
    SUBCASE("a clear stand the footing put in the lead hides; a hold while hidden stays hidden") {
        CHECK(footingHidden(false, FootingWay::ClearTowardTrail, 0.3, t));
        CHECK_FALSE(footingHidden(false, FootingWay::ClearTowardTrail, 0.9, t));
        CHECK(footingHidden(true, FootingWay::Held, 5.0, t));
        CHECK(footingHidden(true, FootingWay::StepUp, 0.67, t));
        CHECK_FALSE(footingHidden(true, FootingWay::StepUp, 0.69, t)); // unhideAt is 0.68f, a hair over 0.68
        CHECK(footingHidden(true, FootingWay::First, kNaN, t));
        CHECK_FALSE(footingHidden(false, FootingWay::First, 0.1, t)); // not the footing's stand: as before
    }
    SUBCASE("the random grid: a visible footing stand is never within two radii of the lead") {
        Grid g;
        for (int i = 0; i < Grid::N; ++i)
            for (int j = 0; j < Grid::N; ++j) g.solid[i][j] = (g.next() % 100u) < 60u;
        bool bad = false;
        int hides = 0;
        for (int n = 0; n < 5000; ++n) {
            const Vec2 lead{1.f + 10.f * g.unit(), 1.f + 10.f * g.unit()};
            const Vec2 spot{lead.x + 2.f * (g.unit() - 0.5f), lead.y + 2.f * (g.unit() - 0.5f)};
            const Vec2 trail{lead.x + 0.8f * (g.unit() - 0.5f), lead.y + 0.8f * (g.unit() - 0.5f)};
            const bool placed = (g.next() & 1u) != 0u;
            const FootingStand s = standOnFooting(kFirstInSolid, spot, trail, placed ? spot : lead, 100.0, 60.0, placed, false, g);
            const double d = std::hypot(s.at.x - lead.x, s.at.y - lead.y);
            const bool hidden = footingHidden(false, s.way, d, t);
            hides += hidden;
            const bool footingStand = s.way == FootingWay::ClearTowardTrail || s.way == FootingWay::StartAtLead;
            bad |= footingStand && !hidden && d < 0.68;
        }
        CHECK_FALSE(bad);
        CHECK(hides > 0);
    }
}

TEST_CASE("party footing: a hidden follower on a floor way clear of the lead shows that frame") {
    const PartyFootingTuning t;
    CHECK_FALSE(footingHidden(true, FootingWay::First, 0.69, t));
    CHECK_FALSE(footingHidden(true, FootingWay::StepUp, 0.69, t));
    CHECK_FALSE(footingHidden(true, FootingWay::ClearTowardTrail, 0.69, t));
    CHECK_FALSE(footingHidden(true, FootingWay::First, 5.0, t));
    // Not on a floor way, or not clear of the lead: still hidden.
    CHECK(footingHidden(true, FootingWay::Held, 5.0, t));
    CHECK(footingHidden(true, FootingWay::StartAtLead, 5.0, t));
    CHECK(footingHidden(true, FootingWay::ClearTowardTrail, 0.5, t));
}

TEST_CASE("party footing: with no trail point the way runs toward where it stood, and it shows once clear") {
    // The cutscene passes no trail point: the host gives `was` as the trail. Solid for x > 1: the slot at 2, it stood
    // at 0.5, the lead at 0.
    auto w = world([](Vec2 p, float) { return p.x > 1.f; }, 0.f, 90.0);
    const Vec2 was{0.5f, 0.f};
    const FootingStand s = standOnFooting(kFirstInSolid, {2.f, 0.f}, was, was, 100.0, 100.0, true, false, w);
    CHECK(s.way == FootingWay::ClearTowardTrail);
    CHECK(s.at.x <= 1.f);
    CHECK(s.at.x >= 0.5f);
    CHECK(s.z == 90.0);
    const double toLead = static_cast<double>(s.at.x);
    CHECK(footingHidden(true, s.way, toLead, {}) == !(toLead >= 0.68));
}
