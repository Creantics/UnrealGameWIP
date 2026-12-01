#include "ftcore/ExploreCamera.h"

#include "ftcore/ArenaLockFrame.h"
#include "ftcore/Json.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ftcore {

namespace {

float lerp(float a, float b, float t) { return a + (b - a) * t; }

struct Field {
    const char* name;
    float* value;
    double lo, hi;
};

// One section's keys over its fields; false with the reason in *error.
template <std::size_t N>
bool readSection(const JsonValue& v, std::string_view section, const Field (&fields)[N], std::string* error) {
    const auto fail = [&](std::string_view key, const char* why) {
        if (error) *error = "explore_camera." + std::string(section) + (key.empty() ? std::string() : "." + std::string(key)) + ": " + why;
        return false;
    };
    if (!v.isObject()) return fail("", "not an object");
    for (std::uint32_t i = 0; i < v.size(); ++i) {
        const std::string_view k = v.key(i);
        bool known = false;
        for (const Field& f : fields) known = known || k == f.name;
        if (!known) return fail(k, "not a known tunable");
    }
    for (const Field& f : fields) {
        const JsonValue x = v[f.name];
        if (x.isAbsent()) continue;
        if (!x.isNumber()) return fail(f.name, "not a number");
        const double d = x.number();
        if (!(d >= f.lo && d <= f.hi)) return fail(f.name, "out of range");
        *f.value = static_cast<float>(d);
    }
    return true;
}

} // namespace

ArenaCameraPose exploreCameraPose(const ExploreCamera& cam, float aim, float controlPitch) {
    const float t = std::isfinite(aim) ? std::clamp(aim, 0.f, 1.f) : 0.f;
    ArenaCameraPose p;
    p.yaw = 0.f;
    p.boomPitch = std::isfinite(controlPitch) ? controlPitch : 0.f;
    p.tilt = cam.tilt;
    p.arm = lerp(cam.arm, cam.aimArm, t);
    p.pivot = cam.pivot;
    p.side = lerp(cam.side, cam.aimSide, t);
    p.up = lerp(cam.up, cam.aimUp, t);
    p.fov = lerp(cam.fov, cam.aimFov, t);
    return p;
}

ArenaCameraPose exploreCloseCameraPose(const ExploreCamera& cam, float aim, float controlPitch, float roomBack, float roomRight) {
    const ArenaCameraPose open = exploreCameraPose(cam, aim, controlPitch);
    const float back = std::isnan(roomBack) ? 0.f : std::max(roomBack, 0.f);
    const float right = std::isnan(roomRight) ? 0.f : std::max(roomRight, 0.f);
    // The pose at arm `arm`: the close lens blended in by how far the arm came in from the open one.
    const auto at = [&](float arm) {
        ArenaCameraPose p = open;
        const float span = open.arm - cam.closeArm;
        const float t = arm >= open.arm ? 0.f : span > 1e-4f ? std::clamp((open.arm - arm) / span, 0.f, 1.f) : 1.f;
        p.arm = arm;
        p.side = std::min(lerp(open.side, cam.closeSide, t), cam.closeSideShare * arm);
        p.side = std::min(p.side, right);
        p.up = lerp(open.up, cam.closeUp, t);
        p.fov = lerp(open.fov, cam.closeFov, t);
        p.tilt = lerp(open.tilt, cam.closeTilt, t);
        return p;
    };
    // How far behind the root the lens sits, level (yaw 0: back is -x).
    const auto behind = [](const ArenaCameraPose& p) { return -arenaCameraLens(p).x; };
    if (behind(open) <= back && open.side <= right) return open;
    if (behind(open) <= back) return at(open.arm);
    // The lens's distance behind grows with the arm (the raised lens adds little as it comes in), so bisect for the
    // longest arm that fits.
    constexpr float kMinArm = 0.1f;
    float lo = kMinArm, hi = open.arm;
    if (behind(at(lo)) > back) return at(lo);
    for (int i = 0; i < 24; ++i) {
        const float m = 0.5f * (lo + hi);
        if (behind(at(m)) <= back) lo = m;
        else hi = m;
    }
    return at(lo);
}

float exploreRoomFollow(float held, float measured, float dt, float grow) {
    if (std::isnan(measured)) measured = 0.f;
    if (std::isnan(held) || measured <= held) return measured;
    const float step = std::isfinite(dt) && dt > 0.f && std::isfinite(grow) && grow > 0.f ? dt * grow : 0.f;
    return std::min(measured, held + step);
}

