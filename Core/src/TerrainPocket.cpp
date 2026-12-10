#include "ftcore/TerrainPocket.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace ftcore {

namespace {

constexpr double kTpPi = 3.14159265358979323846;
constexpr std::uint8_t kStand = 1; // standable
constexpr std::uint8_t kNode = 2;  // in play and not squeezed
constexpr std::uint8_t kBoxTop = 4;
constexpr std::uint8_t kFwd = 8;   // reached from an anchor
constexpr std::uint8_t kBack = 16; // reaches an anchor
// A cell the lead slides on: a neighbour no more than this (m) higher is still a move (across the slope, or off its foot).
constexpr double kSlideLevel = 0.01;
// A pocket within this (m) of an exempt rect's sides counts as inside it.
constexpr double kExemptSlack = 0.5;
// A stair takes at most this many steps.
constexpr int kStairStepsMax = 80;
constexpr std::uint8_t kSeen = 32; // taken into a pocket group
constexpr std::size_t kMaxCells = 100000000;
constexpr double kNearBox = 1.0;

double groundAt(const MassingGround& g, double x, double y) {
    return massingGroundAt(g.grid, g.samplesX, g.samplesY, g.spacing, g.originX, g.originY, x, y);
}

// A box in its own axes, for the cells under it.
struct BoxFrame {
    const MassingBox* box = nullptr;
    double c = 1.0, s = 0.0;
    double hx = 0.0, hy = 0.0; // plan half extents of its footprint's bounds
    double bottomMin = 0.0;
    double nz = 1.0;
};

BoxFrame frameOf(const MassingBox& b) {
    BoxFrame f;
    f.box = &b;
    const double a = b.rot * kTpPi / 180.0;
    f.c = std::cos(a);
    f.s = std::sin(a);
    f.hx = 0.5 * (std::fabs(f.c) * b.sx + std::fabs(f.s) * b.sy);
    f.hy = 0.5 * (std::fabs(f.s) * b.sx + std::fabs(f.c) * b.sy);
    if (b.sloped) {
        const double lo = std::min(b.slopeFrom, b.slopeTo);
        f.bottomMin = b.slopeThick > 0.0 ? lo - b.slopeThick : b.z0;
        const double g = b.sx > 0.0 ? (b.slopeTo - b.slopeFrom) / b.sx : 0.0;
        f.nz = 1.0 / std::sqrt(1.0 + g * g);
    } else {
        f.bottomMin = b.z0 - 0.5 * (std::fabs(b.riseU) * b.sx + std::fabs(b.riseW) * b.sy);
        f.nz = 1.0 / std::sqrt(1.0 + b.riseU * b.riseU + b.riseW * b.riseW);
    }
    return f;
}

// The box's solid over a plan point (massingCorners' shape, read at the point): false outside its footprint.
bool solidAt(const BoxFrame& f, double x, double y, double& bottom, double& top) {
    const MassingBox& b = *f.box;
    const double dx = x - b.cx, dy = y - b.cy;
    const double u = dx * f.c + dy * f.s, w = -dx * f.s + dy * f.c;
    if (std::fabs(u) > b.sx * 0.5 || std::fabs(w) > b.sy * 0.5) return false;
    if (b.sloped) {
        const double zt = b.slopeFrom + (b.slopeTo - b.slopeFrom) * (u / b.sx + 0.5);
        top = zt;
        bottom = b.slopeThick > 0.0 ? zt - b.slopeThick : b.z0;
    } else {
        const double lift = b.riseU * u + b.riseW * w;
        bottom = b.z0 + lift;
        top = b.z0 + std::max(b.z1 - b.z0, kMassingMinHeight) + lift;
    }
    return true;
}

bool usable(const MassingBox& b) {
    return b.sx > 0.0 && b.sy > 0.0 && std::isfinite(b.sx) && std::isfinite(b.sy) && std::isfinite(b.cx) && std::isfinite(b.cy) &&
           std::isfinite(b.rot);
}

// The boxes by bucket, for the points the skirts test.
struct BoxBuckets {
    double x0 = 0.0, y0 = 0.0, size = 8.0;
    std::size_t nx = 0, ny = 0;
    std::vector<std::vector<std::uint32_t>> cells;
    std::vector<BoxFrame> frames;

    void build(const std::vector<MassingBox>& boxes, const std::vector<bool>& include, const PocketRect& r) {
        x0 = r.minX;
        y0 = r.minY;
        nx = static_cast<std::size_t>(std::max(1.0, std::ceil((r.maxX - r.minX) / size)));
        ny = static_cast<std::size_t>(std::max(1.0, std::ceil((r.maxY - r.minY) / size)));
        cells.assign(nx * ny, {});
        frames.resize(boxes.size());
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            frames[i] = frameOf(boxes[i]);
            if (i >= include.size() || !include[i] || !usable(boxes[i])) continue;
            const BoxFrame& f = frames[i];
            const long i0 = std::max(0L, static_cast<long>(std::floor((boxes[i].cx - f.hx - x0) / size)));
            const long i1 = std::min(static_cast<long>(nx) - 1, static_cast<long>(std::floor((boxes[i].cx + f.hx - x0) / size)));
            const long j0 = std::max(0L, static_cast<long>(std::floor((boxes[i].cy - f.hy - y0) / size)));
            const long j1 = std::min(static_cast<long>(ny) - 1, static_cast<long>(std::floor((boxes[i].cy + f.hy - y0) / size)));
            for (long j = j0; j <= j1; ++j)
                for (long k = i0; k <= i1; ++k)
                    cells[static_cast<std::size_t>(j) * nx + static_cast<std::size_t>(k)].push_back(static_cast<std::uint32_t>(i));
        }
    }
    const std::vector<std::uint32_t>* at(double x, double y) const {
        const double fi = std::floor((x - x0) / size), fj = std::floor((y - y0) / size);
        if (fi < 0.0 || fj < 0.0 || fi >= static_cast<double>(nx) || fj >= static_cast<double>(ny)) return nullptr;
        return &cells[static_cast<std::size_t>(fj) * nx + static_cast<std::size_t>(fi)];
    }
};

// The check's grid and its groups.
struct Grid {
    std::size_t nx = 0, ny = 0;
    double x0 = 0.0, y0 = 0.0, cell = 0.5;
    std::vector<float> floor;
    std::vector<std::uint8_t> flags;
    std::vector<std::uint32_t> queue;
    std::vector<std::vector<std::uint32_t>> groups; // each pocket's cells, in the report's order

    double cx(std::size_t i) const { return x0 + (static_cast<double>(i) + 0.5) * cell; }
    double cy(std::size_t j) const { return y0 + (static_cast<double>(j) + 0.5) * cell; }
};

bool buildGrid(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
               const PocketRect& rect, const PocketSpec& spec, Grid& g, std::string* error) {
    const double w = rect.maxX - rect.minX, h = rect.maxY - rect.minY;
    if (!(spec.cell > 0.0) || !(w > 0.0) || !(h > 0.0) || !std::isfinite(w) || !std::isfinite(h)) {
        if (error) *error = "the pocket rect has no area";
        return false;
    }
    const double nxD = std::ceil(w / spec.cell), nyD = std::ceil(h / spec.cell);
    if (nxD * nyD > static_cast<double>(kMaxCells)) {
        if (error) *error = "the pocket rect is over 100 million cells";
        return false;
    }
    g.nx = static_cast<std::size_t>(nxD);
    g.ny = static_cast<std::size_t>(nyD);
    g.x0 = rect.minX;
    g.y0 = rect.minY;
    g.cell = spec.cell;
    const std::size_t n = g.nx * g.ny;
    g.floor.assign(n, 0.0f);
    g.flags.assign(n, 0);
    g.groups.clear();
    for (std::size_t j = 0; j < g.ny; ++j)
        for (std::size_t i = 0; i < g.nx; ++i) g.floor[j * g.nx + i] = static_cast<float>(groundAt(ground, g.cx(i), g.cy(j)));
    // The ground's slope from the cells either side.
    for (std::size_t j = 0; j < g.ny; ++j) {
        for (std::size_t i = 0; i < g.nx; ++i) {
            const std::size_t iw = i > 0 ? i - 1 : i, ie = i + 1 < g.nx ? i + 1 : i;
            const std::size_t js = j > 0 ? j - 1 : j, jn = j + 1 < g.ny ? j + 1 : j;
            const double gx = (static_cast<double>(g.floor[j * g.nx + ie]) - g.floor[j * g.nx + iw]) /
                              (static_cast<double>(ie - iw) * g.cell + (ie == iw ? 1.0 : 0.0));
            const double gy = (static_cast<double>(g.floor[jn * g.nx + i]) - g.floor[js * g.nx + i]) /
                              (static_cast<double>(jn - js) * g.cell + (jn == js ? 1.0 : 0.0));
            if (1.0 / std::sqrt(1.0 + gx * gx + gy * gy) >= spec.walkableZ) g.flags[j * g.nx + i] = kStand;
        }
    }
    // The boxes, lowest bottom first.
    std::vector<BoxFrame> frames;
    for (std::size_t i = 0; i < boxes.size() && i < include.size(); ++i)
        if (include[i] && usable(boxes[i])) frames.push_back(frameOf(boxes[i]));
    std::sort(frames.begin(), frames.end(), [](const BoxFrame& a, const BoxFrame& b) { return a.bottomMin < b.bottomMin; });
    for (const BoxFrame& f : frames) {
        const MassingBox& b = *f.box;
        const double fi0 = std::ceil((b.cx - f.hx - g.x0) / g.cell - 0.5), fi1 = std::floor((b.cx + f.hx - g.x0) / g.cell - 0.5);
        const double fj0 = std::ceil((b.cy - f.hy - g.y0) / g.cell - 0.5), fj1 = std::floor((b.cy + f.hy - g.y0) / g.cell - 0.5);
        if (fi1 < 0.0 || fj1 < 0.0 || fi0 >= static_cast<double>(g.nx) || fj0 >= static_cast<double>(g.ny)) continue;
        const std::size_t i0 = static_cast<std::size_t>(std::max(0.0, fi0)), j0 = static_cast<std::size_t>(std::max(0.0, fj0));
        const std::size_t i1 = std::min(g.nx - 1, static_cast<std::size_t>(fi1)), j1 = std::min(g.ny - 1, static_cast<std::size_t>(fj1));
        const bool flatTop = f.nz >= spec.walkableZ;
        for (std::size_t j = j0; j <= j1; ++j) {
            for (std::size_t i = i0; i <= i1; ++i) {
                double bottom = 0.0, top = 0.0;
                if (!solidAt(f, g.cx(i), g.cy(j), bottom, top)) continue;
                const std::size_t k = j * g.nx + i;
                const double fl = g.floor[k];
                if (top > fl && bottom < fl + spec.capsuleHeight) {
                    g.floor[k] = static_cast<float>(top);
                    g.flags[k] = static_cast<std::uint8_t>(kBoxTop | (flatTop ? kStand : 0));
                }
            }
        }
    }
    // In play: not water, not squeezed.
    const auto wall = [&](std::size_t k, std::size_t m) { return g.floor[m] > g.floor[k] + spec.maxStep; };
    for (std::size_t j = 0; j < g.ny; ++j) {
        for (std::size_t i = 0; i < g.nx; ++i) {
            const std::size_t k = j * g.nx + i;
            if (g.floor[k] < spec.seaLevel) continue;
            const bool squeezeX = i > 0 && i + 1 < g.nx && wall(k, k - 1) && wall(k, k + 1);
            const bool squeezeY = j > 0 && j + 1 < g.ny && wall(k, k - g.nx) && wall(k, k + g.nx);
            if (!squeezeX && !squeezeY) g.flags[k] |= kNode;
        }
    }
    return true;
}

