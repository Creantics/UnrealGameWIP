#include "ftcore/WaterLevels.h"

#include "ftcore/Json.h"
#include "ftcore/MassingPlan.h"
#include "ftcore/SeaAccess.h"
#include "ftcore/WaterBodies.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <limits>
#include <queue>
#include <utility>

namespace ftcore {

namespace {

constexpr double kPi = 3.14159265358979323846;

bool noteKey(std::string_view key) { return !key.empty() && key[0] == '_'; }

struct Reader {
    std::string* error;

    bool fail(const std::string& where, const std::string& what) {
        if (error) *error = where + ": " + what;
        return false;
    }
    bool num(JsonValue v, const std::string& where, double& out) {
        if (!v.isNumber() || !std::isfinite(v.number())) return fail(where, "expected a number");
        out = v.number();
        return true;
    }
    bool name(JsonValue v, const std::string& where, std::string& out) {
        if (!v.isString() || v.string().empty()) return fail(where, "expected a non-empty string");
        out = std::string(v.string());
        return true;
    }
    bool names(JsonValue v, const std::string& where, std::size_t minN, std::size_t maxN, std::vector<std::string>& out) {
        if (!v.isArray()) return fail(where, "expected an array of names");
        if (v.size() < minN || v.size() > maxN)
            return fail(where, "expected " + std::to_string(minN) + ".." + std::to_string(maxN) + " names");
        out.clear();
        for (std::uint32_t i = 0; i < v.size(); ++i) {
            std::string s;
            if (!name(v[i], where + "[" + std::to_string(i) + "]", s)) return false;
            if (std::find(out.begin(), out.end(), s) != out.end()) return fail(where, "\"" + s + "\" is named twice");
            out.push_back(std::move(s));
        }
        return true;
    }
    bool point(JsonValue v, const std::string& where, std::size_t n, double* out) {
        if (!v.isArray() || v.size() != n) return fail(where, "expected " + std::to_string(n) + " numbers");
        for (std::uint32_t i = 0; i < n; ++i)
            if (!num(v[i], where + "[" + std::to_string(i) + "]", out[i])) return false;
        return true;
    }
    bool keys(JsonValue v, const std::string& where, std::initializer_list<std::string_view> allowed) {
        if (!v.isObject()) return fail(where, "expected an object");
        for (std::uint32_t i = 0; i < v.size(); ++i) {
            const std::string_view k = v.key(i);
            if (noteKey(k)) continue;
            if (std::find(allowed.begin(), allowed.end(), k) == allowed.end()) return fail(where + "." + std::string(k), "unknown key");
        }
        return true;
    }
};

template <class T>
int indexById(const std::vector<T>& v, std::string_view id) {
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i].id == id) return static_cast<int>(i);
    return -1;
}

