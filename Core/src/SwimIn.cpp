#include "ftcore/SwimIn.h"

#include "ftcore/GreyRoom.h"
#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/WorldChecks.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <utility>

namespace ftcore {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kEps = 1e-9;
constexpr double kPi = 3.14159265358979323846;

// The cell range [lo, hi] whose points lie within [a, b] along one axis; false when none does.
bool cellRange(double a, double b, double origin, double step, std::size_t n, std::size_t& lo, std::size_t& hi) {
    if (n == 0 || !(step > 0.0)) return false;
    const double f0 = std::ceil((a - origin) / step - kEps), f1 = std::floor((b - origin) / step + kEps);
    const double top = static_cast<double>(n - 1);
    if (f1 < 0.0 || f0 > top || f0 > f1) return false;
    lo = static_cast<std::size_t>(std::max(f0, 0.0));
    hi = static_cast<std::size_t>(std::min(f1, top));
    return true;
}

// A point inside a plan polygon (the crossing rule; either winding).
bool insidePoly(const MassingVec* c, std::size_t n, double x, double y) {
    bool inside = false;
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        const double xi = c[i].x, yi = c[i].y, xj = c[j].x, yj = c[j].y;
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
    }
    return inside;
}

} // namespace

bool SwimGrid::cellAt(double x, double y, std::size_t& out) const {
    if (nx == 0 || ny == 0 || !(step > 0.0) || !std::isfinite(x) || !std::isfinite(y)) return false;
    const double fi = std::round((x - x0) / step), fj = std::round((y - y0) / step);
    if (fi < 0.0 || fj < 0.0 || fi > static_cast<double>(nx - 1) || fj > static_cast<double>(ny - 1)) return false;
    out = static_cast<std::size_t>(fj) * nx + static_cast<std::size_t>(fi);
    return true;
}

void swimGridInit(SwimGrid& g, const MassingGround& ground, const WaterBody* bodies, std::size_t bodyCount) {
    g = SwimGrid{};
    if (!ground.grid || ground.samplesX == 0 || ground.samplesY == 0 || !(ground.spacing > 0.0)) return;
    g.nx = ground.samplesX;
    g.ny = ground.samplesY;
    g.x0 = ground.originX;
    g.y0 = ground.originY;
    g.step = ground.spacing;
    const std::size_t n = g.nx * g.ny;
    g.flags.assign(n, 0);
    g.level.assign(n, 0.f);
    g.dist.assign(n, std::numeric_limits<float>::infinity());
    for (std::size_t j = 0; j < g.ny; ++j) {
        for (std::size_t i = 0; i < g.nx; ++i) {
            const std::size_t c = j * g.nx + i;
            const Vec2 p{static_cast<float>(g.x0 + static_cast<double>(i) * g.step), static_cast<float>(g.y0 + static_cast<double>(j) * g.step)};
            const double z = massingHeightFromValue(ground.grid[c]);
            bool wet = false;
            float best = 0.f;
            for (std::size_t b = 0; b < bodyCount; ++b) {
                const WaterBody& body = bodies[b];
                if (z < body.level && body.covers(p) && (!wet || body.level > best)) {
                    wet = true;
                    best = body.level;
                }
            }
            if (wet) {
                g.flags[c] = kSwimCellWater;
                g.level[c] = best;
                ++g.waterCells;
            }
        }
    }
}