// Whether the lead moves from cell a to its side neighbour b.
inline bool canMove(const Grid& g, const PocketSpec& spec, std::size_t a, std::size_t b) {
    const std::uint8_t fa = g.flags[a], fb = g.flags[b];
    if (!(fa & kNode) || !(fb & kNode)) return false;
    const double dz = static_cast<double>(g.floor[b]) - g.floor[a];
    if (!(fa & kStand)) return dz <= kSlideLevel; // sliding: down, or along the slope (not up it)
    if (dz <= kPocketFlatRise) return true;
    if (!(fb & kStand)) return false;
    if (dz <= spec.maxStep) return true;
    return spec.jumpRise > spec.maxStep && dz <= spec.jumpRise;
}

template <typename F>
inline void eachSide(const Grid& g, std::size_t k, F&& f) {
    const std::size_t i = k % g.nx, j = k / g.nx;
    if (i > 0) f(k - 1);
    if (i + 1 < g.nx) f(k + 1);
    if (j > 0) f(k - g.nx);
    if (j + 1 < g.ny) f(k + g.nx);
}

void analyse(const MassingGround& ground, const std::vector<MassingBox>& boxes, const PocketSpec& spec,
             const std::vector<PocketPoint>& anchors, Grid& g, PocketReport& out) {
    (void)ground;
    out = PocketReport{};
    out.cellsX = g.nx;
    out.cellsY = g.ny;
    const std::size_t n = g.nx * g.ny;
    std::vector<std::uint32_t>& q = g.queue;
    q.clear();
    q.reserve(std::min<std::size_t>(n, 1u << 22));
    // The ways out: standable cells on the edge, and the cells under the points. The ways in: the points (the edge too
    // when there are none).
    std::vector<std::uint32_t> seeds, ins;
    const auto seed = [&](std::size_t k) {
        if ((g.flags[k] & kNode) && (g.flags[k] & kStand)) seeds.push_back(static_cast<std::uint32_t>(k));
    };
    for (std::size_t i = 0; i < g.nx; ++i) {
        seed(i);
        seed((g.ny - 1) * g.nx + i);
    }
    for (std::size_t j = 1; j + 1 < g.ny; ++j) {
        seed(j * g.nx);
        seed(j * g.nx + g.nx - 1);
    }
    for (const PocketPoint& p : anchors) {
        const double fi = std::floor((p.x - g.x0) / g.cell), fj = std::floor((p.y - g.y0) / g.cell);
        if (fi < 0.0 || fj < 0.0 || fi >= static_cast<double>(g.nx) || fj >= static_cast<double>(g.ny)) continue;
        const std::size_t k = static_cast<std::size_t>(fj) * g.nx + static_cast<std::size_t>(fi);
        if (g.flags[k] & kNode) ins.push_back(static_cast<std::uint32_t>(k));
    }
    if (ins.empty()) ins = seeds;
    seeds.insert(seeds.end(), ins.begin(), ins.end());
    for (std::size_t k = 0; k < n; ++k)
        if (g.flags[k] & kNode) ++out.inPlay;
    // Forward: where the lead gets to.
    for (const std::uint32_t s : ins) {
        if (g.flags[s] & kFwd) continue;
        g.flags[s] |= kFwd;
        q.push_back(s);
    }
    for (std::size_t h = 0; h < q.size(); ++h) {
        const std::size_t a = q[h];
        eachSide(g, a, [&](std::size_t b) {
            if (!(g.flags[b] & kFwd) && canMove(g, spec, a, b)) {
                g.flags[b] |= kFwd;
                q.push_back(static_cast<std::uint32_t>(b));
            }
        });
    }
    out.reached = q.size();
    // Backward: where the lead gets back to an anchor from.
    q.clear();
    for (const std::uint32_t s : seeds) {
        if (g.flags[s] & kBack) continue;
        g.flags[s] |= kBack;
        q.push_back(s);
    }
    // The sea is a way out too: a cell beside water drops into it.
    for (std::size_t k = 0; k < n; ++k) {
        if (!(g.flags[k] & kNode) || (g.flags[k] & kBack)) continue;
        bool wet = false;
        eachSide(g, k, [&](std::size_t m) { wet = wet || g.floor[m] < spec.seaLevel; });
        if (!wet) continue;
        g.flags[k] |= kBack;
        q.push_back(static_cast<std::uint32_t>(k));
    }
    for (std::size_t h = 0; h < q.size(); ++h) {
        const std::size_t b = q[h];
        eachSide(g, b, [&](std::size_t a) {
            if (!(g.flags[a] & kBack) && canMove(g, spec, a, b)) {
                g.flags[a] |= kBack;
                q.push_back(static_cast<std::uint32_t>(a));
            }
        });
    }
    // The pockets: reached, not reaching back, side-connected.
    std::vector<BoxFrame> buildings;
    for (const MassingBox& b : boxes)
        if (pocketBuilding(b)) buildings.push_back(frameOf(b));
    std::vector<std::uint16_t> dist;
    for (std::size_t k0 = 0; k0 < n; ++k0) {
        const std::uint8_t f0 = g.flags[k0];
        if (!(f0 & kFwd) || (f0 & kBack) || (f0 & kSeen)) continue;
        std::vector<std::uint32_t> cells;
        cells.push_back(static_cast<std::uint32_t>(k0));
        g.flags[k0] |= kSeen;
        for (std::size_t h = 0; h < cells.size(); ++h) {
            eachSide(g, cells[h], [&](std::size_t m) {
                const std::uint8_t fm = g.flags[m];
                if ((fm & kFwd) && !(fm & kBack) && !(fm & kSeen)) {
                    g.flags[m] |= kSeen;
                    cells.push_back(static_cast<std::uint32_t>(m));
                }
            });
        }
        Pocket p;
        p.cells = cells.size();
        p.area = static_cast<double>(cells.size()) * g.cell * g.cell;
        p.minX = p.minY = std::numeric_limits<double>::max();
        p.maxX = p.maxY = std::numeric_limits<double>::lowest();
        p.floorMin = std::numeric_limits<double>::max();
        double sx = 0.0, sy = 0.0;
        for (const std::uint32_t k : cells) {
            const double x = g.cx(k % g.nx), y = g.cy(k / g.nx);
            sx += x;
            sy += y;
            p.minX = std::min(p.minX, x - 0.5 * g.cell);
            p.maxX = std::max(p.maxX, x + 0.5 * g.cell);
            p.minY = std::min(p.minY, y - 0.5 * g.cell);
            p.maxY = std::max(p.maxY, y + 0.5 * g.cell);
            p.floorMin = std::min(p.floorMin, static_cast<double>(g.floor[k]));
            eachSide(g, k, [&](std::size_t m) {
                if ((g.flags[m] & kBack) && (g.flags[m] & kNode)) {
                    const double fm = g.floor[m];
                    if (!p.hasSpill || fm < p.spill) p.spill = fm;
                    p.hasSpill = true;
                }
            });
        }
        p.cx = sx / static_cast<double>(cells.size());
        p.cy = sy / static_cast<double>(cells.size());
        // Its width: twice its floor's deepest cell's steps in from the floor's edge (city block, a cell a step); its
        // floor, the cells the lead stands on (all of them when it stands on none: a slide).
        {
            std::vector<std::uint32_t> local; // indices into sorted, by distance
            std::vector<std::uint32_t> sorted;
            for (const std::uint32_t k : cells)
                if (g.flags[k] & kStand) sorted.push_back(k);
            if (sorted.empty()) sorted = cells;
            std::sort(sorted.begin(), sorted.end());
            dist.assign(sorted.size(), 0);
            const auto indexOf = [&](std::size_t m) -> std::size_t {
                const auto it = std::lower_bound(sorted.begin(), sorted.end(), static_cast<std::uint32_t>(m));
                return (it != sorted.end() && *it == m) ? static_cast<std::size_t>(it - sorted.begin()) : sorted.size();
            };
            for (std::size_t s = 0; s < sorted.size(); ++s) {
                const std::size_t k = sorted[s], i = k % g.nx, j = k / g.nx;
                const bool edge = i == 0 || j == 0 || i + 1 == g.nx || j + 1 == g.ny || indexOf(k - 1) == sorted.size() ||
                                  indexOf(k + 1) == sorted.size() || indexOf(k - g.nx) == sorted.size() ||
                                  indexOf(k + g.nx) == sorted.size();
                if (edge) {
                    dist[s] = 1;
                    local.push_back(static_cast<std::uint32_t>(s));
                }
            }
            std::uint16_t deepest = local.empty() ? 0 : 1;
            for (std::size_t h = 0; h < local.size(); ++h) {
                const std::size_t s = local[h];
                eachSide(g, sorted[s], [&](std::size_t m) {
                    const std::size_t t = indexOf(m);
                    if (t < sorted.size() && dist[t] == 0) {
                        dist[t] = static_cast<std::uint16_t>(std::min<int>(dist[s] + 1, 65535));
                        deepest = std::max(deepest, dist[t]);
                        local.push_back(static_cast<std::uint32_t>(t));
                    }
                });
            }
            p.width = 2.0 * static_cast<double>(deepest) * g.cell;
        }
        // A building within kNearBox of it.
        for (std::size_t bi = 0; bi < buildings.size() && p.nearBox < 0; ++bi) {
            const BoxFrame& f = buildings[bi];
            const MassingBox& b = *f.box;
            if (b.cx + f.hx < p.minX - kNearBox || b.cx - f.hx > p.maxX + kNearBox || b.cy + f.hy < p.minY - kNearBox ||
                b.cy - f.hy > p.maxY + kNearBox)
                continue;
            const std::size_t step = std::max<std::size_t>(1, cells.size() / 4000);
            for (std::size_t c = 0; c < cells.size(); c += step) {
                const std::size_t k = cells[c];
                if (massingFootprintGap(b, g.cx(k % g.nx), g.cy(k / g.nx)) <= kNearBox) {
                    p.nearBox = static_cast<int>(f.box - boxes.data());
                    break;
                }
            }
        }
        // An exempt rect holding all of it: not reported.
        bool exempt = false;
        for (const PocketRect& r : spec.exempt)
            exempt = exempt || (p.minX >= r.minX - kExemptSlack && p.maxX <= r.maxX + kExemptSlack && p.minY >= r.minY - kExemptSlack &&
                                p.maxY <= r.maxY + kExemptSlack);
        if (exempt) {
            ++out.exempted;
            continue;
        }
        out.pocketCells += cells.size();
        out.pockets.push_back(p);
        g.groups.push_back(std::move(cells));
    }
    // Largest first (the groups kept in the same order).
    std::vector<std::size_t> order(out.pockets.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return out.pockets[a].cells > out.pockets[b].cells; });
    std::vector<Pocket> pockets;
    std::vector<std::vector<std::uint32_t>> groups;
    pockets.reserve(order.size());
    groups.reserve(order.size());
    for (const std::size_t i : order) {
        pockets.push_back(out.pockets[i]);
        groups.push_back(std::move(g.groups[i]));
    }
    out.pockets = std::move(pockets);
    g.groups = std::move(groups);
}