bool parseInto(std::string_view json, WaterFile& f, std::string* error) {
    Reader r{error};
    JsonDocument doc;
    std::string jsonError;
    if (!doc.parse(json, &jsonError)) return r.fail("water file", "bad JSON: " + jsonError);
    const JsonValue root = doc.root();
    if (!r.keys(root, "water file", {"world", "states", "bodies", "reaches", "volumes"})) return false;
    for (const char* k : {"world", "states", "bodies", "reaches"})
        if (!root.has(k)) return r.fail(k, "missing");
    if (!r.name(root["world"], "world", f.world)) return false;
    if (!r.names(root["states"], "states", 1, kWaterFileStatesMax, f.states)) return false;

    const JsonValue bodies = root["bodies"];
    if (!bodies.isArray() || bodies.size() == 0) return r.fail("bodies", "expected an array of 1 or more bodies");
    for (std::uint32_t i = 0; i < bodies.size(); ++i) {
        const std::string at = "bodies[" + std::to_string(i) + "]";
        const JsonValue b = bodies[i];
        if (!r.keys(b, at, {"id", "kind", "rows"})) return false;
        WaterFileBody body;
        if (!r.name(b["id"], at + ".id", body.id)) return false;
        if (indexById(f.bodies, body.id) >= 0) return r.fail(at + ".id", "\"" + body.id + "\" is named twice");
        const std::string_view kind = b["kind"].string();
        if (kind == "still") body.kind = WaterFileKind::Still;
        else if (kind == "flowing") body.kind = WaterFileKind::Flowing;
        else if (kind == "sea") body.kind = WaterFileKind::Sea;
        else return r.fail(at + ".kind", "expected still, flowing or sea");
        if (!r.names(b["rows"], at + ".rows", 1, 100000, body.rows)) return false;
        f.bodies.push_back(std::move(body));
    }

    const JsonValue reaches = root["reaches"];
    if (!reaches.isArray() || reaches.size() == 0) return r.fail("reaches", "expected an array of 1 or more reaches");
    std::vector<std::string> downstreamNames;
    for (std::uint32_t i = 0; i < reaches.size(); ++i) {
        const std::string at = "reaches[" + std::to_string(i) + "]";
        const JsonValue v = reaches[i];
        if (!r.keys(v, at, {"id", "body", "rows", "bedZ", "wallTopZ", "levels", "downstream"})) return false;
        WaterReach reach;
        if (!r.name(v["id"], at + ".id", reach.id)) return false;
        if (indexById(f.reaches, reach.id) >= 0) return r.fail(at + ".id", "\"" + reach.id + "\" is named twice");
        std::string body;
        if (!r.name(v["body"], at + ".body", body)) return false;
        reach.body = indexById(f.bodies, body);
        if (reach.body < 0) return r.fail(at + ".body", "\"" + body + "\" is not a body");
        if (!r.names(v["rows"], at + ".rows", 1, 100000, reach.rows)) return false;
        if (!r.num(v["bedZ"], at + ".bedZ", reach.bedZ) || !r.num(v["wallTopZ"], at + ".wallTopZ", reach.wallTopZ)) return false;
        const JsonValue lv = v["levels"];
        if (!lv.isObject()) return r.fail(at + ".levels", "expected an object of state: level");
        for (std::uint32_t k = 0; k < lv.size(); ++k) {
            const std::string_view s = lv.key(k);
            if (noteKey(s)) continue;
            const int si = static_cast<int>(std::find(f.states.begin(), f.states.end(), s) - f.states.begin());
            if (si >= static_cast<int>(f.states.size())) return r.fail(at + ".levels." + std::string(s), "not a state");
            const JsonValue x = lv.value(k);
            if (x.isNull()) reach.dry = static_cast<std::uint8_t>(reach.dry | (1u << si));
            else if (!r.num(x, at + ".levels." + std::string(s), reach.level[static_cast<std::size_t>(si)])) return false;
        }
        for (const std::string& s : f.states)
            if (!lv.has(s)) return r.fail(at + ".levels", "no level for state \"" + s + "\"");
        std::string down;
        if (v.has("downstream") && !r.name(v["downstream"], at + ".downstream", down)) return false;
        downstreamNames.push_back(down);
        f.reaches.push_back(std::move(reach));
    }
    for (std::size_t i = 0; i < f.reaches.size(); ++i) {
        if (downstreamNames[i].empty()) continue;
        f.reaches[i].downstream = indexById(f.reaches, downstreamNames[i]);
        if (f.reaches[i].downstream < 0)
            return r.fail("reaches[" + std::to_string(i) + "].downstream", "\"" + downstreamNames[i] + "\" is not a reach");
    }

    const JsonValue volumes = root["volumes"];
    if (root.has("volumes") && !volumes.isArray()) return r.fail("volumes", "expected an array");
    for (std::uint32_t i = 0; i < volumes.size(); ++i) {
        const std::string at = "volumes[" + std::to_string(i) + "]";
        const JsonValue v = volumes[i];
        if (!r.keys(v, at, {"id", "kind", "rows", "deepAllowed", "startPost", "onlyEntry", "exits", "circle", "wayOutException"}))
            return false;
        WaterVolume vol;
        if (!r.name(v["id"], at + ".id", vol.id)) return false;
        if (indexById(f.volumes, vol.id) >= 0) return r.fail(at + ".id", "\"" + vol.id + "\" is named twice");
        const std::string_view kind = v["kind"].string();
        if (kind == "dive") vol.dive = true;
        else if (kind != "swim") return r.fail(at + ".kind", "expected swim or dive");
        if (!r.names(v["rows"], at + ".rows", 1, 100000, vol.rows)) return false;
        if (v.has("deepAllowed")) {
            if (!v["deepAllowed"].isBool()) return r.fail(at + ".deepAllowed", "expected true or false");
            vol.deepAllowed = v["deepAllowed"].boolean();
        }
        if (v.has("startPost")) {
            if (!r.point(v["startPost"], at + ".startPost", 3, vol.post.data())) return false;
            vol.hasPost = true;
        }
        if (v.has("onlyEntry") && !r.name(v["onlyEntry"], at + ".onlyEntry", vol.onlyEntry)) return false;
        if (v.has("exits")) {
            const JsonValue e = v["exits"];
            if (!e.isArray()) return r.fail(at + ".exits", "expected an array of [x, y]");
            for (std::uint32_t k = 0; k < e.size(); ++k) {
                std::array<double, 3> p{0.0, 0.0, std::numeric_limits<double>::quiet_NaN()};
                const std::string ek = at + ".exits[" + std::to_string(k) + "]";
                if (!e[k].isArray() || (e[k].size() != 2 && e[k].size() != 3)) return r.fail(ek, "expected [x, y] or [x, y, topZ]");
                if (!r.point(e[k], ek, e[k].size(), p.data())) return false;
                vol.exits.push_back(p);
            }
        }
        if (v.has("circle")) {
            if (!vol.dive) return r.fail(at + ".circle", "only a dive has a circle");
            if (!r.point(v["circle"], at + ".circle", 3, vol.circle.data())) return false;
            if (!(vol.circle[2] > 0.0)) return r.fail(at + ".circle", "the radius must be over 0");
            vol.hasCircle = true;
        }
        if (v.has("wayOutException") && !r.name(v["wayOutException"], at + ".wayOutException", vol.wayOutException)) return false;
        f.volumes.push_back(std::move(vol));
    }
    return true;
}

