#include "ftcore/WaterBodies.h"

#include "ftcore/MassingDress.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/Roads.h"
#include "ftcore/SeaWaves.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ftcore {

namespace {

constexpr float kTwoPi = 6.28318530717958647692f;

// p in a box's own axes.
Vec2 boxLocal(const WaterBody& body, Vec2 p) {
    const float dx = p.x - body.centre.x;
    const float dy = p.y - body.centre.y;
    return {dx * body.cosYaw + dy * body.sinYaw, -dx * body.sinYaw + dy * body.cosYaw};
}

} // namespace

const char* waterKindName(WaterKind kind) {
    switch (kind) {
    case WaterKind::Canal: return "canal";
    case WaterKind::Pool: return "pool";
    case WaterKind::Lake: return "lake";
    case WaterKind::Sea: return "sea";
    }
    return "water";
}

float waterSilt(WaterKind kind) {
    switch (kind) {
    case WaterKind::Canal: return 0.6f;
    case WaterKind::Lake: return 0.35f;
    case WaterKind::Sea: return 0.15f;
    case WaterKind::Pool: return 0.f;
    }
    return 0.f;
}

const char* waterModeName(WaterMode mode) {
    switch (mode) {
    case WaterMode::Dry: return "dry";
    case WaterMode::Wade: return "wade";
    case WaterMode::DeepWade: return "deep wade";
    case WaterMode::Swim: return "swim";
    }
    return "dry";
}

bool WaterBody::covers(Vec2 p) const {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return false;
    switch (shape) {
    case WaterShape::Box: {
        const Vec2 l = boxLocal(*this, p);
        return std::fabs(l.x) <= half.x && std::fabs(l.y) <= half.y;
    }
    case WaterShape::HalfPlane:
        return out(p) >= 0.f;
    case WaterShape::Polygon: {
        if (pointCount < 3) return false;
        bool inside = false;
        for (std::size_t i = 0, j = pointCount - 1u; i < pointCount; j = i++) {
            const Vec2 a = points[i];
            const Vec2 b = points[j];
            // On an edge counts as in.
            const float cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
            if (cross == 0.f && p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) && p.y >= std::min(a.y, b.y) &&
                p.y <= std::max(a.y, b.y))
                return true;
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
        }
        return inside;
    }
    }
    return false;
}

float WaterBody::out(Vec2 p) const {
    if (shape != WaterShape::HalfPlane) return 0.f;
    return (p.x - centre.x) * cosYaw + (p.y - centre.y) * sinYaw;
}

float WaterBody::bedAt(Vec2 p) const {
    if (shape != WaterShape::Box || !(batter > 0.f) || !(shelfBed > bed)) return bed;
    const Vec2 l = boxLocal(*this, p);
    // Across the shorter side, in from the nearer long wall.
    const float fromWall = half.y <= half.x ? half.y - std::fabs(l.y) : half.x - std::fabs(l.x);
    if (!(fromWall >= 0.f)) return bed;
    return level - waterSectionDepth(fromWall, level - shelfBed, shelf, batter, level - bed, lip);
}

bool waterSwimStrip(const WaterBody& body, float swimDepth, WaterSwimStrip& out) {
    out = WaterSwimStrip{};
    if (body.shape != WaterShape::Box || !(swimDepth > 0.f)) return false;
    const bool acrossIsY = body.half.y <= body.half.x;
    const float halfShort = acrossIsY ? body.half.y : body.half.x;
    const float halfLong = acrossIsY ? body.half.x : body.half.y;
    const float deep = body.level - body.bed;
    float fromWall = 0.f;
    if (!(body.batter > 0.f) || !(body.shelfBed > body.bed)) {
        // A flat bed (bedAt gives `bed` everywhere): all of it or none.
        if (!(deep > swimDepth)) return false;
    } else {
        // As waterSectionDepth: the shelf's depth out to `shelf`, then from `top` (the lip's foot) down to `deep`.
        const float shelfDepth = body.level - body.shelfBed;
        const float top = body.lip > 0.f ? (shelfDepth + body.lip < deep ? shelfDepth + body.lip : deep) : shelfDepth;
        if (shelfDepth > swimDepth) {
            fromWall = 0.f;
        } else if (top > swimDepth) {
            fromWall = body.shelf;
        } else if (deep > swimDepth) {
            fromWall = body.shelf + body.batter * ((swimDepth - top) / (deep - top));
        } else {
            return false;
        }
    }
    if (!(fromWall < halfShort)) return false;
    out.fromWall = fromWall;
    out.halfAcross = halfShort - fromWall;
    out.halfAlong = halfLong;
    out.acrossIsY = acrossIsY;
    return true;
}

