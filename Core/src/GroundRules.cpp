#include "ftcore/GroundRules.h"

#include "ftcore/Json.h"
#include "ftcore/SurfaceTable.h"

#include <algorithm>
#include <cmath>
#include <cstring>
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
    bool num(JsonValue v, const std::string& where, double lo, double hi, double& out) {
        if (!v.isNumber() || !std::isfinite(v.number())) return fail(where, "expected a number");
        const double x = v.number();
        if (x < lo || x > hi)
            return fail(where, "expected " + std::to_string(lo) + ".." + std::to_string(hi) + ", got " + std::string(v.raw()));
        out = x;
        return true;
    }
    bool integer(JsonValue v, const std::string& where, int lo, int hi, int& out) {
        if (!v.isInteger()) return fail(where, "expected an integer");
        const std::int64_t x = v.integer();
        if (x < lo || x > hi) return fail(where, "expected " + std::to_string(lo) + ".." + std::to_string(hi));
        out = static_cast<int>(x);
        return true;
    }
    bool name(JsonValue v, const std::string& where, std::string& out) {
        if (!v.isString() || v.string().empty()) return fail(where, "expected a non-empty string");
        out = std::string(v.string());
        return true;
    }
    // A list of 1..maxN distinct non-empty names (minN may be 0).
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
    bool range(JsonValue v, const std::string& where, double lo, double hi, double& a, double& b) {
        if (!v.isArray() || v.size() != 2) return fail(where, "expected [lo, hi]");
        if (!num(v[0u], where + "[0]", lo, hi, a) || !num(v[1u], where + "[1]", lo, hi, b)) return false;
        if (a > b) return fail(where, "lo is above hi");
        return true;
    }
};

int indexOf(const std::vector<std::string>& v, std::string_view s) {
    for (std::size_t i = 0; i < v.size(); ++i)
        if (v[i] == s) return static_cast<int>(i);
    return -1;
}

bool readRule(Reader& r, JsonValue v, const std::string& where, const GroundRules& g, GroundRule& out) {
    if (!v.isObject()) return r.fail(where, "expected an object");
    bool hasDistrict = false, hasHeight = false, hasSlope = false, hasLayer = false;
    for (std::uint32_t i = 0; i < v.size(); ++i) {
        const std::string_view k = v.key(i);
        const JsonValue x = v.value(i);
        const std::string at = where + "." + std::string(k);
        if (noteKey(k)) continue;
        if (k == "district") {
            std::string d;
            if (!r.name(x, at, d)) return false;
            if (d == "*") out.district = GroundRule::kAnyDistrict;
            else {
                const int di = indexOf(g.districts, d);
                if (di < 0) return r.fail(at, "\"" + d + "\" is not in districts");
                out.district = di + 1;
            }
            hasDistrict = true;
        } else if (k == "heightM") {
            if (!r.range(x, at, -100000.0, 100000.0, out.heightLo, out.heightHi)) return false;
            hasHeight = true;
        } else if (k == "slopeDeg") {
            if (!r.range(x, at, 0.0, 90.0, out.slopeLo, out.slopeHi)) return false;
            hasSlope = true;
        } else if (k == "layer") {
            if (!r.integer(x, at, 0, static_cast<int>(g.layers.size()) - 1, out.layer)) return false;
            hasLayer = true;
        } else if (k == "blendM") {
            if (!r.num(x, at, 0.0, 10000.0, out.blendM)) return false;
        } else if (k == "blendDeg") {
            if (!r.num(x, at, 0.0, 90.0, out.blendDeg)) return false;
        } else if (k == "states") {
            std::vector<std::string> s;
            if (!r.names(x, at, 1, kGroundStatesMax, s)) return false;
            out.states = 0;
            for (const std::string& n : s) {
                const int si = indexOf(g.states, n);
                if (si < 0) return r.fail(at, "\"" + n + "\" is not in states");
                out.states = static_cast<std::uint8_t>(out.states | (1u << si));
            }
        } else {
            return r.fail(at, "unknown key");
        }
    }
    if (!hasDistrict) return r.fail(where, "no district");
    if (!hasHeight) return r.fail(where, "no heightM");
    if (!hasSlope) return r.fail(where, "no slopeDeg");
    if (!hasLayer) return r.fail(where, "no layer");
    return true;
}

