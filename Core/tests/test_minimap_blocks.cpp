#include <doctest/doctest.h>

#include "ftcore/MiniMapBlocks.h"

#include <cmath>
#include <cstdint>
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

// miniMapFromBlocks as it was before the median window: blocks whose bounds fit must still give this model.
bool oldMiniMapFromBlocks(const MapBlock* blocks, std::size_t count, MiniMapModel& out, std::size_t* kept = nullptr) {
    out = MiniMapModel{};
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (!ftcore::mapBlockKept(b)) continue;
        const float c = std::fabs(std::cos(b.rot)), s = std::fabs(std::sin(b.rot));
        const float ex = b.hx * c + b.hy * s, ey = b.hx * s + b.hy * c;
        if (n == 0) {
            x0 = b.cx - ex; x1 = b.cx + ex; y0 = b.cy - ey; y1 = b.cy + ey;
        } else {
            x0 = std::fmin(x0, b.cx - ex); x1 = std::fmax(x1, b.cx + ex);
            y0 = std::fmin(y0, b.cy - ey); y1 = std::fmax(y1, b.cy + ey);
        }
        ++n;
    }
    if (kept) *kept = n;
    if (n == 0 || x1 - x0 > ftcore::kMapBlockMaxArea || y1 - y0 > ftcore::kMapBlockMaxArea) return false;
    out.minX = x0 - ftcore::kMapBlockPad;
    out.minY = y0 - ftcore::kMapBlockPad;
    out.maxX = x1 + ftcore::kMapBlockPad;
    out.maxY = y1 + ftcore::kMapBlockPad;
    out.buildings.reserve(n);
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (ftcore::mapBlockKept(b)) out.buildings.push_back(ftcore::MapRect{b.cx, b.cy, b.hx, b.hy, b.rot});
    }
    ftcore::mapBuildGrid(out, ftcore::kMapBlockGridCell);
    return true;
}

void checkSameModel(const MiniMapModel& a, const MiniMapModel& b) {
    CHECK(a.minX == b.minX);
    CHECK(a.minY == b.minY);
    CHECK(a.maxX == b.maxX);
    CHECK(a.maxY == b.maxY);
    REQUIRE(a.buildings.size() == b.buildings.size());
    for (std::size_t i = 0; i < a.buildings.size(); ++i) {
        CHECK(a.buildings[i].cx == b.buildings[i].cx);
        CHECK(a.buildings[i].cy == b.buildings[i].cy);
        CHECK(a.buildings[i].hx == b.buildings[i].hx);
        CHECK(a.buildings[i].hy == b.buildings[i].hy);
        CHECK(a.buildings[i].rot == b.buildings[i].rot);
    }
    CHECK(a.gridCell == b.gridCell);
    CHECK(a.gridW == b.gridW);
    CHECK(a.gridH == b.gridH);
    CHECK(a.grid == b.grid);
    std::vector<std::uint8_t> sa, sb;
    ftcore::saveMiniMap(a, sa);
    ftcore::saveMiniMap(b, sb);
    CHECK(sa == sb);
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

TEST_CASE("minimap blocks: bounds wider than the largest world with no block inside the median window are refused") {
    const std::vector<MapBlock> blocks = {
        block(-2500.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f),
        block(2500.f, 0.f, 10.f, 10.f, 0.f, 0.f, 10.f),
    };
    MiniMapModel m;
    std::size_t kept = 7, left = 7;
    // The median of two is their middle, 0: the window reaches 2100 each way and holds neither.
    CHECK_FALSE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept, &left));
    CHECK(kept == 0);
    CHECK(left == 2);
    CHECK(m.buildings.empty());
}