const char* waterStepOutName(WaterStepOut s) {
    switch (s) {
    case WaterStepOut::Under: return "under";
    case WaterStepOut::StepOut: return "step-out";
    case WaterStepOut::High: return "too high";
    }
    return "?";
}

const char* waterExitClassName(WaterExitClass w) {
    switch (w) {
    case WaterExitClass::Under: return "under";
    case WaterExitClass::StepOut: return "step-out";
    case WaterExitClass::High: return "too high";
    case WaterExitClass::ClimbOut: return "climb-out";
    }
    return "?";
}

bool massingHasWater(const MassingBox* rows, std::size_t n, bool sea, bool canals) {
    if (sea || canals) return true;
    for (std::size_t i = 0; rows && i < n; ++i) {
        const MassingRole role = massingRole(rows[i]);
        if (rows[i].kind == "water" && massingBuilt(role) && role != MassingRole::Wall) return true;
    }
    return false;
}

bool waterRowTouches(const WaterBody& body, const MassingBox& box, float reach) {
    const double hx = 0.5 * box.sx + static_cast<double>(reach), hy = 0.5 * box.sy + static_cast<double>(reach);
    if (!(hx > 0.0) || !(hy > 0.0)) return false;
    const double a = box.rot * 3.14159265358979323846 / 180.0;
    const double c = std::cos(a), s = std::sin(a);
    auto at = [&](double u, double w) {
        return Vec2{static_cast<float>(box.cx + c * u - s * w), static_cast<float>(box.cy + s * u + c * w)};
    };
    if (body.covers(at(0.0, 0.0))) return true;
    const int nu = static_cast<int>(std::ceil(2.0 * hx / 0.25)), nw = static_cast<int>(std::ceil(2.0 * hy / 0.25));
    for (int i = 0; i <= nu; ++i) {
        const double u = -hx + 2.0 * hx * i / nu;
        if (body.covers(at(u, -hy)) || body.covers(at(u, hy))) return true;
    }
    for (int j = 0; j <= nw; ++j) {
        const double w = -hy + 2.0 * hy * j / nw;
        if (body.covers(at(-hx, w)) || body.covers(at(hx, w))) return true;
    }
    return false;
}

bool WaterBody::divesAt(Vec2 p) const {
    if (!swimDeep || !covers(p)) return false;
    if (!hasDiveArea) return true;
    return p.x >= diveMin.x && p.x <= diveMax.x && p.y >= diveMin.y && p.y <= diveMax.y;
}

WaterBody waterBodyFromCanal(const RoadWater& canal) {
    WaterBody body;
    body.kind = WaterKind::Canal;
    body.shape = WaterShape::Box;
    body.level = static_cast<float>(canal.z);
    const bool cut = canal.batter > 0.0 && canal.deep > canal.depth;
    body.bed = static_cast<float>(canal.z - (cut ? canal.deep : canal.depth));
    body.shelfBed = static_cast<float>(canal.z - canal.depth);
    body.shelf = cut ? static_cast<float>(canal.shelf) : 0.f;
    body.batter = cut ? static_cast<float>(canal.batter) : 0.f;
    body.lip = cut && canal.lip > 0.0 ? static_cast<float>(canal.lip) : 0.f;
    body.centre = {static_cast<float>(canal.cx), static_cast<float>(canal.cy)};
    body.half = {static_cast<float>(canal.sx * 0.5), static_cast<float>(canal.sy * 0.5)};
    body.flow = {static_cast<float>(canal.flowX * canal.flow), static_cast<float>(canal.flowY * canal.flow)};
    return body;
}