void swimGridBlock(SwimGrid& g, const MassingBox* solids, std::size_t solidCount, const SwimCapsule& capsule) {
    const double h = g.step * 0.5;
    for (std::size_t k = 0; k < solidCount; ++k) {
        const MassingBox& b = solids[k];
        const double hx = b.sx * 0.5, hy = b.sy * 0.5;
        if (!(hx > 0.0) || !(hy > 0.0)) continue;
        double zLo = b.z0, zHi = b.z1;
        if (b.sloped) {
            zLo = std::min({zLo, b.slopeFrom, b.slopeTo});
            zHi = std::max({zHi, b.slopeFrom, b.slopeTo});
        }
        const double tilt = std::fabs(b.riseU) * hx + std::fabs(b.riseW) * hy;
        zLo -= tilt;
        zHi += tilt;
        const double rc = std::cos(b.rot * kPi / 180.0), rs = std::sin(b.rot * kPi / 180.0);
        const double ac = std::fabs(rc), as = std::fabs(rs);
        const double ex = ac * hx + as * hy, ey = as * hx + ac * hy; // the turned footprint's half extents
        const double sq = h * (ac + as);                             // the cell's half extent along the box's own axes
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        if (!cellRange(b.cx - ex - h, b.cx + ex + h, g.x0, g.step, g.nx, i0, i1) ||
            !cellRange(b.cy - ey - h, b.cy + ey + h, g.y0, g.step, g.ny, j0, j1))
            continue;
        for (std::size_t j = j0; j <= j1; ++j) {
            for (std::size_t i = i0; i <= i1; ++i) {
                const std::size_t c = j * g.nx + i;
                if (!g.open(c)) continue;
                const double feet = static_cast<double>(g.level[c]) - static_cast<double>(kWaterSwimDraft);
                if (!(zLo < feet + 2.0 * capsule.half && zHi > feet)) continue;
                const double dx = g.x0 + static_cast<double>(i) * g.step - b.cx, dy = g.y0 + static_cast<double>(j) * g.step - b.cy;
                // Separated on any axis, touching included: the cell's sides and the box's.
                if (std::fabs(dx) >= h + ex - kEps || std::fabs(dy) >= h + ey - kEps) continue;
                if (std::fabs(dx * rc + dy * rs) >= hx + sq - kEps || std::fabs(-dx * rs + dy * rc) >= hy + sq - kEps) continue;
                g.flags[c] |= kSwimCellBlocked;
                ++g.blockedCells;
            }
        }
    }
}

void swimGridShore(SwimGrid& g, const MassingVec* corners, std::size_t cornerCount, const NavPolyRef* polys,
                   const std::uint32_t* islandOf, std::size_t polyCount, std::uint32_t home) {
    for (std::size_t k = 0; k < polyCount; ++k) {
        if (islandOf[k] != home) continue;
        const NavPolyRef& p = polys[k];
        if (p.count < 3 || static_cast<std::size_t>(p.first) + p.count > cornerCount) continue;
        const MassingVec* c = corners + p.first;
        double x0 = kInf, x1 = -kInf, y0 = kInf, y1 = -kInf;
        for (std::uint32_t q = 0; q < p.count; ++q) {
            x0 = std::min(x0, c[q].x), x1 = std::max(x1, c[q].x);
            y0 = std::min(y0, c[q].y), y1 = std::max(y1, c[q].y);
        }
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        if (!cellRange(x0, x1, g.x0, g.step, g.nx, i0, i1) || !cellRange(y0, y1, g.y0, g.step, g.ny, j0, j1)) continue;
        for (std::size_t j = j0; j <= j1; ++j) {
            for (std::size_t i = i0; i <= i1; ++i) {
                const std::size_t cell = j * g.nx + i;
                if ((g.flags[cell] & kSwimCellShore) != 0) continue;
                if (insidePoly(c, p.count, g.x0 + static_cast<double>(i) * g.step, g.y0 + static_cast<double>(j) * g.step)) {
                    g.flags[cell] |= kSwimCellShore;
                    ++g.shoreCells;
                }
            }
        }
    }
}