const MassingBox* findRow(const std::vector<MassingBox>& boxes, std::string_view id) {
    for (const MassingBox& b : boxes)
        if (b.id == id) return &b;
    return nullptr;
}

struct Bounds {
    double minX, minY, maxX, maxY;
};

Bounds boundsOf(const MassingBox& b) {
    const double a = b.rot * kPi / 180.0, c = std::fabs(std::cos(a)), s = std::fabs(std::sin(a));
    const double hx = (b.sx * c + b.sy * s) / 2, hy = (b.sx * s + b.sy * c) / 2;
    return {b.cx - hx, b.cy - hy, b.cx + hx, b.cy + hy};
}

bool squareTurn(const MassingBox& b) {
    const double q = std::fmod(std::fabs(b.rot), 90.0);
    return q < 1e-6 || 90.0 - q < 1e-6;
}

bool touches(const Bounds& a, const Bounds& b) {
    return a.minX <= b.maxX + kWaterTouchM && b.minX <= a.maxX + kWaterTouchM && a.minY <= b.maxY + kWaterTouchM &&
           b.minY <= a.maxY + kWaterTouchM;
}

bool wet(const WaterReach& r, int s) { return !(r.dry & (1u << s)); }

} // namespace

int WaterFile::stateIndex(std::string_view name) const {
    for (std::size_t i = 0; i < states.size(); ++i)
        if (states[i] == name) return static_cast<int>(i);
    return -1;
}

int WaterFile::reachIndex(std::string_view id) const { return indexById(reaches, id); }

int WaterFile::reachOfRow(std::string_view row) const {
    for (std::size_t i = 0; i < reaches.size(); ++i)
        for (const std::string& x : reaches[i].rows)
            if (x == row) return static_cast<int>(i);
    return -1;
}

bool parseWaterFile(std::string_view json, WaterFile& out, std::string* error) {
    WaterFile f;
    if (!parseInto(json, f, error)) {
        out = WaterFile{};
        return false;
    }
    out = std::move(f);
    return true;
}

double waterLevel(const WaterFile& file, int reach, int state) {
    if (reach < 0 || static_cast<std::size_t>(reach) >= file.reaches.size()) return std::numeric_limits<double>::quiet_NaN();
    const WaterReach& r = file.reaches[static_cast<std::size_t>(reach)];
    const int s = (state < 0 || static_cast<std::size_t>(state) >= file.states.size()) ? 0 : state;
    return wet(r, s) ? r.level[static_cast<std::size_t>(s)] : std::numeric_limits<double>::quiet_NaN();
}

bool waterRowCovers(const MassingBox& box, double x, double y) {
    const double a = box.rot * kPi / 180.0, c = std::cos(a), s = std::sin(a);
    const double dx = x - box.cx, dy = y - box.cy;
    const double u = dx * c + dy * s, w = -dx * s + dy * c;
    return std::fabs(u) <= box.sx / 2 + 1e-9 && std::fabs(w) <= box.sy / 2 + 1e-9;
}

