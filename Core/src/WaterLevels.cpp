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
        if (!r.keys(v, at, {"id", "kind", "rows", "deepAllowed", "startPost", "onlyEntry", "exits", "circle", "wayOutException", "states"}))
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
        if (v.has("states")) { // the states it is live in: one or more of the file's, none twice
            std::vector<std::string> live;
            if (!r.names(v["states"], at + ".states", 1, kWaterFileStatesMax, live)) return false;
            vol.live = 0;
            for (const std::string& s : live) {
                const int si = f.stateIndex(s);
                if (si < 0) return r.fail(at + ".states", "\"" + s + "\" is not a state");
                vol.live = static_cast<std::uint8_t>(vol.live | (1u << si));
            }
        }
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

void solidLocal(const WaterSolid& o, double x, double y, double& u, double& w) {
    const double dx = x - o.cx, dy = y - o.cy;
    u = dx * o.cosR + dy * o.sinR;
    w = -dx * o.sinR + dy * o.cosR;
}

bool solidCovers(const WaterSolid& o, double x, double y) {
    double u = 0.0, w = 0.0;
    solidLocal(o, x, y, u, w);
    return std::abs(u) <= o.halfU + 1e-6 && std::abs(w) <= o.halfW + 1e-6;
}

// (x, y) stands more than kWaterLadderInsideM inside the solid's plan.
bool solidInside(const WaterSolid& o, double x, double y) {
    double u = 0.0, w = 0.0;
    solidLocal(o, x, y, u, w);
    return std::abs(u) <= o.halfU - kWaterLadderInsideM && std::abs(w) <= o.halfW - kWaterLadderInsideM;
}

// A rough test: the solid may lie within r of (x, y).
bool solidNear(const WaterSolid& o, double x, double y, double r) {
    const double reach = r + o.halfU + o.halfW + 1e-6;
    return std::abs(o.cx - x) <= reach && std::abs(o.cy - y) <= reach;
}

// z (bottom or top, at the four corners) at (x, y), by the footprint's bilinear blend, clamped to it.
double solidAt(const WaterSolid& o, const std::array<double, 4>& z, double x, double y) {
    double u = 0.0, w = 0.0;
    solidLocal(o, x, y, u, w);
    const double s = o.halfU > 0.0 ? std::clamp(u / (2.0 * o.halfU) + 0.5, 0.0, 1.0) : 0.5;
    const double q = o.halfW > 0.0 ? std::clamp(w / (2.0 * o.halfW) + 0.5, 0.0, 1.0) : 0.5;
    return z[0] * (1.0 - s) * (1.0 - q) + z[1] * s * (1.0 - q) + z[2] * s * q + z[3] * (1.0 - s) * q;
}

// The footprint's nearest point to (x, y) and its distance.
double solidNearest(const WaterSolid& o, double x, double y, double& qx, double& qy) {
    double u = 0.0, w = 0.0;
    solidLocal(o, x, y, u, w);
    const double cu = std::clamp(u, -o.halfU, o.halfU), cw = std::clamp(w, -o.halfW, o.halfW);
    qx = o.cx + cu * o.cosR - cw * o.sinR;
    qy = o.cy + cu * o.sinR + cw * o.cosR;
    return std::hypot(u - cu, w - cw);
}

// The solids read for one foot: those that may lie within the rule's reach (the ground's farthest top point, and the
// foot's water behind it) of it.
using Nearby = std::vector<std::size_t>;

bool anyCover(const std::vector<WaterSolid>& solids, const Nearby& nearby, double x, double y) {
    for (const std::size_t i : nearby)
        if (solidCovers(solids[i], x, y)) return true;
    return false;
}

// A solid through the surface at (x, y): its bottom at or under the level, its top at or over it.
bool solidFace(const WaterSolid& o, double x, double y, double level) {
    return solidAt(o, o.bottom, x, y) <= level + 1e-6 && solidAt(o, o.top, x, y) >= level - 1e-6;
}

// The climb from the foot is clear: no solid, the wall's own row too, stands over the water at the foot (read
// kWaterLadderFootNearM and kWaterLadderFootFarM back from it, against (ux, uy)) with its bottom over the level and
// under the top + kWaterLadderStandM. A ladder hangs from a deck's edge into the water; it does not rise through the
// deck's underside, and the climber needs room to stand at its top. A read more than kWaterLadderInsideM inside a face
// is not over water: nothing refuses there.
bool ladderClear(const std::vector<WaterSolid>& solids, const Nearby& nearby, double fx, double fy, double ux, double uy,
                 double level, double top) {
    for (const double d : {kWaterLadderFootNearM, kWaterLadderFootFarM}) {
        const double px = fx - d * ux, py = fy - d * uy;
        bool inFace = false;
        for (const std::size_t i : nearby) {
            const WaterSolid& o = solids[i];
            if (o.solid && solidInside(o, px, py) && solidFace(o, px, py, level)) {
                inFace = true;
                break;
            }
        }
        if (inFace) continue;
        for (const std::size_t i : nearby) {
            const WaterSolid& o = solids[i];
            if (!o.solid || !solidCovers(o, px, py)) continue;
            const double b = solidAt(o, o.bottom, px, py);
            if (level + 1e-6 < b && b < top + kWaterLadderStandM - 1e-6) return false;
        }
    }
    return true;
}

