// GreyGroundCut: the ground lowered under carved rooms (made-up fields and rooms only).
#include "ftcore/GreyGroundCut.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace ftcore;

namespace {

constexpr std::size_t kN = 12; // a 12 x 12 field, 1 m apart, its first sample at the plan's origin
constexpr double kStep = 1.0 / 128.0;

std::uint16_t value(double h) { return static_cast<std::uint16_t>(h * 128.0 + 32768.0); }

// Ground rising `perX` m per m east from `base` at x = 0.
std::vector<std::uint16_t> field(double base, double perX) {
    std::vector<std::uint16_t> g(kN * kN);
    for (std::size_t j = 0; j < kN; ++j)
        for (std::size_t i = 0; i < kN; ++i) g[j * kN + i] = value(base + perX * static_cast<double>(i));
    return g;
}

double heightAt(const std::vector<std::uint16_t>& g, std::size_t i, std::size_t j) { return massingHeightFromValue(g[j * kN + i]); }

GreyRoomPlan room(double cx, double cy, double w, double d, double floor, double rot = 0.0, GreyRoomFate fate = GreyRoomFate::Carved) {
    GreyRoomPlan p;
    p.fate = fate;
    p.cx = cx, p.cy = cy, p.rot = rot;
    p.size[0] = w, p.size[1] = d, p.size[2] = 3.0;
    p.floor = floor, p.top = floor + 3.0;
    return p;
}

GreyGroundCuts cut(const GreyRooms& rooms, const std::vector<std::uint16_t>& g, GreyCutReach reach) {
    GreyGroundCuts out;
    REQUIRE(greyGroundCut(rooms, nullptr, g.data(), kN, kN, 1.0, 0.0, 0.0, reach, kGreyGroundCutMargin, out));
    return out;
}

double groundAt(const std::vector<std::uint16_t>& g, double x, double y) { return massingGroundAt(g.data(), kN, kN, 1.0, 0.0, 0.0, x, y); }

} // namespace

TEST_CASE("GreyGroundCut: Inside lowers the samples within a carved room's footprint and nothing else") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5); // 12.0 to 13.5 m across the room
    GreyRooms rooms;
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 11.0)); // samples 4..7 both ways
    const GreyGroundCuts out = cut(rooms, g, GreyCutReach::Inside);
    const double target = 11.0 - kGreyGroundCutMargin;
    for (std::size_t j = 0; j < kN; ++j)
        for (std::size_t i = 0; i < kN; ++i) {
            const bool in = i >= 4 && i <= 7 && j >= 4 && j <= 7;
            if (in) {
                CHECK(heightAt(out.grid, i, j) <= target);
                CHECK(heightAt(out.grid, i, j) > target - kStep);
            } else {
                CHECK(out.grid[j * kN + i] == g[j * kN + i]);
            }
        }
    CHECK(out.samples == 16);
    CHECK(out.roomsCut == 1);
    REQUIRE(out.rooms.size() == 1);
    CHECK(out.rooms[0].samples == 16);
    CHECK(out.rooms[0].deepest == doctest::Approx(13.5 - heightAt(out.grid, 7, 5)));
    CHECK(out.deepest == doctest::Approx(out.rooms[0].deepest));
    // The cells that cross the walls still slope up to the ground outside: a wedge stays in the room by its east wall.
    CHECK(groundAt(out.grid, 7.45, 5.5) > 11.0);
}

TEST_CASE("GreyGroundCut: Cells clears the whole footprint and moves the slope outside the walls") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 11.0)); // x and y 3.5 to 7.5: cells 3..7, their corners 3..8
    const GreyGroundCuts out = cut(rooms, g, GreyCutReach::Cells);
    for (std::size_t j = 0; j < kN; ++j)
        for (std::size_t i = 0; i < kN; ++i) {
            const bool in = i >= 3 && i <= 8 && j >= 3 && j <= 8;
            if (in) CHECK(heightAt(out.grid, i, j) <= 11.0 - kGreyGroundCutMargin);
            else CHECK(out.grid[j * kN + i] == g[j * kN + i]);
        }
    CHECK(out.samples == 36);
    CHECK(out.rooms[0].samples == 36); // each corner counted once, though up to four cells share it
    for (const double x : {3.5, 4.0, 5.5, 7.0, 7.45, 7.5})
        for (const double y : {3.5, 5.5, 7.5}) CHECK(groundAt(out.grid, x, y) <= 11.0 - kGreyGroundCutMargin + 1e-9);
    // Outside the east wall the ground now dips, as much as the room was buried there.
    CHECK(groundAt(out.grid, 8.0, 5.5) < groundAt(g, 8.0, 5.5) - 2.0);
}

TEST_CASE("GreyGroundCut: a footprint touching a cell's edge doesn't take that cell") {
    const std::vector<std::uint16_t> g = field(20.0, 0.0);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.0, 5.0, 2.0, 2.0, 15.0)); // 4 to 6 both ways: cells 4 and 5 only
    const GreyGroundCuts out = cut(rooms, g, GreyCutReach::Cells);
    CHECK(out.samples == 9); // corners 4..6 both ways
    CHECK(out.grid[3 * kN + 5] == g[3 * kN + 5]);
    CHECK(out.grid[5 * kN + 7] == g[5 * kN + 7]);
}