namespace {

// A volume's water in a state and its ways out, shared by waterWayOut and waterSwimReach. rects: the cells to read
// (a dive with a circle: cut to the circle's square); full: the rows' whole footprints, which say where a wall is.
struct Gathered {
    std::vector<Bounds> rects, full;
    std::vector<SeaRect> water;
    std::vector<int> reachOf;
    std::vector<SeaPoint> exits;
    std::size_t ladders = 0;
};

bool gather(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell, Gathered& g,
            std::string* error) {
    auto fail = [&](const std::string& what) {
        if (error) *error = what;
        return false;
    };
    if (volume < 0 || static_cast<std::size_t>(volume) >= file.volumes.size()) return fail("no such volume");
    if (state < 0 || static_cast<std::size_t>(state) >= file.states.size()) return fail("no such state");
    if (!(cell >= 0.25)) return fail("cell under 0.25 m");
    const WaterVolume& v = file.volumes[static_cast<std::size_t>(volume)];
    for (const std::string& id : v.rows) {
        const MassingBox* b = findRow(boxes, id);
        if (!b) return fail(v.id + ": row " + id + " is not in the table");
        if (!squareTurn(*b)) return fail(v.id + ": row " + id + " is turned by " + std::to_string(b->rot) + " degrees");
        const int ri = file.reachOfRow(id);
        if (ri < 0) return fail(v.id + ": row " + id + " is in no reach");
        if (!wet(file.reaches[static_cast<std::size_t>(ri)], state)) continue; // dry in this state: nothing to swim
        Bounds bb = boundsOf(*b);
        g.full.push_back(bb);
        if (v.hasCircle) { // a dive with a circle: only the circle's square of the row is its water
            bb = {std::max(bb.minX, v.circle[0] - v.circle[2]), std::max(bb.minY, v.circle[1] - v.circle[2]),
                  std::min(bb.maxX, v.circle[0] + v.circle[2]), std::min(bb.maxY, v.circle[1] + v.circle[2])};
            if (bb.minX >= bb.maxX || bb.minY >= bb.maxY) continue;
        }
        g.rects.push_back(bb);
        g.water.push_back({bb.minX, bb.minY, bb.maxX, bb.maxY});
        g.reachOf.push_back(ri);
    }
    if (g.rects.empty()) return true; // the volume is dry in this state
    // Its own exits: a ladder or steps always; an edge only where it meets this state's level.
    double level = -std::numeric_limits<double>::infinity();
    for (int ri : g.reachOf) level = std::max(level, file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(state)]);
    for (const auto& e : v.exits)
        if (std::isnan(e[2]) || e[2] <= level + kWaterLowWallM) g.exits.push_back({e[0], e[1]});
    if (!v.wayOutException.empty()) return true; // its ways out are exactly its own exits: no wall is one, no ladder
    auto inWater = [&](double x, double y) {
        for (const Bounds& b : g.full)
            if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY) return true;
        return false;
    };
    // Each row's four edges, sampled every cell; a sample whose outside (half a cell out) is water is not a wall.
    for (std::size_t i = 0; i < g.rects.size(); ++i) {
        const Bounds& b = g.rects[i];
        const WaterReach& reach = file.reaches[static_cast<std::size_t>(g.reachOf[i])];
        const bool low = reach.wallTopZ <= reach.level[static_cast<std::size_t>(state)] + kWaterLowWallM;
        struct Edge {
            double x0, y0, x1, y1, ox, oy;
        };
        const Edge edges[4] = {{b.minX, b.minY, b.maxX, b.minY, 0, -1}, {b.maxX, b.minY, b.maxX, b.maxY, 1, 0},
                               {b.maxX, b.maxY, b.minX, b.maxY, 0, 1}, {b.minX, b.maxY, b.minX, b.minY, -1, 0}};
        for (const Edge& e : edges) {
            const double len = std::hypot(e.x1 - e.x0, e.y1 - e.y0);
            const int n = std::max(1, static_cast<int>(std::ceil(len / cell)));
            // Runs of wall along the edge, each laid out as a ladder run or a low wall's points.
            double runStart = -1.0;
            auto closeRun = [&](double t0, double t1) {
                if (low) return;
                const double runLen = (t1 - t0) * len;
                const int ladders = std::max(1, static_cast<int>(std::floor(runLen / kWaterLadderEveryM)));
                for (int k = 0; k < ladders; ++k) {
                    const double t = t0 + (t1 - t0) * (k + 0.5) / ladders;
                    g.exits.push_back({e.x0 + (e.x1 - e.x0) * t, e.y0 + (e.y1 - e.y0) * t});
                    ++g.ladders;
                }
            };
            for (int k = 0; k <= n; ++k) {
                const double t = static_cast<double>(k) / n;
                const double x = e.x0 + (e.x1 - e.x0) * t, y = e.y0 + (e.y1 - e.y0) * t;
                const bool wall = !inWater(x + e.ox * cell * 0.5, y + e.oy * cell * 0.5);
                if (wall) {
                    if (low) g.exits.push_back({x, y});
                    if (runStart < 0.0) runStart = t;
                } else if (runStart >= 0.0) {
                    closeRun(runStart, t);
                    runStart = -1.0;
                }
            }
            if (runStart >= 0.0) closeRun(runStart, 1.0);
        }
    }
    return true;
}

// Dijkstra over a grid: 8-neighbour steps (cell, or cell * sqrt 2 diagonally, never cutting a closed corner) through
// passable cells, from seeds already set in dist.
void spread(std::size_t nx, std::size_t ny, double cell, const std::vector<char>& open, std::vector<double>& dist) {
    using Item = std::pair<double, std::size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
    for (std::size_t k = 0; k < dist.size(); ++k)
        if (dist[k] < std::numeric_limits<double>::infinity()) q.push({dist[k], k});
    const double diag = cell * std::sqrt(2.0);
    while (!q.empty()) {
        const Item top = q.top();
        q.pop();
        if (top.first > dist[top.second]) continue;
        const std::size_t i = top.second % nx, j = top.second / nx;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                if (di == 0 && dj == 0) continue;
                const long ni = static_cast<long>(i) + di, nj = static_cast<long>(j) + dj;
                if (ni < 0 || nj < 0 || ni >= static_cast<long>(nx) || nj >= static_cast<long>(ny)) continue;
                const std::size_t k = static_cast<std::size_t>(nj) * nx + static_cast<std::size_t>(ni);
                if (!open[k]) continue;
                if (di != 0 && dj != 0 && (!open[j * nx + static_cast<std::size_t>(ni)] || !open[static_cast<std::size_t>(nj) * nx + i]))
                    continue;
                const double d = top.first + ((di != 0 && dj != 0) ? diag : cell);
                if (d < dist[k]) {
                    dist[k] = d;
                    q.push({d, k});
                }
            }
    }
}

} // namespace