bool parseInto(std::string_view json, const SurfaceTable* surfaces, GroundRules& g, std::string* error) {
    Reader r{error};
    JsonDocument doc;
    std::string jsonError;
    if (!doc.parse(json, &jsonError)) return r.fail("ground rules", "bad JSON: " + jsonError);
    const JsonValue root = doc.root();
    if (!root.isObject()) return r.fail("ground rules", "expected an object");
    // The lists first, since the rules refer to them.
    const char* need[] = {"world", "states", "layers", "fallback", "rules"};
    for (const char* k : need)
        if (!root.has(k)) return r.fail(k, "missing");
    for (std::uint32_t i = 0; i < root.size(); ++i) {
        const std::string_view k = root.key(i);
        if (noteKey(k)) continue;
        if (k != "world" && k != "states" && k != "baseZ" && k != "layers" && k != "fallback" && k != "road" &&
            k != "districts" && k != "rules")
            return r.fail(std::string(k), "unknown key");
    }
    if (!r.name(root["world"], "world", g.world)) return false;
    if (!r.names(root["states"], "states", 1, kGroundStatesMax, g.states)) return false;
    if (!r.names(root["layers"], "layers", 1, kGroundLayersMax, g.layers)) return false;
    if (surfaces)
        for (std::size_t i = 0; i < g.layers.size(); ++i)
            if (surfaces->find(g.layers[i]) < 0)
                return r.fail("layers[" + std::to_string(i) + "]", "\"" + g.layers[i] + "\" is not in the surface table");
    if (root.has("districts") && !r.names(root["districts"], "districts", 0, kGroundDistrictsMax, g.districts)) return false;
    for (const std::string& d : g.districts)
        if (d == "*") return r.fail("districts", "\"*\" is kept for any district");
    if (root.has("baseZ") && !r.num(root["baseZ"], "baseZ", -100000.0, 100000.0, g.baseZ)) return false;
    if (!r.integer(root["fallback"], "fallback", 0, static_cast<int>(g.layers.size()) - 1, g.fallback)) return false;
    if (root.has("road") && !r.integer(root["road"], "road", -1, static_cast<int>(g.layers.size()) - 1, g.road)) return false;
    const JsonValue rules = root["rules"];
    if (!rules.isArray() || rules.size() == 0 || rules.size() > kGroundRulesMax)
        return r.fail("rules", "expected an array of 1.." + std::to_string(kGroundRulesMax) + " rules");
    g.rules.resize(rules.size());
    for (std::uint32_t i = 0; i < rules.size(); ++i)
        if (!readRule(r, rules[i], "rules[" + std::to_string(i) + "]", g, g.rules[i])) return false;
    return true;
}

// Keeps the four heaviest of eight layer weights, heaviest first (the lower layer first on a tie), scaled to 1.
GroundWeights topFour(const std::array<double, kGroundLayersMax>& acc) {
    GroundWeights w;
    std::array<bool, kGroundLayersMax> used{};
    double sum = 0.0;
    for (std::size_t k = 0; k < kGroundWeightsMax; ++k) {
        int best = -1;
        for (std::size_t l = 0; l < kGroundLayersMax; ++l)
            if (!used[l] && acc[l] > 0.0 && (best < 0 || acc[l] > acc[static_cast<std::size_t>(best)])) best = static_cast<int>(l);
        if (best < 0) break;
        used[static_cast<std::size_t>(best)] = true;
        w.layer[k] = static_cast<std::uint8_t>(best);
        w.weight[k] = static_cast<float>(acc[static_cast<std::size_t>(best)]);
        sum += acc[static_cast<std::size_t>(best)];
        w.n = static_cast<std::uint8_t>(k + 1);
    }
    for (std::size_t k = 0; k < w.n; ++k) w.weight[k] = static_cast<float>(w.weight[k] / sum);
    return w;
}

} // namespace

int GroundRules::stateIndex(std::string_view name) const {
    for (std::size_t i = 0; i < states.size(); ++i)
        if (states[i] == name) return static_cast<int>(i);
    return -1;
}

bool parseGroundRules(std::string_view json, const SurfaceTable* surfaces, GroundRules& out, std::string* error) {
    GroundRules g;
    if (!parseInto(json, surfaces, g, error)) {
        out = GroundRules{};
        return false;
    }
    out = std::move(g);
    return true;
}

double groundRamp(double x, double lo, double hi, double blend, bool openLo, bool openHi) {
    if (blend <= 0.0) return ((openLo || x >= lo) && (openHi || x <= hi)) ? 1.0 : 0.0;
    const double up = openLo ? 1.0 : (x - lo) / blend + 0.5;
    const double down = openHi ? 1.0 : (hi - x) / blend + 0.5;
    return std::clamp(std::min(up, down), 0.0, 1.0);
}

GroundWeights groundWeights(const GroundRules& rules, const GroundSample& sample, int state) {
    std::array<double, kGroundLayersMax> acc{};
    const double h = sample.z - rules.baseZ;
    for (const GroundRule& rule : rules.rules) {
        if (rule.states != 0xFF && (state < 0 || !(rule.states & (1u << state)))) continue;
        if (rule.district != GroundRule::kAnyDistrict && rule.district != sample.district) continue;
        // A slope edge at its axis limit (0 or 90) is not an edge: nothing lies past it (OR:49093 A.1).
        const double wgt = groundRamp(h, rule.heightLo, rule.heightHi, rule.blendM) *
                           groundRamp(sample.slopeDeg, rule.slopeLo, rule.slopeHi, rule.blendDeg, rule.slopeLo <= 0.0,
                                      rule.slopeHi >= 90.0);
        if (wgt > 0.0) acc[static_cast<std::size_t>(rule.layer)] += wgt;
    }
    double total = 0.0;
    for (const double a : acc) total += a;
    // The rest under a total of 1 is the fallback's (OR:49093 A.2): whole where no rule reaches, none where covered.
    if (total < 1.0) acc[static_cast<std::size_t>(rules.fallback)] += 1.0 - total;
    GroundWeights w = topFour(acc);
    w.uncovered = total <= 0.0;
    return w;
}