// The climb lands: one of the game climb's top points, kWaterLadderLandM past the face (qx, qy) along (ux, uy), has
// kWaterLadderStandM clear over the top: no solid but the top's own (row; -1: none) covering it with its top over the
// top and its bottom under the top + kWaterLadderStandM.
bool ladderLands(const std::vector<WaterSolid>& solids, const Nearby& nearby, double qx, double qy, double ux, double uy,
                 double top, int row) {
    for (const double k : kWaterLadderLandM) {
        const double px = qx + k * ux, py = qy + k * uy;
        bool fits = true;
        for (const std::size_t i : nearby) {
            const WaterSolid& o = solids[i];
            if (static_cast<int>(i) == row || !o.solid || !solidCovers(o, px, py)) continue;
            if (solidAt(o, o.top, px, py) > top + 1e-3 && solidAt(o, o.bottom, px, py) < top + kWaterLadderStandM) {
                fits = false;
                break;
            }
        }
        if (fits) return true;
    }
    return false;
}

// The column at (x, y): the highest top in [lo, hi] of a solid that may hold one, with kWaterLadderStandM clear over it
// (topZ set), or -1.
int ladderColumn(const std::vector<WaterSolid>& solids, const Nearby& nearby, double x, double y, double lo, double hi,
                 double& topZ) {
    int best = -1;
    for (const std::size_t i : nearby) {
        const WaterSolid& o = solids[i];
        if (!o.solid || !o.holdsTop || !solidCovers(o, x, y)) continue;
        const double z = solidAt(o, o.top, x, y);
        if (z < lo || z > hi) continue;
        bool clear = true;
        for (const std::size_t j : nearby) {
            const WaterSolid& other = solids[j];
            if (j == i || !other.solid || !solidCovers(other, x, y)) continue;
            if (solidAt(other, other.top, x, y) > z + 1e-3 && solidAt(other, other.bottom, x, y) < z + kWaterLadderStandM) {
                clear = false;
                break;
            }
        }
        if (clear && (best < 0 || z > topZ)) {
            best = static_cast<int>(i);
            topZ = z;
        }
    }
    return best;
}

// The overhang (bottom over the level) and the face over (x, y), more than kWaterLadderInsideM inside their plans: the
// last of each in the solids' order, or -1.
void ladderCover(const std::vector<WaterSolid>& solids, double level, double x, double y, int& over, int& face) {
    over = face = -1;
    for (std::size_t i = 0; i < solids.size(); ++i) {
        const WaterSolid& o = solids[i];
        if (!o.solid || !solidNear(o, x, y, 1.0) || !solidInside(o, x, y)) continue;
        if (solidAt(o, o.bottom, x, y) > level + 1e-6) over = static_cast<int>(i);
        else if (solidAt(o, o.top, x, y) >= level - 1e-6) face = static_cast<int>(i);
    }
}

// The step along (ox, oy) from (x, y), inside o's plan, to its edge plus kWaterLadderOutM.
double ladderEdgeStep(const WaterSolid& o, double x, double y, double ox, double oy) {
    double u = 0.0, w = 0.0;
    solidLocal(o, x, y, u, w);
    const double du = ox * o.cosR + oy * o.sinR, dw = -ox * o.sinR + oy * o.cosR;
    double t = std::numeric_limits<double>::infinity();
    if (std::abs(du) > 1e-12) t = std::min(t, std::max(0.0, ((du > 0.0 ? o.halfU : -o.halfU) - u) / du));
    if (std::abs(dw) > 1e-12) t = std::min(t, std::max(0.0, ((dw > 0.0 ? o.halfW : -o.halfW) - w) / dw));
    return t + kWaterLadderOutM;
}

// The rule's first step: the foot (fx, fy), facing out along unit (nx, ny), moved out of the water's edge from under an
// overhang (see the rule in WaterLevels.h). water (null: none) is the ladder's own water: a move ending outside it is
// not taken, nor any after it, and guarded is set.
void ladderMoveOut(const std::vector<WaterSolid>& solids, double level, double nx, double ny,
                   bool (*water)(const void*, double, double), const void* waterContext, double& fx, double& fy, int& moves,
                   bool& atLimit, bool& guarded) {
    double x = fx, y = fy;
    moves = 0;
    atLimit = true;
    guarded = false;
    for (int k = 0; k < kWaterLadderMovesMax; ++k) {
        int over = -1, face = -1;
        ladderCover(solids, level, x, y, over, face);
        const int pick = over >= 0 ? over : face;
        if (pick < 0) {
            atLimit = false;
            break;
        }
        const double s = ladderEdgeStep(solids[static_cast<std::size_t>(pick)], x, y, -nx, -ny);
        if (water && !water(waterContext, x - nx * s, y - ny * s)) {
            guarded = true;
            atLimit = false;
            break;
        }
        x -= nx * s;
        y -= ny * s;
        if (over >= 0) {
            fx = x;
            fy = y;
            moves = k + 1;
        }
    }
    if (atLimit) {
        int over = -1, face = -1;
        ladderCover(solids, level, x, y, over, face);
        atLimit = over >= 0 || face >= 0;
    }
}

} // namespace

void waterSolidsFromBoxes(const std::vector<MassingBox>& boxes, const std::vector<double>& nudges, std::vector<WaterSolid>& out) {
    out.clear();
    const double pi = 3.14159265358979323846;
    std::array<MassingVec, 8> corners{};
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const MassingBox& b = boxes[i];
        if (!massingVisible(massingRole(b)) || b.kind == "water") continue;
        massingCorners(b, i < nudges.size() ? nudges[i] : 0.0, corners);
        WaterSolid s;
        s.cx = b.cx;
        s.cy = b.cy;
        s.halfU = b.sx / 2;
        s.halfW = b.sy / 2;
        s.cosR = std::cos(b.rot * pi / 180.0);
        s.sinR = std::sin(b.rot * pi / 180.0);
        for (std::size_t k = 0; k < 4; ++k) {
            s.bottom[k] = corners[k].z;
            s.top[k] = corners[k + 4].z;
        }
        s.solid = b.kind != "skiff";
        out.push_back(s);
    }
}