MassingBox plinthBox(const std::string& id, double cx, double cy, double sx, double sy, double rot, double z0, double z1) {
    MassingBox b;
    b.id = id;
    b.row = "PLINTH";
    b.kind = "plinth";
    b.source = MassingSource::Invented;
    b.cover = false;
    b.cx = cx;
    b.cy = cy;
    b.sx = sx;
    b.sy = sy;
    b.rot = rot;
    b.z0 = z0;
    b.z1 = z1;
    return b;
}

double slopeNz(const MassingGround& ground, double x, double y) {
    constexpr double h = 0.5;
    const double gx = (groundAt(ground, x + h, y) - groundAt(ground, x - h, y)) / (2.0 * h);
    const double gy = (groundAt(ground, x, y + h) - groundAt(ground, x, y - h)) / (2.0 * h);
    return 1.0 / std::sqrt(1.0 + gx * gx + gy * gy);
}

// The lowest ground node of every ground cell a box's footprint overlaps. The ground is bilinear between its nodes, so
// no ground point under the footprint lies lower: a base a sink under this never floats, however steeply the ground
// climbs between the points a sampler reads. Cells only touching an edge are left out; a footprint reaching past the
// grid takes every cell its bounds cover (the ground read clamps there).
double footprintFloor(const MassingGround& g, const MassingBox& b) {
    if (!g.grid || g.samplesX == 0 || g.samplesY == 0 || !(g.spacing > 0.0)) return 0.0; // as the ground read has it
    const double a = b.rot * kTpPi / 180.0;
    const double c = std::cos(a), s = std::sin(a);
    const double hu = 0.5 * b.sx, hw = 0.5 * b.sy;
    const double ex = std::fabs(hu * c) + std::fabs(hw * s), ey = std::fabs(hu * s) + std::fabs(hw * c);
    const double lastX = static_cast<double>(g.samplesX - 1), lastY = static_cast<double>(g.samplesY - 1);
    constexpr double kHair = 1e-9; // node units: a bound on a node line takes no cell past it
    const double fx0 = (b.cx - ex - g.originX) / g.spacing + kHair, fx1 = (b.cx + ex - g.originX) / g.spacing - kHair;
    const double fy0 = (b.cy - ey - g.originY) / g.spacing + kHair, fy1 = (b.cy + ey - g.originY) / g.spacing - kHair;
    const bool inside = fx0 >= 0.0 && fy0 >= 0.0 && fx1 <= lastX && fy1 <= lastY;
    const auto span = [](double f0, double f1, double last, std::size_t& n0, std::size_t& n1) {
        f0 = std::clamp(f0, 0.0, last);
        f1 = std::clamp(std::max(f0, f1), 0.0, last);
        n0 = static_cast<std::size_t>(std::floor(f0));
        n1 = static_cast<std::size_t>(std::max(std::floor(f0), std::ceil(f1) - 1.0));
    };
    std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0; // cells: cell (i, j) spans nodes i..i+1, j..j+1
    span(fx0, fx1, lastX, i0, i1);
    span(fy0, fy1, lastY, j0, j1);
    const auto node = [&](std::size_t i, std::size_t j) {
        return massingHeightFromValue(g.grid[std::min(j, g.samplesY - 1) * g.samplesX + std::min(i, g.samplesX - 1)]);
    };
    // Whether cell (i, j) overlaps the footprint across the box's own axes (its bounds' axes hold by the cell range).
    const auto overlaps = [&](std::size_t i, std::size_t j) {
        double uMin = std::numeric_limits<double>::max(), uMax = std::numeric_limits<double>::lowest();
        double wMin = uMin, wMax = uMax;
        for (int k = 0; k < 4; ++k) {
            const double x = g.originX + static_cast<double>(i + (k & 1)) * g.spacing - b.cx;
            const double y = g.originY + static_cast<double>(j + (k >> 1)) * g.spacing - b.cy;
            const double u = x * c + y * s, w = -x * s + y * c;
            uMin = std::min(uMin, u);
            uMax = std::max(uMax, u);
            wMin = std::min(wMin, w);
            wMax = std::max(wMax, w);
        }
        const double hair = kHair * g.spacing;
        return uMax > -hu + hair && uMin < hu - hair && wMax > -hw + hair && wMin < hw - hair;
    };
    double lo = std::numeric_limits<double>::max();
    for (std::size_t j = j0; j <= j1; ++j) {
        for (std::size_t i = i0; i <= i1; ++i) {
            if (inside && !overlaps(i, j)) continue;
            lo = std::min({lo, node(i, j), node(i + 1, j), node(i, j + 1), node(i + 1, j + 1)});
        }
    }
    return lo;
}

// The skirts of one building, appended to out, each face run recorded in runs.
void skirtsOf(const MassingGround& ground, const std::vector<MassingBox>& boxes, std::size_t self, const BoxBuckets& buckets,
              const PlinthSpec& spec, std::vector<MassingBox>& out, std::size_t& counter, bool& sloped,
              std::vector<SkirtRun>& runs) {
    const MassingBox& b = boxes[self];
    const double a = b.rot * kTpPi / 180.0;
    const double c = std::cos(a), s = std::sin(a);
    const auto toPlan = [&](double u, double w, double& x, double& y) {
        x = b.cx + u * c - w * s;
        y = b.cy + u * s + w * c;
    };
    // Sloping ground: the ground within the band spans more than a step.
    {
        double lo = std::numeric_limits<double>::max(), hi = std::numeric_limits<double>::lowest();
        const double hu = 0.5 * b.sx + spec.band, hw = 0.5 * b.sy + spec.band;
        const int nu = std::max(2, static_cast<int>(std::ceil(2.0 * hu))), nw = std::max(2, static_cast<int>(std::ceil(2.0 * hw)));
        for (int iu = 0; iu <= nu; ++iu) {
            for (int iw = 0; iw <= nw; ++iw) {
                double x = 0.0, y = 0.0;
                toPlan(-hu + 2.0 * hu * iu / nu, -hw + 2.0 * hw * iw / nw, x, y);
                const double z = groundAt(ground, x, y);
                lo = std::min(lo, z);
                hi = std::max(hi, z);
            }
        }
        sloped = hi - lo > spec.pocket.maxStep;
        if (!sloped) return;
    }
    // Whether another box already stands at a point up to `top`.
    const auto taken = [&](double x, double y, double top) {
        const std::vector<std::uint32_t>* list = buckets.at(x, y);
        if (!list) return false;
        for (const std::uint32_t i : *list) {
            if (i == self) continue;
            double bottom = 0.0, t = 0.0;
            if (solidAt(buckets.frames[i], x, y, bottom, t) && t >= top - kPocketSkirtMerge && bottom < top) return true;
        }
        return false;
    };
    constexpr double kOut[] = {0.1, 0.5, 1.0, 1.5, 2.0};
    // m: one cell of the navmesh's coarsest resolution (38 cm, Config/DefaultEngine.ini), past the band's outer edge.
    constexpr double kSkirtPastEdge = 0.38;
    for (int face = 0; face < 4; ++face) {
        // Faces 0, 1: -u, +u (running along w); 2, 3: -w, +w (running along u).
        const bool alongW = face < 2;
        const double sign = (face % 2 == 0) ? -1.0 : 1.0;
        const double length = alongW ? b.sy : b.sx;
        const double half = alongW ? 0.5 * b.sx : 0.5 * b.sy;
        const int pieces = std::max(1, static_cast<int>(std::ceil(length / spec.segment - 1e-9)));
        const double seg = length / pieces;
        struct Piece {
            bool on = false;
            double top = 0.0, bottom = 0.0;
            double ledge = 0.0;  // the top less the open ground beside it (farMin)
            bool capped = false; // the cap lowered its top
        };
        std::vector<Piece> row(static_cast<std::size_t>(pieces));
        // A piece the ground asks for, before its top is set: its band's ground, the open ground beside it, its middle.
        struct Wanted {
            bool on = false;
            double gmin = 0.0, gmax = 0.0, farMin = 0.0, x = 0.0, y = 0.0;
        };
        std::vector<Wanted> want(static_cast<std::size_t>(pieces));
        for (int k = 0; k < pieces; ++k) {
            const double t = -0.5 * length + (k + 0.5) * seg;
            double gmin = std::numeric_limits<double>::max(), gmax = std::numeric_limits<double>::lowest();
            double nearMin = std::numeric_limits<double>::max(), farMax = std::numeric_limits<double>::lowest();
            double farMin = std::numeric_limits<double>::max();
            bool steep = false, wet = false;
            for (int it = -1; it <= 1; ++it) {
                const double along = t + it * 0.45 * seg;
                for (std::size_t io = 0; io < sizeof kOut / sizeof kOut[0]; ++io) {
                    const double o = kOut[io] * spec.band / 2.0;
                    const double n = sign * (half + o);
                    double x = 0.0, y = 0.0;
                    if (alongW) toPlan(n, along, x, y);
                    else toPlan(along, n, x, y);
                    const double z = groundAt(ground, x, y);
                    gmin = std::min(gmin, z);
                    gmax = std::max(gmax, z);
                    if (io == 0) {
                        nearMin = std::min(nearMin, z);
                        wet = wet || z < spec.pocket.seaLevel;
                    }
                    if (io + 1 == sizeof kOut / sizeof kOut[0]) {
                        farMax = std::max(farMax, z);
                        farMin = std::min(farMin, z);
                    }
                    if (slopeNz(ground, x, y) < spec.pocket.walkableZ) steep = true;
                }
                // One coarse navmesh cell past the outer edge (OR:71475 D 2): where a walkable lane keeps falling there, the
                // first navmesh column beyond stands lower than the edge, and the cap is set over it. Only the cap reads
                // it, and only where that ground is walkable (OR:71514 B 5): too steep, it holds no navmesh to join, and
                // a bank falling 1.8 m per m would put the top under the bottom. The slope is read over 1 m about the
                // sample, so a walkable read can still sit in a ditch more than 0.5 m under the band's lowest ground; the
                // guard below skips such a piece.
                const double n = sign * (half + spec.band + kSkirtPastEdge);
                double x = 0.0, y = 0.0;
                if (alongW) toPlan(n, along, x, y);
                else toPlan(along, n, x, y);
                if (slopeNz(ground, x, y) >= spec.pocket.walkableZ) farMin = std::min(farMin, groundAt(ground, x, y));
            }
            const bool dip = farMax - nearMin > spec.pocket.maxStep;
            if (wet || !(steep || dip)) continue;
            Wanted& wk = want[static_cast<std::size_t>(k)];
            wk.on = true;
            wk.gmin = gmin;
            wk.gmax = gmax;
            wk.farMin = farMin;
            if (alongW) toPlan(sign * (half + 0.5 * spec.band), t, wk.x, wk.y);
            else toPlan(t, sign * (half + 0.5 * spec.band), wk.x, wk.y);
        }
        // Ground falling away from the wall: the top stands at most outerRise over the lowest ground at the outer edge and
        // one coarse cell past it, so the walk beside the piece steps onto it (a bank higher at the wall stands over the
        // top: it is ground). With the cap off (OR:73132 C 1) the top is the highest ground, which never stands under the
        // bottom. capMaxLedge is read per stretch (OR:73222 C): a stretch of wanted pieces side by side is capped only when
        // the largest uncapped ledge in it (the highest ground less the open ground beside it) is at most capMaxLedge, so a
        // face's neighbouring pieces don't flip between a low top and a high one. With the default (every piece) it is the
        // same as reading it piece by piece.
        for (int k0 = 0; k0 < pieces;) {
            if (!want[static_cast<std::size_t>(k0)].on) {
                ++k0;
                continue;
            }
            int k1 = k0;
            double largest = std::numeric_limits<double>::lowest();
            while (k1 < pieces && want[static_cast<std::size_t>(k1)].on) {
                const Wanted& wk = want[static_cast<std::size_t>(k1)];
                largest = std::max(largest, wk.gmax - wk.farMin);
                ++k1;
            }
            const bool cap = spec.skirtCap && largest <= spec.capMaxLedge;
            for (int k = k0; k < k1; ++k) {
                const Wanted& wk = want[static_cast<std::size_t>(k)];
                const double top = cap ? std::min(wk.gmax, wk.farMin + spec.outerRise) : wk.gmax;
                if (top <= wk.gmin - spec.sink) continue; // never a piece upside down (OR:71514 B 5, OR:71592 B 4: a ditch past the edge)
                if (taken(wk.x, wk.y, top)) continue;
                row[static_cast<std::size_t>(k)] = Piece{true, top, wk.gmin - spec.sink, top - wk.farMin, top < wk.gmax};
            }
            k0 = k1;
        }
        // Runs of pieces with tops within kPocketSkirtMerge join.
        int k = 0;
        while (k < pieces) {
            if (!row[static_cast<std::size_t>(k)].on) {
                ++k;
                continue;
            }
            const int first = k;
            double top = row[static_cast<std::size_t>(k)].top, bottom = row[static_cast<std::size_t>(k)].bottom;
            double lo = top, hi = top;
            ++k;
            while (k < pieces && row[static_cast<std::size_t>(k)].on) {
                const double t2 = row[static_cast<std::size_t>(k)].top;
                if (std::max(hi, t2) - std::min(lo, t2) > kPocketSkirtMerge) break;
                lo = std::min(lo, t2);
                hi = std::max(hi, t2);
                bottom = std::min(bottom, row[static_cast<std::size_t>(k)].bottom);
                ++k;
            }
            top = hi;
            // The run as laid (OR:73132 C 2): its largest ledge is read at the run's top, which the merge may lift by up
            // to kPocketSkirtMerge over a piece's own.
            SkirtRun run;
            run.building = self;
            run.face = face;
            run.top = top;
            run.bottom = bottom;
            run.pieces = static_cast<std::size_t>(k - first);
            run.ledge = std::numeric_limits<double>::lowest();
            for (int p = first; p < k; ++p) {
                const Piece& pc = row[static_cast<std::size_t>(p)];
                run.ledge = std::max(run.ledge, pc.ledge + (top - pc.top));
                run.capped += pc.capped ? 1 : 0;
            }
            const double t0 = -0.5 * length + first * seg, t1 = -0.5 * length + k * seg;
            const double mid = 0.5 * (t0 + t1), len = t1 - t0;
            double x = 0.0, y = 0.0;
            const double n = sign * (half + 0.5 * spec.band);
            if (alongW) toPlan(n, mid, x, y);
            else toPlan(mid, n, x, y);
            out.push_back(plinthBox("PL-S-" + std::to_string(++counter), x, y, alongW ? spec.band : len, alongW ? len : spec.band, b.rot,
                                    bottom, top));
            run.id = out.back().id;
            run.length = len;
            runs.push_back(std::move(run));
        }
    }
}