WaterBody waterBodyFromRow(const MassingBox& row, float bed) {
    WaterBody body;
    body.kind = WaterKind::Pool;
    body.shape = WaterShape::Box;
    body.level = static_cast<float>(row.z1);
    body.bed = bed;
    body.shelfBed = body.bed;
    body.centre = {static_cast<float>(row.cx), static_cast<float>(row.cy)};
    body.half = {static_cast<float>(row.sx * 0.5), static_cast<float>(row.sy * 0.5)};
    const double a = row.rot * 3.14159265358979323846 / 180.0;
    body.cosYaw = static_cast<float>(std::cos(a));
    body.sinYaw = static_cast<float>(std::sin(a));
    return body;
}

std::size_t waterCellRuns(const MassingBox& row, const MassingGround& ground, float swimDepth, float cell,
                          WaterCellRun* out, std::size_t cap, WaterCellStats& stats) {
    stats = WaterCellStats{};
    if (!(row.sx > 0.0) || !(row.sy > 0.0) || !(cell > 0.f) || !ground.grid || ground.samplesX == 0 || ground.samplesY == 0 ||
        !(ground.spacing > 0.0)) {
        return 0;
    }
    const double a = row.rot * 3.14159265358979323846 / 180.0;
    const double c = std::cos(a), s = std::sin(a);
    const auto at = [&](double u, double w) {
        return massingGroundAt(ground.grid, ground.samplesX, ground.samplesY, ground.spacing, ground.originX, ground.originY,
                               row.cx + c * u - s * w, row.cy + s * u + c * w);
    };
    const double step = static_cast<double>(cell);
    const std::size_t nu = static_cast<std::size_t>(std::ceil(row.sx / step - 1e-9));
    const std::size_t nw = static_cast<std::size_t>(std::ceil(row.sy / step - 1e-9));
    const double level = row.z1;
    double gMin = std::numeric_limits<double>::max(), gMax = std::numeric_limits<double>::lowest();
    std::size_t written = 0;
    for (std::size_t j = 0; j < nw; ++j) {
        const double w0 = -0.5 * row.sy + step * static_cast<double>(j);
        const double w1 = std::min(w0 + step, 0.5 * row.sy);
        bool open = false;
        WaterCellRun run;
        const auto close = [&]() {
            if (!open) return;
            open = false;
            ++stats.runs;
            if (out && written < cap) out[written++] = run;
            else ++stats.runsDropped;
        };
        for (std::size_t i = 0; i < nu; ++i) {
            const double u0 = -0.5 * row.sx + step * static_cast<double>(i);
            const double u1 = std::min(u0 + step, 0.5 * row.sx);
            const double z[5] = {at(u0, w0), at(u1, w0), at(u0, w1), at(u1, w1), at(0.5 * (u0 + u1), 0.5 * (w0 + w1))};
            double hi = z[0], lo = z[0];
            for (const double v : z) {
                hi = std::max(hi, v);
                lo = std::min(lo, v);
            }
            // The field's own samples inside the cell: a cell off the field's grid can hold a sample higher than its
            // corners and middle read (the ground is bilinear between samples, so its highest lies on one).
            {
                double xMin = std::numeric_limits<double>::max(), xMax = std::numeric_limits<double>::lowest();
                double yMin = xMin, yMax = xMax;
                const double cu[4] = {u0, u1, u0, u1}, cw[4] = {w0, w0, w1, w1};
                for (int k = 0; k < 4; ++k) {
                    const double x = row.cx + c * cu[k] - s * cw[k], y = row.cy + s * cu[k] + c * cw[k];
                    xMin = std::min(xMin, x);
                    xMax = std::max(xMax, x);
                    yMin = std::min(yMin, y);
                    yMax = std::max(yMax, y);
                }
                const double last = 1e-9;
                const double fx0 = std::max(std::ceil((xMin - ground.originX) / ground.spacing - last), 0.0);
                const double fx1 = std::min(std::floor((xMax - ground.originX) / ground.spacing + last), static_cast<double>(ground.samplesX - 1));
                const double fy0 = std::max(std::ceil((yMin - ground.originY) / ground.spacing - last), 0.0);
                const double fy1 = std::min(std::floor((yMax - ground.originY) / ground.spacing + last), static_cast<double>(ground.samplesY - 1));
                for (double fy = fy0; fy <= fy1; fy += 1.0) {
                    for (double fx = fx0; fx <= fx1; fx += 1.0) {
                        const double dx = ground.originX + fx * ground.spacing - row.cx, dy = ground.originY + fy * ground.spacing - row.cy;
                        const double u = c * dx + s * dy, w = -s * dx + c * dy;
                        if (u < u0 - last || u > u1 + last || w < w0 - last || w > w1 + last) continue;
                        const double v = massingHeightFromValue(
                            ground.grid[static_cast<std::size_t>(fy) * ground.samplesX + static_cast<std::size_t>(fx)]);
                        hi = std::max(hi, v);
                        lo = std::min(lo, v);
                    }
                }
            }
            gMin = std::min(gMin, lo);
            gMax = std::max(gMax, hi);
            ++stats.cells;
            if (!(level - hi > static_cast<double>(swimDepth))) {
                close();
                continue;
            }
            ++stats.swimCells;
            if (!open) {
                open = true;
                run = WaterCellRun{static_cast<float>(u0), static_cast<float>(u1), static_cast<float>(w0), static_cast<float>(w1),
                                   static_cast<float>(lo), static_cast<float>(hi)};
            } else {
                run.u1 = static_cast<float>(u1);
                run.groundLow = std::min(run.groundLow, static_cast<float>(lo));
                run.groundHigh = std::max(run.groundHigh, static_cast<float>(hi));
            }
        }
        close();
    }
    stats.groundMin = static_cast<float>(gMin);
    stats.groundMax = static_cast<float>(gMax);
    return written;
}