bool waterWayOut(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                 WaterWayOut& out, std::string* error) {
    out = WaterWayOut{};
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error)) return false;
    if (g.rects.empty()) return true; // the volume is dry in this state
    const WaterVolume& v = file.volumes[static_cast<std::size_t>(volume)];
    const std::vector<Bounds>& rects = g.rects;
    const std::vector<SeaRect>& water = g.water;
    const std::vector<SeaPoint>& exits = g.exits;
    out.ladders = g.ladders;
    out.exits = exits.size();
    if (exits.empty()) { // no way out at all: every cell is too far
        out.worst = std::numeric_limits<double>::infinity();
        out.worstX = (rects[0].minX + rects[0].maxX) / 2;
        out.worstY = (rects[0].minY + rects[0].maxY) / 2;
        return true;
    }
    SeaReach reach;
    std::string seaError;
    if (!seaExitReach(water, {}, exits, cell, kWaterWayOutM, reach, &seaError)) {
        if (error) *error = v.id + ": " + seaError;
        return false;
    }
    out.worst = reach.worst;
    out.worstX = reach.worstX;
    out.worstY = reach.worstY;
    return true;
}

bool waterSwimReach(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                    WaterSwimReach& out, std::string* error) {
    out = WaterSwimReach{};
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error)) return false;
    if (g.rects.empty()) return true; // dry in this state
    Bounds u = g.rects[0];
    for (const Bounds& b : g.rects)
        u = {std::min(u.minX, b.minX), std::min(u.minY, b.minY), std::max(u.maxX, b.maxX), std::max(u.maxY, b.maxY)};
    const std::size_t nx = static_cast<std::size_t>(std::ceil((u.maxX - u.minX) / cell));
    const std::size_t ny = static_cast<std::size_t>(std::ceil((u.maxY - u.minY) / cell));
    if (nx == 0 || ny == 0 || nx * ny > 50000000) {
        if (error) *error = "the grid is empty or over 50 million cells";
        return false;
    }
    // The solids: boxes of another kind that stand out of the water over this volume.
    std::vector<const MassingBox*> solids;
    for (const MassingBox& b : boxes) {
        if (b.kind == "water") continue;
        const Bounds bb = boundsOf(b);
        if (bb.maxX < u.minX || bb.minX > u.maxX || bb.maxY < u.minY || bb.minY > u.maxY) continue;
        solids.push_back(&b);
    }
    std::vector<double> levelOf(nx * ny, std::numeric_limits<double>::quiet_NaN()); // NaN: not open water
    for (std::size_t j = 0; j < ny; ++j)
        for (std::size_t i = 0; i < nx; ++i) {
            const double x = u.minX + (static_cast<double>(i) + 0.5) * cell, y = u.minY + (static_cast<double>(j) + 0.5) * cell;
            for (std::size_t k = 0; k < g.rects.size(); ++k) {
                const Bounds& b = g.rects[k];
                if (x < b.minX || x > b.maxX || y < b.minY || y > b.maxY) continue;
                const double lv = file.reaches[static_cast<std::size_t>(g.reachOf[k])].level[static_cast<std::size_t>(state)];
                bool blocked = false;
                for (const MassingBox* s : solids)
                    if (s->z1 > lv && s->z0 < lv && waterRowCovers(*s, x, y)) {
                        blocked = true;
                        break;
                    }
                if (!blocked) levelOf[j * nx + i] = lv;
                break;
            }
        }
    std::vector<char> open(nx * ny, 0);
    for (std::size_t k = 0; k < nx * ny; ++k) open[k] = std::isnan(levelOf[k]) ? 0 : 1;
    std::vector<double> dist(nx * ny, std::numeric_limits<double>::infinity());
    const long snap = static_cast<long>(std::ceil(kWaterExitSnapM / cell));
    out.exits = g.exits.size();
    for (const SeaPoint& e : g.exits) {
        // The nearest open cell within kWaterExitSnapM of the way out seeds the swim.
        const long ci = static_cast<long>(std::floor((e.x - u.minX) / cell)), cj = static_cast<long>(std::floor((e.y - u.minY) / cell));
        double best = std::numeric_limits<double>::infinity();
        std::size_t at = 0;
        for (long dj = -snap; dj <= snap; ++dj)
            for (long di = -snap; di <= snap; ++di) {
                const long i = ci + di, j = cj + dj;
                if (i < 0 || j < 0 || i >= static_cast<long>(nx) || j >= static_cast<long>(ny)) continue;
                const std::size_t k = static_cast<std::size_t>(j) * nx + static_cast<std::size_t>(i);
                if (!open[k]) continue;
                const double d = std::hypot(u.minX + (static_cast<double>(i) + 0.5) * cell - e.x, u.minY + (static_cast<double>(j) + 0.5) * cell - e.y);
                if (d < best) {
                    best = d;
                    at = k;
                }
            }
        if (best <= kWaterExitSnapM) {
            ++out.seeded;
            dist[at] = std::min(dist[at], best);
        }
    }
    spread(nx, ny, cell, open, dist);
    for (std::size_t c = 0; c < nx * ny; ++c) {
        if (!open[c]) continue;
        ++out.cells;
        if (dist[c] == std::numeric_limits<double>::infinity()) {
            ++out.unreachable;
            continue;
        }
        if (dist[c] > out.farthest) {
            out.farthest = dist[c];
            out.farX = u.minX + (static_cast<double>(c % nx) + 0.5) * cell;
            out.farY = u.minY + (static_cast<double>(c / nx) + 0.5) * cell;
        }
    }
    return true;
}