bool waterLadderTop(const WaterLadderWorld& world, double level, double footX, double footY, double outX, double outY,
                    WaterLadderTop& out) {
    out = WaterLadderTop{};
    out.footX = footX;
    out.footY = footY;
    if (!world.solids) return false;
    const std::vector<WaterSolid>& solids = *world.solids;
    const double lo = level - kWaterLadderUnderM, cap = level + world.cap;
    const double nLen = std::hypot(outX, outY);
    const bool hasNormal = nLen > 1e-9;
    const double nx = hasNormal ? outX / nLen : 0.0, ny = hasNormal ? outY / nLen : 0.0;
    int moves = 0;
    bool atLimit = false, guarded = false;
    if (hasNormal) ladderMoveOut(solids, level, nx, ny, world.water, world.waterContext, footX, footY, moves, atLimit, guarded);
    out.footX = footX;
    out.footY = footY;
    out.moves = moves;
    out.atMoveLimit = atLimit;
    out.guarded = guarded;
    Nearby nearby;
    for (std::size_t i = 0; i < solids.size(); ++i)
        if (solidNear(solids[i], footX, footY,
                      kWaterLadderReachM + std::max(kWaterLadderPushM, kWaterLadderLandM[2]) + kWaterLadderFootFarM + 0.1))
            nearby.push_back(i);
    struct Cand {
        double d, qx, qy;
        int i;
    };
    std::vector<Cand> cands;
    for (const std::size_t i : nearby) {
        const WaterSolid& o = solids[i];
        if (!o.solid) continue;
        double qx = 0.0, qy = 0.0;
        const double d = solidNearest(o, footX, footY, qx, qy);
        if (d <= kWaterLadderReachM) cands.push_back({d, qx, qy, static_cast<int>(i)});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d || (a.d == b.d && a.i < b.i); });
    // Rows first, nearest first; the rows within kWaterLadderTieM of each other read together, the lowest top kept.
    for (std::size_t i = 0; i < cands.size();) {
        std::size_t j = i;
        while (j < cands.size() && cands[j].d - cands[i].d <= kWaterLadderTieM) ++j;
        bool found = false;
        for (std::size_t k = i; k < j; ++k) {
            const Cand& c = cands[k];
            double ux = 0.0, uy = 0.0;
            if (hasNormal && c.d <= 0.05) {
                ux = nx;
                uy = ny;
            } else if (c.d > 1e-9) {
                ux = (c.qx - footX) / c.d;
                uy = (c.qy - footY) / c.d;
            } else if (hasNormal) {
                ux = nx;
                uy = ny;
            }
            const double tx = c.qx + kWaterLadderPushM * ux, ty = c.qy + kWaterLadderPushM * uy;
            const WaterSolid& wall = solids[static_cast<std::size_t>(c.i)];
            const double hi = std::min(solidAt(wall, wall.top, tx, ty) + kWaterLadderOverWallM, cap);
            double topZ = 0.0;
            const int row = ladderColumn(solids, nearby, tx, ty, lo, hi, topZ);
            if (row < 0 || !ladderClear(solids, nearby, footX, footY, ux, uy, level, topZ) ||
                !ladderLands(solids, nearby, c.qx, c.qy, ux, uy, topZ, row))
                continue;
            if (!found || topZ < out.z) {
                out = WaterLadderTop{tx, ty, topZ, row, footX, footY, moves, atLimit, guarded};
                found = true;
            }
        }
        if (found) return true;
        i = j;
    }
    // No row serves: the ground.
    if (!world.ground) return false;
    const double pi = 3.14159265358979323846;
    const int rings = static_cast<int>(kWaterLadderReachM / kWaterLadderGroundStepM + 1e-9);
    for (int ri = 1; ri <= rings; ++ri) {
        const double rr = ri * kWaterLadderGroundStepM;
        const int m = std::max(1, static_cast<int>(2.0 * pi * rr / kWaterLadderGroundStepM));
        for (int jj = 0; jj < m; ++jj) {
            const double a = 2.0 * pi * jj / m;
            const double ux = std::cos(a), uy = std::sin(a);
            const double x = footX + rr * ux, y = footY + rr * uy;
            if (anyCover(solids, nearby, x, y)) continue;
            const double g = world.ground(world.context, x, y);
            if (!(g >= lo && g <= cap)) continue;
            const double tx = x + kWaterLadderPushM * ux, ty = y + kWaterLadderPushM * uy;
            if (anyCover(solids, nearby, tx, ty)) continue;
            const double gt = world.ground(world.context, tx, ty);
            if (!(gt >= lo && gt <= cap)) continue;
            if (!ladderClear(solids, nearby, footX, footY, ux, uy, level, gt) || !ladderLands(solids, nearby, x, y, ux, uy, gt, -1))
                continue;
            out = WaterLadderTop{tx, ty, gt, -1, footX, footY, moves, atLimit, guarded};
            return true;
        }
    }
    return false;
}

