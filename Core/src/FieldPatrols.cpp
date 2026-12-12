#include "ftcore/FieldPatrols.h"

#include "ftcore/Json.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace ftcore {

namespace {

bool patrolKind(std::string_view s) {
    if (s.empty() || s.size() > 48) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

bool patrolSceneId(std::string_view s) {
    if (s.empty() || s.size() > 32) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

bool patrolNumber(JsonValue j, std::string_view key, const std::string& path, double lo, double hi, float& out,
                  std::vector<std::string>& errors) {
    const JsonValue v = j[key];
    if (v.isAbsent()) return true;
    const double d = v.number(1e30);
    if (!v.isNumber() || !std::isfinite(d) || d < lo || d > hi) {
        errors.push_back(path + "." + std::string(key) + ": expected a number in " + std::to_string(lo) + ".." +
                         std::to_string(hi));
        return false;
    }
    out = static_cast<float>(d);
    return true;
}

} // namespace

const FieldPatrolRow* FieldPatrolTable::find(std::string_view scene, std::uint32_t beat, std::uint32_t step) const {
    for (const FieldPatrolRow& r : rows)
        if (r.beat == beat && r.step == step && r.scene == scene) return &r;
    return nullptr;
}

bool importFieldPatrols(std::string_view json, FieldPatrolTable& out, std::string* error) {
    out = FieldPatrolTable{};
    std::vector<std::string> errors;
    const auto finish = [&]() {
        if (errors.empty()) return true;
        if (error) {
            error->clear();
            for (const std::string& e : errors) {
                if (!error->empty()) *error += '\n';
                *error += e;
            }
        }
        return false;
    };
    JsonDocument doc;
    std::string err;
    if (!doc.parse(json, &err)) {
        errors.push_back("patrol file: " + err);
        return finish();
    }
    const JsonValue root = doc.root();
    if (!root.isObject()) {
        errors.push_back("patrol file: expected an object");
        return finish();
    }
    for (std::uint32_t k = 0; k < root.size(); ++k)
        if (root.key(k) != "version" && root.key(k) != "patrols")
            errors.push_back("patrol file: unknown key " + std::string(root.key(k)));
    if (const JsonValue v = root["version"]; !(v.isInteger() && v.integer() == 1)) errors.push_back("version: expected 1");
    const JsonValue list = root["patrols"];
    if (!list.isArray()) {
        errors.push_back("patrols: expected an array");
        return finish();
    }
    FieldPatrolTable table;
    for (std::uint32_t i = 0; i < list.size(); ++i) {
        const JsonValue j = list[i];
        const std::string path = "patrols[" + std::to_string(i) + "]";
        if (!j.isObject()) {
            errors.push_back(path + ": expected an object");
            continue;
        }
        bool good = true;
        for (std::uint32_t k = 0; k < j.size(); ++k) {
            const std::string_view key = j.key(k);
            static constexpr std::string_view keys[] = {"world", "scene", "beat", "step", "enemies", "ahead", "width"};
            if (std::find(std::begin(keys), std::end(keys), key) == std::end(keys)) {
                errors.push_back(path + ": unknown key " + std::string(key));
                good = false;
            }
        }
        FieldPatrolRow r;
        r.world = std::string(j["world"].string());
        if (!j["world"].isString() || !patrolKind(r.world)) {
            errors.push_back(path + ".world: expected a world id");
            good = false;
        }
        r.scene = std::string(j["scene"].string());
        if (!j["scene"].isString() || !patrolSceneId(r.scene)) {
            errors.push_back(path + ".scene: expected a scene id");
            good = false;
        }
        const JsonValue b = j["beat"];
        if (!b.isInteger() || b.integer() < 0 || b.integer() > 4095) {
            errors.push_back(path + ".beat: expected an integer in 0..4095");
            good = false;
        } else {
            r.beat = static_cast<std::uint32_t>(b.integer());
        }
        const JsonValue s = j["step"];
        if (!s.isInteger() || s.integer() < 0 || s.integer() > 63) {
            errors.push_back(path + ".step: expected an integer in 0..63");
            good = false;
        } else {
            r.step = static_cast<std::uint32_t>(s.integer());
        }
        const JsonValue e = j["enemies"];
        if (!e.isArray() || e.size() == 0 || e.size() > kFieldPatrolMaxEnemies) {
            errors.push_back(path + ".enemies: expected 1.." + std::to_string(kFieldPatrolMaxEnemies) + " arena kinds");
            good = false;
        } else {
            for (std::uint32_t k = 0; k < e.size(); ++k) {
                const std::string_view kind = e[k].string();
                if (!e[k].isString() || !patrolKind(kind)) {
                    errors.push_back(path + ".enemies[" + std::to_string(k) + "]: expected an arena kind");
                    good = false;
                } else {
                    r.enemies.emplace_back(kind);
                }
            }
        }
        good = patrolNumber(j, "ahead", path, 4.0, 40.0, r.ahead, errors) && good;
        good = patrolNumber(j, "width", path, 2.0, 20.0, r.width, errors) && good;
        if (good && table.find(r.scene, r.beat, r.step)) {
            errors.push_back(path + ": a second patrol for " + r.scene + " beat " + std::to_string(r.beat) + " step " +
                             std::to_string(r.step));
            good = false;
        }
        if (good) table.rows.push_back(std::move(r));
    }
    if (!errors.empty()) return finish();
    out = std::move(table);
    return true;
}

GuardSpec fieldPatrolGuard(const FieldPatrolRow& row, Vec2 start, Vec2 facing) {
    GuardSpec g;
    const float len = std::sqrt(facing.x * facing.x + facing.y * facing.y);
    if (!(len > 1e-3f)) {
        g.route[0] = start;
        g.routeCount = 1;
        return g;
    }
    const Vec2 dir{facing.x / len, facing.y / len};
    const Vec2 side{-dir.y, dir.x};
    const Vec2 mid{start.x + dir.x * row.ahead, start.y + dir.y * row.ahead};
    g.route[0] = {mid.x + side.x * row.width, mid.y + side.y * row.width};
    g.route[1] = {mid.x - side.x * row.width, mid.y - side.y * row.width};
    g.routeCount = 2;
    g.facing = {-side.x, -side.y};
    return g;
}

void fieldPatrolLineup(const FieldPatrolRow& row, std::string& out) {
    out.clear();
    for (const std::string& k : row.enemies) {
        if (!out.empty()) out += ',';
        out += k;
    }
}

} // namespace ftcore
