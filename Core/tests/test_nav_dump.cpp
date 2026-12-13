#include <doctest/doctest.h>

#include "ftcore/NavDump.h"

#include "ftcore/MassingPlan.h"

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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

TEST_CASE("nav bounds: the square alone with no walls; with walls, their faces and the margin past them") {
    const std::vector<MassingBox> none;
    const MassingNavBounds sq = massingNavBounds(1000.0, none, kMassingNavWallMargin);
    CHECK(sq.x0 == 0.0);
    CHECK(sq.x1 == 1000.0);
    CHECK(sq.y0 == 0.0);
    CHECK(sq.y1 == 1000.0);
    std::vector<MassingBox> walls(2);
    walls[0].cx = 455.0; // a wall north of the square's edge, 3 m thick: its outer face at y 1143
    walls[0].cy = 1141.5;
    walls[0].sx = 336.0;
    walls[0].sy = 3.0;
    walls[1].cx = 632.5; // a wall inside the square, near its south edge
    walls[1].cy = 171.5;
    walls[1].sx = 231.0;
    walls[1].sy = 3.0;
    const MassingNavBounds faces = massingNavBounds(1000.0, walls, 0.0);
    CHECK(faces.x0 == 0.0);
    CHECK(faces.x1 == 1000.0);
    CHECK(faces.y0 == 0.0);
    CHECK(faces.y1 == doctest::Approx(1143.0));
    const MassingNavBounds grown = massingNavBounds(1000.0, walls, kMassingNavWallMargin);
    CHECK(grown.x0 == 0.0);
    CHECK(grown.x1 == 1000.0);
    CHECK(grown.y0 == 0.0); // the inner wall's margin (to y 150) stays inside the square
    CHECK(grown.y1 == doctest::Approx(1163.0));
    // A point 12 m beyond the far wall: off the faces' bounds, on the grown ones.
    CHECK(1155.0 > faces.y1);
    CHECK(1155.0 <= grown.y1);
    CHECK(kMassingNavWallMargin == 20.0);
}

TEST_CASE("nav bounds: a goal takes the box in to the goal and the margin round it; a goal inside leaves it as it was") {
    const std::vector<MassingBox> none;
    MassingNavBounds b = massingNavBounds(1000.0, none, kMassingNavWallMargin);
    massingNavBoundsTakeIn(b, 500.0, 980.0, kMassingNavWallMargin); // its margin reaches the edge exactly: no change
    CHECK(b.x0 == 0.0);
    CHECK(b.x1 == 1000.0);
    CHECK(b.y0 == 0.0);
    CHECK(b.y1 == doctest::Approx(1000.0));
    massingNavBoundsTakeIn(b, 400.0, 600.0, kMassingNavWallMargin); // well inside: no change
    CHECK(b.x0 == 0.0);
    CHECK(b.x1 == 1000.0);
    CHECK(b.y0 == 0.0);
    CHECK(b.y1 == 1000.0);
    massingNavBoundsTakeIn(b, 1012.0, 700.0, kMassingNavWallMargin); // 12 m past the east edge: east to 1032
    CHECK(b.x1 == doctest::Approx(1032.0));
    CHECK(b.y1 == 1000.0);
    massingNavBoundsTakeIn(b, -12.0, -40.0, 5.0); // past the west and south edges, a margin of its own
    CHECK(b.x0 == doctest::Approx(-17.0));
    CHECK(b.y0 == doctest::Approx(-45.0));
    CHECK(b.x1 == doctest::Approx(1032.0));
    // A wall's margin and a goal's widen the same box; the wider of the two holds.
    std::vector<MassingBox> w(1);
    w[0].cx = 1100.0;
    w[0].cy = 500.0;
    w[0].sx = 2.0;
    w[0].sy = 40.0;
    MassingNavBounds c = massingNavBounds(1000.0, w, kMassingNavWallMargin);
    CHECK(c.x1 == doctest::Approx(1121.0));
    massingNavBoundsTakeIn(c, 1050.0, 500.0, kMassingNavWallMargin);
    CHECK(c.x1 == doctest::Approx(1121.0));
}

