#pragma once

// A plain top-down minimap model from a level's own blocks, for a map with no baked minimap and no layout tables (the
// grey maps, an interior, a station): each block is a static mesh's oriented box in the engine frame, metres. Blocks
// tall enough to be a building or a wall (kMapBuildingMinHeight) are drawn as buildings; the area shown is their bounds
// with a margin. No roads, water, doors or names: the HUD minimap and the map screen show the layout and the player's
// mark. When the blocks kept reach wider than the largest world, the map is cut to that world's square about their
// median (miniMapFromBlocks). Header-only; run once when a map is drawn, not per frame: no allocation beyond the
// model's own vectors, but for the two lists of centres the median is taken from when the blocks are cut.

#include "ftcore/MiniMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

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

// A block's rotated box's own half extents along engine x and y (m).
inline void mapBlockExtent(const MapBlock& b, float& ex, float& ey) {
    const float c = std::fabs(std::cos(b.rot)), s = std::fabs(std::sin(b.rot));
    ex = b.hx * c + b.hy * s;
    ey = b.hx * s + b.hy * c;
}

// The square a block set wider than kMapBlockMaxArea is cut to (engine m): kMapBlockMaxArea across, centred on the
// median of the kept blocks' centres, x and y apart (an even count: the mean of the middle two).
struct MapBlockWindow {
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
};

// Whether a block's rotated box lies wholly inside the window (its edge counts as inside).
inline bool mapBlockInWindow(const MapBlock& b, const MapBlockWindow& w) {
    float ex = 0.f, ey = 0.f;
    mapBlockExtent(b, ex, ey);
    return b.cx - ex >= w.x0 && b.cx + ex <= w.x1 && b.cy - ey >= w.y0 && b.cy + ey <= w.y1;
}

namespace map_block_detail {

inline float median(std::vector<float>& v) {
    const std::size_t mid = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid), v.end());
    const float upper = v[mid];
    if (v.size() % 2 != 0) return upper;
    const float lower = *std::max_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(mid));
    return lower + (upper - lower) * 0.5f;
}

} // namespace map_block_detail

// The window about the median of the kept blocks' centres (`n` of them, n > 0).
inline MapBlockWindow mapBlockMedianWindow(const MapBlock* blocks, std::size_t count, std::size_t n) {
    std::vector<float> xs, ys;
    xs.reserve(n);
    ys.reserve(n);
    for (std::size_t i = 0; i < count; ++i) {
        if (!mapBlockKept(blocks[i])) continue;
        xs.push_back(blocks[i].cx);
        ys.push_back(blocks[i].cy);
    }
    MapBlockWindow w;
    if (xs.empty()) return w;
    const float mx = map_block_detail::median(xs), my = map_block_detail::median(ys);
    const float half = kMapBlockMaxArea * 0.5f;
    w.x0 = mx - half;
    w.x1 = mx + half;
    w.y0 = my - half;
    w.y1 = my + half;
    return w;
}

namespace map_block_detail {

// miniMapFromBlocks for kept blocks (n of them) whose bounds are wider than kMapBlockMaxArea: the same model from the
// kept blocks wholly inside the median window. `out` is already empty.
inline bool windowed(const MapBlock* blocks, std::size_t count, std::size_t n, MiniMapModel& out, std::size_t* kept,
                     std::size_t* leftOut) {
    const MapBlockWindow w = mapBlockMedianWindow(blocks, count, n);
    float x0 = 0.f, y0 = 0.f, x1 = 0.f, y1 = 0.f;
    std::size_t inside = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (!mapBlockKept(b) || !mapBlockInWindow(b, w)) continue;
        float ex = 0.f, ey = 0.f;
        mapBlockExtent(b, ex, ey);
        if (inside == 0) {
            x0 = b.cx - ex; x1 = b.cx + ex; y0 = b.cy - ey; y1 = b.cy + ey;
        } else {
            x0 = std::fmin(x0, b.cx - ex); x1 = std::fmax(x1, b.cx + ex);
            y0 = std::fmin(y0, b.cy - ey); y1 = std::fmax(y1, b.cy + ey);
        }
        ++inside;
    }
    if (kept) *kept = inside;
    if (leftOut) *leftOut = n - inside;
    if (inside == 0) return false;
    out.minX = x0 - kMapBlockPad;
    out.minY = y0 - kMapBlockPad;
    out.maxX = x1 + kMapBlockPad;
    out.maxY = y1 + kMapBlockPad;
    out.buildings.reserve(inside);
    for (std::size_t i = 0; i < count; ++i) {
        const MapBlock& b = blocks[i];
        if (mapBlockKept(b) && mapBlockInWindow(b, w)) out.buildings.push_back(MapRect{b.cx, b.cy, b.hx, b.hy, b.rot});
    }
    mapBuildGrid(out, kMapBlockGridCell);
    return true;
}

} // namespace map_block_detail

// Fills `out` from the blocks kept (mapBlockKept); `kept`, when given, gets the count drawn. False, with `out` emptied,
// when none is kept. When the kept blocks' bounds are wider than kMapBlockMaxArea, only those wholly inside the median
// window (mapBlockMedianWindow) are drawn; `leftOut`, when given, gets how many kept blocks that leaves out (0 when the
// bounds fit), and the call is false, `out` emptied, when none is inside. Bounds that fit take the plain path unchanged.
inline bool miniMapFromBlocks(const MapBlock* blocks, std::size_t count, MiniMapModel& out, std::size_t* kept = nullptr,
                              std::size_t* leftOut = nullptr) {
    out = MiniMapModel{};
    if (leftOut) *leftOut = 0;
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
    if (n == 0) return false;
    if (x1 - x0 > kMapBlockMaxArea || y1 - y0 > kMapBlockMaxArea)
        return map_block_detail::windowed(blocks, count, n, out, kept, leftOut);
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