void groundApplyRoad(const GroundRules& rules, float alpha, GroundWeights& w) {
    if (rules.road < 0 || alpha <= 0.f) return;
    const float a = std::min(alpha, 1.f);
    std::array<double, kGroundLayersMax> acc{};
    for (std::size_t k = 0; k < w.n; ++k) acc[w.layer[k]] += static_cast<double>(w.weight[k]) * (1.0 - a);
    acc[static_cast<std::size_t>(rules.road)] += a;
    w = topFour(acc);
}

void groundMasks(const GroundRules& rules, const float* heights, int w, int h, double cellM,
                 const std::uint8_t* districts, const std::uint8_t* road, int state, std::uint8_t* maskA,
                 std::uint8_t* maskB, std::size_t* uncovered) {
    if (uncovered) *uncovered = 0;
    if (w <= 0 || h <= 0 || !heights || !maskA || !maskB) return;
    const std::size_t n = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    std::memset(maskA, 0, n * 4);
    std::memset(maskB, 0, n * 4);
    auto at = [&](int x, int y) { return static_cast<double>(heights[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)]); };
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const int x0 = std::max(x - 1, 0), x1 = std::min(x + 1, w - 1);
            const int y0 = std::max(y - 1, 0), y1 = std::min(y + 1, h - 1);
            const double gx = x1 > x0 ? (at(x1, y) - at(x0, y)) / ((x1 - x0) * cellM) : 0.0;
            const double gy = y1 > y0 ? (at(x, y1) - at(x, y0)) / ((y1 - y0) * cellM) : 0.0;
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x);
            GroundSample s;
            s.z = at(x, y);
            s.slopeDeg = std::atan(std::sqrt(gx * gx + gy * gy)) * 180.0 / kPi;
            s.district = districts ? districts[i] : 0;
            GroundWeights wt = groundWeights(rules, s, state);
            if (uncovered && wt.uncovered) ++*uncovered;
            if (road) groundApplyRoad(rules, static_cast<float>(road[i]) / 255.f, wt);
            // Bytes that sum to 255: each weight rounded down, the rest to the heaviest.
            int bytes[kGroundWeightsMax] = {};
            int total = 0;
            for (std::size_t k = 0; k < wt.n; ++k) {
                bytes[k] = static_cast<int>(std::floor(static_cast<double>(wt.weight[k]) * 255.0));
                total += bytes[k];
            }
            if (wt.n > 0) bytes[0] += 255 - total;
            for (std::size_t k = 0; k < wt.n; ++k) {
                const std::size_t l = wt.layer[k];
                std::uint8_t* m = l < 4 ? maskA : maskB;
                m[i * 4 + (l & 3u)] = static_cast<std::uint8_t>(bytes[k]);
            }
        }
    }
}

bool parsePgm(std::string_view bytes, int& w, int& h, std::vector<std::uint8_t>& out, std::string* error) {
    auto fail = [&](const char* what) {
        if (error) *error = std::string("pgm: ") + what;
        out.clear();
        return false;
    };
    std::size_t p = 0;
    auto skipSpace = [&]() {
        for (;;) {
            while (p < bytes.size() && (bytes[p] == ' ' || bytes[p] == '\t' || bytes[p] == '\r' || bytes[p] == '\n')) ++p;
            if (p < bytes.size() && bytes[p] == '#') {
                while (p < bytes.size() && bytes[p] != '\n') ++p;
                continue;
            }
            return;
        }
    };
    auto readInt = [&](long& v) {
        skipSpace();
        const std::size_t s = p;
        v = 0;
        while (p < bytes.size() && bytes[p] >= '0' && bytes[p] <= '9' && p - s < 9) v = v * 10 + (bytes[p++] - '0');
        return p > s && (p >= bytes.size() || bytes[p] < '0' || bytes[p] > '9');
    };
    if (bytes.size() < 2 || bytes[0] != 'P' || bytes[1] != '5') return fail("not a binary PGM (P5)");
    p = 2;
    long lw = 0, lh = 0, maxv = 0;
    if (!readInt(lw) || !readInt(lh) || !readInt(maxv)) return fail("bad header");
    if (lw < 1 || lh < 1 || lw > 65536 || lh > 65536) return fail("size out of 1..65536");
    if (maxv != 255) return fail("maxval is not 255");
    if (p >= bytes.size() || !(bytes[p] == ' ' || bytes[p] == '\t' || bytes[p] == '\r' || bytes[p] == '\n'))
        return fail("no space after the header");
    ++p;
    const std::size_t n = static_cast<std::size_t>(lw) * static_cast<std::size_t>(lh);
    if (bytes.size() - p != n) return fail("data is not width x height bytes");
    out.assign(reinterpret_cast<const std::uint8_t*>(bytes.data() + p), reinterpret_cast<const std::uint8_t*>(bytes.data() + p) + n);
    w = static_cast<int>(lw);
    h = static_cast<int>(lh);
    return true;
}

} // namespace ftcore