namespace {

std::string navEnv(const char* name) {
    std::string value;
#ifdef _MSC_VER
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) == 0 && raw != nullptr) value = raw;
    std::free(raw);
#else
    if (const char* raw = std::getenv(name)) value = raw;
#endif
    return value;
}

std::string navFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// A goals table's points (its x and y columns, as the builder's own reader takes them; '#' and '"#' rows skipped).
bool navGoalPoints(const std::string& text, std::vector<double>& xs, std::vector<double>& ys) {
    std::istringstream in(text);
    std::string line;
    int cx = -1, cy = -1;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t first = line.find_first_not_of(" \t");
        if (first == std::string::npos || line[first] == '#' || line.compare(first, 2, "\"#") == 0) continue;
        std::vector<std::string> cells;
        std::size_t at = 0;
        while (true) {
            const std::size_t comma = line.find(',', at);
            std::string cell = line.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
            const std::size_t a = cell.find_first_not_of(" \t"), b = cell.find_last_not_of(" \t");
            cells.push_back(a == std::string::npos ? std::string() : cell.substr(a, b - a + 1));
            if (comma == std::string::npos) break;
            at = comma + 1;
        }
        if (cx < 0) {
            for (std::size_t i = 0; i < cells.size(); ++i) {
                if (cells[i] == "x") cx = static_cast<int>(i);
                if (cells[i] == "y") cy = static_cast<int>(i);
            }
            if (cx < 0 || cy < 0) return false;
            continue;
        }
        if (static_cast<std::size_t>(cx) >= cells.size() || static_cast<std::size_t>(cy) >= cells.size()) return false;
        xs.push_back(std::strtod(cells[static_cast<std::size_t>(cx)].c_str(), nullptr));
        ys.push_back(std::strtod(cells[static_cast<std::size_t>(cy)].c_str(), nullptr));
    }
    return cx >= 0 && !xs.empty();
}

} // namespace

TEST_CASE("nav bounds: a real goals table (opt-in): the box with every goal taken in, against the box of the square and walls") {
    // FT_NAVB_GOALS (a goals table), FT_NAVB_SIDE (the -Side, 1000 if unset), FT_NAVB_WALLS (a -Walls table, optional),
    // FT_NAVB_WANT: "same" (every goal already inside, so the box is unchanged) or "wider" (it grows, and every goal then
    // stands inside it by the margin). Skipped unless FT_NAVB_GOALS is set.
    const std::string goalsPath = navEnv("FT_NAVB_GOALS");
    if (goalsPath.empty()) return;
    const std::string sideText = navEnv("FT_NAVB_SIDE");
    const double side = sideText.empty() ? 1000.0 : std::strtod(sideText.c_str(), nullptr);
    std::vector<MassingBox> walls;
    const std::string wallsPath = navEnv("FT_NAVB_WALLS");
    std::string err;
    if (!wallsPath.empty()) REQUIRE_MESSAGE(importMassingBoxes(navFile(wallsPath), walls, &err), err);
    std::vector<double> xs, ys;
    REQUIRE(navGoalPoints(navFile(goalsPath), xs, ys));
    const MassingNavBounds before = massingNavBounds(side, walls, kMassingNavWallMargin);
    MassingNavBounds after = before;
    for (std::size_t i = 0; i < xs.size(); ++i) massingNavBoundsTakeIn(after, xs[i], ys[i], kMassingNavWallMargin);
    MESSAGE("goals " << xs.size() << ", walls " << walls.size() << ", side " << side << ": before x " << before.x0 << ".." << before.x1
                     << ", y " << before.y0 << ".." << before.y1 << "; after x " << after.x0 << ".." << after.x1 << ", y " << after.y0
                     << ".." << after.y1);
    const std::string want = navEnv("FT_NAVB_WANT");
    REQUIRE((want == "same" || want == "wider"));
    const bool same = after.x0 == before.x0 && after.x1 == before.x1 && after.y0 == before.y0 && after.y1 == before.y1;
    if (want == "same") {
        CHECK(same);
    } else {
        CHECK_FALSE(same);
        for (std::size_t i = 0; i < xs.size(); ++i) {
            CHECK(xs[i] - kMassingNavWallMargin >= after.x0);
            CHECK(xs[i] + kMassingNavWallMargin <= after.x1);
            CHECK(ys[i] - kMassingNavWallMargin >= after.y0);
            CHECK(ys[i] + kMassingNavWallMargin <= after.y1);
        }
    }
}

