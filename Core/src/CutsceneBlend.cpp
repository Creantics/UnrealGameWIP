#include "ftcore/CutsceneBlend.h"

#include <algorithm>
#include <cmath>

namespace ftcore {

namespace {

constexpr float kRad = 3.14159265f / 180.f;
constexpr float kHeadMargin = 0.04f; // the head's centre at least this share in from each edge
constexpr float kMaxLetOut = 3.f;    // the swing's distance let out at most this many times
constexpr float kEndSnap = 1e-4f;    // s: within this of the end, the clock is at the end

bool finite(float v) { return std::isfinite(v); }

CutsceneVec3 add(const CutsceneVec3& a, const CutsceneVec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
CutsceneVec3 sub(const CutsceneVec3& a, const CutsceneVec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
CutsceneVec3 scale(const CutsceneVec3& a, float k) { return {a.x * k, a.y * k, a.z * k}; }
CutsceneVec3 mix(const CutsceneVec3& a, const CutsceneVec3& b, float t) { return add(a, scale(sub(b, a), t)); }
float dot(const CutsceneVec3& a, const CutsceneVec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// The bearing in degrees -180..180 of `to` - `from` along `turn` (0 the shorter way, > 0 growing, < 0 shrinking).
float bearingStep(float from, float to, float turn) {
    float d = std::fmod(to - from, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d <= -180.f) d += 360.f;
    if (turn > 0.f && d < 0.f) d += 360.f;
    if (turn < 0.f && d > 0.f) d -= 360.f;
    return d;
}

// Quintic smootherstep: its speed and its acceleration are both 0 at each end, so the first and last steps are tiny
// (about 5.3/N^2 of the peak over N steps) and the lens neither starts nor stops with a jolt.
float smooth(float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); }

// The lens at bearing `bearing` (degrees, around the lead's feet), `reach` m out level and `height` m over the feet,
// looking at the point `look` (relative to the feet).
CutsceneLens placed(const CutsceneVec3& feet, float bearing, float reach, float height, const CutsceneVec3& look, float fov) {
    CutsceneLens l;
    l.pose.position = {feet.x + reach * std::cos(bearing * kRad), feet.y + reach * std::sin(bearing * kRad), feet.z + height};
    l.pose.lookAt = add(feet, look);
    l.fov = fov;
    return l;
}

bool headIn(const CutsceneLens& l, float aspect, const CutsceneVec3& head) {
    const ArenaFramePoint p = cutsceneLensPoint(l, aspect, head);
    return p.ahead && p.x >= kHeadMargin && p.x <= 1.f - kHeadMargin && p.y >= kHeadMargin && p.y <= 1.f - kHeadMargin;
}

} // namespace

CutsceneLens exploreCutsceneLens(const ArenaCameraPose& pose, const CutsceneVec3& feet) {
    const ArenaLensAt at = arenaCameraLens(pose);
    CutsceneLens l;
    l.pose.position = {feet.x + at.x, feet.y + at.y, feet.z + pose.pivot + at.z};
    const float p = (pose.boomPitch + pose.tilt) * kRad, y = pose.yaw * kRad;
    const CutsceneVec3 forward{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
    // Out along the view to the point level with the lead (its feet's distance along the view, level).
    const CutsceneVec3 toFeet = sub(feet, l.pose.position);
    const float level = std::sqrt(forward.x * forward.x + forward.y * forward.y);
    const float along = level > 1e-4f ? (toFeet.x * forward.x + toFeet.y * forward.y) / level : 0.f;
    const float reach = level > 1e-4f ? along / level : 0.f;
    l.pose.lookAt = add(l.pose.position, scale(forward, std::max(reach, 0.5f)));
    l.fov = pose.fov;
    return l;
}

ArenaFramePoint cutsceneLensPoint(const CutsceneLens& lens, float aspect, const CutsceneVec3& at) {
    ArenaFramePoint out;
    const CutsceneVec3 axis = sub(lens.pose.lookAt, lens.pose.position);
    const float len = std::sqrt(dot(axis, axis));
    if (!(len > 1e-6f) || !(aspect > 0.f) || !finite(lens.fov)) return out;
    const CutsceneVec3 f = scale(axis, 1.f / len);
    // Right: level and square to the view (+y at yaw 0); up: square to both.
    const float lv = std::sqrt(f.x * f.x + f.y * f.y);
    const CutsceneVec3 r = lv > 1e-6f ? CutsceneVec3{-f.y / lv, f.x / lv, 0.f} : CutsceneVec3{0.f, 1.f, 0.f};
    const CutsceneVec3 u{f.y * r.z - f.z * r.y, f.z * r.x - f.x * r.z, f.x * r.y - f.y * r.x};
    const CutsceneVec3 d = sub(at, lens.pose.position);
    const float fwd = dot(d, f);
    if (!(fwd > 1e-4f)) return out;
    const float tanH = std::tan(0.5f * lens.fov * kRad), tanV = tanH / aspect;
    out.x = 0.5f * (1.f + dot(d, r) / (fwd * tanH));
    out.y = 0.5f * (1.f + dot(d, u) / (fwd * tanV));
    out.ahead = finite(out.x) && finite(out.y);
    if (!out.ahead) out.x = out.y = 0.f;
    return out;
}

void CutsceneCameraBlend::begin(CutsceneBlendKind kind, const CutsceneLens& from, float seconds, float turn) {
    kind_ = kind;
    from_ = from;
    seconds_ = finite(seconds) && seconds > 0.f ? seconds : 0.f;
    elapsed_ = 0.f;
    turn_ = finite(turn) ? turn : 0.f;
}

void CutsceneCameraBlend::step(float dt) {
    if (!(finite(dt) && dt > 0.f)) return;
    elapsed_ = std::min(elapsed_ + dt, seconds_);
    if (seconds_ - elapsed_ <= kEndSnap) elapsed_ = seconds_;
}

float CutsceneCameraBlend::t() const {
    if (kind_ == CutsceneBlendKind::Cut || seconds_ <= 0.f || elapsed_ >= seconds_) return 1.f;
    return std::clamp(elapsed_ / seconds_, 0.f, 1.f);
}

CutsceneLens CutsceneCameraBlend::lens(const CutsceneLens& to, const CutsceneLead& lead, float aspect) const {
    const float tt = t();
    if (tt >= 1.f) return to;
    if (tt <= 0.f) return from_;
    const float s = smooth(tt);
    const CutsceneVec3& feet = lead.feet;
    const CutsceneVec3 a = sub(from_.pose.position, feet), b = sub(to.pose.position, feet);
    const float bearingA = std::atan2(a.y, a.x) / kRad, bearingB = std::atan2(b.y, b.x) / kRad;
    const float bearing = bearingA + s * bearingStep(bearingA, bearingB, turn_);
    const float reachA = std::sqrt(a.x * a.x + a.y * a.y), reachB = std::sqrt(b.x * b.x + b.y * b.y);
    const float reach = reachA + s * (reachB - reachA);
    const float height = a.z + s * (b.z - a.z);
    const CutsceneVec3 look = mix(sub(from_.pose.lookAt, feet), sub(to.pose.lookAt, feet), s);
    const float fov = from_.fov + s * (to.fov - from_.fov);
    CutsceneLens l = placed(feet, bearing, reach, height, look, fov);
    const CutsceneVec3 head{feet.x, feet.y, feet.z + lead.headHeight};
    if (headIn(l, aspect, head)) return l;
    // Let the swing's distance out until the head is in (the least that does it).
    if (headIn(placed(feet, bearing, reach * kMaxLetOut, height, look, fov), aspect, head)) {
        float lo = 1.f, hi = kMaxLetOut;
        for (int i = 0; i < 20; ++i) {
            const float m = 0.5f * (lo + hi);
            if (headIn(placed(feet, bearing, reach * m, height, look, fov), aspect, head)) hi = m;
            else lo = m;
        }
        return placed(feet, bearing, reach * hi, height, look, fov);
    }
    // Else turn the look point toward the head (the least that does it; looking at it puts it at the centre).
    const CutsceneVec3 headRel{0.f, 0.f, lead.headHeight};
    float lo = 0.f, hi = 1.f;
    for (int i = 0; i < 20; ++i) {
        const float m = 0.5f * (lo + hi);
        if (headIn(placed(feet, bearing, reach, height, mix(look, headRel, m), fov), aspect, head)) hi = m;
        else lo = m;
    }
    return placed(feet, bearing, reach, height, mix(look, headRel, hi), fov);
}

} // namespace ftcore