void swimGridReach(SwimGrid& g) {
    using Item = std::pair<double, std::size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
    std::fill(g.dist.begin(), g.dist.end(), std::numeric_limits<float>::infinity());
    g.seeds = g.reached = 0;
    std::vector<double> dist(g.flags.size(), kInf);
    const auto shore = [&g](std::size_t i, std::size_t j) {
        for (int dj = -1; dj <= 1; ++dj) {
            for (int di = -1; di <= 1; ++di) {
                const long ii = static_cast<long>(i) + di, jj = static_cast<long>(j) + dj;
                if (ii < 0 || jj < 0 || ii >= static_cast<long>(g.nx) || jj >= static_cast<long>(g.ny)) continue;
                if ((g.flags[static_cast<std::size_t>(jj) * g.nx + static_cast<std::size_t>(ii)] & kSwimCellShore) != 0) return true;
            }
        }
        return false;
    };
    for (std::size_t j = 0; j < g.ny; ++j) {
        for (std::size_t i = 0; i < g.nx; ++i) {
            const std::size_t c = j * g.nx + i;
            if (g.open(c) && shore(i, j)) {
                dist[c] = 0.0;
                queue.push({0.0, c});
                ++g.seeds;
            }
        }
    }
    const double diag = g.step * std::sqrt(2.0);
    while (!queue.empty()) {
        const Item top = queue.top();
        queue.pop();
        const std::size_t c = top.second;
        if (top.first > dist[c]) continue;
        const long i = static_cast<long>(c % g.nx), j = static_cast<long>(c / g.nx);
        const auto openAt = [&g](long ii, long jj) {
            return ii >= 0 && jj >= 0 && ii < static_cast<long>(g.nx) && jj < static_cast<long>(g.ny) &&
                   g.open(static_cast<std::size_t>(jj) * g.nx + static_cast<std::size_t>(ii));
        };
        for (int dj = -1; dj <= 1; ++dj) {
            for (int di = -1; di <= 1; ++di) {
                if (di == 0 && dj == 0) continue;
                const long ii = i + di, jj = j + dj;
                if (!openAt(ii, jj)) continue;
                if (di != 0 && dj != 0 && (!openAt(i + di, j) || !openAt(i, j + dj))) continue;
                const std::size_t n = static_cast<std::size_t>(jj) * g.nx + static_cast<std::size_t>(ii);
                const double d = top.first + (di != 0 && dj != 0 ? diag : g.step);
                if (d < dist[n]) {
                    dist[n] = d;
                    queue.push({d, n});
                }
            }
        }
    }
    for (std::size_t c = 0; c < dist.size(); ++c) {
        if (dist[c] < kInf) {
            g.dist[c] = static_cast<float>(dist[c]);
            ++g.reached;
        }
    }
}

const char* swimInStartKindName(SwimInStartKind k) {
    switch (k) {
    case SwimInStartKind::None: return "none";
    case SwimInStartKind::Straight: return "straight";
    case SwimInStartKind::Route: return "on the swim's route";
    }
    return "?";
}

namespace {

// True when the straight line from (sx, sy) to the point `endOut` out from the door's face crosses only open water
// cells, sampled every half cell.
bool swimStraightOpen(const SwimGrid& g, const GreyDoorOut& door, double sx, double sy, double endOut) {
    const double ex = door.x + door.nx * endOut, ey = door.y + door.ny * endOut;
    const double run = std::hypot(ex - sx, ey - sy);
    const int steps = std::max(1, static_cast<int>(std::ceil(run / (g.step * 0.5))));
    for (int k = 0; k <= steps; ++k) {
        const double t = static_cast<double>(k) / static_cast<double>(steps);
        std::size_t c = 0;
        if (!g.cellAt(sx + (ex - sx) * t, sy + (ey - sy) * t, c) || !g.open(c)) return false;
    }
    return true;
}

} // namespace

const char* swimInFailName(SwimInFail f) {
    switch (f) {
    case SwimInFail::None: return "none";
    case SwimInFail::OffGrid: return "off the ground's grid";
    case SwimInFail::FrontDry: return "no water in front of the door";
    case SwimInFail::NotReached: return "no swim reaches it";
    case SwimInFail::SillUnder: return "the sill is under the swimmer's feet";
    case SwimInFail::SillHigh: return "the sill is too high to climb out";
    case SwimInFail::NoWall: return "the sill's face is under the climb's wall trace";
    case SwimInFail::NoStand: return "no clear dry top to climb onto";
    }
    return "?";
}