TEST_CASE("nav bounds: a turned wall widens the box by its footprint's bounding box") {
    std::vector<MassingBox> w(1);
    w[0].cx = 1100.0;
    w[0].cy = 500.0;
    w[0].sx = 40.0;
    w[0].sy = 2.0;
    w[0].rot = 90.0;
    const MassingNavBounds a = massingNavBounds(1000.0, w, 0.0);
    CHECK(a.x1 == doctest::Approx(1101.0));
    CHECK(a.y0 == 0.0);
    CHECK(a.y1 == 1000.0);
    w[0].cx = -50.0;
    w[0].cy = -50.0;
    w[0].sx = 40.0;
    w[0].sy = 0.0;
    w[0].rot = 45.0;
    const MassingNavBounds b = massingNavBounds(1000.0, w, 5.0);
    CHECK(b.x0 == doctest::Approx(-50.0 - 20.0 * 0.70710678118654752 - 5.0));
    CHECK(b.y0 == doctest::Approx(-50.0 - 20.0 * 0.70710678118654752 - 5.0));
    CHECK(b.x1 == 1000.0);
    CHECK(b.y1 == 1000.0);
}

TEST_CASE("reach nodes: a whole number from 1 to the engine's 65535; anything else is refused and changes nothing") {
    CHECK(kReachSearchNodesDefault == 32768u);
    CHECK(kReachSearchNodesMax == 65535u);
    std::uint32_t n = 7;
    std::string error;
    REQUIRE_MESSAGE(parseReachSearchNodes("1", n, &error), error);
    CHECK(n == 1u);
    REQUIRE(parseReachSearchNodes("32768", n, &error));
    CHECK(n == 32768u);
    REQUIRE(parseReachSearchNodes("65535", n, &error));
    CHECK(n == 65535u);
    REQUIRE(parseReachSearchNodes("040000", n, &error));
    CHECK(n == 40000u);
    for (const char* bad : {"", "0", "000", "65536", "100000", "4294967295", "4294967296", "99999999999999999999", "-1", "+5",
                            " 5", "5 ", "5,000", "5.0", "1e4", "0x10", "abc", "32768nodes"}) {
        CAPTURE(std::string(bad));
        error.clear();
        n = 7;
        CHECK_FALSE(parseReachSearchNodes(bad, n, &error));
        CHECK(n == 7u);
        CHECK(error.rfind("-ReachNodes: ", 0) == 0);
    }
    error.clear();
    CHECK_FALSE(parseReachSearchNodes("65536", n, &error));
    CHECK(error.find("over the engine's ceiling") != std::string::npos);
    error.clear();
    CHECK_FALSE(parseReachSearchNodes("0", n, &error));
    CHECK(error.find("zero") != std::string::npos);
    CHECK(parseReachSearchNodes("12", n)); // no error string asked for
    CHECK(n == 12u);
}

