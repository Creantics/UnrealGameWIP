#include "ftcore/GreyNight.h"

#include "ftcore/Json.h"

#include <cmath>
#include <cstdio>
#include <limits>

namespace ftcore {

namespace {

constexpr float kDegToRad = 0.017453292519943295f;
constexpr float kRadToDeg = 57.29577951308232f;

constexpr std::string_view kClassNames[kGreyClassCount] = {"ground", "building", "landmark", "enterable",
                                                           "route",  "skiff",    "water",    "skyline"};

constexpr unsigned bit(GreyClass c) { return 1u << static_cast<unsigned>(c); }

std::string shortNumber(float f) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", static_cast<double>(f));
    return buf;
}

// splitmix32-style finaliser.
std::uint32_t mix(std::uint32_t h) {
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

float hash01(std::uint32_t seed, std::uint32_t face, std::uint32_t col, std::uint32_t row) {
    std::uint32_t h = mix(seed ^ 0x9e3779b9u);
    h = mix(h ^ (face * 0x85ebca6bu));
    h = mix(h ^ (col * 0xc2b2ae35u));
    h = mix(h ^ (row * 0x27d4eb2fu));
    return static_cast<float>(h >> 8) * (1.f / 16777216.f);
}

// How many steps of `pitch` fit along `length` (0 when none).
int fits(float length, float pitch) {
    if (!(length > 0.f) || !(pitch > 0.f)) return 0;
    return static_cast<int>(std::floor(length / pitch + 1e-4f));
}

struct Reader {
    std::vector<std::string>& errors;
    std::vector<std::string>* warnings;
    bool bad = false;

    void error(std::string m) {
        errors.push_back(std::move(m));
        bad = true;
    }
    void warn(std::string m) {
        if (warnings) warnings->push_back(std::move(m));
    }
    void number(const JsonValue& v, const std::string& at, float lo, float hi, float& value) {
        const double d = v.number(0.0);
        const std::string range = shortNumber(lo) + ".." + shortNumber(hi);
        if (!v.isNumber() || !std::isfinite(d)) {
            error(at + ": " + std::string(v.raw()) + " is not a number (expected " + range + ")");
            return;
        }
        const float f = static_cast<float>(d);
        if (!(f >= lo && f <= hi)) {
            error(at + ": " + std::string(v.raw()) + " is out of range (expected " + range + ")");
            return;
        }
        value = f;
    }
    void classes(const JsonValue& v, const std::string& at, unsigned& out) {
        if (!v.isArray() || v.size() == 0) {
            error(at + ": expected a non-empty array of grey classes");
            return;
        }
        unsigned mask = 0;
        for (std::uint32_t i = 0; i < v.size(); ++i) {
            const JsonValue s = v[i];
            GreyClass c = GreyClass::Skip;
            if (!s.isString() || !greyClassFromName(s.string(), c)) {
                error(at + "[" + std::to_string(i) + "]: expected one of ground, building, landmark, enterable, route, skiff, water, skyline");
                continue;
            }
            if (mask & bit(c)) {
                error(at + "[" + std::to_string(i) + "]: " + std::string(s.string()) + " is named twice");
                continue;
            }
            mask |= bit(c);
        }
        out = mask;
    }

    struct Field {
        const char* name;
        float* value;
        float lo, hi;
    };
    // The keys of one sub-block: "classes" (when `mask` is given), "about", and the number fields.
    template <std::size_t N>
    void fields(const JsonValue& j, const std::string& path, const Field (&list)[N], unsigned* mask) {
        if (!j.isObject()) {
            error(path + ": expected an object");
            return;
        }
        for (std::uint32_t k = 0; k < j.size(); ++k) {
            const std::string_view key = j.key(k);
            const JsonValue v = j.value(k);
            const std::string at = path + "." + std::string(key);
            if (key == "about") continue;
            if (mask && key == "classes") {
                classes(v, at, *mask);
                continue;
            }
            const Field* field = nullptr;
            for (const Field& f : list)
                if (key == f.name) field = &f;
            if (!field) {
                warn(path + ": unknown key: " + std::string(key));
                continue;
            }
            number(v, at, field->lo, field->hi, *field->value);
        }
    }
};

} // namespace

bool greyClassFromName(std::string_view name, GreyClass& out) {
    for (int i = 0; i < kGreyClassCount; ++i) {
        if (kClassNames[i] == name) {
            out = static_cast<GreyClass>(i);
            return true;
        }
    }
    return false;
}

std::string_view greyClassName(GreyClass cls) {
    const int i = static_cast<int>(cls);
    return i >= 0 && i < kGreyClassCount ? kClassNames[i] : std::string_view("skip");
}

bool parseGreyNight(const JsonValue& block, const std::string& path, GreyNight& out, std::vector<std::string>& errors,
                    std::vector<std::string>* warnings) {
    out = GreyNight{};
    Reader r{errors, warnings};
    if (!block.isObject()) {
        r.error(path + ": expected an object");
        return false;
    }
    GreyNight g;
    g.on = true;
    // The skyline ring is lit as the buildings it stood in for (a class of its own only so the minimap can leave it out).
    g.windows.classes = bit(GreyClass::Building) | bit(GreyClass::Landmark) | bit(GreyClass::Skyline);
    g.lamps.classes = bit(GreyClass::Route);
    g.edges.classes = bit(GreyClass::Enterable);
    for (std::uint32_t k = 0; k < block.size(); ++k) {
        const std::string_view key = block.key(k);
        const JsonValue v = block.value(k);
        const std::string at = path + "." + std::string(key);
        if (key == "about") continue;
        if (key == "windows") {
            GreyNight::Windows& w = g.windows;
            w.on = true;
            const Reader::Field f[] = {
                {"cellW", &w.cellW, 0.1f, 20.f},   {"cellH", &w.cellH, 0.1f, 20.f},       {"pitchW", &w.pitchW, 0.2f, 50.f},
                {"pitchH", &w.pitchH, 0.2f, 50.f}, {"litShare", &w.litShare, 0.f, 1.f},  {"depthM", &w.depthM, 0.005f, 1.f},
                {"r", &w.rgb.r, 0.f, 4.f},         {"g", &w.rgb.g, 0.f, 4.f},             {"b", &w.rgb.b, 0.f, 4.f},
                {"nits", &w.nits, 0.f, 100000.f},
            };
            r.fields(v, at, f, &w.classes);
            if (w.cellW > w.pitchW || w.cellH > w.pitchH)
                r.error(at + ": expected a cell no larger than its pitch (cellW <= pitchW, cellH <= pitchH)");
        } else if (key == "lamps") {
            GreyNight::Lamps& l = g.lamps;
            l.on = true;
            const Reader::Field f[] = {
                {"pitchM", &l.pitchM, 1.f, 500.f},  {"dotM", &l.dotM, 0.05f, 5.f},
                {"heightM", &l.heightM, 0.f, 50.f}, {"insetM", &l.insetM, 0.f, 20.f},
                {"twoRowsFromM", &l.twoRowsFromM, 0.f, 200.f},
                {"r", &l.rgb.r, 0.f, 4.f},          {"g", &l.rgb.g, 0.f, 4.f},
                {"b", &l.rgb.b, 0.f, 4.f},          {"nits", &l.nits, 0.f, 100000.f},
                {"alongX", &l.alongX, 0.f, 1.f},    {"minGapM", &l.minGapM, 0.f, 100.f},
                {"spotCandela", &l.spotCandela, 0.f, 100000.f},
                {"spotInnerDeg", &l.spotInnerDeg, 0.f, 89.f}, {"spotOuterDeg", &l.spotOuterDeg, 1.f, 89.f},
                {"spotRadiusM", &l.spotRadiusM, 0.5f, 100.f}, {"spotDrawM", &l.spotDrawM, 0.f, 10000.f},
                {"spotFadeM", &l.spotFadeM, 0.f, 1000.f},     {"spotFogScatter", &l.spotFogScatter, 0.f, 10.f},
                {"poolM", &l.poolM, 0.f, 50.f},               {"poolNits", &l.poolNits, 0.f, 100000.f},
                {"clearM", &l.clearM, 0.f, 20.f},             {"minPoolM", &l.minPoolM, 0.f, 50.f},
                {"deadShare", &l.deadShare, 0.f, 1.f},
            };
            r.fields(v, at, f, &l.classes);
            if (l.alongX != 0.f && l.alongX != 1.f) r.error(at + ".alongX: expected 0 or 1");
            if (l.spotInnerDeg > l.spotOuterDeg) r.error(at + ": expected spotInnerDeg <= spotOuterDeg");
            if (l.spotDrawM > 0.f && l.spotFadeM > l.spotDrawM) r.error(at + ": expected spotFadeM <= spotDrawM");
            if (l.spotCandela > 0.f && !(l.heightM > 0.f && l.spotRadiusM > l.heightM))
                r.error(at + ": expected a spot to reach the ground under it (heightM > 0 and spotRadiusM > heightM)");
            if (l.deadShare > 0.f && l.spotCandela <= 0.f && l.poolNits <= 0.f)
                r.warn(at + ".deadShare: set with no lamp light (spotCandela and poolNits 0): only the dead lamps' dots go dark");
        } else if (key == "edges") {
            GreyNight::Edges& e = g.edges;
            e.on = true;
            const Reader::Field f[] = {
                {"widthM", &e.widthM, 0.02f, 5.f}, {"thickM", &e.thickM, 0.005f, 1.f}, {"r", &e.rgb.r, 0.f, 4.f},
                {"g", &e.rgb.g, 0.f, 4.f},         {"b", &e.rgb.b, 0.f, 4.f},          {"nits", &e.nits, 0.f, 100000.f},
            };
            r.fields(v, at, f, &e.classes);
        } else if (key == "sky") {
            if (!v.isObject()) {
                r.error(at + ": expected an object");
                continue;
            }
            for (std::uint32_t s = 0; s < v.size(); ++s) {
                const std::string_view sk = v.key(s);
                const std::string sat = at + "." + std::string(sk);
                if (sk == "about") continue;
                if (sk == "night") {
                    GreyNight::SkyNight& n = g.skyNight;
                    n.on = true;
                    const Reader::Field f[] = {
                        {"fogR", &n.fog.r, 0.f, 100.f}, {"fogG", &n.fog.g, 0.f, 100.f}, {"fogB", &n.fog.b, 0.f, 100.f},
                        {"fogDensity", &n.fogDensity, 0.f, 1.f},
                    };
                    r.fields(v.value(s), sat, f, nullptr);
                } else if (sk == "overcast") {
                    GreyNight::SkyOvercast& o = g.skyOvercast;
                    o.on = true;
                    const Reader::Field f[] = {
                        {"r", &o.flat.r, 0.f, 4.f}, {"g", &o.flat.g, 0.f, 4.f}, {"b", &o.flat.b, 0.f, 4.f},
                    };
                    r.fields(v.value(s), sat, f, nullptr);
                } else {
                    r.warn(at + ": unknown key: " + std::string(sk));
                }
            }
        } else if (key == "water") {
            GreyNight::Water& w = g.water;
            w.on = true;
            const Reader::Field f[] = {
                {"r", &w.rgb.r, 0.f, 1.f}, {"g", &w.rgb.g, 0.f, 1.f}, {"b", &w.rgb.b, 0.f, 1.f},
                {"roughness", &w.roughness, 0.f, 1.f}, {"sea", &w.sea, 0.f, 1.f},
            };
            r.fields(v, at, f, nullptr);
            if (w.sea != 0.f && w.sea != 1.f) r.error(at + ".sea: expected 0 or 1");
        } else {
            r.warn(path + ": unknown key: " + std::string(key));
        }
    }
    if (!g.windows.on && !g.lamps.on && !g.edges.on && !g.skyNight.on && !g.skyOvercast.on && !g.water.on)
        r.error(path + ": expected at least one of windows, lamps, edges, sky (night or overcast), water");
    if (r.bad) return false;
    out = g;
    return true;
}

std::uint32_t greyNightSeed(double x, double y, double z) {
    const auto q = [](double v) {
        const double t = std::floor(v * 10.0 + 0.5);
        return static_cast<std::uint32_t>(static_cast<std::int64_t>(t));
    };
    std::uint32_t h = mix(q(x) ^ 0x68e31da4u);
    h = mix(h ^ q(y));
    return mix(h ^ (q(z) * 0x1b56c4e9u));
}

int greyNightWindowCells(const GreyNight::Windows& w, float hx, float hy, float hz) {
    const int rows = fits(2.f * hz, w.pitchH);
    return rows * 2 * (fits(2.f * hy, w.pitchW) + fits(2.f * hx, w.pitchW));
}

int greyNightWindows(const GreyNight::Windows& w, float hx, float hy, float hz, std::uint32_t seed,
                     std::vector<GreyNightPiece>& out) {
    const int rows = fits(2.f * hz, w.pitchH);
    if (rows == 0) return 0;
    const float rowStart = -hz + 0.5f * (2.f * hz - static_cast<float>(rows) * w.pitchH) + 0.5f * w.pitchH;
    const float off = 0.01f + 0.5f * w.depthM; // a cell stands just proud of its face
    int lit = 0;
    // Faces 0, 1: +x and -x (they run along y); faces 2, 3: +y and -y (they run along x).
    for (std::uint32_t face = 0; face < 4; ++face) {
        const bool alongY = face < 2;
        const float width = 2.f * (alongY ? hy : hx);
        const float sign = (face % 2 == 0) ? 1.f : -1.f;
        const float out1 = sign * ((alongY ? hx : hy) + off);
        const int cols = fits(width, w.pitchW);
        if (cols == 0) continue;
        const float colStart = -0.5f * width + 0.5f * (width - static_cast<float>(cols) * w.pitchW) + 0.5f * w.pitchW;
        for (int c = 0; c < cols; ++c) {
            const float u = colStart + static_cast<float>(c) * w.pitchW;
            for (int r = 0; r < rows; ++r) {
                if (!(hash01(seed, face, static_cast<std::uint32_t>(c), static_cast<std::uint32_t>(r)) < w.litShare)) continue;
                const float z = rowStart + static_cast<float>(r) * w.pitchH;
                out.push_back(alongY ? GreyNightPiece{out1, u, z, w.depthM, w.cellW, w.cellH}
                                     : GreyNightPiece{u, out1, z, w.cellW, w.depthM, w.cellH});
                ++lit;
            }
        }
    }
    return lit;
}

int greyNightLamps(const GreyNight::Lamps& l, float hx, float hy, float hz, std::vector<GreyNightPiece>& out) {
    if (!(hx > 0.f) || !(hy > 0.f)) return 0;
    const bool alongX = l.alongX > 0.5f || hx >= hy;
    const float length = 2.f * (alongX ? hx : hy);
    const float width = 2.f * (alongX ? hy : hx);
    const int n = fits(length, l.pitchM) > 0 ? fits(length, l.pitchM) : 1;
    const float first = -0.5f * static_cast<float>(n - 1) * l.pitchM;
    const bool two = width >= l.twoRowsFromM && 0.5f * width - l.insetM > 0.f;
    const float across[2] = {two ? 0.5f * width - l.insetM : 0.f, -(0.5f * width - l.insetM)};
    const float z = hz + l.heightM;
    int placed = 0;
    for (int row = 0; row < (two ? 2 : 1); ++row) {
        for (int i = 0; i < n; ++i) {
            const float u = first + static_cast<float>(i) * l.pitchM;
            const float v = across[row];
            out.push_back(alongX ? GreyNightPiece{u, v, z, l.dotM, l.dotM, l.dotM}
                                 : GreyNightPiece{v, u, z, l.dotM, l.dotM, l.dotM});
            ++placed;
        }
    }
    return placed;
}

int greyNightDropNear(const std::vector<float>& xyz, float minGapM, std::vector<unsigned char>& keep) {
    const std::size_t n = xyz.size() / 3;
    keep.assign(n, 1);
    if (!(minGapM > 0.f)) return 0;
    const float gap2 = minGapM * minGapM;
    int dropped = 0;
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j < i; ++j) {
            if (!keep[j]) continue;
            const float dx = xyz[3 * i] - xyz[3 * j];
            const float dy = xyz[3 * i + 1] - xyz[3 * j + 1];
            const float dz = xyz[3 * i + 2] - xyz[3 * j + 2];
            if (dx * dx + dy * dy + dz * dz < gap2) {
                keep[i] = 0;
                ++dropped;
                break;
            }
        }
    }
    return dropped;
}