SwimInVerdict swimInJudgeDoor(const SwimGrid& g, const GreyDoorOut& door, double roomFloor, double roomTop, const SwimCapsule& capsule) {
    SwimInVerdict v;
    const double nx = door.nx, ny = door.ny, tx = -ny, ty = nx;
    v.startX = door.x + nx * kSwimInStartOut;
    v.startY = door.y + ny * kSwimInStartOut;
    v.startYaw = std::atan2(-ny, -nx) * 180.0 / kPi;

    // The front: open water within reach of the face and half the door's width (at least half a cell) of its middle.
    const double halfW = std::max(door.width, g.step) * 0.5;
    const double ex = std::fabs(nx) * kSwimInFrontReach + std::fabs(tx) * halfW;
    const double ey = std::fabs(ny) * kSwimInFrontReach + std::fabs(ty) * halfW;
    const double mx = door.x + nx * kSwimInFrontReach * 0.5, my = door.y + ny * kSwimInFrontReach * 0.5;
    bool anyOn = false, anyWater = false;
    double best = kInf;
    std::size_t bestCell = 0;
    std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
    if (cellRange(mx - ex, mx + ex, g.x0, g.step, g.nx, i0, i1) && cellRange(my - ey, my + ey, g.y0, g.step, g.ny, j0, j1)) {
        for (std::size_t j = j0; j <= j1; ++j) {
            for (std::size_t i = i0; i <= i1; ++i) {
                const double cx = g.x0 + static_cast<double>(i) * g.step - door.x, cy = g.y0 + static_cast<double>(j) * g.step - door.y;
                const double along = cx * nx + cy * ny, lat = cx * tx + cy * ty;
                if (!(along > kEps && along <= kSwimInFrontReach + kEps && std::fabs(lat) <= halfW + kEps)) continue;
                anyOn = true;
                const std::size_t c = j * g.nx + i;
                if ((g.flags[c] & kSwimCellWater) == 0) continue;
                anyWater = true;
                if (!g.open(c) || !std::isfinite(g.dist[c])) continue;
                const double d = static_cast<double>(g.dist[c]) + along;
                if (d < best) {
                    best = d;
                    bestCell = c;
                }
            }
        }
    }
    if (!anyOn) {
        v.fail = SwimInFail::OffGrid;
    } else if (!anyWater) {
        v.fail = SwimInFail::FrontDry;
    } else if (!(best < kInf)) {
        v.fail = SwimInFail::NotReached;
    }

    // The start: open water the swim reaches, and a straight swim from it to the face.
    std::size_t sc = 0;
    if (!g.cellAt(v.startX, v.startY, sc)) {
        v.startWhy = "off the ground's grid";
    } else if ((g.flags[sc] & kSwimCellWater) == 0) {
        v.startWhy = "not water";
    } else if (!g.open(sc)) {
        v.startWhy = "a solid stands there";
    } else if (!std::isfinite(g.dist[sc])) {
        v.startWhy = "no swim reaches it";
    } else {
        v.startFeet = static_cast<double>(g.level[sc]) - static_cast<double>(kWaterSwimDraft);
        const double endOut = std::max(1.0, g.step);
        const double run = kSwimInStartOut - endOut;
        const int steps = std::max(1, static_cast<int>(std::ceil(run / (g.step * 0.5))));
        v.startOpen = true;
        for (int k = 0; k <= steps && v.startOpen; ++k) {
            const double out = kSwimInStartOut - run * static_cast<double>(k) / static_cast<double>(steps);
            std::size_t c = 0;
            if (!g.cellAt(door.x + nx * out, door.y + ny * out, c) || !g.open(c)) {
                v.startOpen = false;
                v.startWhy = "the straight swim to the door crosses a solid or dry ground";
            }
        }
    }
    if (v.startOpen) v.startKind = SwimInStartKind::Straight;

    // Else the swim's own route: back from its end by the steepest fall of dist, to kSwimInStartOut back (or the shore),
    // then forward to the first route point with a straight swim to the face.
    if (!v.startOpen && best < kInf) {
        const double endOut = std::max(1.0, g.step);
        const double diag = g.step * std::sqrt(2.0);
        std::vector<std::size_t> route{bestCell};
        std::vector<double> back{0.0};
        std::size_t c = bestCell;
        while (back.back() < kSwimInStartOut && g.dist[c] > 0.0f) {
            const long i = static_cast<long>(c % g.nx), j = static_cast<long>(c / g.nx);
            const auto openAt = [&g](long ii, long jj) {
                return ii >= 0 && jj >= 0 && ii < static_cast<long>(g.nx) && jj < static_cast<long>(g.ny) &&
                       g.open(static_cast<std::size_t>(jj) * g.nx + static_cast<std::size_t>(ii));
            };
            // The cell the walk came from: a neighbour whose dist plus the step equals this one's (a shortest swim runs
            // through it), a straight step before a diagonal, so the route keeps the swim's own line.
            std::size_t next = c;
            double stepLen = 0.0;
            const double here = static_cast<double>(g.dist[c]);
            const double tol = 1e-3 + 1e-6 * here;
            for (int pass = 0; pass < 2 && next == c; ++pass) {
                for (int dj = -1; dj <= 1 && next == c; ++dj) {
                    for (int di = -1; di <= 1 && next == c; ++di) {
                        if (di == 0 && dj == 0) continue;
                        const bool diagonal = di != 0 && dj != 0;
                        if (diagonal != (pass == 1)) continue;
                        if (!openAt(i + di, j + dj)) continue;
                        if (diagonal && (!openAt(i + di, j) || !openAt(i, j + dj))) continue;
                        const std::size_t n = static_cast<std::size_t>(j + dj) * g.nx + static_cast<std::size_t>(i + di);
                        const double run = diagonal ? diag : g.step;
                        if (std::isfinite(g.dist[n]) && std::fabs(static_cast<double>(g.dist[n]) + run - here) <= tol) {
                            next = n;
                            stepLen = run;
                        }
                    }
                }
            }
            if (next == c) break;
            c = next;
            route.push_back(c);
            back.push_back(back.back() + stepLen);
        }
        for (std::size_t k = route.size(); k-- > 0;) {
            const double px = g.x0 + static_cast<double>(route[k] % g.nx) * g.step;
            const double py = g.y0 + static_cast<double>(route[k] / g.nx) * g.step;
            const double out = (px - door.x) * nx + (py - door.y) * ny;
            if (out <= endOut) continue;
            if (!swimStraightOpen(g, door, px, py, endOut)) continue;
            v.startOpen = true;
            v.startKind = SwimInStartKind::Route;
            v.startBack = back[k];
            v.startX = px;
            v.startY = py;
            v.startFeet = static_cast<double>(g.level[route[k]]) - static_cast<double>(kWaterSwimDraft);
            v.startYaw = std::atan2(door.y + ny * endOut - py, door.x + nx * endOut - px) * 180.0 / kPi;
            break;
        }
    }
    if (v.fail != SwimInFail::None) return v;

    v.reached = true;
    v.length = best;
    v.frontX = g.x0 + static_cast<double>(bestCell % g.nx) * g.step;
    v.frontY = g.y0 + static_cast<double>(bestCell / g.nx) * g.step;
    const float level = g.level[bestCell];
    v.level = level;
    v.feet = waterStepOutFeet(level, -std::numeric_limits<float>::infinity());
    v.sillOverFeet = door.sill - v.feet;
    v.way = waterExitClassOf(level, static_cast<float>(door.sill), kSwimInStep, -std::numeric_limits<float>::infinity());
    if (v.way == WaterExitClass::Under) {
        v.fail = SwimInFail::SillUnder;
        return v;
    }
    if (v.way == WaterExitClass::High) {
        v.fail = SwimInFail::SillHigh;
        return v;
    }
    if (v.way == WaterExitClass::StepOut) {
        v.climbTop = door.sill;
        v.headroom = door.head - (door.sill + 2.0 * capsule.half);
        v.pass = true;
        return v;
    }
    // A climb-out: the wall trace meets the sill's face, then the first top trace the game would take.
    const double chest = std::max(v.feet + capsule.half, v.level + kWaterClimbFaceOverSurfaceCm * 0.01);
    if (!(door.sill > chest)) {
        v.fail = SwimInFail::NoWall;
        return v;
    }
    const double start = v.feet + kWaterClimbTopMostCm * 0.01, least = v.feet + kWaterClimbTopLeastCm * 0.01;
    for (const double pastCm : kWaterClimbOntoPastCm) {
        const double past = capsule.radius + pastCm * 0.01;
        const bool inPassage = past <= door.depth + kEps;
        const double top = inPassage ? door.sill : roomFloor;
        const double head = inPassage ? door.head : roomTop;
        if (!(start < head) || !(top <= start + kEps && top >= least - kEps && top > v.level)) continue;
        const double standTop = top + kWaterClimbStandLiftCm * 0.01 + 2.0 * capsule.half;
        if (standTop > head + kEps || (inPassage && door.width < 2.0 * capsule.radius - kEps)) continue;
        v.climbTop = top;
        v.climbPast = past;
        v.headroom = head - standTop;
        v.pass = true;
        return v;
    }
    v.fail = SwimInFail::NoStand;
    return v;
}

} // namespace ftcore