namespace {

// A volume's water in a state and its ways out, shared by waterWayOut, waterSwimReach and waterDiveAir. rects: the
// cells to read (a dive with a circle: cut to the circle's square).
struct Gathered {
    std::vector<Bounds> rects;
    std::vector<SeaRect> water;
    std::vector<int> reachOf;
    std::vector<SeaPoint> exits;
    std::size_t ladders = 0;
    std::size_t laddersDropped = 0; // slots with no top under the ladder rule
    std::size_t ownDropped = 0;     // own exits [x, y] with no top under the ladder rule
    std::vector<WaterLaidLadder> laid; // with the ladder rule's world: each ladder laid and own exit kept, with its top
};

// Each rect's four edges (where walled[i]), sampled every cell; a sample whose outside (half a cell out) is water by
// inWater is not a wall. A low wall (its reach's wallTopZ no more than level + kWaterLowWallM) is a way out at every
// sample; a run of high wall gets a ladder every kWaterLadderEveryM (at least one, at its middle). With ladderWorld,
// each ladder slot takes the first of its wall samples, from its middle outward every cell, where the ladder rule
// gives a top (facing out of the water); a slot with none lays none (dropped). The slots are half-open: each runs
// from its start up to the next one's, the last to the run's end.
// The wall layer's own water test, as the ladder rule's water.
template <class InWater>
bool inWaterAt(const void* context, double x, double y) {
    return (*static_cast<const InWater*>(context))(x, y);
}

template <class InWater>
void layWalls(const WaterFile& file, const std::vector<Bounds>& rects, const std::vector<int>& reachOf, const std::vector<char>& walled,
              int state, double cell, const InWater& inWater, std::vector<SeaPoint>& exits, std::size_t& ladderCount,
              const WaterLadderWorld* ladderWorld, std::size_t& dropped, std::vector<WaterLaidLadder>* laidOut) {
    // The rule reads each laid ladder's own water: the volume's, the test the walls are found by.
    WaterLadderWorld own;
    if (ladderWorld) {
        own = *ladderWorld;
        own.water = &inWaterAt<InWater>;
        own.waterContext = &inWater;
    }
    for (std::size_t i = 0; i < rects.size(); ++i) {
        if (!walled[i]) continue;
        const Bounds& b = rects[i];
        const WaterReach& reach = file.reaches[static_cast<std::size_t>(reachOf[i])];
        const double level = reach.level[static_cast<std::size_t>(state)];
        const bool low = reach.wallTopZ <= level + kWaterLowWallM;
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
                    const double ta = t0 + (t1 - t0) * k / ladders, tb = t0 + (t1 - t0) * (k + 1) / ladders;
                    const double tc = (ta + tb) / 2;
                    if (!ladderWorld) {
                        exits.push_back({e.x0 + (e.x1 - e.x0) * tc, e.y0 + (e.y1 - e.y0) * tc});
                        ++ladderCount;
                        continue;
                    }
                    const bool lastSlot = k + 1 == ladders;
                    const double step = len > 0.0 ? cell / len : 1.0;
                    bool placed = false;
                    for (int m = 0; !placed; ++m) {
                        bool inSlot = false;
                        for (const int sgn : {1, -1}) {
                            if (m == 0 && sgn < 0) continue;
                            const double ts = tc + sgn * m * step;
                            if (ts < ta - 1e-9 || ts > tb + 1e-9 || (!lastSlot && ts > tb - 1e-9)) continue;
                            inSlot = true;
                            const double fx = e.x0 + (e.x1 - e.x0) * ts, fy = e.y0 + (e.y1 - e.y0) * ts;
                            if (inWater(fx + e.ox * cell * 0.5, fy + e.oy * cell * 0.5)) continue; // not a wall sample
                            WaterLadderTop top;
                            if (waterLadderTop(own, level, fx, fy, e.ox, e.oy, top)) {
                                exits.push_back({top.footX, top.footY}); // the rule's foot: moved out from under an overhang
                                ++ladderCount;
                                if (laidOut) laidOut->push_back(WaterLaidLadder{top.footX, top.footY, e.ox, e.oy, top, false});
                                placed = true;
                                break;
                            }
                        }
                        if (!inSlot) break;
                    }
                    if (!placed) ++dropped;
                }
            };
            for (int k = 0; k <= n; ++k) {
                const double t = static_cast<double>(k) / n;
                const double x = e.x0 + (e.x1 - e.x0) * t, y = e.y0 + (e.y1 - e.y0) * t;
                const bool wall = !inWater(x + e.ox * cell * 0.5, y + e.oy * cell * 0.5);
                if (wall) {
                    if (low) exits.push_back({x, y});
                    if (runStart < 0.0) runStart = t;
                } else if (runStart >= 0.0) {
                    closeRun(runStart, t);
                    runStart = -1.0;
                }
            }
            if (runStart >= 0.0) closeRun(runStart, 1.0);
        }
    }
}