ExploreLeadShares exploreLeadShares(const ArenaCameraPose& pose, float aspect, const ExploreLeadPoints& lead) {
    const ArenaFramePoint head = arenaFramePoint(pose, aspect, {0.f, 0.f, lead.headCentre});
    const ArenaFramePoint shoulder = arenaFramePoint(pose, aspect, {0.f, 0.f, lead.shoulder});
    const ArenaFramePoint left = arenaFramePoint(pose, aspect, {0.f, -lead.halfWidth, lead.spanAt});
    const ArenaFramePoint right = arenaFramePoint(pose, aspect, {0.f, lead.halfWidth, lead.spanAt});
    const ArenaFramePoint tips = arenaFramePoint(pose, aspect, {0.f, 0.f, lead.fingertips});
    const ArenaFramePoint knee = arenaFramePoint(pose, aspect, {0.f, 0.f, lead.knee});
    const ArenaFramePoint feet = arenaFramePoint(pose, aspect, {0.f, 0.f, 0.f});
    ExploreLeadShares s;
    if (!(head.ahead && shoulder.ahead && left.ahead && right.ahead && tips.ahead && knee.ahead && feet.ahead)) return s;
    s.ahead = true;
    s.headX = head.x;
    s.headY = head.y;
    s.shoulderY = shoulder.y;
    s.spanLeft = left.x;
    s.spanRight = right.x;
    s.fingertipsY = tips.y;
    s.kneeY = knee.y;
    // The bottom edge's height on the body: the centre line's y rises with the height (the lens looks at it from behind,
    // pitched less than straight down), so bisect between the feet and the head's centre.
    if (feet.y < 0.f && head.y > 0.f) {
        float lo = 0.f, hi = lead.headCentre;
        for (int i = 0; i < 32; ++i) {
            const float m = 0.5f * (lo + hi);
            const ArenaFramePoint at = arenaFramePoint(pose, aspect, {0.f, 0.f, m});
            if (at.ahead && at.y < 0.f) lo = m;
            else hi = m;
        }
        s.cut = 0.5f * (lo + hi);
    }
    return s;
}

bool importExploreCamera(std::string_view json, ExploreCamera& cam, ExploreLeadPoints& lead, std::string* error) {
    JsonDocument doc;
    if (!doc.parse(json, error)) return false;
    const JsonValue root = doc.root();
    if (!root.isObject()) {
        if (error) *error = "explore_camera: not an object";
        return false;
    }
    for (std::uint32_t i = 0; i < root.size(); ++i) {
        const std::string_view k = root.key(i);
        if (k != "version" && k != "rig" && k != "aim" && k != "close" && k != "lead") {
            if (error) *error = "explore_camera." + std::string(k) + ": not a known section";
            return false;
        }
    }
    ExploreCamera c = cam;
    ExploreLeadPoints l = lead;
    const Field rig[] = {
        {"arm", &c.arm, 0.5, 10.0}, {"pivot", &c.pivot, 0.3, 3.0}, {"side", &c.side, -2.0, 2.0},
        {"up", &c.up, -1.0, 2.0},   {"fov", &c.fov, 30.0, 120.0},  {"tilt", &c.tilt, -45.0, 45.0},
    };
    const Field aim[] = {
        {"arm", &c.aimArm, 0.3, 10.0}, {"side", &c.aimSide, -2.0, 2.0}, {"up", &c.aimUp, -1.0, 2.0}, {"fov", &c.aimFov, 20.0, 120.0},
    };
    const Field closeLens[] = {
        {"arm", &c.closeArm, 0.2, 3.0},  {"side", &c.closeSide, -2.0, 2.0},   {"sideShare", &c.closeSideShare, 0.0, 2.0},
        {"up", &c.closeUp, -1.0, 2.0},   {"fov", &c.closeFov, 30.0, 120.0},   {"tilt", &c.closeTilt, -45.0, 45.0},
        {"grow", &c.roomGrow, 0.1, 20.0},
    };
    const Field body[] = {
        {"height", &l.height, 0.0, 2.5},       {"headCentre", &l.headCentre, 0.0, 2.5}, {"shoulder", &l.shoulder, 0.0, 2.5},
        {"spanAt", &l.spanAt, 0.0, 2.5},       {"halfWidth", &l.halfWidth, 0.05, 0.6},  {"fingertips", &l.fingertips, 0.0, 2.5},
        {"knee", &l.knee, 0.0, 2.5},
    };
    const JsonValue rigObj = root["rig"];
    if (!rigObj.isAbsent() && !readSection(rigObj, "rig", rig, error)) return false;
    const JsonValue aimObj = root["aim"];
    if (!aimObj.isAbsent() && !readSection(aimObj, "aim", aim, error)) return false;
    const JsonValue closeObj = root["close"];
    if (!closeObj.isAbsent() && !readSection(closeObj, "close", closeLens, error)) return false;
    const JsonValue leadObj = root["lead"];
    if (!leadObj.isAbsent() && !readSection(leadObj, "lead", body, error)) return false;
    if (!(c.aimArm <= c.arm)) {
        if (error) *error = "explore_camera.aim.arm: longer than the rig's";
        return false;
    }
    if (!(c.closeArm < c.aimArm)) {
        if (error) *error = "explore_camera.close.arm: not shorter than the aimed one";
        return false;
    }
    if (!(l.knee < l.fingertips && l.fingertips < l.spanAt && l.spanAt < l.shoulder && l.shoulder < l.headCentre &&
          l.headCentre < l.height)) {
        if (error) *error = "explore_camera.lead: points out of order";
        return false;
    }
    cam = c;
    lead = l;
    return true;
}

} // namespace ftcore