// Skirts of different buildings that stand in one line, end to end, turned alike and as deep, their tops within
// kPocketSkirtMerge, become one box (out[first..] are the skirts; the first of a run keeps its id). Its top is the
// run's highest and its bottom the lowest, as a face's own runs join.
void joinSkirts(std::vector<MassingBox>& out, std::size_t first, double band) {
    struct Line {
        std::int64_t turn = 0, offset = 0; // the long axis' direction (0.01 degrees, mod 180) and its line's offset (cm)
        double t0 = 0.0, t1 = 0.0;         // along the direction, m
        std::size_t at = 0;
        bool alongW = false;
    };
    const std::size_t n = out.size() - first;
    if (n < 2) return;
    std::vector<Line> lines(n);
    for (std::size_t i = 0; i < n; ++i) {
        const MassingBox& b = out[first + i];
        Line& l = lines[i];
        l.at = first + i;
        l.alongW = std::fabs(b.sx - band) < 1e-9 && std::fabs(b.sy - band) > 1e-9;
        const double len = l.alongW ? b.sy : b.sx;
        double deg = std::fmod(b.rot + (l.alongW ? 90.0 : 0.0), 180.0);
        if (deg < 0.0) deg += 180.0;
        l.turn = std::llround(deg * 100.0) % 18000;
        const double a = static_cast<double>(l.turn) / 100.0 * kTpPi / 180.0;
        const double dx = std::cos(a), dy = std::sin(a);
        l.offset = std::llround((-b.cx * dy + b.cy * dx) * 100.0);
        const double mid = b.cx * dx + b.cy * dy;
        l.t0 = mid - 0.5 * len;
        l.t1 = mid + 0.5 * len;
    }
    std::sort(lines.begin(), lines.end(), [](const Line& p, const Line& q) {
        if (p.turn != q.turn) return p.turn < q.turn;
        if (p.offset != q.offset) return p.offset < q.offset;
        if (p.t0 != q.t0) return p.t0 < q.t0;
        return p.at < q.at;
    });
    constexpr double kTouch = 0.02; // m: the ends this near meet
    std::vector<bool> gone(out.size(), false);
    for (std::size_t h = 0; h < n;) {
        MassingBox& head = out[lines[h].at];
        const double headDepth = lines[h].alongW ? head.sx : head.sy;
        double lo = head.z1, hi = head.z1, bottom = head.z0, t1 = lines[h].t1;
        std::size_t e = h + 1;
        for (; e < n; ++e) {
            const Line& l = lines[e];
            const MassingBox& b = out[l.at];
            if (l.turn != lines[h].turn || l.offset != lines[h].offset || std::fabs(l.t0 - t1) > kTouch) break;
            if (std::fabs((l.alongW ? b.sx : b.sy) - headDepth) > 1e-9) break;
            if (std::max(hi, b.z1) - std::min(lo, b.z1) > kPocketSkirtMerge) break;
            lo = std::min(lo, b.z1);
            hi = std::max(hi, b.z1);
            bottom = std::min(bottom, b.z0);
            t1 = l.t1;
            gone[l.at] = true;
        }
        if (e > h + 1) {
            const double a = static_cast<double>(lines[h].turn) / 100.0 * kTpPi / 180.0;
            const double dx = std::cos(a), dy = std::sin(a);
            const double shift = 0.5 * (lines[h].t0 + t1) - (head.cx * dx + head.cy * dy);
            head.cx += shift * dx;
            head.cy += shift * dy;
            (lines[h].alongW ? head.sy : head.sx) = t1 - lines[h].t0;
            head.z0 = bottom;
            head.z1 = hi;
        }
        h = e;
    }
    std::size_t w = first;
    for (std::size_t i = first; i < out.size(); ++i) {
        if (gone[i]) continue;
        if (w != i) out[w] = std::move(out[i]);
        ++w;
    }
    out.resize(w);
}

// Grid-aligned fill boxes over a pocket's cells whose floor is under `level`.
void fillsOf(const MassingGround& ground, const Grid& g, const std::vector<std::uint32_t>& cells, double level, double sink,
             std::vector<MassingBox>& out, std::size_t& counter, std::size_t& made) {
    struct Run {
        std::size_t i0, i1, j;
    };
    std::vector<std::uint32_t> under;
    for (const std::uint32_t k : cells)
        if (static_cast<double>(g.floor[k]) < level) under.push_back(k);
    std::sort(under.begin(), under.end());
    std::vector<Run> runs;
    for (std::size_t h = 0; h < under.size();) {
        const std::size_t k = under[h], j = k / g.nx, i = k % g.nx;
        std::size_t e = h + 1;
        while (e < under.size() && under[e] == under[e - 1] + 1 && under[e] / g.nx == j) ++e;
        runs.push_back(Run{i, i + (e - h) - 1, j});
        h = e;
    }
    std::sort(runs.begin(), runs.end(), [](const Run& a, const Run& b) {
        if (a.i0 != b.i0) return a.i0 < b.i0;
        if (a.i1 != b.i1) return a.i1 < b.i1;
        return a.j < b.j;
    });
    for (std::size_t h = 0; h < runs.size();) {
        std::size_t e = h + 1;
        while (e < runs.size() && runs[e].i0 == runs[h].i0 && runs[e].i1 == runs[h].i1 && runs[e].j == runs[e - 1].j + 1) ++e;
        const double x0 = g.x0 + static_cast<double>(runs[h].i0) * g.cell, x1 = g.x0 + static_cast<double>(runs[h].i1 + 1) * g.cell;
        const double y0 = g.y0 + static_cast<double>(runs[h].j) * g.cell, y1 = g.y0 + static_cast<double>(runs[e - 1].j + 1) * g.cell;
        double lo = std::numeric_limits<double>::max();
        for (double y = y0; y <= y1 + 1e-9; y += g.cell * 0.5)
            for (double x = x0; x <= x1 + 1e-9; x += g.cell * 0.5) lo = std::min(lo, groundAt(ground, x, y));
        out.push_back(plinthBox("PL-F-" + std::to_string(++counter), 0.5 * (x0 + x1), 0.5 * (y0 + y1), x1 - x0, y1 - y0, 0.0,
                                std::min(lo, level) - sink, level));
        ++made;
        h = e;
    }
}

