#include "ftcore/SwimIn.h"

#include "ftcore/GreyRoom.h"
#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/WorldChecks.h"

#include "CsvRead.h"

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
    case SwimInStartKind::Normal: return "on the door's normal";
    case SwimInStartKind::Clear: return "the clearest within 20 m inside the climb's angle";
    }
    return "?";
}

const char* swimInStartMissName(SwimInStartMiss m) {
    switch (m) {
    case SwimInStartMiss::None: return "none";
    case SwimInStartMiss::NoClear: return "no clear straight swim to the door within 20 m";
    case SwimInStartMiss::Short: return "the longest clear straight swim within 20 m is under the least";
    case SwimInStartMiss::Slant: return "the longest clear straight swim within 20 m is off the door's normal past the climb's angle";
    }
    return "?";
}

double swimInClimbAngleMost(double halfWidth, double endOut, double onto, double radius, double reach) {
    if (!(radius < halfWidth) || !(radius < reach)) return 0.0;
    const double reachMost = std::acos(radius / reach); // past it the capsule meets the face before the trace does
    const auto side = [&](double a) { return endOut * std::tan(a) + onto * std::sin(a) + radius - halfWidth; };
    if (side(reachMost) <= 0.0) return reachMost * 180.0 / kPi;
    double lo = 0.0, hi = reachMost; // side rises with a: side(lo) <= 0 < side(hi)
    for (int k = 0; k < 60; ++k) {
        const double mid = 0.5 * (lo + hi);
        if (side(mid) <= 0.0) lo = mid;
        else hi = mid;
    }
    return lo * 180.0 / kPi;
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

namespace {

// The start (see SwimIn.h): the straight point kSwimInStartOut out; else the farthest open point on the door's normal;
// else the cell with the longest clear straight swim inside the climb's angle; each at least kSwimInStartLeast of swim.
// `onto` is the climb's landing past the face (m: the capsule's radius plus the trace's past), for the angle.
void judgeStart(const SwimGrid& g, const GreyDoorOut& door, double onto, const SwimCapsule& capsule, SwimInVerdict& v) {
    const double nx = door.nx, ny = door.ny;
    const double endOut = std::max(1.0, g.step);
    const double ex = door.x + nx * endOut, ey = door.y + ny * endOut; // the face's end point
    v.startX = door.x + nx * kSwimInStartOut;
    v.startY = door.y + ny * kSwimInStartOut;
    v.startYaw = std::atan2(-ny, -nx) * 180.0 / kPi;
    v.startAngleMost = swimInClimbAngleMost(door.width * 0.5, endOut, onto, capsule.radius, kWaterClimbReachCm * 0.01);

    // The straight point: open water the swim reaches, and a straight swim from it to the end point.
    std::size_t sc = 0;
    if (!g.cellAt(v.startX, v.startY, sc)) {
        v.startWhy = "off the ground's grid";
    } else if ((g.flags[sc] & kSwimCellWater) == 0) {
        v.startWhy = "not water";
    } else if (!g.open(sc)) {
        v.startWhy = "a solid stands there";
    } else if (!std::isfinite(g.dist[sc])) {
        v.startWhy = "no swim reaches it";
    } else if (!swimStraightOpen(g, door, v.startX, v.startY, endOut)) {
        v.startWhy = "the straight swim to the door crosses a solid or dry ground";
    } else {
        v.startOpen = true;
        v.startKind = SwimInStartKind::Straight;
        v.startSwim = kSwimInStartOut - endOut;
        v.startFeet = static_cast<double>(g.level[sc]) - static_cast<double>(kWaterSwimDraft);
        return;
    }

    // Every other candidate: open, reached, out past the end point, within kSwimInStartOut of the door, a clear line.
    bool anyClear = false;
    double longest = 0.0, longestAngle = 0.0; // the longest clear swim at any angle (the Short and Slant reasons)
    double inSwim = -1.0, inX = 0.0, inY = 0.0, inAngle = 0.0;
    std::size_t inCell = 0;
    const auto take = [&](SwimInStartKind kind, double px, double py, std::size_t c, double swim, double angle) {
        v.startOpen = true;
        v.startKind = kind;
        v.startSwim = swim;
        v.startAngle = angle;
        v.startX = px;
        v.startY = py;
        v.startFeet = static_cast<double>(g.level[c]) - static_cast<double>(kWaterSwimDraft);
        v.startYaw = std::atan2(ey - py, ex - px) * 180.0 / kPi;
    };
    const auto candidate = [&](double px, double py, std::size_t c, double& swim, double& angle) {
        if (!g.open(c) || !std::isfinite(g.dist[c])) return false;
        if ((px - door.x) * nx + (py - door.y) * ny <= endOut + kEps) return false;
        if (std::hypot(px - door.x, py - door.y) > kSwimInStartOut + kEps) return false;
        swim = std::hypot(ex - px, ey - py);
        const double cosA = std::clamp(((ex - px) * -nx + (ey - py) * -ny) / swim, -1.0, 1.0);
        angle = std::acos(cosA) * 180.0 / kPi;
        return true;
    };
    const auto note = [&](double swim, double angle) {
        anyClear = true;
        if (swim > longest) {
            longest = swim;
            longestAngle = angle;
        }
    };

    // The door's normal, farthest first, a cell's spacing in each time from kSwimInStartOut: at no angle.
    const int steps = static_cast<int>(std::floor((kSwimInStartOut - endOut) / g.step + kEps));
    for (int k = 1; k < steps; ++k) {
        const double out = kSwimInStartOut - k * g.step;
        const double px = door.x + nx * out, py = door.y + ny * out;
        std::size_t c = 0;
        double swim = 0.0, angle = 0.0;
        if (!g.cellAt(px, py, c) || !candidate(px, py, c, swim, angle) || !swimStraightOpen(g, door, px, py, endOut)) continue;
        note(swim, angle);
        if (swim >= kSwimInStartLeast - kEps) {
            take(SwimInStartKind::Normal, px, py, c, swim, angle);
            return;
        }
    }

    // Else every cell within kSwimInStartOut: inside the angle, the longest clear swim (the first found keeps a tie).
    std::size_t ci0 = 0, ci1 = 0, cj0 = 0, cj1 = 0;
    if (cellRange(door.x - kSwimInStartOut, door.x + kSwimInStartOut, g.x0, g.step, g.nx, ci0, ci1) &&
        cellRange(door.y - kSwimInStartOut, door.y + kSwimInStartOut, g.y0, g.step, g.ny, cj0, cj1)) {
        for (std::size_t j = cj0; j <= cj1; ++j) {
            for (std::size_t i = ci0; i <= ci1; ++i) {
                const std::size_t c = j * g.nx + i;
                const double px = g.x0 + static_cast<double>(i) * g.step, py = g.y0 + static_cast<double>(j) * g.step;
                double swim = 0.0, angle = 0.0;
                if (!candidate(px, py, c, swim, angle)) continue;
                const bool inside = angle <= v.startAngleMost + kEps;
                if (swim <= longest && !(inside && swim > inSwim)) continue; // can change nothing
                if (!swimStraightOpen(g, door, px, py, endOut)) continue;
                note(swim, angle);
                if (inside && swim > inSwim) {
                    inSwim = swim;
                    inX = px;
                    inY = py;
                    inCell = c;
                    inAngle = angle;
                }
            }
        }
    }
    if (inSwim >= kSwimInStartLeast - kEps) {
        take(SwimInStartKind::Clear, inX, inY, inCell, inSwim, inAngle);
        return;
    }
    if (!anyClear) {
        v.startMiss = SwimInStartMiss::NoClear;
    } else if (longest >= kSwimInStartLeast - kEps) {
        v.startMiss = SwimInStartMiss::Slant; // long enough only outside the angle
        v.startBest = longest;
        v.startBestAngle = longestAngle;
    } else {
        v.startMiss = SwimInStartMiss::Short;
        v.startBest = longest;
        v.startBestAngle = longestAngle;
    }
}

// The door's swim and climb (see SwimIn.h); the start is judgeStart's.
SwimInVerdict judgeDoorClimb(const SwimGrid& g, const GreyDoorOut& door, double roomFloor, double roomTop, const SwimCapsule& capsule) {
    SwimInVerdict v;
    const double nx = door.nx, ny = door.ny, tx = -ny, ty = nx;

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

} // namespace

SwimInVerdict swimInJudgeDoor(const SwimGrid& g, const GreyDoorOut& door, double roomFloor, double roomTop, const SwimCapsule& capsule) {
    SwimInVerdict v = judgeDoorClimb(g, door, roomFloor, roomTop, capsule);
    // The landing the angle is worked for: the climb's own trace where it passes, else the nearest of the game's.
    const double onto = v.pass ? v.climbPast : capsule.radius + kWaterClimbOntoPastCm[0] * 0.01;
    judgeStart(g, door, onto, capsule, v);
    return v;
}

SwimGoal parseSwimGoal(std::string_view text) {
    const std::size_t comma = text.find(',');
    if (comma == std::string_view::npos || text.find(',', comma + 1) != std::string_view::npos) return {};
    SwimGoal g;
    if (!detail::parseNumber(text.substr(0, comma), g.x) || !detail::parseNumber(text.substr(comma + 1), g.y) ||
        !std::isfinite(g.x) || !std::isfinite(g.y))
        return {};
    g.on = true;
    return g;
}

double swimGoalPast(double atX, double atY, double goalX, double goalY, double aheadX, double aheadY) {
    const double len = std::sqrt(aheadX * aheadX + aheadY * aheadY);
    if (!(len > 0.0) || !std::isfinite(len)) return -std::numeric_limits<double>::infinity();
    return ((atX - goalX) * aheadX + (atY - goalY) * aheadY) / len;
}

bool swimGoalReached(double pastCm, double bodyRadiusCm) {
    const double r = std::isfinite(bodyRadiusCm) && bodyRadiusCm > 0.0 ? bodyRadiusCm : 0.0;
    return std::isfinite(pastCm) && pastCm >= -(r + kSwimGoalSlackCm);
}

} // namespace ftcore
