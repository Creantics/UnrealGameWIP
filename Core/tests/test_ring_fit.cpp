#include "ftcore/RingFit.h"

#include <doctest/doctest.h>

#include <cmath>
#include <string>
#include <vector>

using namespace ftcore;

namespace {
FitRect rect(double cx, double cy, double w, double d, double yaw = 0.0) {
    FitRect r;
    r.cx = cx;
    r.cy = cy;
    r.hx = w * 0.5;
    r.hy = d * 0.5;
    r.yaw = yaw;
    return r;
}
} // namespace

TEST_CASE("ring fit: a ring that clears the floor by the margin fits as asked; one that does not shrinks by the arena fit's steps") {
    const std::vector<FitRect> floor{rect(0.0, 0.0, 26.0, 26.0)};
    const std::vector<FitRect> none;
    // 26 x 26: 13 m to the walls, so 12.4 m clears the 0.6 m margin.
    const RingFit a = fitRingInFootprint(floor, none, 0.0, 0.0, 12.0, 1.0);
    CHECK(a.result == RingFitResult::Fits);
    CHECK(a.ring == doctest::Approx(12.0));
    CHECK(a.scale == doctest::Approx(1.0));
    CHECK(ringFitsAt(floor, none, 0.0, 0.0, 12.4));
    CHECK_FALSE(ringFitsAt(floor, none, 0.0, 0.0, 12.5));
    // 14.5 asked: 12.76 (0.88) is over 12.4, 11.165 (0.77) fits.
    const RingFit b = fitRingInFootprint(floor, none, 0.0, 0.0, 14.5, 1.0);
    CHECK(b.result == RingFitResult::Shrunk);
    CHECK(b.scale == doctest::Approx(0.77));
    CHECK(b.ring == doctest::Approx(14.5 * 0.77));
    // 28.9 asked: its least is 0.68 of it (19.65 m), which this floor can't hold.
    const RingFit c = fitRingInFootprint(floor, none, 0.0, 0.0, 28.9, 1.0);
    CHECK(c.result == RingFitResult::NoFit);
    CHECK(c.ring == doctest::Approx(0.0));
    CHECK(c.least == doctest::Approx(28.9 * 0.68));
}

TEST_CASE("ring fit: a point near a wall takes one of the arena fit's centres out from it") {
    const std::vector<FitRect> floor{rect(0.0, 0.0, 26.0, 26.0)};
    const RingFit f = fitRingInFootprint(floor, {}, 3.0, 0.0, 10.0, 1.0);
    // At (3, 0) a 10 m ring and its margin reach 13.6 m east: past the 13 m wall. The first of the arena fit's centres
    // that holds it is 0.12 R out at 135 degrees.
    CHECK(f.result == RingFitResult::Fits);
    CHECK(f.ring == doctest::Approx(10.0));
    CHECK(f.cx == doctest::Approx(3.0 - 1.2 * std::sqrt(0.5)));
    CHECK(f.cy == doctest::Approx(1.2 * std::sqrt(0.5)));
    CHECK(ringFitsAt(floor, {}, f.cx, f.cy, f.ring));
    CHECK_FALSE(ringFitsAt(floor, {}, 3.0, 0.0, 10.0));
}

TEST_CASE("ring fit: abutting floor pieces join with no seam; a gap between them does not") {
    // Two 10 x 20 pieces side by side: a 20 x 20 floor.
    const std::vector<FitRect> joined{rect(-5.0, 0.0, 10.0, 20.0), rect(5.0, 0.0, 10.0, 20.0)};
    CHECK(ringFitsAt(joined, {}, 0.0, 0.0, 9.0));
    const std::vector<FitRect> apart{rect(-5.5, 0.0, 10.0, 20.0), rect(5.5, 0.0, 10.0, 20.0)};
    CHECK_FALSE(ringFitsAt(apart, {}, 0.0, 0.0, 9.0));
    // A turned floor: a 20 x 20 piece at 45 degrees holds the same ring.
    const std::vector<FitRect> turned{rect(0.0, 0.0, 20.0, 20.0, 45.0)};
    CHECK(ringFitsAt(turned, {}, 0.0, 0.0, 9.0));
    CHECK_FALSE(ringFitsAt(turned, {}, 0.0, 0.0, 9.5));
}