bool waterDiveAir(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                  WaterDiveAir& out, std::string* error) {
    out = WaterDiveAir{};
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error)) return false;
    if (g.rects.empty()) return true; // dry in this state
    Bounds u = g.rects[0];
    for (const Bounds& b : g.rects)
        u = {std::min(u.minX, b.minX), std::min(u.minY, b.minY), std::max(u.maxX, b.maxX), std::max(u.maxY, b.maxY)};
    const std::size_t nx = static_cast<std::size_t>(std::ceil((u.maxX - u.minX) / cell));
    const std::size_t ny = static_cast<std::size_t>(std::ceil((u.maxY - u.minY) / cell));
    if (nx == 0 || ny == 0 || nx * ny > 50000000) {
        if (error) *error = "the grid is empty or over 50 million cells";
        return false;
    }
    std::vector<const MassingBox*> solids;
    for (const MassingBox& b : boxes) {
        if (b.kind == "water") continue;
        const Bounds bb = boundsOf(b);
        if (bb.maxX < u.minX || bb.minX > u.maxX || bb.maxY < u.minY || bb.minY > u.maxY) continue;
        solids.push_back(&b);
    }
    std::vector<char> open(nx * ny, 0);
    std::vector<double> column(nx * ny, 0.0), dist(nx * ny, std::numeric_limits<double>::infinity());
    for (std::size_t j = 0; j < ny; ++j)
        for (std::size_t i = 0; i < nx; ++i) {
            const double x = u.minX + (static_cast<double>(i) + 0.5) * cell, y = u.minY + (static_cast<double>(j) + 0.5) * cell;
            for (std::size_t k = 0; k < g.rects.size(); ++k) {
                const Bounds& b = g.rects[k];
                if (x < b.minX || x > b.maxX || y < b.minY || y > b.maxY) continue;
                const WaterReach& r = file.reaches[static_cast<std::size_t>(g.reachOf[k])];
                const double lv = r.level[static_cast<std::size_t>(state)];
                bool floorSolid = false, roof = false;
                for (const MassingBox* s : solids) {
                    if (!waterRowCovers(*s, x, y)) continue;
                    if (s->z0 <= r.bedZ + 1.0 && s->z1 > r.bedZ) floorSolid = true;
                    if (s->z0 < lv && s->z1 > lv) roof = true;
                }
                const std::size_t c = j * nx + i;
                if (!floorSolid) {
                    open[c] = 1;
                    column[c] = lv - r.bedZ;
                    if (!roof) dist[c] = 0.0;
                }
                if (roof) ++out.roofed;
                break;
            }
        }
    spread(nx, ny, cell, open, dist);
    for (std::size_t c = 0; c < nx * ny; ++c) {
        if (!open[c]) continue;
        ++out.cells;
        if (dist[c] == std::numeric_limits<double>::infinity()) {
            ++out.noAir;
            continue;
        }
        const double d = dist[c] + column[c];
        if (d > out.farthest) {
            out.farthest = d;
            out.farX = u.minX + (static_cast<double>(c % nx) + 0.5) * cell;
            out.farY = u.minY + (static_cast<double>(c / nx) + 0.5) * cell;
        }
    }
    return true;
}

