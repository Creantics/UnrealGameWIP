#pragma once

// A plain top-down minimap model from a level's own blocks, for a map with no baked minimap and no layout tables (the
// grey maps, an interior, a station): each block is a static mesh's oriented box in the engine frame, metres. Blocks
// tall enough to be a building or a wall (kMapBuildingMinHeight) are drawn as buildings; the area shown is their bounds
// with a margin. No roads, water, doors or names: the HUD minimap and the map screen show the layout and the player's
// mark. Header-only; no allocation beyond the model's own vectors.

#include "ftcore/MiniMap.h"

#include <cmath>
#include <cstddef>

namespace ftcore {

struct MapBlock {
    float cx = 0.f, cy = 0.f;  // centre, engine m
    float hx = 0.f, hy = 0.f;  // half sizes along the block's own axes, m
    float rot = 0.f;           // radians, from engine +x toward engine +y (the actor's yaw)
    float z0 = 0.f, z1 = 0.f;  // bottom and top, engine m
};

// The margin around the blocks' bounds (m).
inline constexpr float kMapBlockPad = 20.f;
// A block longer than this (half size, m) is ground or a sea plate, not a building.
inline constexpr float kMapBlockMaxHalf = 150.f;
// A block thinner than this (half size, m) is a cable or a line, not a wall.
inline constexpr float kMapBlockMinHalf = 0.04f;
// The widest area a block map shows (m): the largest world's square.
inline constexpr float kMapBlockMaxArea = 4200.f;
// The lookup grid's cell (m) on a block map, which has no roads to look up.
inline constexpr float kMapBlockGridCell = 16.f;

// Whether a block is drawn: tall enough, not ground-sized, not a line, all numbers finite.
inline bool mapBlockKept(const MapBlock& b) {
    const float v[] = {b.cx, b.cy, b.hx, b.hy, b.rot, b.z0, b.z1};
    for (float f : v)
        if (!std::isfinite(f)) return false;
    if (b.z1 - b.z0 < static_cast<float>(kMapBuildingMinHeight)) return false;
    if (b.hx > kMapBlockMaxHalf || b.hy > kMapBlockMaxHalf) return false;
    if (b.hx < kMapBlockMinHalf || b.hy < kMapBlockMinHalf) return false;
    return true;
}

// Fills `out` from the blocks kept (mapBlockKept); `kept`, when given, gets their count. False, with `out` emptied, when
// none is kept or their bounds are wider than kMapBlockMaxArea.
inline bool miniMapFromBlocks(const MapBlock* blocks, std::size_t count, MiniMapModel& out, std::size_t* kept = nullptr) {
    out = MiniMapModel{};
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    std::size_t n = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (!mapBlockKept(b)) continue;
        // The rotated box's own bounds.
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
    if (n == 0 || x1 - x0 > kMapBlockMaxArea || y1 - y0 > kMapBlockMaxArea) return false;
    out.minX = x0 - kMapBlockPad;
    out.minY = y0 - kMapBlockPad;
    out.maxX = x1 + kMapBlockPad;
    out.maxY = y1 + kMapBlockPad;
    out.buildings.reserve(n);
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (mapBlockKept(b)) out.buildings.push_back(MapRect{b.cx, b.cy, b.hx, b.hy, b.rot});
    }
    // No roads: the lookup grid only has to exist, so its cells are coarse.
    mapBuildGrid(out, kMapBlockGridCell);
    return true;
}

} // namespace ftcore