// One stair out of a pocket: from a cell beside it that has a way out (its floor the stair's top) straight into it, a step
// every cell down by `rise`, three cells wide, until a cell of the pocket lies no lower than the step it would carry. Tries
// the lowest such sides first. False when no side gives one.
bool stairOf(const MassingGround& ground, const Grid& g, const std::vector<std::uint32_t>& cells, double rise, double sink,
             std::vector<MassingBox>& out, std::size_t& counter) {
    std::vector<std::uint32_t> in(cells);
    std::sort(in.begin(), in.end());
    const auto inPocket = [&](std::size_t k) { return std::binary_search(in.begin(), in.end(), static_cast<std::uint32_t>(k)); };
    struct Side {
        std::size_t s, p;
        float z;
    };
    std::vector<Side> sides;
    for (const std::uint32_t p : cells)
        eachSide(g, p, [&](std::size_t m) {
            if ((g.flags[m] & kBack) && (g.flags[m] & kNode)) sides.push_back(Side{m, p, g.floor[m]});
        });
    std::sort(sides.begin(), sides.end(), [](const Side& a, const Side& b) { return a.z != b.z ? a.z < b.z : a.p < b.p; });
    const std::size_t tries = std::min<std::size_t>(sides.size(), 64);
    const std::size_t stride = std::max<std::size_t>(1, sides.size() / std::max<std::size_t>(tries, 1));
    for (std::size_t t = 0; t < sides.size(); t += stride) {
        const Side& sd = sides[t];
        const long long nx = static_cast<long long>(g.nx);
        const long long d = static_cast<long long>(sd.p) - static_cast<long long>(sd.s);
        const bool alongX = d == 1 || d == -1;
        long long c = static_cast<long long>(sd.p);
        double top = sd.z;
        std::vector<std::pair<long long, double>> steps;
        bool done = false;
        for (int k = 0; k < kStairStepsMax; ++k) {
            const long long i = c % nx, j = c / nx;
            if (c < 0 || j >= static_cast<long long>(g.ny) || i - (alongX ? 0 : 1) < 0 || i + (alongX ? 0 : 1) >= nx ||
                j - (alongX ? 1 : 0) < 0 || j + (alongX ? 1 : 0) >= static_cast<long long>(g.ny))
                break;
            const std::size_t uc = static_cast<std::size_t>(c);
            if (!inPocket(uc) && !steps.empty()) break; // left the pocket before reaching its floor
            const double f = g.floor[uc];
            if (!steps.empty() && f >= top - 1e-6) {
                // The lead stands here and steps up onto the last step (no more than `rise` over it).
                done = (g.flags[uc] & kStand) && (g.flags[uc] & kNode) && f <= top + rise + 1e-6;
                break;
            }
            steps.emplace_back(c, top);
            top -= rise;
            c += d;
        }
        if (!done) continue;
        for (const auto& [cell, z] : steps) {
            const std::size_t uc = static_cast<std::size_t>(cell);
            const double x = g.cx(uc % g.nx), y = g.cy(uc / g.nx);
            const double sxw = alongX ? g.cell : 3.0 * g.cell, syw = alongX ? 3.0 * g.cell : g.cell;
            double lo = z;
            for (int a = -1; a <= 1; ++a)
                for (int b = -1; b <= 1; ++b) lo = std::min(lo, groundAt(ground, x + 0.5 * a * sxw, y + 0.5 * b * syw));
            out.push_back(plinthBox("PL-X-" + std::to_string(++counter), x, y, sxw, syw, 0.0, lo - sink, z));
        }
        return true;
    }
    return false;
}

} // namespace

bool parsePocketRects(const std::string& text, std::vector<PocketRect>& out) {
    out.clear();
    std::size_t p = 0;
    while (p < text.size()) {
        std::size_t q = text.find(';', p);
        if (q == std::string::npos) q = text.size();
        double v[4];
        std::size_t at = p;
        for (int i = 0; i < 4; ++i) {
            const std::size_t comma = i < 3 ? text.find(',', at) : q;
            if (comma == std::string::npos || comma > q) return false;
            const std::string t = text.substr(at, comma - at);
            char* end = nullptr;
            v[i] = std::strtod(t.c_str(), &end);
            if (t.empty() || end != t.c_str() + t.size() || !std::isfinite(v[i])) return false;
            at = comma + 1;
        }
        out.push_back(PocketRect{std::min(v[0], v[2]), std::min(v[1], v[3]), std::max(v[0], v[2]), std::max(v[1], v[3])});
        p = q + 1;
    }
    return true;
}

bool pocketBuilding(const MassingBox& box) {
    if (!(box.kind == "kit" || box.kind == "box" || box.kind == "slab")) return false;
    if (!massingVisible(massingRole(box)) || box.sloped || box.riseU != 0.0 || box.riseW != 0.0) return false;
    return box.z1 - box.z0 >= kPocketBuildingHeight && box.sx > 0.0 && box.sy > 0.0;
}

PocketRect pocketRectOf(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                        double margin) {
    PocketRect r{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(),
                 std::numeric_limits<double>::lowest()};
    bool any = false;
    for (std::size_t i = 0; i < boxes.size() && i < include.size(); ++i) {
        if (!include[i] || !usable(boxes[i])) continue;
        const BoxFrame f = frameOf(boxes[i]);
        r.minX = std::min(r.minX, boxes[i].cx - f.hx);
        r.maxX = std::max(r.maxX, boxes[i].cx + f.hx);
        r.minY = std::min(r.minY, boxes[i].cy - f.hy);
        r.maxY = std::max(r.maxY, boxes[i].cy + f.hy);
        any = true;
    }
    if (!any) return PocketRect{};
    r.minX -= margin;
    r.minY -= margin;
    r.maxX += margin;
    r.maxY += margin;
    if (ground.grid && ground.samplesX > 1 && ground.samplesY > 1 && ground.spacing > 0.0) {
        r.minX = std::max(r.minX, ground.originX);
        r.minY = std::max(r.minY, ground.originY);
        r.maxX = std::min(r.maxX, ground.originX + static_cast<double>(ground.samplesX - 1) * ground.spacing);
        r.maxY = std::min(r.maxY, ground.originY + static_cast<double>(ground.samplesY - 1) * ground.spacing);
    }
    return r;
}

bool findPockets(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                 const PocketRect& rect, const std::vector<PocketPoint>& anchors, const PocketSpec& spec, PocketReport& out,
                 std::string* error) {
    Grid g;
    if (!buildGrid(ground, boxes, include, rect, spec, g, error)) return false;
    analyse(ground, boxes, spec, anchors, g, out);
    return true;
}

bool planPlinths(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                 const PocketRect& rect, const std::vector<PocketPoint>& anchors, const PlinthSpec& spec,
                 std::vector<MassingBox>& out, PlinthStats& stats, std::string* error) {
    stats = PlinthStats{};
    std::vector<MassingBox> all(boxes);
    std::vector<bool> inc(include);
    inc.resize(all.size(), false);
    Grid g;
    PocketReport report;
    if (!buildGrid(ground, all, inc, rect, spec.pocket, g, error)) return false;
    analyse(ground, all, spec.pocket, anchors, g, report);
    stats.pocketsBefore = report.pockets.size();
    stats.pocketCellsBefore = report.pocketCells;
    const std::size_t first = out.size();
    std::size_t skirtCounter = 0, fillCounter = 0, stairCounter = 0;
    if (spec.skirts) {
        BoxBuckets buckets;
        buckets.build(all, inc, rect);
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (!inc[i] || !pocketBuilding(all[i])) continue;
            bool sloped = false;
            skirtsOf(ground, all, i, buckets, spec, out, skirtCounter, sloped, stats.skirtRuns);
            stats.slopedBuildings += sloped ? 1 : 0;
        }
        if (spec.joinSkirts) joinSkirts(out, first, spec.band);
        // Each skirt as it stands (joined or not) reaches a sink under the lowest ground anywhere under it: the pieces
        // read the ground at a few points, and off a wall's foot it can climb metres between them.
        for (std::size_t i = first; i < out.size(); ++i) out[i].z0 = std::min(out[i].z0, footprintFloor(ground, out[i]) - spec.sink);
        stats.skirts = out.size() - first;
    }
    for (std::size_t i = first; i < out.size(); ++i) {
        all.push_back(out[i]);
        inc.push_back(true);
    }
    const std::size_t afterSkirts = out.size();
    for (int pass = 0; (spec.fills || spec.stairs) && pass < spec.fillPasses; ++pass) {
        if (!buildGrid(ground, all, inc, rect, spec.pocket, g, error)) return false;
        analyse(ground, all, spec.pocket, anchors, g, report);
        const std::size_t before = out.size();
        for (std::size_t p = 0; p < report.pockets.size(); ++p) {
            const Pocket& pk = report.pockets[p];
            if (!pk.hasSpill) continue;
            if (spec.fills && pk.width <= spec.pocket.narrowWidth + 1e-9 && pk.spill - pk.floorMin <= spec.fillMaxRise) {
                std::size_t made = 0;
                fillsOf(ground, g, g.groups[p], pk.spill, spec.sink, out, fillCounter, made);
                stats.filledPockets += made > 0 ? 1 : 0;
            } else if (spec.stairs) {
                const std::size_t was = out.size();
                if (stairOf(ground, g, g.groups[p], spec.stairRise, spec.sink, out, stairCounter)) {
                    stats.stairs += out.size() - was;
                    ++stats.stairedPockets;
                } else if (spec.fills && pk.spill - pk.floorMin <= spec.fillMaxRise) {
                    // No stair fits (too thin for its rise): filled whatever its width.
                    std::size_t made = 0;
                    fillsOf(ground, g, g.groups[p], pk.spill, spec.sink, out, fillCounter, made);
                    stats.filledPockets += made > 0 ? 1 : 0;
                    stats.wideFilled += made > 0 ? 1 : 0;
                }
            }
        }
        if (out.size() == before) break;
        ++stats.passes;
        for (std::size_t i = before; i < out.size(); ++i) {
            all.push_back(out[i]);
            inc.push_back(true);
        }
    }
    stats.fills = out.size() - afterSkirts - stats.stairs;
    if (!buildGrid(ground, all, inc, rect, spec.pocket, g, error)) return false;
    analyse(ground, all, spec.pocket, anchors, g, report);
    stats.pocketsAfter = report.pockets.size();
    stats.pocketCellsAfter = report.pocketCells;
    for (const Pocket& p : report.pockets) (p.width > spec.pocket.narrowWidth + 1e-9 ? stats.wideLeft : stats.narrowLeft) += 1;
    stats.after = std::move(report);
    return true;
}