bool checkWaterFile(const WaterFile& file, const std::vector<MassingBox>& boxes, std::vector<std::string>& faults) {
    const std::size_t before = faults.size();
    auto fault = [&](const std::string& s) { faults.push_back(s); };
    auto rowOk = [&](const std::string& at, const std::string& id) {
        const MassingBox* b = findRow(boxes, id);
        if (!b) fault(at + ": row " + id + " is not in the boxes table");
        else if (b->kind != "water") fault(at + ": row " + id + " is of kind " + b->kind + ", not water");
        return b;
    };
    const int nStates = static_cast<int>(file.states.size());
    for (std::size_t bi = 0; bi < file.bodies.size(); ++bi) {
        const WaterFileBody& body = file.bodies[bi];
        const std::string at = "bodies." + body.id;
        bool hasReach = false;
        for (const WaterReach& r : file.reaches) hasReach = hasReach || r.body == static_cast<int>(bi);
        if (!hasReach) fault(at + ": no reach");
        for (const std::string& id : body.rows) {
            rowOk(at, id);
            int in = 0;
            for (const WaterReach& r : file.reaches)
                if (r.body == static_cast<int>(bi)) in += static_cast<int>(std::count(r.rows.begin(), r.rows.end(), id));
            if (in != 1) fault(at + ": row " + id + " lies in " + std::to_string(in) + " of its reaches, not 1");
        }
    }
    for (std::size_t ri = 0; ri < file.reaches.size(); ++ri) {
        const WaterReach& r = file.reaches[ri];
        const std::string at = "reaches." + r.id;
        const WaterFileBody& body = file.bodies[static_cast<std::size_t>(r.body)];
        for (const std::string& id : r.rows)
            if (std::find(body.rows.begin(), body.rows.end(), id) == body.rows.end())
                fault(at + ": row " + id + " is not a row of body " + body.id);
        for (int s = 0; s < nStates; ++s) {
            if (!wet(r, s)) continue;
            const double lv = r.level[static_cast<std::size_t>(s)];
            if (!(r.bedZ < lv && lv <= r.wallTopZ))
                fault(at + ": level " + std::to_string(lv) + " in " + file.states[static_cast<std::size_t>(s)] + " is not over bedZ " +
                      std::to_string(r.bedZ) + " and at most wallTopZ " + std::to_string(r.wallTopZ));
        }
        if (r.downstream >= 0) {
            const WaterReach& d = file.reaches[static_cast<std::size_t>(r.downstream)];
            if (d.body != r.body) fault(at + ": downstream " + d.id + " is of another body");
            for (int s = 0; s < nStates; ++s)
                if (wet(r, s) && wet(d, s) && d.level[static_cast<std::size_t>(s)] > r.level[static_cast<std::size_t>(s)])
                    fault(at + ": downstream " + d.id + " stands higher in " + file.states[static_cast<std::size_t>(s)]);
            // No loop: following downstream from here never comes back.
            int k = r.downstream;
            for (std::size_t steps = 0; k >= 0 && steps <= file.reaches.size(); ++steps) {
                if (k == static_cast<int>(ri)) {
                    fault(at + ": its downstream chain loops back to it");
                    break;
                }
                k = file.reaches[static_cast<std::size_t>(k)].downstream;
            }
        }
    }
    for (std::size_t vi = 0; vi < file.volumes.size(); ++vi) {
        const WaterVolume& v = file.volumes[vi];
        const std::string at = "volumes." + v.id;
        int body = -2;
        std::vector<Bounds> own;
        for (const std::string& id : v.rows) {
            const MassingBox* b = rowOk(at, id);
            const int ri = file.reachOfRow(id);
            const int bi = ri < 0 ? -1 : file.reaches[static_cast<std::size_t>(ri)].body;
            if (body == -2) body = bi;
            else if (bi != body) fault(at + ": rows lie in more than one body");
            if (b) own.push_back(boundsOf(*b));
        }
        if (v.dive && !v.hasPost) fault(at + ": a dive needs a startPost");
        if (!v.dive && v.hasPost) fault(at + ": a swim has no startPost");
        if (v.hasCircle && !own.empty()) {
            Bounds u = own[0];
            for (const Bounds& b : own) u = {std::min(u.minX, b.minX), std::min(u.minY, b.minY), std::max(u.maxX, b.maxX), std::max(u.maxY, b.maxY)};
            const double cx = v.circle[0], cy = v.circle[1], cr = v.circle[2];
            if (cx - cr < u.minX - 1e-9 || cx + cr > u.maxX + 1e-9 || cy - cr < u.minY - 1e-9 || cy + cr > u.maxY + 1e-9)
                fault(at + ": the circle passes its rows' bounds");
            if (v.hasPost && std::hypot(v.post[0] - cx, v.post[1] - cy) > cr) fault(at + ": the startPost lies outside the circle");
        }
        if (v.hasPost) {
            const std::string* in = nullptr;
            for (const std::string& id : v.rows) {
                const MassingBox* b = findRow(boxes, id);
                if (b && waterRowCovers(*b, v.post[0], v.post[1])) {
                    in = &id;
                    break;
                }
            }
            if (!in) fault(at + ": the startPost lies in none of its rows");
            else {
                const int ri = file.reachOfRow(*in);
                if (ri >= 0)
                    for (int s = 0; s < nStates; ++s)
                        if (wet(file.reaches[static_cast<std::size_t>(ri)], s) && v.post[2] < file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(s)])
                            fault(at + ": the startPost is under the water in " + file.states[static_cast<std::size_t>(s)]);
            }
        }
        if (!v.onlyEntry.empty()) {
            const MassingBox* e = findRow(boxes, v.onlyEntry);
            if (!e) fault(at + ": onlyEntry " + v.onlyEntry + " is not in the boxes table");
            else {
                bool touching = false;
                for (const Bounds& b : own) touching = touching || touches(b, boundsOf(*e));
                if (!touching) fault(at + ": onlyEntry " + v.onlyEntry + " does not touch the volume");
            }
        }
        bool rowsOk = !own.empty() && own.size() == v.rows.size();
        if (rowsOk && !v.wayOutException.empty()) {
            // The exception: exactly its own exits, each meeting the water, and no pocket cut off from them.
            if (v.exits.empty()) fault(at + ": a wayOutException needs its own exits");
            for (int s = 0; s < nStates; ++s) {
                double level = -std::numeric_limits<double>::infinity();
                bool anyWet = false;
                for (const std::string& id : v.rows) {
                    const int ri = file.reachOfRow(id);
                    if (ri < 0 || !wet(file.reaches[static_cast<std::size_t>(ri)], s)) continue;
                    anyWet = true;
                    level = std::max(level, file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(s)]);
                }
                if (!anyWet) continue;
                for (std::size_t k = 0; k < v.exits.size(); ++k)
                    if (!std::isnan(v.exits[k][2]) && v.exits[k][2] > level + kWaterLowWallM)
                        fault(at + ": exit " + std::to_string(k) + " stands " + std::to_string(v.exits[k][2] - level) + " m over the water in " +
                              file.states[static_cast<std::size_t>(s)]);
                std::string err;
                const std::string st = file.states[static_cast<std::size_t>(s)];
                if (v.dive) {
                    WaterDiveAir da;
                    if (!waterDiveAir(file, static_cast<int>(vi), boxes, s, 1.0, da, &err)) fault(at + ": dive air in " + st + ": " + err);
                    else if (da.noAir > 0)
                        fault(at + ": in " + st + " " + std::to_string(da.noAir) + " of " + std::to_string(da.cells) + " cells reach no open air");
                    continue;
                }
                WaterSwimReach sr;
                if (!waterSwimReach(file, static_cast<int>(vi), boxes, s, 1.0, sr, &err))
                    fault(at + ": swim reach in " + st + ": " + err);
                else {
                    if (sr.seeded < sr.exits)
                        fault(at + ": in " + st + " " + std::to_string(sr.exits - sr.seeded) + " of its ways out have no open water within " +
                              std::to_string(kWaterExitSnapM) + " m");
                    if (sr.unreachable > 0)
                        fault(at + ": in " + st + " " + std::to_string(sr.unreachable) + " of " + std::to_string(sr.cells) +
                              " cells reach no way out by open water");
                }
            }
            rowsOk = false; // the 25 m check is waived
        }
        if (rowsOk)
            for (int s = 0; s < nStates; ++s) {
                WaterWayOut w;
                std::string err;
                if (!waterWayOut(file, static_cast<int>(vi), boxes, s, 1.0, w, &err)) {
                    fault(at + ": way out in " + file.states[static_cast<std::size_t>(s)] + ": " + err);
                    break;
                }
                if (w.worst > kWaterWayOutM)
                    fault(at + ": in " + file.states[static_cast<std::size_t>(s)] + " a swimmer at (" + std::to_string(w.worstX) + ", " +
                          std::to_string(w.worstY) + ") is " + std::to_string(w.worst) + " m from a way out");
            }
    }
    return faults.size() == before;
}