TEST_CASE("minimap blocks: wide bounds are cut to the largest world's square about the blocks' median") {
    std::vector<MapBlock> blocks;
    // A town: 11 x 11 blocks, 100 m apart, about the origin.
    for (int i = -5; i <= 5; ++i)
        for (int j = -5; j <= 5; ++j) blocks.push_back(block(i * 100.f, j * 100.f, 10.f, 10.f, 0.f, 0.f, 12.f));
    // Four blocks well inside the window, 1500 m out: drawn.
    for (const float d : {-1500.f, 1500.f}) {
        blocks.push_back(block(d, 0.f, 10.f, 10.f, 0.f, 0.f, 30.f));
        blocks.push_back(block(0.f, d, 10.f, 10.f, 0.f, 0.f, 30.f));
    }
    // Eight far blocks, 2400 m or more out on some axis: left out.
    for (const float d : {-2500.f, 2500.f}) {
        blocks.push_back(block(d, 0.f, 10.f, 10.f, 0.f, 0.f, 40.f));
        blocks.push_back(block(0.f, d, 10.f, 10.f, 0.f, 0.f, 40.f));
    }
    for (const float dx : {-2400.f, 2400.f})
        for (const float dy : {-2400.f, 2400.f}) blocks.push_back(block(dx, dy, 10.f, 10.f, 0.f, 0.f, 40.f));
    // A block whose centre is inside the window but whose side crosses its edge (2095 + 10 > 2100): left out.
    blocks.push_back(block(2095.f, 0.f, 10.f, 10.f, 0.f, 0.f, 20.f));
    // Ground and a cable: not kept at all, so not counted as left out.
    blocks.push_back(block(0.f, 0.f, 2000.f, 2000.f, 0.f, -10.f, 0.f));
    blocks.push_back(block(5.f, 5.f, 30.f, 0.01f, 0.f, 0.f, 8.f));

    const ftcore::MapBlockWindow w = ftcore::mapBlockMedianWindow(blocks.data(), blocks.size(), 134);
    CHECK(w.x0 == doctest::Approx(-0.5f * ftcore::kMapBlockMaxArea));
    CHECK(w.x1 == doctest::Approx(0.5f * ftcore::kMapBlockMaxArea));
    CHECK(w.y0 == doctest::Approx(-0.5f * ftcore::kMapBlockMaxArea));
    CHECK(w.y1 == doctest::Approx(0.5f * ftcore::kMapBlockMaxArea));

    MiniMapModel m;
    std::size_t kept = 0, left = 0;
    REQUIRE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept, &left));
    CHECK(kept == 125);
    CHECK(left == 9);
    CHECK(m.buildings.size() == 125);
    CHECK(m.minX == doctest::Approx(-1510.f - ftcore::kMapBlockPad));
    CHECK(m.maxX == doctest::Approx(1510.f + ftcore::kMapBlockPad));
    CHECK(m.minY == doctest::Approx(-1510.f - ftcore::kMapBlockPad));
    CHECK(m.maxY == doctest::Approx(1510.f + ftcore::kMapBlockPad));
    for (const ftcore::MapRect& r : m.buildings) {
        CHECK(std::fabs(r.cx) <= 1500.f);
        CHECK(std::fabs(r.cy) <= 1500.f);
    }
    CHECK(m.gridW >= 1);
    CHECK(m.grid.size() == static_cast<std::size_t>(m.gridW) * m.gridH);
}

TEST_CASE("minimap blocks: the window follows the blocks' median, not the bounds' middle") {
    std::vector<MapBlock> blocks;
    for (int i = 0; i < 9; ++i) blocks.push_back(block(10000.f + i * 10.f, 5000.f, 2.f, 2.f, 0.f, 0.f, 6.f));
    blocks.push_back(block(0.f, 0.f, 2.f, 2.f, 0.f, 0.f, 6.f));
    blocks.push_back(block(-3000.f, 0.f, 2.f, 2.f, 0.f, 0.f, 6.f));
    MiniMapModel m;
    std::size_t kept = 0, left = 0;
    REQUIRE(ftcore::miniMapFromBlocks(blocks.data(), blocks.size(), m, &kept, &left));
    CHECK(kept == 9);
    CHECK(left == 2);
    CHECK(m.minX == doctest::Approx(9998.f - ftcore::kMapBlockPad));
    CHECK(m.maxX == doctest::Approx(10082.f + ftcore::kMapBlockPad));
    CHECK(m.minY == doctest::Approx(4998.f - ftcore::kMapBlockPad));
}

TEST_CASE("minimap blocks: blocks that fit give the same model as before the window, to the byte") {
    std::vector<MapBlock> blocks;
    // Turned and plain blocks across 4000 m, with ground and a cable left off as before.
    for (int i = 0; i < 40; ++i) {
        const float x = -2000.f + static_cast<float>(i) * 99.7f + 10.f;
        const float y = 1500.f - static_cast<float>(i % 7) * 431.3f;
        blocks.push_back(block(x, y, 4.f + static_cast<float>(i % 5), 9.5f, 0.37f * static_cast<float>(i), 0.f,
                               3.f + static_cast<float>(i % 9)));
    }
    blocks.push_back(block(0.f, 0.f, 2000.f, 2000.f, 0.f, -10.f, 0.f));
    blocks.push_back(block(5.f, 5.f, 30.f, 0.01f, 0.f, 0.f, 8.f));
    // And a set exactly as wide as the largest world (2090 + 10 each way): not wider, so the plain path.
    const std::vector<MapBlock> edge = {
        block(-2090.f, -2090.f, 10.f, 10.f, 0.f, 0.f, 10.f),
        block(2090.f, 2090.f, 10.f, 10.f, 0.f, 0.f, 10.f),
        block(30.f, -40.f, 25.f, 6.f, 1.1f, 0.f, 14.f),
    };
    const std::vector<MapBlock>* const sets[] = {&blocks, &edge};
    for (const std::vector<MapBlock>* set : sets) {
        MiniMapModel now, before;
        std::size_t keptNow = 0, keptBefore = 0, left = 7;
        const bool okNow = ftcore::miniMapFromBlocks(set->data(), set->size(), now, &keptNow, &left);
        const bool okBefore = oldMiniMapFromBlocks(set->data(), set->size(), before, &keptBefore);
        REQUIRE(okNow);
        REQUIRE(okBefore);
        CHECK(keptNow == keptBefore);
        CHECK(left == 0);
        checkSameModel(now, before);
    }
}
