#include "ftcore/SetPieces.h"

#include "ftcore/Json.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace ftcore {

namespace {

constexpr float kPi = 3.14159265358979f;

bool pieceKeysOk(JsonValue j, const std::string& path, std::initializer_list<std::string_view> keys,
                 std::vector<std::string>& errors) {
    bool good = true;
    for (std::uint32_t k = 0; k < j.size(); ++k) {
        const std::string_view key = j.key(k);
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            errors.push_back(path + ": unknown key " + std::string(key));
            good = false;
        }
    }
    return good;
}

// A number in lo..hi at j[key]; `need` false lets it be absent (out keeps its value).
bool pieceNumber(JsonValue j, std::string_view key, const std::string& path, double lo, double hi, bool need,
                 float& out, std::vector<std::string>& errors) {
    const JsonValue v = j[key];
    if (v.isAbsent() && !need) return true;
    const double d = v.number(1e30);
    if (!v.isNumber() || !std::isfinite(d) || d < lo || d > hi) {
        errors.push_back(path + "." + std::string(key) + ": expected a number in " + std::to_string(lo) + ".." +
                         std::to_string(hi));
        return false;
    }
    out = static_cast<float>(d);
    return true;
}

bool pieceName(std::string_view s) {
    if (s.empty() || s.size() > 48) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

bool pieceSceneId(std::string_view s) {
    if (s.empty() || s.size() > 32) return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

float wrapAngle(float a) {
    while (a > kPi) a -= 2.f * kPi;
    while (a < -kPi) a += 2.f * kPi;
    return a;
}

} // namespace

const char* setPieceKindName(SetPieceKind kind) {
    switch (kind) {
    case SetPieceKind::Swim: return "swim";
    case SetPieceKind::Drive: return "drive";
    case SetPieceKind::Skiff: return "skiff";
    case SetPieceKind::RailBike: return "railbike";
    }
    return "?";
}

const SetPieceRow* SetPieceTable::find(std::string_view scene, std::uint32_t beat, std::uint32_t step) const {
    for (const SetPieceRow& r : rows)
        if (r.beat == beat && r.step == step && r.scene == scene) return &r;
    return nullptr;
}

bool importSetPieceTable(std::string_view json, SetPieceTable& out, std::string* error) {
    out = SetPieceTable{};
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
        errors.push_back("set piece file: " + err);
        return finish();
    }
    const JsonValue root = doc.root();
    if (!root.isObject()) {
        errors.push_back("set piece file: expected an object");
        return finish();
    }
    pieceKeysOk(root, "set piece file", {"version", "pieces"}, errors);
    if (const JsonValue v = root["version"]; !(v.isInteger() && v.integer() == 1)) errors.push_back("version: expected 1");
    const JsonValue list = root["pieces"];
    if (!list.isArray()) {
        errors.push_back("pieces: expected an array");
        return finish();
    }

    SetPieceTable table;
    for (std::uint32_t i = 0; i < list.size(); ++i) {
        const JsonValue j = list[i];
        const std::string path = "pieces[" + std::to_string(i) + "]";
        if (!j.isObject()) {
            errors.push_back(path + ": expected an object");
            continue;
        }
        bool good = pieceKeysOk(j, path,
                                {"scene", "beat", "step", "kind", "distance", "radius", "seconds", "vehicle", "guide",
                                 "water"},
                                errors);
        SetPieceRow r;
        r.scene = std::string(j["scene"].string());
        if (!j["scene"].isString() || !pieceSceneId(r.scene)) {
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
        const std::string_view kind = j["kind"].string();
        if (kind == "swim") r.kind = SetPieceKind::Swim;
        else if (kind == "drive") r.kind = SetPieceKind::Drive;
        else if (kind == "skiff") r.kind = SetPieceKind::Skiff;
        else if (kind == "railbike") r.kind = SetPieceKind::RailBike;
        else {
            errors.push_back(path + ".kind: expected swim, drive, skiff or railbike");
            good = false;
        }
        good = pieceNumber(j, "distance", path, 5.0, 2000.0, true, r.distance, errors) && good;
        good = pieceNumber(j, "radius", path, 1.0, 20.0, true, r.radius, errors) && good;
        if (good && r.radius >= r.distance) {
            errors.push_back(path + ".radius: expected less than the distance");
            good = false;
        }
        if (j.has("seconds")) {
            float sec = 0.f;
            if (!pieceNumber(j, "seconds", path, 0.0, 900.0, true, sec, errors)) {
                good = false;
            } else if (sec != 0.f && sec < 10.f) {
                errors.push_back(path + ".seconds: expected 0 or 10..900");
                good = false;
            } else {
                r.seconds = sec;
            }
        }
        if (const JsonValue v = j["vehicle"]; !v.isAbsent()) {
            r.vehicle = std::string(v.string());
            if (!v.isString() || !pieceName(r.vehicle)) {
                errors.push_back(path + ".vehicle: expected a file name (a-z, 0-9, _)");
                good = false;
            }
        }
        if (const JsonValue g = j["guide"]; !g.isAbsent()) {
            if (!g.isBool()) {
                errors.push_back(path + ".guide: expected true or false");
                good = false;
            } else {
                r.guide = g.boolean();
            }
        }
        if (const JsonValue w = j["water"]; !w.isAbsent()) {
            const std::string wp = path + ".water";
            if (!w.isObject()) {
                errors.push_back(wp + ": expected an object");
                good = false;
            } else {
                r.hasWater = true;
                good = pieceKeysOk(w, wp, {"halfWidth", "depth", "level"}, errors) && good;
                good = pieceNumber(w, "halfWidth", wp, 2.0, 200.0, true, r.water.halfWidth, errors) && good;
                good = pieceNumber(w, "depth", wp, 0.5, 50.0, true, r.water.depth, errors) && good;
                if (const JsonValue l = w["level"]; !l.isAbsent()) {
                    const std::string lp = wp + ".level";
                    if (!l.isObject()) {
                        errors.push_back(lp + ": expected an object");
                        good = false;
                    } else {
                        good = pieceKeysOk(l, lp, {"rise", "fromScene"}, errors) && good;
                        good = pieceNumber(l, "rise", lp, 0.1, 20.0, true, r.water.level.rise, errors) && good;
                        r.water.level.fromScene = std::string(l["fromScene"].string());
                        if (!l["fromScene"].isString() || !pieceSceneId(r.water.level.fromScene)) {
                            errors.push_back(lp + ".fromScene: expected a scene id");
                            good = false;
                        }
                    }
                }
            }
        }
        if (good) {
            if (r.kind == SetPieceKind::Swim) {
                if (!r.vehicle.empty() || r.guide) {
                    errors.push_back(path + ": a swim takes no vehicle and no guide");
                    good = false;
                }
                if (!r.hasWater || r.water.depth < kWaterSwimDepth) {
                    errors.push_back(path + ": a swim needs water at least " + std::to_string(kWaterSwimDepth) +
                                     " m deep");
                    good = false;
                }
            } else if (r.vehicle.empty()) {
                errors.push_back(path + ": a " + setPieceKindName(r.kind) + " needs a vehicle");
                good = false;
            }
        }
        if (good && table.find(r.scene, r.beat, r.step)) {
            errors.push_back(path + ": scene " + r.scene + " beat " + std::to_string(r.beat) + " step " +
                             std::to_string(r.step) + " given twice");
            good = false;
        }
        if (good) table.rows.push_back(std::move(r));
    }
    if (!errors.empty()) return finish();
    out = std::move(table);
    return true;
}

SetPieceCourse setPieceCourse(const SetPieceRow& row, Vec2 start, float z, float yaw) {
    SetPieceCourse c;
    c.start = start;
    c.dir = {std::cos(yaw), std::sin(yaw)};
    c.goal = {start.x + c.dir.x * row.distance, start.y + c.dir.y * row.distance};
    c.z = z;
    c.distance = row.distance;
    c.radius = row.radius;
    return c;
}

float setPieceAlong(const SetPieceCourse& course, Vec2 p) {
    return (p.x - course.start.x) * course.dir.x + (p.y - course.start.y) * course.dir.y;
}

float setPieceAside(const SetPieceCourse& course, Vec2 p) {
    return -(p.x - course.start.x) * course.dir.y + (p.y - course.start.y) * course.dir.x;
}

VehicleGuide setPieceGuide(const SetPieceRow& row, const SetPieceCourse& course, Vec2 p) {
    VehicleGuide g;
    if (!row.guide) return g;
    const float along = setPieceAlong(course, p);
    if (along < -kSetPieceGuideMargin || along > course.distance + kSetPieceGuideMargin) return g;
    g.present = true;
    g.dirX = course.dir.x;
    g.dirY = course.dir.y;
    g.offset = setPieceAside(course, p) * 100.f;
    return g;
}

WaterBody setPieceWater(const SetPieceRow& row, const SetPieceCourse& course, bool levelReached) {
    WaterBody w;
    w.kind = WaterKind::Lake;
    w.shape = WaterShape::Box;
    w.cosYaw = course.dir.x;
    w.sinYaw = course.dir.y;
    if (!row.hasWater) return w;
    const float mid = course.distance * 0.5f;
    w.centre = {course.start.x + course.dir.x * mid, course.start.y + course.dir.y * mid};
    w.half = {mid + kSetPieceWaterMargin, row.water.halfWidth};
    const bool raised = levelReached && !row.water.level.fromScene.empty();
    const float rise = raised ? row.water.level.rise : 0.f;
    if (row.kind == SetPieceKind::Swim) {
        w.bed = course.z;
        w.level = course.z + row.water.depth + rise;
    } else {
        w.level = course.z + rise;
        w.bed = w.level - row.water.depth;
    }
    w.shelfBed = w.bed;
    return w;
}

SetPiecePilot setPiecePilot(const SetPieceRow& row, const SetPieceCourse& course, Vec2 p, float heading, float speed) {
    SetPiecePilot out;
    const float dx = course.goal.x - p.x, dy = course.goal.y - p.y;
    const float dist = std::sqrt(dx * dx + dy * dy);
    if (row.kind == SetPieceKind::Swim) {
        if (dist > 1e-3f) out.swim = {dx / dist, dy / dist};
        return out;
    }
    const float err = wrapAngle(std::atan2(dy, dx) - heading);
    out.steer = std::clamp(err * 2.f, -1.f, 1.f);
    if (dist <= course.radius * 0.5f) {
        out.brake = 1.f;
    } else if (dist <= kSetPiecePilotEase) {
        // Ease in: hold about 4 m/s for each 10 m left, braking when faster.
        const float want = std::max(2.f, dist * 0.4f);
        if (speed > want + 1.f) out.brake = 0.5f;
        else out.throttle = speed < want ? 0.6f : 0.f;
    } else {
        out.throttle = 1.f;
    }
    return out;
}

void SetPieceRun::begin(const SetPieceRow& row, const SetPieceCourse& course) {
    course_ = course;
    seconds_ = row.seconds;
    done_ = false;
    begun_ = true;
    tries_ = 0;
    restart();
}

void SetPieceRun::restart() {
    time_ = mode_ = other_ = 0.f;
    best_ = 0.f;
    hasLast_ = false;
    ++tries_;
}

SetPieceEvent SetPieceRun::tick(const SetPieceSample& sample, float dt) {
    if (!begun_ || done_) return SetPieceEvent::None;
    if (std::isfinite(dt) && dt > 0.f) time_ += dt;
    if (hasLast_) {
        const float mx = sample.at.x - last_.x, my = sample.at.y - last_.y;
        const float moved = std::sqrt(mx * mx + my * my);
        if (std::isfinite(moved)) (sample.inMode ? mode_ : other_) += moved;
    }
    last_ = sample.at;
    hasLast_ = true;
    best_ = std::max(best_, setPieceAlong(course_, sample.at));
    const float gx = sample.at.x - course_.goal.x, gy = sample.at.y - course_.goal.y;
    if (sample.inMode && gx * gx + gy * gy <= course_.radius * course_.radius) {
        done_ = true;
        return SetPieceEvent::Reached;
    }
    if (seconds_ > 0.f && time_ >= seconds_) return SetPieceEvent::TimedOut;
    return SetPieceEvent::None;
}

} // namespace ftcore