TEST_CASE("reach both ways: a forward answer that ran its course stands; a spent one asks the goal") {
    const ReachQuery full{ReachWay::Full, false}, fullAtLimit{ReachWay::Full, true};
    const ReachQuery partial{ReachWay::Partial, false}, partialSpent{ReachWay::Partial, true};
    const ReachQuery none{ReachWay::None, false}, noneSpent{ReachWay::None, true};
    // The forward search decides alone: full, or emptied short of the goal. No reverse is asked, and none is read.
    for (const bool oneWay : {false, true}) {
        CAPTURE(oneWay);
        CHECK(reachBothWays(full, false, none, oneWay) == ReachDecision::Reached);
        CHECK(reachBothWays(fullAtLimit, false, none, oneWay) == ReachDecision::Reached);
        CHECK(reachBothWays(partial, false, none, oneWay) == ReachDecision::Unreached);
        CHECK(reachBothWays(none, false, none, oneWay) == ReachDecision::Unreached);
        CHECK(reachBothWays(partial, true, full, oneWay) == ReachDecision::Unreached); // a stray reverse changes nothing
        CHECK_FALSE(reachWantsReverse(full));
        CHECK_FALSE(reachWantsReverse(fullAtLimit));
        CHECK_FALSE(reachWantsReverse(partial));
        CHECK_FALSE(reachWantsReverse(none));
        CHECK(reachWantsReverse(partialSpent));
        CHECK(reachWantsReverse(noneSpent));
    }
    // Spent forward, links both ways: the reverse decides.
    for (const ReachQuery spent : {partialSpent, noneSpent}) {
        CHECK(reachBothWays(spent, false, none, false) == ReachDecision::Undecided); // the reverse never ran
        CHECK(reachBothWays(spent, true, full, false) == ReachDecision::Reached);
        CHECK(reachBothWays(spent, true, fullAtLimit, false) == ReachDecision::Reached);
        CHECK(reachBothWays(spent, true, partial, false) == ReachDecision::Unreached); // the goal's island emptied: a miss
        CHECK(reachBothWays(spent, true, none, false) == ReachDecision::Undecided); // no path, pool not spent: proves nothing
        CHECK(reachBothWays(spent, true, partialSpent, false) == ReachDecision::Undecided);
        CHECK(reachBothWays(spent, true, noneSpent, false) == ReachDecision::Undecided);
    }
    // Spent forward on a mesh with a one-way link: no reverse answer is sound.
    for (const ReachQuery reverse : {full, fullAtLimit, partial, none, partialSpent, noneSpent})
        CHECK(reachBothWays(partialSpent, true, reverse, true) == ReachDecision::Undecided);
    CHECK(std::string(reachDecisionName(ReachDecision::Reached)) == "reached");
    CHECK(std::string(reachDecisionName(ReachDecision::Unreached)) == "unreached");
    CHECK(std::string(reachDecisionName(ReachDecision::Undecided)) == "undecided");
}

TEST_CASE("reachJudge: a want against the both-ways answer") {
    using ftcore::ReachDecision;
    using ftcore::ReachVerdict;
    using ftcore::ReachWant;
    using ftcore::reachJudge;
    // Reached wants.
    CHECK(reachJudge(ReachWant::Reached, true, ReachDecision::Reached) == ReachVerdict::Pass);
    CHECK(reachJudge(ReachWant::Reached, true, ReachDecision::Unreached) == ReachVerdict::Fail);
    CHECK(reachJudge(ReachWant::Reached, true, ReachDecision::Undecided) == ReachVerdict::Undecided);
    // Miss wants.
    CHECK(reachJudge(ReachWant::Miss, true, ReachDecision::Unreached) == ReachVerdict::Pass);
    CHECK(reachJudge(ReachWant::Miss, true, ReachDecision::Reached) == ReachVerdict::Fail);
    CHECK(reachJudge(ReachWant::Miss, true, ReachDecision::Undecided) == ReachVerdict::Undecided);
    // Off the navmesh: no search ran.
    for (const ReachDecision d : {ReachDecision::Reached, ReachDecision::Unreached, ReachDecision::Undecided}) {
        CHECK(reachJudge(ReachWant::Reached, false, d) == ReachVerdict::Fail);
        CHECK(reachJudge(ReachWant::Miss, false, d) == ReachVerdict::Undecided);
    }
    // The case the both-ways answer was built for: a MISS want whose forward search ran out (partial, limit hit) and
    // whose reverse came back full is judged reached, so the want fails rather than staying undecided.
    const ftcore::ReachQuery spent{ftcore::ReachWay::Partial, true};
    const ftcore::ReachQuery backFull{ftcore::ReachWay::Full, false};
    CHECK(reachJudge(ReachWant::Miss, true, ftcore::reachBothWays(spent, true, backFull, false)) == ReachVerdict::Fail);
    const ftcore::ReachQuery backIsland{ftcore::ReachWay::Partial, false};
    CHECK(reachJudge(ReachWant::Miss, true, ftcore::reachBothWays(spent, true, backIsland, false)) == ReachVerdict::Pass);
    CHECK(std::string(ftcore::reachVerdictName(ReachVerdict::Pass)) == "pass");
    CHECK(std::string(ftcore::reachVerdictName(ReachVerdict::Fail)) == "fail");
    CHECK(std::string(ftcore::reachVerdictName(ReachVerdict::Undecided)) == "undecided");
}