WaterBody waterSea(float edgeX, float level, float bed, float buoyLine) {
    WaterBody body;
    body.kind = WaterKind::Sea;
    body.shape = WaterShape::HalfPlane;
    body.level = level;
    body.bed = bed;
    body.centre = {edgeX, 0.f};
    body.cosYaw = 1.f;
    body.sinYaw = 0.f;
    body.buoyLine = std::max(buoyLine, 0.f);
    return body;
}

WaterBody waterSeaSwimEdge(float edgeX, float swimEdgeX, float level, float bed, float buoyLine) {
    const float from = std::isfinite(swimEdgeX) ? std::max(edgeX, swimEdgeX) : edgeX;
    // The buoy line stays where it was: buoyLine out from edgeX. One already passed stays at the new edge (0: none).
    const float line = buoyLine > 0.f ? std::max(edgeX + buoyLine - from, 0.f) : 0.f;
    return waterSea(from, level, bed, line);
}

WaterExit waterExitFromRoad(const RoadWaterExit& exit) {
    WaterExit e;
    e.kind = exit.kind == RoadExitKind::Steps ? WaterExitKind::Steps : WaterExitKind::Ladder;
    e.foot = {static_cast<float>(exit.footX), static_cast<float>(exit.footY)};
    e.top = {static_cast<float>(exit.topX), static_cast<float>(exit.topY)};
    e.topZ = static_cast<float>(exit.topZ);
    e.out = {static_cast<float>(exit.outX), static_cast<float>(exit.outY)};
    return e;
}

WaterExit waterExitToEngine(const WaterExit& planExit, float side) {
    WaterExit e = planExit;
    e.foot = {planExit.foot.x - side * 0.5f, side * 0.5f - planExit.foot.y};
    e.top = {planExit.top.x - side * 0.5f, side * 0.5f - planExit.top.y};
    e.out.y = -planExit.out.y;
    return e;
}

WaterBody waterBodyToEngine(const WaterBody& planBody, float side) {
    WaterBody body = planBody;
    auto point = [side](Vec2 p) { return Vec2{p.x - side * 0.5f, side * 0.5f - p.y}; };
    body.centre = point(planBody.centre);
    body.sinYaw = -planBody.sinYaw; // y turned over: an angle turns the other way
    body.flow.y = -planBody.flow.y;
    for (std::size_t i = 0; i < planBody.pointCount; ++i) body.points[i] = point(planBody.points[i]);
    // The dive area's corners: y turned over swaps which is the low one.
    body.diveMin = {planBody.diveMin.x - side * 0.5f, side * 0.5f - planBody.diveMax.y};
    body.diveMax = {planBody.diveMax.x - side * 0.5f, side * 0.5f - planBody.diveMin.y};
    return body;
}