bool gather(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell, Gathered& g,
            std::string* error, const WaterLadderWorld* ladderWorld = nullptr) {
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
        if (v.hasCircle) { // a dive with a circle: only the circle's square of the row is its water
            bb = {std::max(bb.minX, v.circle[0] - v.circle[2]), std::max(bb.minY, v.circle[1] - v.circle[2]),
                  std::min(bb.maxX, v.circle[0] + v.circle[2]), std::min(bb.maxY, v.circle[1] + v.circle[2])};
            if (bb.minX >= bb.maxX || bb.minY >= bb.maxY) continue;
        }
        g.rects.push_back(bb);
        g.water.push_back({bb.minX, bb.minY, bb.maxX, bb.maxY});
        g.reachOf.push_back(ri);
    }
    if (!v.liveIn(state)) { // not live in this state: nothing to swim, as if dry
        g.rects.clear();
        g.water.clear();
        g.reachOf.clear();
        return true;
    }
    if (g.rects.empty()) return true; // the volume is dry in this state
    // Its own exits: a ladder or steps always; an edge only where it meets this state's level.
    double level = -std::numeric_limits<double>::infinity();
    for (int ri : g.reachOf) level = std::max(level, file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(state)]);
    for (const auto& e : v.exits) {
        if (std::isnan(e[2])) { // a ladder or steps: with the ladder rule's world, only where it gives a top
            WaterLadderTop top;
            if (ladderWorld && !waterLadderTop(*ladderWorld, level, e[0], e[1], 0.0, 0.0, top)) {
                ++g.ownDropped;
                continue;
            }
            g.exits.push_back({e[0], e[1]});
            if (ladderWorld) g.laid.push_back(WaterLaidLadder{e[0], e[1], 0.0, 0.0, top, true});
        } else if (e[2] <= level + kWaterLowWallM)
            g.exits.push_back({e[0], e[1]});
    }
    if (!v.wayOutException.empty()) return true; // its ways out are exactly its own exits: no wall is one, no ladder
    // The outside test: the rows of the volume's body wet in this state (its own rows among them), near the volume.
    Bounds around = g.rects[0];
    for (const Bounds& b : g.rects)
        around = {std::min(around.minX, b.minX), std::min(around.minY, b.minY), std::max(around.maxX, b.maxX), std::max(around.maxY, b.maxY)};
    around = {around.minX - cell, around.minY - cell, around.maxX + cell, around.maxY + cell};
    const int body = file.reaches[static_cast<std::size_t>(g.reachOf[0])].body;
    std::vector<const MassingBox*> bodyRows;
    for (const WaterReach& r : file.reaches) {
        if (r.body != body || !wet(r, state)) continue;
        for (const std::string& id : r.rows) {
            const MassingBox* b = findRow(boxes, id);
            if (!b) continue; // a row missing from the table is the check's fault, not a wall's
            const Bounds bb = boundsOf(*b);
            if (bb.maxX < around.minX || bb.minX > around.maxX || bb.maxY < around.minY || bb.minY > around.maxY) continue;
            bodyRows.push_back(b);
        }
    }
    auto inWater = [&](double x, double y) {
        for (const MassingBox* b : bodyRows)
            if (waterRowCovers(*b, x, y)) return true;
        return false;
    };
    // Each row's four edges, sampled every cell; a sample whose outside (half a cell out) is water is not a wall.
    layWalls(file, g.rects, g.reachOf, std::vector<char>(g.rects.size(), 1), state, cell, inWater, g.exits, g.ladders, ladderWorld,
             g.laddersDropped, ladderWorld ? &g.laid : nullptr);
    return true;
}