int greyNightEdges(const GreyNight::Edges& e, float hx, float hy, float hz, std::vector<GreyNightPiece>& out) {
    const float w = e.widthM;
    if (!(hx >= w) || !(hy >= w)) return 0; // narrower than two strips: none
    const float z = hz + 0.5f * e.thickM;
    // Two strips along x over the whole length, two along y between them.
    out.push_back({0.f, hy - 0.5f * w, z, 2.f * hx, w, e.thickM});
    out.push_back({0.f, -(hy - 0.5f * w), z, 2.f * hx, w, e.thickM});
    const float inner = 2.f * hy - 2.f * w;
    if (!(inner > 0.f)) return 2;
    out.push_back({hx - 0.5f * w, 0.f, z, w, inner, e.thickM});
    out.push_back({-(hx - 0.5f * w), 0.f, z, w, inner, e.thickM});
    return 4;
}

float greyLampGroundRadius(float heightM, float outerDeg, float radiusM) {
    if (!(heightM > 0.f) || !(radiusM > heightM) || !(outerDeg > 0.f) || !(outerDeg < 90.f)) return 0.f;
    const float cone = heightM * std::tan(outerDeg * kDegToRad);
    const float reach = std::sqrt(radiusM * radiusM - heightM * heightM);
    return std::fmin(cone, reach);
}