bool WaterBodies::add(const WaterBody& body) {
    if (count_ >= kWaterMaxBodies) return false;
    if (!std::isfinite(body.level) || !std::isfinite(body.bed) || !(body.bed <= body.level)) return false;
    switch (body.shape) {
    case WaterShape::Box:
        if (!(body.half.x > 0.f) || !(body.half.y > 0.f)) return false;
        break;
    case WaterShape::Polygon:
        if (body.pointCount < 3 || body.pointCount > kWaterMaxPoints) return false;
        break;
    case WaterShape::HalfPlane:
        break;
    }
    if (!std::isfinite(body.shelfBed) || !std::isfinite(body.shelf) || !std::isfinite(body.batter) || body.shelf < 0.f ||
        body.batter < 0.f || !std::isfinite(body.lip) || body.lip < 0.f)
        return false;
    // A dive area is a real box: finite corners, min under max on both axes.
    if (body.hasDiveArea && !(std::isfinite(body.diveMin.x) && std::isfinite(body.diveMin.y) && std::isfinite(body.diveMax.x) &&
                              std::isfinite(body.diveMax.y) && body.diveMin.x < body.diveMax.x && body.diveMin.y < body.diveMax.y))
        return false;
    const float axis = std::hypot(body.cosYaw, body.sinYaw);
    if (!(axis > 0.f)) return false;
    bodies_[count_] = body;
    bodies_[count_].cosYaw = body.cosYaw / axis;
    bodies_[count_].sinYaw = body.sinYaw / axis;
    ++count_;
    return true;
}

int WaterBodies::bodyAt(Vec2 p) const {
    int best = -1;
    for (std::size_t i = 0; i < count_; ++i) {
        const WaterBody& b = bodies_[i];
        if (!b.covers(p)) continue;
        if (best < 0) {
            best = static_cast<int>(i);
            continue;
        }
        const WaterBody& a = bodies_[static_cast<std::size_t>(best)];
        if (b.level > a.level || (b.level == a.level && b.bed < a.bed)) best = static_cast<int>(i);
    }
    return best;
}

float WaterBodies::surfaceOf(std::size_t i, Vec2 p, float t) const {
    const WaterBody& b = bodies_[i];
    if (b.waves && waves_) return b.level + seaHeight(*waves_, p.x * 100.f, p.y * 100.f, t) * 0.01f;
    return b.level;
}

bool WaterBodies::surfaceHeight(Vec2 p, float t, float& out) const {
    const int i = bodyAt(p);
    if (i < 0) return false;
    out = surfaceOf(static_cast<std::size_t>(i), p, t);
    return true;
}

float WaterBodies::depth(Vec2 p) const {
    const int i = bodyAt(p);
    if (i < 0) return 0.f;
    const WaterBody& b = bodies_[static_cast<std::size_t>(i)];
    return b.level - b.bedAt(p);
}

bool WaterBodies::addExit(const WaterExit& exit) {
    if (exitCount_ >= kWaterMaxExits) return false;
    const float len = std::hypot(exit.out.x, exit.out.y);
    if (!(len > 0.f) || !std::isfinite(len) || !std::isfinite(exit.foot.x) || !std::isfinite(exit.foot.y) ||
        !std::isfinite(exit.top.x) || !std::isfinite(exit.top.y) || !std::isfinite(exit.topZ))
        return false;
    exits_[exitCount_] = exit;
    exits_[exitCount_].out = {exit.out.x / len, exit.out.y / len};
    ++exitCount_;
    return true;
}

int WaterBodies::nearestExit(Vec2 p, float within) const {
    int best = -1;
    float bestSq = within < 0.f ? 3.0e38f : within * within;
    for (std::size_t i = 0; i < exitCount_; ++i) {
        const float dx = exits_[i].foot.x - p.x, dy = exits_[i].foot.y - p.y;
        const float sq = dx * dx + dy * dy;
        if (sq <= bestSq) {
            bestSq = sq;
            best = static_cast<int>(i);
        }
    }
    return best;
}