namespace {

// The plan distance from a point to a box's footprint (0 inside it).
double footDistance(const BoxFrame& f, double x, double y) {
    const MassingBox& b = *f.box;
    const double dx = x - b.cx, dy = y - b.cy;
    const double u = dx * f.c + dy * f.s, w = -dx * f.s + dy * f.c;
    const double du = std::max(0.0, std::fabs(u) - b.sx * 0.5), dw = std::max(0.0, std::fabs(w) - b.sy * 0.5);
    return std::sqrt(du * du + dw * dw);
}

struct PlanPt {
    double x = 0.0, y = 0.0;
};

double turnOf(const PlanPt& o, const PlanPt& a, const PlanPt& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

// The convex hull of pts, counter-clockwise (Andrew's monotone chain); pts is sorted in place.
void convexHull(std::vector<PlanPt>& pts, std::vector<PlanPt>& hull) {
    hull.clear();
    std::sort(pts.begin(), pts.end(), [](const PlanPt& a, const PlanPt& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    if (pts.size() < 3) {
        hull = pts;
        return;
    }
    hull.resize(2 * pts.size());
    std::size_t k = 0;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && turnOf(hull[k - 2], hull[k - 1], pts[i]) <= 0.0) --k;
        hull[k++] = pts[i];
    }
    for (std::size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && turnOf(hull[k - 2], hull[k - 1], pts[i - 1]) <= 0.0) --k;
        hull[k++] = pts[i - 1];
    }
    hull.resize(k - 1);
}

double segmentDistance(double px, double py, const PlanPt& a, const PlanPt& b) {
    const double dx = b.x - a.x, dy = b.y - a.y, l = dx * dx + dy * dy;
    const double t = l > 0.0 ? std::clamp(((px - a.x) * dx + (py - a.y) * dy) / l, 0.0, 1.0) : 0.0;
    return std::hypot(px - (a.x + t * dx), py - (a.y + t * dy));
}

// 0 inside a counter-clockwise hull (or on it), else the distance to it.
double hullDistance(const std::vector<PlanPt>& hull, double x, double y) {
    if (hull.empty()) return std::numeric_limits<double>::max();
    if (hull.size() == 1) return std::hypot(x - hull[0].x, y - hull[0].y);
    bool inside = hull.size() >= 3;
    double best = std::numeric_limits<double>::max();
    const PlanPt p{x, y};
    for (std::size_t i = 0; i < hull.size(); ++i) {
        const PlanPt& a = hull[i];
        const PlanPt& b = hull[(i + 1) % hull.size()];
        if (turnOf(a, b, p) < -1e-9) inside = false;
        best = std::min(best, segmentDistance(x, y, a, b));
    }
    return inside ? 0.0 : best;
}

void footCorners(const BoxFrame& f, std::vector<PlanPt>& out) {
    const MassingBox& b = *f.box;
    for (int k = 0; k < 4; ++k) {
        const double u = (k == 0 || k == 3 ? -0.5 : 0.5) * b.sx, w = (k < 2 ? -0.5 : 0.5) * b.sy;
        out.push_back(PlanPt{b.cx + u * f.c - w * f.s, b.cy + u * f.s + w * f.c});
    }
}

struct HangPt {
    double x = 0.0, y = 0.0, gap = 0.0, base = 0.0, top = 0.0, ground = 0.0;
};

struct FloatScratch {
    std::vector<std::uint32_t> held;
    std::vector<HangPt> hang;
    std::vector<PlanPt> grounded, pts, hull;
};

// Sample steps along one side of a box, at least 1 and capped, so a huge box can't run the check away.
int sampleSteps(double size, double sample) {
    return static_cast<int>(std::clamp(std::ceil(size / sample - 1e-9), 1.0, 4096.0));
}

enum class FloatVerdict { Sound, Floating, Spanned };

bool floatBounds(const std::vector<MassingBox>& boxes, const std::vector<bool>& include, PocketRect& r) {
    r = PocketRect{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest(),
                   std::numeric_limits<double>::lowest()};
    for (std::size_t i = 0; i < boxes.size() && i < include.size(); ++i) {
        if (!include[i] || !usable(boxes[i])) continue;
        const BoxFrame f = frameOf(boxes[i]);
        r.minX = std::min(r.minX, boxes[i].cx - f.hx);
        r.minY = std::min(r.minY, boxes[i].cy - f.hy);
        r.maxX = std::max(r.maxX, boxes[i].cx + f.hx);
        r.maxY = std::max(r.maxY, boxes[i].cy + f.hy);
    }
    return r.minX <= r.maxX;
}

bool checkedForFloat(const MassingBox& b) { return usable(b) && (b.sloped || b.z1 - b.z0 > kMassingMinHeight); }

// One box's float: its worst point, and with spanRule whether its supporters carry it.
FloatVerdict checkFloat(const MassingGround& ground, const std::size_t i, const BoxBuckets& buckets, const FloatSpec& spec,
                        const std::vector<bool>& sound, FloatScratch& s, FloatBox& worst, bool& shallow) {
    const BoxFrame& f = buckets.frames[i];
    const MassingBox& b = *f.box;
    const bool spans = spec.spanRule && std::find(spec.spanKinds.begin(), spec.spanKinds.end(), b.kind) != spec.spanKinds.end();
    const int nu = sampleSteps(b.sx, spec.sample);
    const int nw = sampleSteps(b.sy, spec.sample);
    worst = FloatBox{};
    worst.box = i;
    worst.gap = std::numeric_limits<double>::lowest();
    worst.groundMin = std::numeric_limits<double>::max();
    shallow = false;
    s.held.clear();
    s.hang.clear();
    s.grounded.clear();
    for (int iu = 0; iu <= nu; ++iu) {
        for (int iw = 0; iw <= nw; ++iw) {
            // Just inside the footprint, so the box's own solid holds the point.
            const double u = (static_cast<double>(iu) / nu - 0.5) * b.sx * 0.999;
            const double w = (static_cast<double>(iw) / nw - 0.5) * b.sy * 0.999;
            const double x = b.cx + u * f.c - w * f.s, y = b.cy + u * f.s + w * f.c;
            double base = 0.0, top = 0.0;
            if (!solidAt(f, x, y, base, top)) continue;
            const double z = groundAt(ground, x, y);
            if (z < spec.seaLevel) continue;
            worst.groundMin = std::min(worst.groundMin, z);
            const double gap = base - z;
            if (!spans && gap <= worst.gap) continue;
            bool held = false;
            if (const std::vector<std::uint32_t>* list = buckets.at(x, y)) {
                for (const std::uint32_t k : *list) {
                    if (k == i || !sound[k]) continue;
                    double kb = 0.0, kt = 0.0;
                    if (solidAt(buckets.frames[k], x, y, kb, kt) && kt >= base - spec.support && kb < base) {
                        held = true;
                        if (!spans) break;
                        if (std::find(s.held.begin(), s.held.end(), k) == s.held.end()) s.held.push_back(k);
                    }
                }
            }
            if (held) continue;
            if (gap > worst.gap) {
                worst.gap = gap;
                worst.x = x;
                worst.y = y;
                worst.base = base;
                worst.top = top;
                worst.ground = z;
            }
            if (spans && gap > spec.visible) s.hang.push_back(HangPt{x, y, gap, base, top, z});
            else if (spans) s.grounded.push_back(PlanPt{x, y}); // resting on the ground: a held point, like a supporter's
        }
    }
    if (worst.gap == std::numeric_limits<double>::lowest()) return FloatVerdict::Sound; // all of it on the water or held up
    shallow = worst.gap > -spec.sink;
    if (worst.gap <= spec.visible) return FloatVerdict::Sound;
    if (!spans) return FloatVerdict::Floating;
    worst.supporters = s.held.size();
    // Held points are the sound supporters' footprints and the box's own points resting on the ground.
    if (s.held.empty() && s.grounded.empty()) return FloatVerdict::Floating;
    s.pts.clear();
    for (const std::uint32_t k : s.held) footCorners(buckets.frames[k], s.pts);
    s.pts.insert(s.pts.end(), s.grounded.begin(), s.grounded.end());
    convexHull(s.pts, s.hull);
    const double eave = floatEave(spec, b);
    const HangPt* fail = nullptr;
    for (const HangPt& h : s.hang) {
        double nearest = std::numeric_limits<double>::max();
        for (const std::uint32_t k : s.held) nearest = std::min(nearest, footDistance(buckets.frames[k], h.x, h.y));
        for (const PlanPt& g : s.grounded) nearest = std::min(nearest, std::hypot(h.x - g.x, h.y - g.y));
        const double out = hullDistance(s.hull, h.x, h.y);
        bool ok = false;
        if (out <= 1e-9) {
            worst.span = std::max(worst.span, 2.0 * nearest);
            ok = 2.0 * nearest <= spec.maxSpan + 1e-9;
        } else {
            worst.overhang = std::max(worst.overhang, out);
            ok = out <= eave + 1e-9;
        }
        if (!ok && (!fail || h.gap > fail->gap)) fail = &h;
    }
    if (!fail) return FloatVerdict::Spanned;
    worst.gap = fail->gap;
    worst.x = fail->x;
    worst.y = fail->y;
    worst.base = fail->base;
    worst.top = fail->top;
    worst.ground = fail->ground;
    return FloatVerdict::Floating;
}

void sortFloats(std::vector<FloatBox>& v) {
    std::stable_sort(v.begin(), v.end(), [](const FloatBox& a, const FloatBox& c) { return a.gap > c.gap; });
}

} // namespace

bool findFloats(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                const FloatSpec& spec, FloatReport& out, std::string* error, const std::vector<bool>* sound) {
    out = FloatReport{};
    if (!(spec.sample >= 0.05) || !std::isfinite(spec.sample)) {
        if (error) *error = "the float check's sample is under 0.05 m";
        return false;
    }
    // The buckets span every box marked.
    PocketRect r;
    if (!floatBounds(boxes, include, r)) return true;
    BoxBuckets buckets;
    buckets.build(boxes, include, r);
    std::vector<bool> ok(boxes.size(), true);
    for (std::size_t i = 0; sound && i < boxes.size() && i < sound->size(); ++i) ok[i] = (*sound)[i];
    const bool chain = spec.spanRule && spec.chainCheck;
    std::vector<bool> next;
    FloatScratch scratch;
    // Each pass drops the boxes found floating from the supporters; a box only loses supporters, so the passes settle.
    for (int pass = 0; pass < 32; ++pass) {
        out = FloatReport{};
        out.passes = pass + 1;
        next = ok;
        for (std::size_t i = 0; i < boxes.size() && i < include.size(); ++i) {
            if (!include[i] || !checkedForFloat(boxes[i])) continue;
            ++out.checked;
            FloatBox worst;
            bool shallow = false;
            const FloatVerdict v = checkFloat(ground, i, buckets, spec, ok, scratch, worst, shallow);
            out.shallow += shallow ? 1 : 0;
            if (v == FloatVerdict::Sound) continue;
            worst.building = pocketBuilding(boxes[i]);
            if (v == FloatVerdict::Spanned) {
                out.spanned.push_back(worst);
                continue;
            }
            worst.failing = worst.gap > spec.failAny || (worst.building && worst.gap > spec.failBuilding);
            worst.crouch = worst.building && worst.gap >= spec.crouchLow && worst.gap <= spec.crouchHigh;
            out.failing += worst.failing ? 1 : 0;
            out.crouch += worst.crouch ? 1 : 0;
            out.floating.push_back(worst);
            next[i] = false;
        }
        if (!chain || next == ok) break;
        ok.swap(next);
    }
    sortFloats(out.floating);
    sortFloats(out.spanned);
    return true;
}