float greyLampClearance(float x, float y, float zLamp, float reachM, const std::vector<GreyFootprint>& boxes, int* nearest) {
    float best = std::numeric_limits<float>::max();
    int at = -1;
    for (std::size_t i = 0; i < boxes.size(); ++i) {
        const GreyFootprint& b = boxes[i];
        if (b.z1 < zLamp - reachM || b.z0 > zLamp) continue; // above the light or below its reach
        const float c = std::cos(b.yawDeg * kDegToRad), s = std::sin(b.yawDeg * kDegToRad);
        const float dx = x - b.x, dy = y - b.y;
        const float u = std::fabs(c * dx + s * dy) - b.hx; // into the box's own frame
        const float v = std::fabs(-s * dx + c * dy) - b.hy;
        const float d = std::hypot(std::fmax(u, 0.f), std::fmax(v, 0.f));
        if (d < best) {
            best = d;
            at = static_cast<int>(i);
        }
    }
    if (nearest) *nearest = at;
    return best;
}

bool greyLampDead(const GreyNight::Lamps& l, std::uint32_t seed) {
    return l.deadShare > 0.f && hash01(seed, 4u, 0u, 0u) < l.deadShare;
}

GreyLampLight greyLampLight(const GreyNight::Lamps& l, float clearanceM, bool dead) {
    GreyLampLight o;
    const bool spots = l.spotCandela > 0.f;
    if (dead) {
        o.state = GreyLampState::Dead;
        o.spot = spots;
        o.innerDeg = spots ? l.spotInnerDeg : 0.f;
        o.outerDeg = spots ? l.spotOuterDeg : 0.f;
        return o;
    }
    const float full = spots ? greyLampGroundRadius(l.heightM, l.spotOuterDeg, l.spotRadiusM) : l.poolM;
    const float room = clearanceM - l.clearM;
    const float pool = std::fmax(0.f, std::fmin(full, room));
    const bool cut = pool < full;
    o.poolM = l.poolNits > 0.f ? pool : 0.f;
    if (!spots) {
        o.state = cut ? GreyLampState::Narrowed : GreyLampState::On;
        return o;
    }
    if (cut && pool < l.minPoolM) {
        o.state = GreyLampState::Off; // no spot; the disc stays, at full
        return o;
    }
    o.spot = true;
    o.candela = l.spotCandela;
    // Drawn at every distance, the spot always lights its own pool: no disc. Else the disc takes over past spotDrawM.
    o.poolFades = l.spotDrawM > 0.f;
    if (!o.poolFades) o.poolM = 0.f;
    o.outerDeg = l.spotOuterDeg;
    o.innerDeg = l.spotInnerDeg;
    if (cut) {
        o.state = GreyLampState::Narrowed;
        o.outerDeg = std::atan(pool / l.heightM) * kRadToDeg;
        o.innerDeg = std::fmin(l.spotInnerDeg, o.outerDeg);
    }
    return o;
}