// A dive's whole body (D2 a): own holds the dive's own gather (not empty). Every row of its body wet in the state is
// open water (whole); the ways out are the own exits of every volume of the body live in the state, each meeting the
// water (the level of that volume's wet rows in the body), and the walls of every row in no excepted volume.
bool gatherBody(const WaterFile& file, const Gathered& own, const std::vector<MassingBox>& boxes, int state, double cell, Gathered& g,
                std::string* error, const WaterLadderWorld* ladderWorld) {
    const int body = file.reaches[static_cast<std::size_t>(own.reachOf[0])].body;
    auto excepted = [&](const std::string& id) {
        for (const WaterVolume& ev : file.volumes)
            if (!ev.wayOutException.empty() && std::find(ev.rows.begin(), ev.rows.end(), id) != ev.rows.end()) return true;
        return false;
    };
    std::vector<const MassingBox*> bodyRows;
    std::vector<char> walled;
    for (std::size_t ri = 0; ri < file.reaches.size(); ++ri) {
        const WaterReach& r = file.reaches[ri];
        if (r.body != body || !wet(r, state)) continue;
        for (const std::string& id : r.rows) {
            const MassingBox* b = findRow(boxes, id);
            if (!b) {
                if (error) *error = "body of the dive: row " + id + " is not in the table";
                return false;
            }
            if (!squareTurn(*b)) {
                if (error) *error = "body of the dive: row " + id + " is turned by " + std::to_string(b->rot) + " degrees";
                return false;
            }
            const Bounds bb = boundsOf(*b);
            g.rects.push_back(bb);
            g.water.push_back({bb.minX, bb.minY, bb.maxX, bb.maxY});
            g.reachOf.push_back(static_cast<int>(ri));
            bodyRows.push_back(b);
            walled.push_back(excepted(id) ? 0 : 1);
        }
    }
    for (const WaterVolume& ov : file.volumes) {
        if (!ov.liveIn(state)) continue;
        double level = -std::numeric_limits<double>::infinity();
        bool inBody = false;
        for (const std::string& id : ov.rows) {
            const int ri = file.reachOfRow(id);
            if (ri < 0) continue;
            const WaterReach& r = file.reaches[static_cast<std::size_t>(ri)];
            if (r.body != body || !wet(r, state)) continue;
            inBody = true;
            level = std::max(level, r.level[static_cast<std::size_t>(state)]);
        }
        if (!inBody) continue;
        for (const auto& e : ov.exits) {
            if (std::isnan(e[2])) {
                WaterLadderTop top;
                if (ladderWorld && !waterLadderTop(*ladderWorld, level, e[0], e[1], 0.0, 0.0, top)) {
                    ++g.ownDropped;
                    continue;
                }
                g.exits.push_back({e[0], e[1]});
                if (ladderWorld) g.laid.push_back(WaterLaidLadder{e[0], e[1], 0.0, 0.0, top, true});
            } else if (e[2] <= level + kWaterLowWallM)
                g.exits.push_back({e[0], e[1]});
        }
    }
    auto inWater = [&](double x, double y) {
        for (const MassingBox* b : bodyRows)
            if (waterRowCovers(*b, x, y)) return true;
        return false;
    };
    layWalls(file, g.rects, g.reachOf, walled, state, cell, inWater, g.exits, g.ladders, ladderWorld, g.laddersDropped,
             ladderWorld ? &g.laid : nullptr);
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

// A volume's open water on a `cell` m grid over its rects' union: a cell (by its centre) takes the level of the first
// rect that holds it, and is shut when a box of another kind stands out of the water there (z1 over the level, z0
// under it). A box whose source is Proxy shuts nothing: the build never stands one (a carved host leaves the build so,
// greyRoomsIntoBoxes, and its pieces stand in its place). A WALL row still shuts: the walls table builds it as a hidden
// collider. The solids are laid by their own bounds, so the cost is the cells plus the solids' cells.
struct OpenGrid {
    Bounds u{};
    std::size_t nx = 0, ny = 0;
    std::vector<char> open;
};

bool openGrid(const WaterFile& file, const Gathered& g, const std::vector<MassingBox>& boxes, int state, double cell, OpenGrid& out,
              std::string* error) {
    Bounds u = g.rects[0];
    for (const Bounds& b : g.rects)
        u = {std::min(u.minX, b.minX), std::min(u.minY, b.minY), std::max(u.maxX, b.maxX), std::max(u.maxY, b.maxY)};
    const std::size_t nx = static_cast<std::size_t>(std::ceil((u.maxX - u.minX) / cell));
    const std::size_t ny = static_cast<std::size_t>(std::ceil((u.maxY - u.minY) / cell));
    if (nx == 0 || ny == 0 || nx * ny > 50000000) {
        if (error) *error = "the grid is empty or over 50 million cells";
        return false;
    }
    // The cells whose centres lie in [lo, hi] along an axis, clamped to the grid; empty when lo > hi.
    auto span = [&](double lo, double hi, double origin, std::size_t n, std::size_t& a, std::size_t& b) {
        const double fa = std::ceil((lo - origin) / cell - 0.5) - 1.0, fb = std::floor((hi - origin) / cell - 0.5) + 1.0;
        if (fb < 0.0 || fa > static_cast<double>(n) - 1.0 || fa > fb) return false;
        a = static_cast<std::size_t>(std::max(0.0, fa));
        b = static_cast<std::size_t>(std::min(static_cast<double>(n) - 1.0, fb));
        return true;
    };
    std::vector<double> levelOf(nx * ny, std::numeric_limits<double>::quiet_NaN()); // NaN: no water here
    for (std::size_t k = 0; k < g.rects.size(); ++k) {
        const Bounds& b = g.rects[k];
        const double lv = file.reaches[static_cast<std::size_t>(g.reachOf[k])].level[static_cast<std::size_t>(state)];
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        if (!span(b.minX, b.maxX, u.minX, nx, i0, i1) || !span(b.minY, b.maxY, u.minY, ny, j0, j1)) continue;
        for (std::size_t j = j0; j <= j1; ++j)
            for (std::size_t i = i0; i <= i1; ++i) {
                const double x = u.minX + (static_cast<double>(i) + 0.5) * cell, y = u.minY + (static_cast<double>(j) + 0.5) * cell;
                const std::size_t c = j * nx + i;
                if (std::isnan(levelOf[c]) && x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY) levelOf[c] = lv;
            }
    }
    std::vector<char> open(nx * ny, 0);
    for (std::size_t c = 0; c < nx * ny; ++c) open[c] = std::isnan(levelOf[c]) ? 0 : 1;
    for (const MassingBox& s : boxes) {
        if (s.kind == "water" || s.source == MassingSource::Proxy) continue;
        const Bounds sb = boundsOf(s);
        std::size_t i0 = 0, i1 = 0, j0 = 0, j1 = 0;
        if (!span(sb.minX, sb.maxX, u.minX, nx, i0, i1) || !span(sb.minY, sb.maxY, u.minY, ny, j0, j1)) continue;
        for (std::size_t j = j0; j <= j1; ++j)
            for (std::size_t i = i0; i <= i1; ++i) {
                const std::size_t c = j * nx + i;
                if (!open[c]) continue;
                const double lv = levelOf[c];
                const double x = u.minX + (static_cast<double>(i) + 0.5) * cell, y = u.minY + (static_cast<double>(j) + 0.5) * cell;
                if (s.z1 > lv && s.z0 < lv && waterRowCovers(s, x, y)) open[c] = 0;
            }
    }
    out.u = u;
    out.nx = nx;
    out.ny = ny;
    out.open = std::move(open);
    return true;
}

// Each way out seeds the nearest open cell within kWaterExitSnapM of it, at that distance. Returns how many seeded.
std::size_t seedExits(const OpenGrid& grid, const std::vector<SeaPoint>& exits, double cell, std::vector<double>& dist) {
    const long snap = static_cast<long>(std::ceil(kWaterExitSnapM / cell));
    std::size_t seeded = 0;
    for (const SeaPoint& e : exits) {
        const long ci = static_cast<long>(std::floor((e.x - grid.u.minX) / cell)), cj = static_cast<long>(std::floor((e.y - grid.u.minY) / cell));
        double best = std::numeric_limits<double>::infinity();
        std::size_t at = 0;
        for (long dj = -snap; dj <= snap; ++dj)
            for (long di = -snap; di <= snap; ++di) {
                const long i = ci + di, j = cj + dj;
                if (i < 0 || j < 0 || i >= static_cast<long>(grid.nx) || j >= static_cast<long>(grid.ny)) continue;
                const std::size_t k = static_cast<std::size_t>(j) * grid.nx + static_cast<std::size_t>(i);
                if (!grid.open[k]) continue;
                const double d = std::hypot(grid.u.minX + (static_cast<double>(i) + 0.5) * cell - e.x,
                                            grid.u.minY + (static_cast<double>(j) + 0.5) * cell - e.y);
                if (d < best) {
                    best = d;
                    at = k;
                }
            }
        if (best <= kWaterExitSnapM) {
            ++seeded;
            dist[at] = std::min(dist[at], best);
        }
    }
    return seeded;
}

} // namespace

