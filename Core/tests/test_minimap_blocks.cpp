#include <doctest/doctest.h>

#include "ftcore/MiniMapBlocks.h"

#include <cmath>
#include <limits>
#include <vector>

using ftcore::MapBlock;
using ftcore::MiniMapModel;

namespace {
MapBlock block(float cx, float cy, float hx, float hy, float rot, float z0, float z1) {
    MapBlock b;
    b.cx = cx; b.cy = cy; b.hx = hx; b.hy = hy; b.rot = rot; b.z0 = z0; b.z1 = z1;
    return b;
}
} // namespace

TEST_CASE("minimap blocks: tall blocks are buildings, the area is their bounds with the margin") {
    const std::vector<MapBlock> blocks = {
        block(0.f, 0.f, 5.f, 10.f, 0.f, 0.f, 12.f),     // a house
        block(100.f, -40.f, 0.1f, 6.f, 0.f, 0.f, 3.5f), // a wall
    };
    MiniMapModel m;
    std::size_t kept = 0;
    REQUIRE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept));
    CHECK(kept == 2);
    REQUIRE(m.buildings.size() == 2);
    CHECK(m.buildings[0].cx == doctest::Approx(0.f));
    CHECK(m.buildings[0].hy == doctest::Approx(10.f));
    CHECK(m.minX == doctest::Approx(-5.f - ftcore::kMapBlockPad));
    CHECK(m.maxX == doctest::Approx(100.1f + ftcore::kMapBlockPad));
    CHECK(m.minY == doctest::Approx(-46.f - ftcore::kMapBlockPad));
    CHECK(m.maxY == doctest::Approx(10.f + ftcore::kMapBlockPad));
    CHECK(m.roads.empty());
    CHECK(m.gridW >= 1);
    CHECK(m.gridH >= 1);
    CHECK(m.grid.size() == static_cast<std::size_t>(m.gridW) * m.gridH);
}

TEST_CASE("minimap blocks: a turned block's bounds hold its corners") {
    const float quarter = 3.14159265f * 0.5f;
    const std::vector<MapBlock> blocks = {block(0.f, 0.f, 20.f, 2.f, quarter, 0.f, 10.f)};
    MiniMapModel m;
    REQUIRE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m));
    // Turned a quarter, the long side runs along y.
    CHECK(m.maxY == doctest::Approx(20.f + ftcore::kMapBlockPad).epsilon(0.001));
    CHECK(m.maxX == doctest::Approx(2.f + ftcore::kMapBlockPad).epsilon(0.001));
    CHECK(m.buildings[0].rot == doctest::Approx(quarter));
}

TEST_CASE("minimap blocks: ground, kerbs, lines and broken numbers are left off") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::vector<MapBlock> blocks = {
        block(0.f, 0.f, 2000.f, 2000.f, 0.f, -10.f, 0.f), // the ground plate, tall but huge
        block(5.f, 5.f, 4.f, 0.3f, 0.f, 0.f, 0.2f),       // a kerb
        block(5.f, 5.f, 30.f, 0.01f, 0.f, 0.f, 8.f),      // a cable
        block(nan, 5.f, 4.f, 4.f, 0.f, 0.f, 8.f),         // broken
        block(5.f, 5.f, 4.f, 4.f, 0.f, 0.f, std::numeric_limits<float>::infinity()),
    };
    for (const MapBlock& b : blocks) CHECK_FALSE(ftcore::mapBlockKept(b));
    MiniMapModel m;
    m.buildings.push_back(ftcore::MapRect{});
    std::size_t kept = 7;
    CHECK_FALSE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept));
    CHECK(kept == 0);
    CHECK(m.buildings.empty()); // emptied on failure
    CHECK_FALSE(ftcore::miniMapFromBlocks(nullptr, 0, m));
}

TEST_CASE("minimap blocks: bounds wider than the largest world are refused") {
    const std::vector<MapBlock> blocks = {
        block(-2500.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f),
        block(2500.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f),
    };
    MiniMapModel m;
    std::size_t kept = 0;
    CHECK_FALSE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept));
    CHECK(kept == 2);
    CHECK(m.buildings.empty());
}