const char* floatFixName(FloatFix fix) {
    switch (fix) {
    case FloatFix::None: return "none";
    case FloatFix::Skirt: return "skirt";
    case FloatFix::Podium: return "podium";
    case FloatFix::Lower: return "lower";
    case FloatFix::UnderBox: return "underbox";
    case FloatFix::Snap: return "snap";
    case FloatFix::Drop: return "drop";
    case FloatFix::RaisePiers: return "raise-piers";
    case FloatFix::EndPosts: return "end-posts";
    case FloatFix::Left: return "left";
    case FloatFix::Posts: return "posts";
    }
    return "?";
}

double floatEave(const FloatSpec& spec, const MassingBox& box) {
    double eave = spec.maxEave;
    for (const KindEave& k : spec.kindEaves)
        if (k.kind == box.kind && box.z1 - box.z0 <= k.maxDepth + 1e-9) eave = k.eave;
    return eave;
}

namespace {

void shiftBox(MassingBox& b, double dz) {
    b.z0 += dz;
    b.z1 += dz;
    if (b.sloped) {
        b.slopeFrom += dz;
        b.slopeTo += dz;
    }
}

// The piers (kind "pier", sound, level) under a deck whose tops stand short of its base, each with the lowest deck base
// over it.
void shortPiers(const BoxBuckets& buckets, const std::vector<MassingBox>& boxes, const std::vector<bool>& sound, std::size_t deck,
                const FloatSpec& spec, std::vector<std::pair<std::size_t, double>>& out) {
    out.clear();
    const BoxFrame& f = buckets.frames[deck];
    const MassingBox& b = boxes[deck];
    const int nu = sampleSteps(b.sx, spec.sample);
    const int nw = sampleSteps(b.sy, spec.sample);
    for (int iu = 0; iu <= nu; ++iu) {
        for (int iw = 0; iw <= nw; ++iw) {
            const double u = (static_cast<double>(iu) / nu - 0.5) * b.sx * 0.999;
            const double w = (static_cast<double>(iw) / nw - 0.5) * b.sy * 0.999;
            const double x = b.cx + u * f.c - w * f.s, y = b.cy + u * f.s + w * f.c;
            double base = 0.0, top = 0.0;
            if (!solidAt(f, x, y, base, top)) continue;
            const std::vector<std::uint32_t>* list = buckets.at(x, y);
            if (!list) continue;
            for (const std::uint32_t k : *list) {
                const MassingBox& p = boxes[k];
                if (k == deck || !sound[k] || p.kind != "pier" || p.sloped || p.riseU != 0.0 || p.riseW != 0.0) continue;
                double kb = 0.0, kt = 0.0;
                if (!solidAt(buckets.frames[k], x, y, kb, kt) || kt >= base - spec.support || kb >= base) continue;
                auto at = std::find_if(out.begin(), out.end(), [k](const std::pair<std::size_t, double>& e) { return e.first == k; });
                if (at == out.end()) out.emplace_back(k, base);
                else at->second = std::min(at->second, base);
            }
        }
    }
}

bool isDeck(const MassingBox& b) { return b.kind == "deck"; }

// A deck's underside at (u, w) in its own axes (solidAt's bottom, read without the footprint test).
double deckBase(const MassingBox& b, double u, double w) {
    if (b.sloped) {
        const double zt = b.slopeFrom + (b.slopeTo - b.slopeFrom) * (b.sx > 0.0 ? u / b.sx + 0.5 : 0.5);
        return b.slopeThick > 0.0 ? zt - b.slopeThick : b.z0;
    }
    return b.z0 + b.riseU * u + b.riseW * w;
}

struct DeckPost {
    double x = 0.0, y = 0.0;
    double groundHi = 0.0; // the highest ground under it
    double topLo = 0.0;    // its top's lowest
    bool laid = false;
    bool pile = false;     // over FloatSpec::postMaxHeight: a pile, never braced
};

// FloatSpec::deckPosts: posts under deck `i` of `boxes` on a grid, down to sink under the lowest ground under each (the
// seabed too), and zig-zag braces between neighbouring timber posts; a post standing over postMaxHeight is a pile. A post
// is left out where a sound box already holds the deck's underside at its middle, or where the underside stands within
// 0.3 m of the ground; a brace bay where the posts stand less than a metre clear between 0.5 m over the ground and 0.4 m
// under the deck.
void addDeckPosts(const MassingGround& ground, const BoxBuckets& buckets, const std::vector<MassingBox>& boxes,
                  const std::vector<bool>& sound, std::size_t i, const FloatSpec& ps, FoundationPlan& plan, std::size_t& counter,
                  FoundationStats& stats) {
    const BoxFrame& f = buckets.frames[i];
    const MassingBox& b = boxes[i];
    const double side = std::max(ps.postSize, 0.05);
    const double pileSide = std::max(ps.pileSize, side);
    const double spacing = std::max(ps.postSpacing, side);
    const double inset = std::max(0.0, floatEave(ps, b) - 0.5);
    // Centres along u flush with the ends, across w set in by the inset; at most `spacing` apart.
    const auto line = [&](double length, double in, std::vector<double>& at) {
        at.clear();
        const double avail = std::max(0.0, length - 2.0 * in - side);
        const int n = avail > 1e-9 ? static_cast<int>(std::ceil(avail / spacing - 1e-9)) + 1 : 1;
        for (int k = 0; k < n; ++k) at.push_back(n == 1 ? 0.0 : -0.5 * avail + avail * k / (n - 1));
    };
    std::vector<double> us, ws;
    line(b.sx, 0.0, us);
    line(b.sy, inset, ws);
    const auto planAt = [&](double u, double w, double& x, double& y) {
        x = b.cx + u * f.c - w * f.s;
        y = b.cy + u * f.s + w * f.c;
    };
    const auto add = [&](const char* prefix, double cx, double cy, double sx, double sy, double rot, double z0, double z1) -> MassingBox& {
        plan.added.push_back(plinthBox(std::string(prefix) + std::to_string(++counter), cx, cy, sx, sy, rot, z0, z1));
        plan.wears.push_back(i);
        return plan.added.back();
    };
    // A post `s` square at (u, w): the lowest ground under it (returned), the highest (p.groundHi), its top's ends along u
    // (from, to) and its top's lowest (p.topLo).
    const auto measure = [&](DeckPost& p, double u, double w, double s, double& from, double& to) {
        const double half = 0.5 * s;
        planAt(u, w, p.x, p.y);
        double low = groundAt(ground, p.x, p.y);
        p.groundHi = low;
        for (int k = 0; k < 4; ++k) {
            double x = 0.0, y = 0.0;
            planAt(u + (k & 1 ? half : -half), w + (k & 2 ? half : -half), x, y);
            const double z = groundAt(ground, x, y);
            low = std::min(low, z);
            p.groundHi = std::max(p.groundHi, z);
        }
        from = std::max(deckBase(b, u - half, w - half), deckBase(b, u - half, w + half));
        to = std::max(deckBase(b, u + half, w - half), deckBase(b, u + half, w + half));
        p.topLo = std::min(from, to);
        return low;
    };
    // How far a pile's centre may stand from the deck's middle: its faces inside the deck's ends and the rows' outer faces.
    const double pileU = std::max(0.0, 0.5 * (b.sx - pileSide));
    const double pileW = std::max(0.0, 0.5 * (b.sy - 2.0 * inset - pileSide));
    std::vector<DeckPost> grid(us.size() * ws.size());
    for (std::size_t iu = 0; iu < us.size(); ++iu) {
        for (std::size_t iw = 0; iw < ws.size(); ++iw) {
            DeckPost& p = grid[iu * ws.size() + iw];
            double u = us[iu], w = ws[iw], s = side, from = 0.0, to = 0.0;
            double low = measure(p, u, w, s, from, to);
            if (std::max(from, to) - low > ps.postMaxHeight) {
                p.pile = true;
                s = pileSide;
                u = std::clamp(u, -pileU, pileU);
                w = std::clamp(w, -pileW, pileW);
                low = measure(p, u, w, s, from, to);
            }
            if (p.topLo - p.groundHi < 0.3) continue;
            // A pier (or any sound box) already under the deck here.
            const double mid = deckBase(b, u, w);
            bool held = false;
            if (const std::vector<std::uint32_t>* list = buckets.at(p.x, p.y)) {
                for (const std::uint32_t k : *list) {
                    double kb = 0.0, kt = 0.0;
                    if (k != i && sound[k] && solidAt(buckets.frames[k], p.x, p.y, kb, kt) && kt >= mid - ps.support && kb < mid) held = true;
                }
            }
            if (held) continue;
            MassingBox& post = add("PL-D-", p.x, p.y, s, s, b.rot, low - ps.sink, std::max(from, to));
            if (p.pile) {
                post.kind = "pile";
                ++stats.piles;
            }
            if (std::fabs(to - from) > 0.1) {
                // A ramp's post: its top slopes with the underside, its bottom flat.
                post.sloped = true;
                post.slopeFrom = from;
                post.slopeTo = to;
                post.slopeThick = -1.0;
            }
            p.laid = true;
            ++stats.posts;
        }
    }
    // Braces between neighbouring timber posts: along each row (the deck's u) and across each bent (its w).
    const double bs = std::max(ps.braceSize, 0.05);
    const auto brace = [&](const DeckPost& a, const DeckPost& c, double rot) {
        if (!a.laid || !c.laid || a.pile || c.pile) return;
        const double len = std::hypot(c.x - a.x, c.y - a.y);
        if (len <= side + 1e-9) return;
        double groundHi = std::max(a.groundHi, c.groundHi);
        for (int k = 1; k < 8; ++k) {
            const double t = k / 8.0;
            groundHi = std::max(groundHi, groundAt(ground, a.x + (c.x - a.x) * t, a.y + (c.y - a.y) * t));
        }
        const double zLo = groundHi + 0.5, zHi = std::min(a.topLo, c.topLo) - 0.4;
        const double h = zHi - zLo;
        if (h < 1.0) return;
        const int panels = std::clamp(static_cast<int>(std::lround(h / len)), 1, 16);
        const double step = h / panels;
        for (int k = 0; k < panels; ++k) {
            const double za = zLo + (k % 2 == 0 ? k : k + 1) * step, zc = zLo + (k % 2 == 0 ? k + 1 : k) * step;
            const double z0 = 0.5 * (za + zc) - 0.5 * bs;
            MassingBox& br = add("PL-K-", 0.5 * (a.x + c.x), 0.5 * (a.y + c.y), len, bs, rot, z0, z0 + bs);
            br.kind = "brace";
            br.riseU = (zc - za) / len;
            ++stats.braces;
        }
    };
    for (std::size_t iw = 0; iw < ws.size(); ++iw)
        for (std::size_t iu = 0; iu + 1 < us.size(); ++iu) brace(grid[iu * ws.size() + iw], grid[(iu + 1) * ws.size() + iw], b.rot);
    for (std::size_t iu = 0; iu < us.size(); ++iu)
        for (std::size_t iw = 0; iw + 1 < ws.size(); ++iw) brace(grid[iu * ws.size() + iw], grid[iu * ws.size() + iw + 1], b.rot + 90.0);
}

} // namespace