float greyPoolFallOff(float heightM, float r, float reachM, float cosInner, float cosOuter) {
    if (!(heightM > 0.f)) return 0.f;
    const float d2 = heightM * heightM + r * r;
    const float cosT = heightM / std::sqrt(d2);
    const float incidence = cosT * cosT * cosT;
    float window = 1.f;
    if (reachM > 0.f) {
        auto w = [&](float x2) {
            const float q = x2 / (reachM * reachM);
            const float s = std::fmin(1.f, std::fmax(0.f, 1.f - q * q));
            return s * s;
        };
        const float wh = w(heightM * heightM);
        if (!(wh > 0.f)) return 0.f; // the reach does not get down to the ground: no disc
        window = w(d2) / wh;
    }
    float cone = 0.f;
    if (cosInner > cosOuter) {
        const float s = std::fmin(1.f, std::fmax(0.f, (cosT - cosOuter) / (cosInner - cosOuter)));
        cone = s * s;
    } else {
        cone = cosT > cosOuter ? 1.f : 0.f;
    }
    return incidence * window * cone;
}

GreyPoolCone greyPoolCone(const GreyNight::Lamps& l, const GreyLampLight& light) {
    GreyPoolCone o;
    const float h = l.heightM, pool = light.poolM;
    if (!(pool > 0.f) || !(h > 0.f)) return o;
    if (light.spot && light.outerDeg > 0.f) {
        // A lit spot: its own cone (a narrowed one's outer already meets the cut radius) and its reach.
        const float outerDeg = light.outerDeg;
        float innerDeg = light.innerDeg;
        if (!(innerDeg < outerDeg))
            innerDeg = l.spotOuterDeg > l.spotInnerDeg && l.spotOuterDeg > 0.f ? outerDeg * (l.spotInnerDeg / l.spotOuterDeg) : 0.f;
        // A full pool ends where its cone or its reach does (greyLampGroundRadius), a narrowed one where its cut cone
        // does: the profile is 0 at the disc's radius either way.
        o.cosOuter = std::cos(outerDeg * kDegToRad);
        o.cosInner = std::cos(innerDeg * kDegToRad);
        if (!(o.cosInner > o.cosOuter)) o.cosInner = 1.f;
        o.reachM = l.spotRadiusM;
        return o;
    }
    // No spot over the disc: a cone whose edge meets the disc's radius, inner 0, no range window.
    o.cosOuter = h / std::sqrt(h * h + pool * pool);
    o.cosInner = 1.f;
    o.reachM = 0.f;
    return o;
}

const char* greyPoolFallOffHlsl() {
    return "float pD2 = H * H + R * R;\n"
           "float pCos = H / sqrt(max(pD2, 1e-8));\n"
           "float pInc = pCos * pCos * pCos;\n"
           "float pWin = 1.0;\n"
           "if (Reach > 0.0) {\n"
           "  float pQh = (H * H) / (Reach * Reach);\n"
           "  float pQd = pD2 / (Reach * Reach);\n"
           "  float pWh = saturate(1.0 - pQh * pQh); pWh *= pWh;\n"
           "  float pWd = saturate(1.0 - pQd * pQd); pWd *= pWd;\n"
           "  pWin = pWh > 0.0 ? pWd / pWh : 0.0;\n"
           "}\n"
           "float pCone = CosInner > CosOuter ? saturate((pCos - CosOuter) / (CosInner - CosOuter)) : (pCos > CosOuter ? 1.0 : 0.0);\n"
           "pCone = CosInner > CosOuter ? pCone * pCone : pCone;\n"
           "float FallOff = H > 0.0 ? pInc * pWin * pCone : 0.0;\n";
}

} // namespace ftcore