Vec2 WaterBodies::flowAt(Vec2 p) const {
    const int i = bodyAt(p);
    if (i < 0) return {};
    const WaterBody& b = bodies_[static_cast<std::size_t>(i)];
    Vec2 push = b.flow;
    if (b.shape == WaterShape::Box) {
        const float speed = std::hypot(b.flow.x, b.flow.y);
        if (speed > 0.f) {
            // Slack toward the walls either side of the flow: across the box, from its middle line.
            const Vec2 l = boxLocal(b, p);
            const float fx = (b.flow.x * b.cosYaw + b.flow.y * b.sinYaw) / speed;
            const float fy = (-b.flow.x * b.sinYaw + b.flow.y * b.cosYaw) / speed;
            const float across = std::fabs(-l.x * fy + l.y * fx);
            const float halfAcross = std::fabs(b.half.x * fy) + std::fabs(b.half.y * fx);
            const float u = halfAcross > 0.f ? std::min(across / halfAcross, 1.f) : 0.f;
            const float share = 1.f - (1.f - kWaterBankSlack) * u * u;
            push = {b.flow.x * share, b.flow.y * share};
        }
    } else if (b.shape == WaterShape::HalfPlane && b.buoyLine > 0.f) {
        const float past = b.out(p) - b.buoyLine;
        if (past > 0.f) {
            const float pull = std::min(past * kWaterBuoyPull, kWaterBuoyPullMax);
            push.x -= b.cosYaw * pull;
            push.y -= b.sinYaw * pull;
        }
    }
    return push;
}

bool WaterBodies::overWater(Vec2 p, float groundZ, float margin) const {
    for (std::size_t i = 0; i < count_; ++i) {
        const WaterBody& b = bodies_[i];
        if (b.covers(p) && !(groundZ > b.level + margin)) return true;
    }
    return false;
}

bool WaterBodies::onSteps(Vec2 p, float groundZ, float slack, float margin) const {
    for (std::size_t i = 0; i < exitCount_; ++i) {
        const WaterExit& e = exits_[i];
        if (e.kind != WaterExitKind::Steps || !(groundZ < e.topZ - slack)) continue;
        // Across the wall: 0 at the wall's face, growing into the water. Along it: 0 at the head, `run` at the foot.
        const float across = kWaterStepsFootIn - ((p.x - e.foot.x) * e.out.x + (p.y - e.foot.y) * e.out.y);
        if (across < -margin || across > kWaterStepsWidth + margin) continue;
        const Vec2 wall{-e.out.y, e.out.x};
        const float run = (e.foot.x - e.top.x) * wall.x + (e.foot.y - e.top.y) * wall.y;
        const float along = ((p.x - e.top.x) * wall.x + (p.y - e.top.y) * wall.y) * (run < 0.f ? -1.f : 1.f);
        if (along >= -margin && along <= std::fabs(run) + margin) return true;
    }
    return false;
}

WaterCamera WaterBodies::camera(Vec2 p, float z, float t, float margin) const {
    WaterCamera cam;
    for (std::size_t i = 0; i < count_; ++i) {
        const WaterBody& b = bodies_[i];
        if (!b.covers(p)) continue;
        const float surface = surfaceOf(i, p, t);
        if (!(z < surface + margin) || z < b.bed - margin) continue;
        const float depth = std::max(surface - z, 0.f);
        if (!cam.under || depth > cam.depth) {
            cam.under = true;
            cam.body = static_cast<int>(i);
            cam.depth = depth;
            cam.surface = surface;
        }
    }
    return cam;
}