TEST_CASE("GreyGroundCut: never raises a sample; ground already under the floor stays") {
    std::vector<std::uint16_t> g = field(10.0, 0.0);
    g[5 * kN + 5] = value(8.0); // a pit under the room's floor
    GreyRooms rooms;
    rooms.plans.push_back(room(5.0, 5.0, 4.0, 4.0, 9.5));
    rooms.plans.push_back(room(5.0, 5.0, 4.0, 4.0, 30.0)); // far over the ground: nothing to do
    for (const GreyCutReach reach : {GreyCutReach::Inside, GreyCutReach::Cells}) {
        const GreyGroundCuts out = cut(rooms, g, reach);
        for (std::size_t at = 0; at < g.size(); ++at) CHECK(out.grid[at] <= g[at]);
        CHECK(out.grid[5 * kN + 5] == g[5 * kN + 5]);
        CHECK(out.rooms[1].samples == 0);
        CHECK(out.roomsCut == 1);
    }
}

TEST_CASE("GreyGroundCut: cutting a cut field changes nothing") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 11.0));
    rooms.plans.push_back(room(3.0, 8.0, 3.0, 2.0, 10.6, 90.0));
    for (const GreyCutReach reach : {GreyCutReach::Inside, GreyCutReach::Cells}) {
        const GreyGroundCuts once = cut(rooms, g, reach);
        const GreyGroundCuts twice = cut(rooms, once.grid, reach);
        CHECK(twice.grid == once.grid);
        CHECK(twice.samples == 0);
        CHECK(twice.roomsCut == 0);
    }
}

TEST_CASE("GreyGroundCut: stacked rooms take the lower floor, in either order") {
    const std::vector<std::uint16_t> g = field(12.0, 0.0);
    GreyRooms upFirst, downFirst, lowOnly;
    upFirst.plans = {room(5.0, 5.0, 4.0, 4.0, 11.0), room(5.0, 5.0, 4.0, 4.0, 8.0)};
    downFirst.plans = {room(5.0, 5.0, 4.0, 4.0, 8.0), room(5.0, 5.0, 4.0, 4.0, 11.0)};
    lowOnly.plans = {room(5.0, 5.0, 4.0, 4.0, 8.0)};
    for (const GreyCutReach reach : {GreyCutReach::Inside, GreyCutReach::Cells}) {
        const GreyGroundCuts a = cut(upFirst, g, reach), b = cut(downFirst, g, reach), c = cut(lowOnly, g, reach);
        CHECK(a.grid == b.grid);
        CHECK(a.grid == c.grid);
        CHECK(heightAt(a.grid, 5, 5) <= 8.0 - kGreyGroundCutMargin);
        CHECK(a.samples == c.samples);
        CHECK(a.rooms[0].samples == a.rooms[1].samples); // each room's share is read against the field as given
    }
}

TEST_CASE("GreyGroundCut: a cut rounds down to a whole step and clamps to the format") {
    const std::vector<std::uint16_t> g = field(10.0, 0.0);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.0, 5.0, 2.0, 2.0, 9.3));
    const GreyGroundCuts out = cut(rooms, g, GreyCutReach::Inside);
    const double h = heightAt(out.grid, 5, 5), target = 9.3 - kGreyGroundCutMargin;
    CHECK(h <= target);
    CHECK(h > target - kStep);
    CHECK(std::fabs(h * 128.0 - std::round(h * 128.0)) < 1e-9);

    GreyRooms deep;
    deep.plans.push_back(room(5.0, 5.0, 2.0, 2.0, -400.0)); // under the format's lowest height
    const GreyGroundCuts low = cut(deep, g, GreyCutReach::Inside);
    CHECK(low.grid[5 * kN + 5] == 0);
}

TEST_CASE("GreyGroundCut: a turned room cuts its own footprint, not its bounds") {
    const std::vector<std::uint16_t> g = field(10.0, 0.0);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.0, 5.0, 3.0, 3.0, 9.0, 45.0)); // a diamond reaching 2.12 m along x and y
    const GreyGroundCuts out = cut(rooms, g, GreyCutReach::Inside);
    CHECK(heightAt(out.grid, 5, 5) < 9.0);
    CHECK(heightAt(out.grid, 7, 5) < 9.0); // u 1.41, w -1.41: inside
    CHECK(heightAt(out.grid, 6, 6) < 9.0);
    CHECK(out.grid[7 * kN + 7] == g[7 * kN + 7]); // inside the bounds, outside the diamond
    CHECK(out.grid[3 * kN + 3] == g[3 * kN + 3]);
    CHECK(out.grid[6 * kN + 7] == g[6 * kN + 7]);
    CHECK(out.samples == 13);
}