TEST_CASE("goal start: all three empty walks from the entry, all three numbers from the start, anything else is refused") {
    double x = -1.0, y = -1.0, z = -1.0;
    CHECK(goalStartRead("", " ", "", x, y, z) == GoalStartRead::None);
    CHECK(goalStartRead("12.5", " -40", "+3.25 ", x, y, z) == GoalStartRead::Start);
    CHECK(x == doctest::Approx(12.5));
    CHECK(y == doctest::Approx(-40.0));
    CHECK(z == doctest::Approx(3.25));
    CHECK(goalStartRead("12.5", "", "3", x, y, z) == GoalStartRead::Bad);  // one missing
    CHECK(goalStartRead("12.5", "4", "high", x, y, z) == GoalStartRead::Bad); // not a number
    CHECK(goalStartRead("12.5", "4", "3m", x, y, z) == GoalStartRead::Bad);
    CHECK(goalStartRead("nan", "4", "3", x, y, z) == GoalStartRead::Bad);
}

TEST_CASE("goal start: on the navmesh when it projects within the goal slack, across and up or down") {
    CHECK(goalStartOnMesh(100.0, 200.0, 5.0, 100.3, 200.4, 5.5, 0.6, 0.75));       // 0.5 across, 0.5 up
    CHECK_FALSE(goalStartOnMesh(100.0, 200.0, 5.0, 100.6, 200.4, 5.0, 0.6, 0.75)); // 0.72 across
    CHECK_FALSE(goalStartOnMesh(100.0, 200.0, 5.0, 100.0, 200.0, 4.0, 0.6, 0.75)); // 1 m down: a deck's start over the ground
}

TEST_CASE("the nav box's height: the ground's span, and a box round a walk that rises past it") {
    const ftcore::MassingNavSpan span = ftcore::massingNavSpan(-33.93, 23.70);
    CHECK(span.low == doctest::Approx(-43.93));
    CHECK(span.high == doctest::Approx(43.70));
    // The lead's capsule: 1.76 m. A floor at 39.9 m reaches 41.66 + 2 = 43.66, under the top 43.70: no box of its own;
    // one at 40.0 m reaches 43.76, over it.
    CHECK_FALSE(ftcore::massingNavPointAbove(span, 39.9, 1.76));
    CHECK(ftcore::massingNavPointAbove(span, 40.0, 1.76));
    CHECK(ftcore::massingNavPointAbove(span, 439.2, 1.76));
    // A summit walk: start (2000, 2000), goal (1983, 2021), both at 439.2 m; 20 m round both.
    const ftcore::MassingNavBox3 b = ftcore::massingNavHighBox(1983.0, 2021.0, 439.2, 2000.0, 2000.0, 439.2, 20.0, 1.76);
    CHECK(b.x0 == doctest::Approx(1963.0));
    CHECK(b.x1 == doctest::Approx(2020.0));
    CHECK(b.y0 == doctest::Approx(1980.0));
    CHECK(b.y1 == doctest::Approx(2041.0));
    CHECK(b.z0 == doctest::Approx(429.2));
    CHECK(b.z1 == doctest::Approx(442.96));
    // A goal with no start: its own point twice.
    const ftcore::MassingNavBox3 c = ftcore::massingNavHighBox(10.0, 20.0, 50.0, 10.0, 20.0, 50.0, 20.0, 1.76);
    CHECK(c.x1 - c.x0 == doctest::Approx(40.0));
    CHECK(c.y1 - c.y0 == doctest::Approx(40.0));
    CHECK(c.z1 - c.z0 == doctest::Approx(13.76));
    // Two floors: from under the lower to over the higher.
    const ftcore::MassingNavBox3 d = ftcore::massingNavHighBox(0.0, 0.0, 60.0, 5.0, 5.0, 80.0, 20.0, 1.76);
    CHECK(d.z0 == doctest::Approx(50.0));
    CHECK(d.z1 == doctest::Approx(83.76));
}