bool waterWayOut(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                 WaterWayOut& out, std::string* error, const WaterLadderWorld* ladderWorld) {
    out = WaterWayOut{};
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error, ladderWorld)) return false;
    if (g.rects.empty()) return true; // the volume is dry in this state
    const WaterVolume& v = file.volumes[static_cast<std::size_t>(volume)];
    out.bodyWide = v.dive && v.wayOutException.empty();
    Gathered whole;
    if (out.bodyWide) {
        std::string bodyError;
        if (!gatherBody(file, g, boxes, state, cell, whole, &bodyError, ladderWorld)) {
            if (error) *error = v.id + ": " + bodyError;
            return false;
        }
    }
    const Gathered& use = out.bodyWide ? whole : g;
    out.ladders = use.ladders;
    out.laddersDropped = use.laddersDropped;
    out.ownDropped = use.ownDropped;
    out.exits = use.exits.size();
    OpenGrid grid;
    std::string gridError;
    if (!openGrid(file, use, boxes, state, cell, grid, &gridError)) {
        if (error) *error = v.id + ": " + gridError;
        return false;
    }
    std::vector<double> dist(grid.nx * grid.ny, std::numeric_limits<double>::infinity());
    out.seeded = seedExits(grid, use.exits, cell, dist);
    spread(grid.nx, grid.ny, cell, grid.open, dist);
    for (std::size_t c = 0; c < grid.nx * grid.ny; ++c) {
        if (!grid.open[c]) continue;
        const double x = grid.u.minX + (static_cast<double>(c % grid.nx) + 0.5) * cell;
        const double y = grid.u.minY + (static_cast<double>(c / grid.nx) + 0.5) * cell;
        if (out.bodyWide) { // only the dive's own cells are judged
            bool own = false;
            for (const Bounds& b : g.rects)
                if (x >= b.minX && x <= b.maxX && y >= b.minY && y <= b.maxY) {
                    own = true;
                    break;
                }
            if (!own) continue;
        }
        ++out.cells;
        if (dist[c] == std::numeric_limits<double>::infinity()) {
            if (out.cutOff++ == 0) { // the first cell cut off is the one named
                out.worst = dist[c];
                out.worstX = x;
                out.worstY = y;
            }
            continue;
        }
        if (out.cutOff == 0 && dist[c] > out.worst) {
            out.worst = dist[c];
            out.worstX = x;
            out.worstY = y;
        }
    }
    if (out.cells == 0) { // every cell is shut: no water to swim, but no way out found either
        out.worst = std::numeric_limits<double>::infinity();
        out.worstX = (g.rects[0].minX + g.rects[0].maxX) / 2;
        out.worstY = (g.rects[0].minY + g.rects[0].maxY) / 2;
    }
    return true;
}

bool waterSwimReach(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                    WaterSwimReach& out, std::string* error, const WaterLadderWorld* ladderWorld) {
    out = WaterSwimReach{};
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error, ladderWorld)) return false;
    if (g.rects.empty()) return true; // dry in this state
    OpenGrid grid;
    if (!openGrid(file, g, boxes, state, cell, grid, error)) return false;
    std::vector<double> dist(grid.nx * grid.ny, std::numeric_limits<double>::infinity());
    out.exits = g.exits.size();
    out.seeded = seedExits(grid, g.exits, cell, dist);
    spread(grid.nx, grid.ny, cell, grid.open, dist);
    for (std::size_t c = 0; c < grid.nx * grid.ny; ++c) {
        if (!grid.open[c]) continue;
        ++out.cells;
        if (dist[c] == std::numeric_limits<double>::infinity()) {
            ++out.unreachable;
            continue;
        }
        if (dist[c] > out.farthest) {
            out.farthest = dist[c];
            out.farX = grid.u.minX + (static_cast<double>(c % grid.nx) + 0.5) * cell;
            out.farY = grid.u.minY + (static_cast<double>(c / grid.nx) + 0.5) * cell;
        }
    }
    return true;
}