TEST_CASE("ring fit: a 0.5 m gap in the floor is found however big the ring") {
    // Two floors 80 m across with a 0.5 m strip between them, 10 m north of the point: every circle over 10 m crosses it.
    const std::vector<FitRect> floors{rect(0.0, -15.0, 80.0, 50.0), rect(0.0, 25.25, 80.0, 29.5)};
    const std::vector<FitRect> none;
    CHECK_FALSE(ringFitsAt(floors, none, 0.0, 0.0, 20.0));
    CHECK_FALSE(ringFitsAt(floors, none, 0.0, 0.0, 28.9));
    CHECK_FALSE(ringFitsAt(floors, none, 0.0, 0.0, 10.0)); // 10.6 with the margin: over the gap's near edge
    CHECK(ringFitsAt(floors, none, 0.0, 0.0, 9.3));        // 9.9: short of it
    // A 0.5 m square hole inside an unbroken floor, 7 m out on a diagonal.
    std::vector<FitRect> holed;
    holed.push_back(rect(0.0, -20.0, 60.0, 39.0 + 0.0));     // y -39.5 .. -0.5
    holed.push_back(rect(0.0, 20.0, 60.0, 39.0 + 0.0));      // y 0.5 .. 39.5
    holed.push_back(rect(-15.125, 0.0, 29.75, 1.0));         // x -30 .. -0.25 across the strip
    holed.push_back(rect(15.125, 0.0, 29.75, 1.0));          // x 0.25 .. 30
    // The hole is x -0.25 .. 0.25, y -0.5 .. 0.5 at (0, 0); a ring centred 7 m off it must find it.
    CHECK_FALSE(ringFitsAt(holed, none, 5.0, 5.0, 12.0));
    CHECK(ringFitsAt(holed, none, 20.0, 20.0, 6.0));          // well away from the hole
}

TEST_CASE("ring fit: a solid inside the floor keeps the ring off it, by the margin") {
    const std::vector<FitRect> floor{rect(0.0, 0.0, 40.0, 40.0)};
    const std::vector<FitRect> pillar{rect(8.0, 0.0, 1.0, 1.0)};
    // The pillar's face is 7.5 m out: a ring of 6.8 clears it by more than 0.6, a ring of 7 does not.
    CHECK(ringFitsAt(floor, pillar, 0.0, 0.0, 6.8));
    CHECK_FALSE(ringFitsAt(floor, pillar, 0.0, 0.0, 7.0));
    const RingFit f = fitRingInFootprint(floor, pillar, 0.0, 0.0, 10.0, 1.0);
    CHECK(f.ring > 0.0);
    CHECK(ringFitsAt(floor, pillar, f.cx, f.cy, f.ring));
}

TEST_CASE("ring fit: never under the pinned 6 m nor the body radius + 5 m; a small ask is fitted at 6") {
    const std::vector<FitRect> floor{rect(0.0, 0.0, 26.0, 26.0)};
    CHECK(ringFitLeast(8.5, 0.5) == doctest::Approx(6.0));
    CHECK(ringFitLeast(8.5, 2.0) == doctest::Approx(7.0));
    CHECK(ringFitLeast(28.9, 1.0) == doctest::Approx(19.652));
    const RingFit small = fitRingInFootprint(floor, {}, 0.0, 0.0, 5.0, 0.5);
    CHECK(small.result == RingFitResult::Fits);
    CHECK(small.ring == doctest::Approx(6.0));
    // A 13 x 13 room: 6.5 to the walls, so 5.9 m clears; the 6 m floor does not fit.
    const std::vector<FitRect> tight{rect(0.0, 0.0, 13.0, 13.0)};
    const RingFit t = fitRingInFootprint(tight, {}, 0.0, 0.0, 8.5, 0.5);
    CHECK(t.result == RingFitResult::NoFit);
    CHECK(std::string(ringFitResultName(t.result)) == "no_fit");
    // No floor: nothing fits.
    CHECK(fitRingInFootprint({}, {}, 0.0, 0.0, 8.0, 0.5).result == RingFitResult::NoFit);
}