bool waterFileBodies(const WaterFile& file, const std::vector<MassingBox>& boxes, int state, WaterBodies& out, std::string* error) {
    auto fail = [&](const std::string& what) {
        if (error) *error = what;
        return false;
    };
    std::vector<WaterBody> made;
    for (const WaterReach& r : file.reaches) {
        if (!wet(r, state)) continue;
        const WaterFileBody& body = file.bodies[static_cast<std::size_t>(r.body)];
        for (const std::string& id : r.rows) {
            const MassingBox* b = findRow(boxes, id);
            if (!b) return fail("row " + id + " is not in the boxes table");
            WaterBody w;
            w.kind = body.kind == WaterFileKind::Still ? WaterKind::Lake : body.kind == WaterFileKind::Flowing ? WaterKind::Canal : WaterKind::Sea;
            w.shape = WaterShape::Box;
            w.level = static_cast<float>(r.level[static_cast<std::size_t>(state)]);
            w.bed = static_cast<float>(r.bedZ);
            w.shelfBed = w.bed;
            w.centre = {static_cast<float>(b->cx), static_cast<float>(b->cy)};
            w.half = {static_cast<float>(b->sx / 2), static_cast<float>(b->sy / 2)};
            const double a = b->rot * kPi / 180.0;
            w.cosYaw = static_cast<float>(std::cos(a));
            w.sinYaw = static_cast<float>(std::sin(a));
            for (const WaterVolume& v : file.volumes) {
                if (!v.dive || !v.deepAllowed || std::find(v.rows.begin(), v.rows.end(), id) == v.rows.end()) continue;
                w.swimDeep = true;
                if (v.hasCircle) {
                    w.hasDiveArea = true;
                    w.diveMin = {static_cast<float>(v.circle[0] - v.circle[2]), static_cast<float>(v.circle[1] - v.circle[2])};
                    w.diveMax = {static_cast<float>(v.circle[0] + v.circle[2]), static_cast<float>(v.circle[1] + v.circle[2])};
                }
            }
            made.push_back(w);
        }
    }
    if (out.count() + made.size() > kWaterMaxBodies)
        return fail(std::to_string(made.size()) + " water rows in this state; the set holds " + std::to_string(kWaterMaxBodies - out.count()) + " more");
    for (const WaterBody& w : made)
        if (!out.add(w)) return fail("a water row has no footprint");
    return true;
}

} // namespace ftcore