WaterDive WaterBodies::dive(Vec2 p) const {
    WaterDive d;
    d.body = bodyAt(p);
    if (d.body < 0) return d;
    const WaterBody& b = bodies_[static_cast<std::size_t>(d.body)];
    if (!b.swimDeep) return d;
    d.allowed = b.divesAt(p);
    if (b.hasDiveArea) {
        struct Side {
            float inside; // m in from this side (negative past it)
            Vec2 inward;
            Vec2 past;    // a point kWaterDiveSideProbe m past the side's middle
        };
        const float midX = (b.diveMin.x + b.diveMax.x) * 0.5f;
        const float midY = (b.diveMin.y + b.diveMax.y) * 0.5f;
        const Side sides[4] = {
            {p.x - b.diveMin.x, {1.f, 0.f}, {b.diveMin.x - kWaterDiveSideProbe, midY}},
            {b.diveMax.x - p.x, {-1.f, 0.f}, {b.diveMax.x + kWaterDiveSideProbe, midY}},
            {p.y - b.diveMin.y, {0.f, 1.f}, {midX, b.diveMin.y - kWaterDiveSideProbe}},
            {b.diveMax.y - p.y, {0.f, -1.f}, {midX, b.diveMax.y + kWaterDiveSideProbe}},
        };
        for (const Side& s : sides) {
            if (!b.covers(s.past)) continue; // a wall or a bank: the swimmer is stopped there, not pushed
            if (s.inside < d.edgeDistance) {
                d.edgeDistance = s.inside;
                d.edgeInward = s.inward;
            }
        }
    } else if (b.shape == WaterShape::HalfPlane && b.buoyLine > 0.f) {
        d.edgeDistance = b.buoyLine - b.out(p);
        d.edgeInward = {-b.cosYaw, -b.sinYaw};
    }
    return d;
}

float waterWadeFactor(float depth) {
    if (!(depth > 0.f)) return 1.f;
    if (depth <= kWaterWadeDepth) return 1.f - (1.f - kWaterWadeFactor) * (depth / kWaterWadeDepth);
    if (depth >= kWaterSwimDepth) return kWaterDeepFactor;
    return kWaterWadeFactor -
           (kWaterWadeFactor - kWaterDeepFactor) * ((depth - kWaterWadeDepth) / (kWaterSwimDepth - kWaterWadeDepth));
}

WaterState waterState(const WaterBodies& water, const WaterCapsule& capsule, float t) {
    WaterState s;
    const int i = water.bodyAt(capsule.p);
    if (i < 0) return s;
    const WaterBody& b = water.body(static_cast<std::size_t>(i));
    const float surface = water.surfaceOf(static_cast<std::size_t>(i), capsule.p, t);
    const float immersion = surface - capsule.feetZ;
    if (!(immersion > 0.f)) return s; // over the water: on a bridge, in the air
    const float ground = capsule.hasGround && std::isfinite(capsule.groundZ) ? capsule.groundZ : b.bedAt(capsule.p);
    const float column = std::max(surface - ground, 0.f);
    s.body = i;
    s.surface = surface;
    s.column = column;
    s.immersion = immersion;
    s.submerged = capsule.height > 0.f ? std::clamp(immersion / capsule.height, 0.f, 1.f) : 1.f;
    s.flow = water.flowAt(capsule.p);
    const bool swim = column > kWaterSwimDepth || (capsule.swimming && column >= kWaterSwimExit);
    if (swim) {
        s.mode = WaterMode::Swim;
        s.speedFactor = kWaterDeepFactor;
        return s;
    }
    // Wading: as deep as the feet are in it (a hop out of a wade is less held than the wade).
    const float wet = std::min(column, immersion);
    s.mode = wet > kWaterWadeDepth ? WaterMode::DeepWade : WaterMode::Wade;
    s.speedFactor = waterWadeFactor(wet);
    return s;
}

float waterSwimFeetZ(float surface, float t) {
    return surface - kWaterSwimDraft + kWaterBobHeight * std::sin(kTwoPi * t / kWaterBobPeriod);
}

float WaterRipples::amplitudeOf(const Slot& s) {
    if (!(s.life > 0.f) || s.age >= s.life) return 0.f;
    const float t = s.age / s.life;
    const float rise = std::min(s.age / 0.06f, 1.f);
    const float fall = 1.f - t;
    return s.strength * rise * fall * std::sqrt(fall);
}

void WaterRipples::add(Vec2 p, float strength, float life, float speed, float radius) {
    if (!(strength > 0.f) || !(life > 0.f) || !std::isfinite(p.x) || !std::isfinite(p.y)) return;
    std::size_t pick = 0;
    float faintest = 2.f;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        // An empty or spent slot first; else the faintest ring now. A ring just added has not risen yet, so its
        // full strength stands for it.
        const Slot& s = slots_[i];
        const bool dead = !(s.life > 0.f) || s.age >= s.life;
        const float now = dead ? -1.f : (s.age < 0.06f ? s.strength : amplitudeOf(s));
        if (now < faintest) {
            faintest = now;
            pick = i;
        }
    }
    Slot& s = slots_[pick];
    s.p = p;
    s.age = 0.f;
    s.life = life;
    s.strength = std::min(strength, 1.f);
    s.speed = std::max(speed, 0.f);
    s.radius = std::max(radius, 0.f);
}

