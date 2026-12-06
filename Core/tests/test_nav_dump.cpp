#include <doctest/doctest.h>

#include "ftcore/NavDump.h"

#include <string>

using namespace ftcore;

TEST_CASE("nav dump: a plan point goes to the engine frame and back unchanged") {
    for (const double side : {1000.0, 3500.0, 4000.0})
        for (const double x : {0.0, 12.25, 431.5, side})
            for (const double y : {0.0, 268.5, 999.0, side}) {
                const MassingVec e = massingEnginePoint(side, x, y, 1.35);
                const MassingVec p = massingPlanPoint(side, e.x, e.y, e.z);
                CHECK(p.x == doctest::Approx(x));
                CHECK(p.y == doctest::Approx(y));
                CHECK(p.z == doctest::Approx(1.35));
            }
}

TEST_CASE("nav dump: the box reads in plan metres, with or without heights, and refuses anything else") {
    NavDumpBox b;
    std::string error;
    REQUIRE_MESSAGE(parseNavDumpBox("410,220,426,228", b, &error), error);
    CHECK(b.x0 == 410.0);
    CHECK(b.y1 == 228.0);
    CHECK_FALSE(b.hasZ);
    CHECK(navDumpHolds(b, 418.0, 225.0, -1000.0));
    CHECK_FALSE(navDumpHolds(b, 418.0, 229.0, 0.0));
    REQUIRE(parseNavDumpBox("410,220,426,228,-2.5,4", b, &error));
    CHECK(b.hasZ);
    CHECK(b.z0 == -2.5);
    CHECK(navDumpHolds(b, 418.0, 225.0, 1.35));
    CHECK_FALSE(navDumpHolds(b, 418.0, 225.0, 5.0));
    const NavDumpBox kept = b;
    for (const char* bad : {"", "410,220,426", "410,220,426,228,1", "410,220,426,228,1,2,3", "426,220,410,228", "410,228,426,220",
                            "410,220,426,228,4,-2.5", "410,,426,228", "410,220,426,abc", "410,220,426,228 ", "nan,220,426,228"}) {
        CAPTURE(std::string(bad));
        error.clear();
        CHECK_FALSE(parseNavDumpBox(bad, b, &error));
        CHECK(error.find("-NavDump: ") == 0);
        CHECK(b.x0 == kept.x0); // left as it was
    }
}

TEST_CASE("nav dump: the engine bounds hold exactly the box's points, the plan's y turned round") {
    NavDumpBox b;
    REQUIRE(parseNavDumpBox("410,220,426,228,0,3", b));
    const double side = 1000.0;
    const NavDumpEngineBounds e = navDumpEngineBounds(side, b);
    CHECK(e.lo.x < e.hi.x);
    CHECK(e.lo.y < e.hi.y);
    CHECK(e.lo.z == 0.0);
    CHECK(e.hi.z == 3.0);
    // Each corner of the box, sent to the engine, lies on the bounds; and back again, in the box.
    for (const double x : {b.x0, b.x1})
        for (const double y : {b.y0, b.y1}) {
            const MassingVec p = massingEnginePoint(side, x, y, 1.0);
            CHECK(p.x >= e.lo.x - 1e-9);
            CHECK(p.x <= e.hi.x + 1e-9);
            CHECK(p.y >= e.lo.y - 1e-9);
            CHECK(p.y <= e.hi.y + 1e-9);
            const MassingVec q = massingPlanPoint(side, p.x, p.y, p.z);
            CHECK(navDumpHolds(b, q.x, q.y, q.z));
        }
    CHECK(kNavDumpMaxPolys == 200);
}
