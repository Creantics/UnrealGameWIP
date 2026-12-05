// Kit size: a kit piece scaled to its box fails when its scale factors stretch it unevenly (written before the code).
#include "ftcore/MassingPlan.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <initializer_list>

using namespace ftcore;

namespace {

MassingKitPlace placed(double x, double y, double z) {
    MassingKitPlace p;
    p.scale = {x, y, z};
    return p;
}

bool near(double a, double b, double eps = 1e-9) { return std::fabs(a - b) <= eps; }

} // namespace

TEST_CASE("kit size: an even scale has ratio 1 and passes") {
    const MassingKitSize s = massingKitSizeCheck(placed(2.0, 2.0, 2.0));
    CHECK(near(s.ratio, 1.0));
    CHECK_FALSE(s.fail);
    CHECK(s.issue == MassingKitSizeIssue::None);
    CHECK(kMassingKitStretchMax == 1.10);
}

TEST_CASE("kit size: the limit is largest over smallest > 1.10; at 1.10 it passes, past it it fails on the odd axis") {
    const MassingKitSize at = massingKitSizeCheck(placed(2.0, 2.0, 2.2));
    CHECK(near(at.ratio, 1.1, 1e-12));
    CHECK_FALSE(at.fail);
    const MassingKitSize past = massingKitSizeCheck(placed(2.0, 2.0, 2.21));
    CHECK(past.fail);
    CHECK(past.issue == MassingKitSizeIssue::Stretch);
    CHECK(past.stretchAxis == 2);
    const MassingKitSize low = massingKitSizeCheck(placed(1.0, 0.8, 1.0));  // a squashed axis is a stretch too
    CHECK(low.fail);
    CHECK(low.stretchAxis == 1);
    CHECK(near(low.ratio, 1.25));
}

TEST_CASE("kit size: a thin panel stretched near its face passes") {
    const MassingKitSize s = massingKitSizeCheck(placed(4.0, 4.1, 4.0));
    CHECK(near(s.ratio, 1.025));
    CHECK_FALSE(s.fail);
}

TEST_CASE("kit size: a zero factor has no size and fails") {
    const MassingKitSize s = massingKitSizeCheck(placed(1.0, 0.0, 1.0));
    CHECK(s.fail);
    CHECK(s.issue == MassingKitSizeIssue::NoSize);
}

TEST_CASE("kit size: a real row at its own size passes") {
    const MassingKitSize s = massingKitSizeCheck(placed(1.0, 1.0, 1.0));
    CHECK_FALSE(s.fail);
    CHECK(near(s.ratio, 1.0));
}

TEST_CASE("kit size: the three scaled rows of the 12-03 build pass (log factors, 2 decimals)") {
    CHECK(near(massingKitSizeCheck(placed(4.08, 4.06, 4.08)).ratio, 1.005, 0.002));
    CHECK(near(massingKitSizeCheck(placed(2.10, 2.02, 2.12)).ratio, 1.050, 0.002));
    CHECK(near(massingKitSizeCheck(placed(4.08, 4.02, 4.13)).ratio, 1.027, 0.002));
    for (const MassingKitPlace& p : {placed(4.08, 4.06, 4.08), placed(2.10, 2.02, 2.12), placed(4.08, 4.02, 4.13)})
        CHECK_FALSE(massingKitSizeCheck(p).fail);
}

TEST_CASE("kit size: a negative factor (a mirrored piece) is taken by its size") {
    const MassingKitSize s = massingKitSizeCheck(placed(-2.0, 2.0, 2.0));
    CHECK(near(s.ratio, 1.0));
    CHECK_FALSE(s.fail);
}

TEST_CASE("kit size: every issue has its text, and a check allocates nothing") {
    for (const MassingKitSizeIssue i : {MassingKitSizeIssue::None, MassingKitSizeIssue::Stretch, MassingKitSizeIssue::NoSize}) {
        const char* t = massingKitSizeReason(i);
        REQUIRE(t != nullptr);
        CHECK(std::strlen(t) > 0);
    }
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    const MassingKitSize s = massingKitSizeCheck(placed(2.0, 2.0, 2.3));
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(s.fail);
    CHECK(after.count == before.count);
}