void WaterRipples::advance(float dt) {
    if (!(dt > 0.f)) return;
    for (Slot& s : slots_) {
        if (!(s.life > 0.f)) continue;
        s.age += dt;
        if (s.age >= s.life) s = Slot{};
    }
}

WaterRing WaterRipples::ring(std::size_t i) const {
    WaterRing r;
    if (i >= slots_.size()) return r;
    const Slot& s = slots_[i];
    r.amplitude = amplitudeOf(s);
    if (r.amplitude > 0.f) {
        r.p = s.p;
        r.radius = s.radius + s.speed * s.age;
    }
    return r;
}

std::size_t WaterRipples::live() const {
    std::size_t n = 0;
    for (const Slot& s : slots_) n += (amplitudeOf(s) > 0.f || (s.life > 0.f && s.age < 0.06f)) ? 1u : 0u;
    return n;
}

float waterSplashStrength(float fallSpeed) {
    const float share = std::isfinite(fallSpeed) ? std::clamp(fallSpeed / kWaterSplashFall, 0.f, 1.f) : 0.f;
    return kWaterSplashMin + (1.f - kWaterSplashMin) * share;
}

WaterStirEvents WaterStir::step(WaterRipples& rings, const WaterState& state, Vec2 p, Vec2 velocity, float fallSpeed, float dt) {
    WaterStirEvents e;
    const bool in = state.mode != WaterMode::Dry && state.immersion > 0.f;
    if (in && !in_) {
        e.entered = true;
        e.splash = waterSplashStrength(fallSpeed);
        rings.add(p, e.splash, kWaterSplashLife, kWaterSplashSpeed, 0.15f);
        rings.add(p, 0.6f * e.splash, kWaterSplashLife, 0.55f * kWaterSplashSpeed, 0.05f);
        sinceRing_ = 0.f;
    }
    e.left = !in && in_;
    in_ = in;
    if (!in) {
        moving_ = false;
        return e;
    }
    const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
    e.speed = std::isfinite(speed) ? speed : 0.f;
    moving_ = e.speed > (moving_ ? kWaterWakeStop : kWaterWakeSpeed);
    e.moving = moving_;
    sinceRing_ += std::max(dt, 0.f);
    if (e.moving && sinceRing_ >= kWaterWakeEvery) {
        sinceRing_ = 0.f;
        // The deeper in, the more water it pushes; a swimmer's stroke as much as a deep wade.
        const float push = std::clamp(0.35f + 0.5f * state.immersion, 0.35f, 0.85f);
        rings.add(p, push * std::clamp(e.speed / 1.5f, 0.4f, 1.f), kWaterWakeLife, std::clamp(e.speed / 3.f, 0.3f, 0.9f), 0.2f);
        e.fed = true;
    } else if (!e.moving && sinceRing_ >= kWaterIdleEvery) {
        sinceRing_ = 0.f;
        rings.add(p, 0.22f, kWaterIdleLife, 0.45f, 0.22f);
        e.fed = true;
    }
    return e;
}

void WaterWetness::step(float immersion, float height, float dt, float dryScale, float waterSilt) {
    const float passed = std::max(dt, 0.f);
    if (immersion > 0.f && std::isfinite(immersion)) {
        // A full dunk carries the line over the head.
        const float reach = std::min(immersion, std::max(height, 0.f) + 0.2f);
        // What was wet higher up stays in the line while it is still more wet than dry.
        line = wetness >= 0.5f ? std::max(line, reach) : reach;
        wetness = 1.f;
        silt = std::isfinite(waterSilt) ? std::clamp(waterSilt, 0.f, 1.f) : 0.f;
        return;
    }
    wetness = std::max(wetness - passed * std::max(dryScale, 0.f) / kWaterDryTime, 0.f);
    // A stain keeps its line once dry: the tide line shows most then.
    if (!(wetness > 0.f) && !(silt > 0.f)) {
        line = 0.f;
    }
}

} // namespace ftcore