bool planFoundations(const MassingGround& ground, const std::vector<MassingBox>& boxes, const std::vector<bool>& include,
                     const std::vector<bool>* keepShape, const FloatSpec& spec, FoundationPlan& plan, FoundationStats& stats,
                     std::string* error) {
    plan = FoundationPlan{};
    stats = FoundationStats{};
    FloatSpec ps = spec;
    ps.spanRule = true;
    ps.chainCheck = false; // a supporter the plan fixes holds once fixed
    PocketRect r;
    if (!floatBounds(boxes, include, r)) return true;
    BoxBuckets buckets;
    buckets.build(boxes, include, r);
    std::vector<bool> sound(boxes.size(), true), next;
    FloatReport rep;
    std::vector<std::pair<std::size_t, double>> piers;
    // A deck with no short pier to raise (and too high to lower) is left; it then holds nothing, and the plan reruns.
    const auto leftDeck = [&](const FloatBox& fb) {
        if (ps.deckPosts || !isDeck(boxes[fb.box])) return false; // with deckPosts it gets posts instead
        shortPiers(buckets, boxes, sound, fb.box, ps, piers);
        return piers.empty() && fb.gap > ps.failAny;
    };
    bool settled = false;
    for (int pass = 0; pass < 8 && !settled; ++pass) {
        plan.passes = pass + 1;
        if (!findFloats(ground, boxes, include, ps, rep, error, &sound)) return false;
        next.assign(boxes.size(), true);
        for (const FloatBox& fb : rep.floating)
            if (leftDeck(fb)) next[fb.box] = false;
        settled = next == sound;
        if (!settled) sound.swap(next);
    }
    // Out of passes: the report must match the mask the fixes read.
    if (!settled && !findFloats(ground, boxes, include, ps, rep, error, &sound)) return false;
    stats.floating = rep.floating.size();
    std::vector<std::size_t> editAt(boxes.size(), kFoundationTerrace);
    const auto edit = [&](std::size_t i) -> MassingBox& {
        if (editAt[i] == kFoundationTerrace) {
            editAt[i] = plan.edits.size();
            plan.edits.push_back(FloatEdit{i, boxes[i]});
        }
        return plan.edits[editAt[i]].to;
    };
    std::vector<bool> raised(boxes.size(), false);
    std::size_t counter = 0;
    const auto add =[&](const char* prefix, double cx, double cy, double sx, double sy, double rot, double z0, double z1, std::size_t wears) {
        plan.added.push_back(plinthBox(std::string(prefix) + std::to_string(++counter), cx, cy, sx, sy, rot, z0, z1));
        plan.wears.push_back(wears);
    };
    for (const FloatBox& fb : rep.floating) {
        const std::size_t i = fb.box;
        const MassingBox& b = boxes[i];
        const BoxFrame& f = buckets.frames[i];
        const double floor = fb.groundMin - ps.sink;
        FloatFix fix = FloatFix::Lower;
        if (fb.building) {
            if (fb.gap <= ps.maxSkirt) {
                fix = FloatFix::Skirt;
                add("PL-B-", b.cx, b.cy, b.sx, b.sy, b.rot, floor, b.z0, i);
                ++stats.skirts;
            } else {
                fix = FloatFix::Podium;
                const double cut = b.z0 - ps.podiumCut;
                add("PL-P-", b.cx, b.cy, b.sx, b.sy, b.rot, cut, b.z0, i);
                add("PL-T-", b.cx, b.cy, b.sx, b.sy, b.rot, floor, cut, kFoundationTerrace);
                ++stats.podiums;
            }
        } else if (b.kind == "marking") {
            // Flat paint: down onto the ground, never thickened.
            fix = FloatFix::Snap;
            shiftBox(edit(i), -fb.gap);
            ++stats.snapped;
        } else if (b.kind == "mast") {
            fix = FloatFix::Drop;
            double onto = std::numeric_limits<double>::lowest();
            if (const std::vector<std::uint32_t>* list = buckets.at(b.cx, b.cy)) {
                for (const std::uint32_t k : *list) {
                    double kb = 0.0, kt = 0.0;
                    if (k != i && sound[k] && solidAt(buckets.frames[k], b.cx, b.cy, kb, kt) && kt <= f.bottomMin + ps.support) onto = std::max(onto, kt);
                }
            }
            if (onto == std::numeric_limits<double>::lowest()) onto = fb.groundMin;
            shiftBox(edit(i), onto - f.bottomMin);
            ++stats.dropped;
        } else if (isDeck(b)) {
            shortPiers(buckets, boxes, sound, i, ps, piers);
            if (!piers.empty()) {
                fix = FloatFix::RaisePiers;
                // A pier under two decks goes up to the higher base it meets; each pier counts once.
                for (const std::pair<std::size_t, double>& p : piers) {
                    MassingBox& to = edit(p.first);
                    to.z1 = std::max(to.z1, p.second);
                    if (!raised[p.first]) ++stats.piersRaised;
                    raised[p.first] = true;
                }
            } else if (fb.gap > ps.failAny) {
                // With deckPosts: posts below, once the check after the other fixes shows it still floating.
                fix = ps.deckPosts ? FloatFix::None : FloatFix::Left;
                stats.left += ps.deckPosts ? 0 : 1;
            }
        } else if (b.kind == "bridge") {
            fix = FloatFix::EndPosts;
            const double len = std::min(ps.postLength, 0.25 * b.sx);
            for (int e = -1; e <= 1; e += 2) {
                const double u = e * (0.5 * b.sx - 0.5 * len);
                const double x = b.cx + u * f.c, y = b.cy + u * f.s;
                double low = groundAt(ground, x, y);
                for (int k = 0; k < 4; ++k) {
                    const double du = (k & 1 ? 0.5 : -0.5) * len, dw = (k & 2 ? 0.5 : -0.5) * b.sy;
                    low = std::min(low, groundAt(ground, x + du * f.c - dw * f.s, y + du * f.s + dw * f.c));
                }
                double base = b.z0, top = b.z1;
                solidAt(f, x, y, base, top);
                // An end already sunk in its bank needs no post.
                if (base - (low - ps.sink) >= kMassingMinHeight) add("PL-E-", x, y, len, b.sy, b.rot, low - ps.sink, base, i);
            }
            ++stats.endPosts;
        }
        if (fix == FloatFix::Lower) {
            if (keepShape && i < keepShape->size() && (*keepShape)[i]) {
                fix = FloatFix::UnderBox;
                add("PL-U-", b.cx, b.cy, b.sx, b.sy, b.rot, floor, f.bottomMin, i);
                ++stats.underBoxes;
            } else {
                MassingBox& to = edit(i);
                if (b.sloped) {
                    // Its bottom goes flat (a plate down to z0), its top kept.
                    to.slopeThick = -1.0;
                    to.z0 = std::min(floor, f.bottomMin);
                } else {
                    to.z0 = b.z0 + std::min(-(fb.gap + ps.sink), floor - f.bottomMin);
                }
                ++stats.lowered;
            }
        }
        plan.rows.push_back(FloatFixRow{i, fix, fb.gap});
    }
    if (!ps.deckPosts) return true;
    // Deck posts: the check after the fixes above (spanRule and chainCheck on, as classifyFloats' after); each deck still
    // floating there gets posts and braces (its short piers stay raised).
    std::vector<MassingBox> all;
    std::vector<bool> inc;
    applyFoundations(boxes, include, plan, all, inc);
    FloatSpec as = ps;
    as.chainCheck = true;
    FloatReport after;
    if (!findFloats(ground, all, inc, as, after, error)) return false;
    std::vector<bool> held(all.size(), true);
    for (const FloatBox& fb : after.floating) held[fb.box] = false;
    PocketRect ra;
    floatBounds(all, inc, ra);
    BoxBuckets ab;
    ab.build(all, inc, ra);
    for (const FloatBox& fb : after.floating) {
        if (fb.box >= boxes.size() || !isDeck(all[fb.box])) continue;
        addDeckPosts(ground, ab, all, held, fb.box, ps, plan, counter, stats);
        ++stats.posted;
        auto row = std::find_if(plan.rows.begin(), plan.rows.end(), [&fb](const FloatFixRow& e) { return e.box == fb.box; });
        if (row != plan.rows.end()) row->fix = FloatFix::Posts;
        else plan.rows.push_back(FloatFixRow{fb.box, FloatFix::Posts, fb.gap});
    }
    return true;
}

void applyFoundations(const std::vector<MassingBox>& boxes, const std::vector<bool>& include, const FoundationPlan& plan,
                      std::vector<MassingBox>& outBoxes, std::vector<bool>& outInclude) {
    outBoxes = boxes;
    outInclude = include;
    outInclude.resize(boxes.size(), false);
    for (const FloatEdit& e : plan.edits)
        if (e.box < outBoxes.size()) outBoxes[e.box] = e.to;
    outBoxes.insert(outBoxes.end(), plan.added.begin(), plan.added.end());
    outInclude.resize(outBoxes.size(), true);
}

void classifyFloats(const FloatReport& before, const FoundationPlan& plan, const FloatReport& after, FloatOutcomes& out) {
    out = FloatOutcomes{};
    std::size_t n = 0;
    for (const FloatBox& f : before.floating) n = std::max(n, f.box + 1);
    for (const FloatBox& f : after.floating) n = std::max(n, f.box + 1);
    for (const FloatBox& f : after.spanned) n = std::max(n, f.box + 1);
    for (const FloatFixRow& f : plan.rows) n = std::max(n, f.box + 1);
    constexpr std::size_t none = static_cast<std::size_t>(-1);
    std::vector<std::size_t> afterFloat(n, none), afterSpan(n, none), fixOf(n, none);
    std::vector<bool> wasFloat(n, false);
    for (std::size_t k = 0; k < after.floating.size(); ++k) afterFloat[after.floating[k].box] = k;
    for (std::size_t k = 0; k < after.spanned.size(); ++k) afterSpan[after.spanned[k].box] = k;
    for (std::size_t k = 0; k < plan.rows.size(); ++k) fixOf[plan.rows[k].box] = k;
    for (const FloatBox& f : before.floating) {
        wasFloat[f.box] = true;
        FloatOutcomeRow row;
        row.box = f.box;
        row.before = f.gap;
        if (fixOf[f.box] != none) row.fix = plan.rows[fixOf[f.box]].fix;
        if (afterFloat[f.box] != none) {
            const FloatBox& a = after.floating[afterFloat[f.box]];
            row.outcome = FloatOutcome::Failing;
            row.after = a.gap;
            row.span = a.span;
            row.overhang = a.overhang;
            ++out.failing;
        } else if (afterSpan[f.box] != none) {
            const FloatBox& a = after.spanned[afterSpan[f.box]];
            row.outcome = FloatOutcome::Spanned;
            row.after = a.gap;
            row.span = a.span;
            row.overhang = a.overhang;
            ++out.spanned;
        } else {
            ++out.fixed;
        }
        out.rows.push_back(row);
    }
    for (const FloatBox& f : after.floating) out.newFloats += wasFloat[f.box] ? 0 : 1;
}

} // namespace ftcore