bool waterLaidLadders(const WaterFile& file, int volume, const std::vector<MassingBox>& boxes, int state, double cell,
                      const WaterLadderWorld& ladders, std::vector<WaterLaidLadder>& out, std::string* error) {
    out.clear();
    Gathered g;
    if (!gather(file, volume, boxes, state, cell, g, error, &ladders)) return false;
    out = std::move(g.laid);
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
                // A Proxy row is never built (no collision), so it neither fills the column nor roofs it. A row standing
                // on the bed fills the cell only when it reaches the level; one that ends under the water is a raised
                // floor, and the cell stays open over it with the shorter column.
                bool floorSolid = false, roof = false;
                double floorTop = r.bedZ;
                for (const MassingBox* s : solids) {
                    if (!waterRowCovers(*s, x, y)) continue;
                    if (s->source == MassingSource::Proxy) continue;
                    const bool fromBed = s->z0 <= r.bedZ + 1.0 && s->z1 > r.bedZ;
                    if (fromBed && s->z1 >= lv) floorSolid = true;
                    else if (fromBed) floorTop = std::max(floorTop, s->z1);
                    if (s->z0 < lv && s->z1 > lv) roof = true;
                }
                const std::size_t c = j * nx + i;
                if (!floorSolid) {
                    open[c] = 1;
                    column[c] = lv - floorTop;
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

bool checkWaterFile(const WaterFile& file, const std::vector<MassingBox>& boxes, std::vector<std::string>& faults,
                    const WaterLadderWorld* ladderWorld) {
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
                        if (v.liveIn(s) && wet(file.reaches[static_cast<std::size_t>(ri)], s) && v.post[2] < file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(s)])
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
                if (!v.liveIn(s)) continue; // not live in this state: not checked
                double level = -std::numeric_limits<double>::infinity();
                bool anyWet = false;
                for (const std::string& id : v.rows) {
                    const int ri = file.reachOfRow(id);
                    if (ri < 0 || !wet(file.reaches[static_cast<std::size_t>(ri)], s)) continue;
                    anyWet = true;
                    level = std::max(level, file.reaches[static_cast<std::size_t>(ri)].level[static_cast<std::size_t>(s)]);
                }
                if (!anyWet) continue;
                for (std::size_t k = 0; k < v.exits.size(); ++k) {
                    if (std::isnan(v.exits[k][2])) continue; // a ladder exit: checked by the ladder rule below
                    if (v.exits[k][2] > level + kWaterLowWallM)
                        fault(at + ": exit " + std::to_string(k) + " stands " + std::to_string(v.exits[k][2] - level) + " m over the water in " +
                              file.states[static_cast<std::size_t>(s)]);
                    // A given exit deeper than a swimmer wades is no way out: the swimmer keeps swimming over it.
                    if (v.exits[k][2] < level - static_cast<double>(kWaterSwimExit))
                        fault(at + ": exit " + std::to_string(k) + " lies " + std::to_string(level - v.exits[k][2]) + " m under the water in " +
                              file.states[static_cast<std::size_t>(s)]);
                }
                if (ladderWorld)
                    for (std::size_t k = 0; k < v.exits.size(); ++k) {
                        WaterLadderTop top;
                        if (std::isnan(v.exits[k][2]) && !waterLadderTop(*ladderWorld, level, v.exits[k][0], v.exits[k][1], 0.0, 0.0, top))
                            fault(at + ": exit " + std::to_string(k) + " has no top under the ladder rule in " + file.states[static_cast<std::size_t>(s)]);
                    }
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
                if (!waterSwimReach(file, static_cast<int>(vi), boxes, s, 1.0, sr, &err, ladderWorld))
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
                if (!v.liveIn(s)) continue; // not live in this state: not checked
                WaterWayOut w;
                std::string err;
                if (!waterWayOut(file, static_cast<int>(vi), boxes, s, 1.0, w, &err, ladderWorld)) {
                    fault(at + ": way out in " + file.states[static_cast<std::size_t>(s)] + ": " + err);
                    break;
                }
                if (w.ownDropped > 0)
                    fault(at + ": in " + file.states[static_cast<std::size_t>(s)] + " " + std::to_string(w.ownDropped) +
                          " of its own exits [x, y] have no top under the ladder rule");
                if (w.cutOff > 0)
                    fault(at + ": in " + file.states[static_cast<std::size_t>(s)] + " " + std::to_string(w.cutOff) + " of " +
                          std::to_string(w.cells) + " cells reach no way out by open water, the first at (" + std::to_string(w.worstX) +
                          ", " + std::to_string(w.worstY) + ")");
                else if (w.worst > kWaterWayOutM)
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
                if (!v.dive || !v.deepAllowed || !v.liveIn(state) || std::find(v.rows.begin(), v.rows.end(), id) == v.rows.end()) continue;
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

bool waterBuildRows(const WaterFile& file, const std::vector<MassingBox>& boxes, std::string_view state,
                    const WaterLadderWorld* ladders, WaterBodies& out, std::vector<std::string>& faults, WaterBuildCount* count) {
    WaterBuildCount made;
    const int s = file.stateIndex(state);
    if (s < 0) {
        faults.push_back("state: " + std::string(state) + " is not one of the file's states");
        return false;
    }
    if (!checkWaterFile(file, boxes, faults, ladders)) return false;
    std::vector<WaterExit> exits;
    bool clean = true;
    if (ladders) {
        std::vector<WaterLaidLadder> laid;
        for (std::size_t vi = 0; vi < file.volumes.size(); ++vi) {
            const WaterVolume& v = file.volumes[vi];
            if (!v.liveIn(s)) continue;
            std::string why;
            if (!waterLaidLadders(file, static_cast<int>(vi), boxes, s, kWaterBuildCellM, *ladders, laid, &why)) {
                faults.push_back("volumes." + v.id + ": " + why);
                return false;
            }
            for (const WaterLaidLadder& l : laid) {
                double ox = l.outX, oy = l.outY;
                if (ox == 0.0 && oy == 0.0) {
                    ox = l.top.x - l.footX;
                    oy = l.top.y - l.footY;
                }
                const double len = std::sqrt(ox * ox + oy * oy);
                if (!(len > 1e-6)) {
                    faults.push_back("volumes." + v.id + ": the own exit at (" + std::to_string(l.footX) + ", " + std::to_string(l.footY) +
                                     ") has its top at its foot, so no way out's direction");
                    clean = false;
                    continue;
                }
                bool taken = false;
                for (const WaterExit& had : exits) {
                    const double dx = static_cast<double>(had.foot.x) - l.footX, dy = static_cast<double>(had.foot.y) - l.footY;
                    if (dx * dx + dy * dy <= kWaterTouchM * kWaterTouchM) {
                        taken = true;
                        break;
                    }
                }
                if (taken) {
                    ++made.shared;
                    continue;
                }
                WaterExit e;
                e.kind = WaterExitKind::Ladder;
                e.foot = {static_cast<float>(l.footX), static_cast<float>(l.footY)};
                e.top = {static_cast<float>(l.top.x), static_cast<float>(l.top.y)};
                e.topZ = static_cast<float>(l.top.z);
                e.out = {static_cast<float>(ox / len), static_cast<float>(oy / len)};
                exits.push_back(e);
                if (l.own) ++made.own;
                else ++made.ladders;
            }
        }
    }
    if (!clean) return false;
    if (out.exitCount() + exits.size() > kWaterMaxExits) {
        faults.push_back("the water file lays " + std::to_string(exits.size()) + " ways out in " + std::string(state) + "; the set holds " +
                         std::to_string(kWaterMaxExits - out.exitCount()) + " more");
        return false;
    }
    const std::size_t before = out.count();
    std::string error;
    if (!waterFileBodies(file, boxes, s, out, &error)) {
        faults.push_back("bodies: " + error);
        return false;
    }
    made.bodies = out.count() - before;
    for (const WaterExit& e : exits) out.addExit(e); // room and direction checked above: none is refused
    if (count) *count = made;
    return true;
}

} // namespace ftcore