TEST_CASE("GreyGroundCut: shells, refused rooms and skipped rows cut nothing") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 9.0, 0.0, GreyRoomFate::Shell));
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 9.0, 0.0, GreyRoomFate::Refused));
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 9.0, 0.0, GreyRoomFate::Skipped));
    rooms.plans.push_back(room(50.0, 50.0, 4.0, 4.0, 9.0)); // carved, but off the field
    for (const GreyCutReach reach : {GreyCutReach::Inside, GreyCutReach::Cells}) {
        const GreyGroundCuts out = cut(rooms, g, reach);
        CHECK(out.grid == g);
        CHECK(out.samples == 0);
        CHECK(out.roomsCut == 0);
        CHECK(out.rooms.size() == 4);
    }
}

TEST_CASE("GreyGroundCut: a field it can't read is handed back unchanged") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5);
    GreyRooms rooms;
    rooms.plans.push_back(room(5.5, 5.5, 4.0, 4.0, 9.0));
    GreyGroundCuts out;
    CHECK_FALSE(greyGroundCut(rooms, nullptr, g.data(), kN, kN, 0.0, 0.0, 0.0, GreyCutReach::Inside, kGreyGroundCutMargin, out));
    CHECK(out.grid == g);
    CHECK(out.samples == 0);
    CHECK_FALSE(greyGroundCut(rooms, nullptr, g.data(), kN, kN, 1.0, 0.0, 0.0, GreyCutReach::Cells, -0.1, out));
    CHECK(out.grid == g);
    CHECK_FALSE(greyGroundCut(rooms, nullptr, g.data(), 0, kN, 1.0, 0.0, 0.0, GreyCutReach::Inside, kGreyGroundCutMargin, out));
    CHECK(out.grid.empty());
    CHECK_FALSE(greyGroundCut(rooms, nullptr, nullptr, kN, kN, 1.0, 0.0, 0.0, GreyCutReach::Inside, kGreyGroundCutMargin, out));
    CHECK(out.rooms.size() == 1);
    CHECK_FALSE(greyGroundCut(rooms, nullptr, g.data(), kN, kN, 1.0, 0.0, 0.0, GreyCutReach::CellsInHost, kGreyGroundCutMargin, out));
    CHECK(out.grid == g);
}

TEST_CASE("GreyGroundCut: CellsInHost moves no ground outside the room's host, a face on a grid line included") {
    const std::vector<std::uint16_t> g = field(10.0, 0.5);
    const std::vector<MassingBox> boxes(1, [] {
        MassingBox b; // x 2 to 8 (its east face on the samples at x 8), y 0 to 10
        b.cx = 5.0, b.cy = 5.0, b.sx = 6.0, b.sy = 10.0;
        return b;
    }());
    GreyRooms rooms;
    rooms.plans.push_back(room(6.15, 5.0, 3.3, 3.0, 11.0)); // x 4.5 to 7.8, y 3.5 to 6.5: its east wall near the host's face
    rooms.plans[0].host = 0;
    GreyGroundCuts cells, inHost;
    REQUIRE(greyGroundCut(rooms, &boxes, g.data(), kN, kN, 1.0, 0.0, 0.0, GreyCutReach::Cells, kGreyGroundCutMargin, cells));
    REQUIRE(greyGroundCut(rooms, &boxes, g.data(), kN, kN, 1.0, 0.0, 0.0, GreyCutReach::CellsInHost, kGreyGroundCutMargin, inHost));
    CHECK(cells.samples == 25);  // corners x 4..8, y 3..7
    CHECK(inHost.samples == 20); // x 8 lies on the face: its cells reach outside
    for (std::size_t j = 3; j <= 7; ++j) {
        CHECK(cells.grid[j * kN + 8] < g[j * kN + 8]);
        CHECK(inHost.grid[j * kN + 8] == g[j * kN + 8]);
        for (std::size_t i = 4; i <= 7; ++i) CHECK(inHost.grid[j * kN + i] == cells.grid[j * kN + i]);
    }
    for (const double x : {8.0, 8.25, 8.5, 9.0})
        for (const double y : {3.0, 5.0, 7.0}) {
            CHECK(groundAt(inHost.grid, x, y) == doctest::Approx(groundAt(g, x, y)));
        }
    CHECK(groundAt(cells.grid, 8.25, 5.0) < groundAt(g, 8.25, 5.0) - 1.0); // Cells digs there
    CHECK(groundAt(inHost.grid, 6.0, 5.0) <= 11.0 - kGreyGroundCutMargin);
    CHECK(groundAt(inHost.grid, 7.75, 5.0) > 11.0); // the wall is near the host's face: the slope stays in the room there

    rooms.plans[0].host = 1; // not among the boxes: nothing cut
    GreyGroundCuts none;
    REQUIRE(greyGroundCut(rooms, &boxes, g.data(), kN, kN, 1.0, 0.0, 0.0, GreyCutReach::CellsInHost, kGreyGroundCutMargin, none));
    CHECK(none.grid == g);
    CHECK(none.roomsCut == 0);
}
