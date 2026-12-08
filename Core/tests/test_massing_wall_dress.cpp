#include "ftcore/MassingPlan.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>

TEST_CASE("massingWallDress: invented walls dress by row, others keep their surface") {
    using namespace ftcore;

    MassingBox wall;
    wall.id = "TEST-WALL-A";
    wall.row = "TEST-GARDEN-ROW";
    wall.kind = "wall";
    wall.source = MassingSource::Invented;
    wall.sx = 4.0;
    wall.sy = 0.4;
    wall.z1 = 1.5;

    const auto checkFallback = [](const MassingBox& box) {
        const MassingWallDress dress = massingWallDress(box);
        CHECK(dress.surface == massingLookSurface(box));
        CHECK(dress.copingHeight == 0.0);
        CHECK(dress.copingOverhang == 0.0);
        CHECK(dress.plinthHeight == 0.0);
    };
    MassingBox lawn = wall;
    lawn.kind = "lawn";
    checkFallback(lawn);

    MassingBox planWall = wall;
    planWall.source = MassingSource::Plan;
    planWall.cover = true;
    checkFallback(planWall);

    MassingBox secondWall = wall;
    secondWall.id = "TEST-WALL-B";
    secondWall.sy = 0.7;
    CHECK(massingWallDress(wall).surface == massingWallDress(secondWall).surface);
    CHECK(massingLookSurface(wall) == MassingLookSurface::PoleConcrete);

    constexpr std::array surfaces{
        MassingLookSurface::PoleConcrete,
        MassingLookSurface::BuildingTile,
        MassingLookSurface::BuildingBoard,
        MassingLookSurface::BuildingA,
        MassingLookSurface::BuildingB,
    };
    std::array<int, surfaces.size()> counts{};
    for (int row = 0; row < 256; ++row) {
        wall.row = "TEST-WALL-ROW-" + std::to_string(row);
        const auto surface = massingWallDress(wall).surface;
        const auto found = std::find(surfaces.begin(), surfaces.end(), surface);
        REQUIRE(found != surfaces.end());
        ++counts[static_cast<std::size_t>(found - surfaces.begin())];
    }
    for (std::size_t i = 1; i < counts.size(); ++i) {
        CHECK(counts[i] > 0);
        CHECK(counts.front() > counts[i]);
    }

    struct Edge {
        double z0, z1;
        double sx, sy;
        double copingHeight, copingOverhang, plinthHeight;
    };
    constexpr Edge edges[] = {
        {0.25, 0.84, 4.0, 0.50, 0.0,  0.0,  0.0},  // 0.59 m high
        {0.0,  0.60, 0.50, 4.0, 0.06, 0.03, 0.0},  // 0.60 m high, 0.50 m thick
        {0.0,  0.60, 4.0, 0.51, 0.0,  0.0,  0.0},  // 0.51 m thick
        {0.0,  1.19, 4.0, 0.50, 0.06, 0.03, 0.0},
        {0.0,  1.20, 4.0, 0.50, 0.06, 0.03, 0.15},
        {0.0,  1.20, 4.0, 0.51, 0.0,  0.0,  0.15}, // Plinth is independent of thickness.
        {0.0,  0.29, 4.0, 0.50, 0.0,  0.0,  0.0},
    };
    for (const Edge& edge : edges) {
        wall.z0 = edge.z0;
        wall.z1 = edge.z1;
        wall.sx = edge.sx;
        wall.sy = edge.sy;
        CAPTURE(wall.z1 - wall.z0);
        CAPTURE(std::min(wall.sx, wall.sy));
        const MassingWallDress dress = massingWallDress(wall);
        CHECK(dress.copingHeight == edge.copingHeight);
        CHECK(dress.copingOverhang == edge.copingOverhang);
        CHECK(dress.plinthHeight == edge.plinthHeight);
    }
}
