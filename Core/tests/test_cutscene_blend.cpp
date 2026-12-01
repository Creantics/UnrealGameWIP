#include "ftcore/CutsceneBlend.h"
#include "ftcore/ExploreCamera.h"
#include <doctest/doctest.h>

#include <cmath>

using namespace ftcore;

namespace {

constexpr float kAspect = 16.f / 9.f;
constexpr float kFrame = 1.f / 60.f;

bool samePoint(const CutsceneVec3& a, const CutsceneVec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
bool sameLens(const CutsceneLens& a, const CutsceneLens& b) {
    return samePoint(a.pose.position, b.pose.position) && samePoint(a.pose.lookAt, b.pose.lookAt) && a.fov == b.fov;
}
float gap(const CutsceneVec3& a, const CutsceneVec3& b) {
    const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return std::sqrt(x * x + y * y + z * z);
}

// The follow camera on a lead standing at `feet`, facing +x, looking level.
CutsceneLens follow(const CutsceneVec3& feet) { return exploreCutsceneLens(exploreCameraPose(ExploreCamera{}, 0.f, 0.f), feet); }

// A close shot of the face from the front-left (REF-CAM 1201's first shot after its orbit entry): 0.9 m ahead and
// 0.35 m to the lead's left, a little over the head, looking at it.
CutsceneLens faceFrontLeft(const CutsceneLead& lead) {
    CutsceneLens l;
    l.pose.position = {lead.feet.x + 0.9f, lead.feet.y - 0.35f, lead.feet.z + lead.headHeight + 0.05f};
    l.pose.lookAt = {lead.feet.x, lead.feet.y, lead.feet.z + lead.headHeight};
    l.fov = 45.f;
    return l;
}


// The per-frame steps of a series of samples (n + 1 samples give n steps), judged as the camera harness judges them:
// the first and final steps at or under a tenth of the largest; one rise and one fall (steps within a thousandth of the
// largest of the one before count as level; the direction turns from up to down once and never back; a series that
// only rises, only falls or stays level fails); and no jump (the largest change between neighbouring steps, as a share
// of the largest step, at most 1.5 times what a cubic smoothstep sampled over as many steps gives).
struct Eased {
    float first = 0.f, last = 0.f, largest = 0.f, jump = 0.f, idealJump = 0.f;
    bool once = false;
};

Eased eased(const float* steps, int n) {
    Eased e;
    for (int i = 0; i < n; ++i) e.largest = std::fmax(e.largest, steps[i]);
    if (!(e.largest > 0.f)) return e;
    e.first = steps[0] / e.largest;
    e.last = steps[n - 1] / e.largest;
    const float tol = 1e-3f * e.largest;
    int dir = 0;
    bool rose = false, fell = false, back = false;
    float jump = 0.f;
    for (int i = 1; i < n; ++i) {
        const float d = steps[i] - steps[i - 1];
        jump = std::fmax(jump, std::fabs(d));
        if (std::fabs(d) <= tol) continue;
        const int now = d > 0.f ? 1 : -1;
        if (dir == -1 && now == 1) back = true;
        rose = rose || now == 1;
        fell = fell || now == -1;
        dir = now;
    }
    e.once = rose && fell && !back;
    e.jump = jump / e.largest;
    const auto c = [](float t) { return t * t * (3.f - 2.f * t); };
    float idealLargest = 0.f, idealJump = 0.f, prev = 0.f;
    for (int i = 0; i < n; ++i) {
        const float d = c(static_cast<float>(i + 1) / n) - c(static_cast<float>(i) / n);
        idealLargest = std::fmax(idealLargest, d);
        if (i > 0) idealJump = std::fmax(idealJump, std::fabs(d - prev));
        prev = d;
    }
    e.idealJump = idealJump / idealLargest;
    return e;
}

void checkEased(const Eased& e) {
    CHECK(e.largest > 0.f);
    CHECK(e.first <= 0.1f);
    CHECK(e.last <= 0.1f);
    CHECK(e.once);
    CHECK(e.jump <= 1.5f * e.idealJump);
}

} // namespace

TEST_CASE("cutscene blend: t ends at exactly 1 at the blend's length, and a blend from play takes REF-CAM 1201's") {
    const CutsceneBlendTimes times;
    CHECK(times.entry == doctest::Approx(1.35f));
    CHECK(times.exit == doctest::Approx(0.5f));
    CutsceneCameraBlend blend;
    blend.begin(CutsceneBlendKind::Orbit, follow({}), times.entry);
    CHECK(blend.t() == 0.f);
    const int frames = static_cast<int>(std::lround(times.entry / kFrame)); // 81 frames of 1/60 s
    for (int i = 0; i < frames - 1; ++i) blend.step(kFrame);
    CHECK(blend.t() < 1.f);
    CHECK_FALSE(blend.done());
    blend.step(kFrame);
    CHECK(blend.t() == 1.f);
    CHECK(blend.done());
    blend.step(kFrame);
    CHECK(blend.t() == 1.f);
}

TEST_CASE("cutscene blend: the lens is the start's at t 0, the end's at t 1, and near the start just after it") {
    const CutsceneLead lead;
    const CutsceneLens from = follow(lead.feet), to = faceFrontLeft(lead);
    CutsceneCameraBlend blend;
    blend.begin(CutsceneBlendKind::Orbit, from, 1.35f);
    CHECK(sameLens(blend.lens(to, lead, kAspect), from));
    blend.step(1.f / 240.f);
    const CutsceneLens early = blend.lens(to, lead, kAspect);
    CHECK(gap(early.pose.position, from.pose.position) < 0.01f);
    CHECK(gap(early.pose.lookAt, from.pose.lookAt) < 0.01f);
    blend.step(2.f);
    CHECK(sameLens(blend.lens(to, lead, kAspect), to));
}

TEST_CASE("cutscene blend: the orbit from behind the right shoulder to the face's front left keeps the head in frame") {
    const CutsceneLead lead;
    const CutsceneLens from = follow(lead.feet), to = faceFrontLeft(lead);
    const CutsceneVec3 head{lead.feet.x, lead.feet.y, lead.feet.z + lead.headHeight};
    const float reachFrom = std::hypot(from.pose.position.x, from.pose.position.y);
    const float reachTo = std::hypot(to.pose.position.x, to.pose.position.y);
    for (const float turn : {0.f, 1.f, -1.f}) {
        CAPTURE(turn);
        CutsceneCameraBlend blend;
        blend.begin(CutsceneBlendKind::Orbit, from, 1.35f, turn);
        for (int i = 0; i <= 82; ++i) {
            CAPTURE(i);
            const CutsceneLens l = blend.lens(to, lead, kAspect);
            const ArenaFramePoint p = cutsceneLensPoint(l, kAspect, head);
            REQUIRE(p.ahead);
            CHECK(p.x >= 0.f);
            CHECK(p.x <= 1.f);
            CHECK(p.y >= 0.f);
            CHECK(p.y <= 1.f);
            // Around the lead, not through it: never nearer its feet's vertical line than the nearer end.
            CHECK(std::hypot(l.pose.position.x, l.pose.position.y) >= std::fmin(reachFrom, reachTo) - 1e-3f);
            blend.step(kFrame);
        }
    }
}

TEST_CASE("cutscene blend: the exit converges on the follow camera of a lead walking off") {
    constexpr float kWalk = 1.4f; // m/s
    const CutsceneLead start;
    const CutsceneLens last = faceFrontLeft(start);
    CutsceneCameraBlend blend;
    blend.begin(CutsceneBlendKind::Orbit, last, CutsceneBlendTimes{}.exit);
    float elapsed = 0.f, before = 1e30f;
    for (int i = 0; i <= 40 && !blend.done(); ++i) {
        CAPTURE(i);
        CutsceneLead lead = start;
        lead.feet.x += kWalk * elapsed;
        const CutsceneLens target = follow(lead.feet);
        const CutsceneLens l = blend.lens(target, lead, kAspect);
        const ArenaFramePoint p = cutsceneLensPoint(l, kAspect, {lead.feet.x, lead.feet.y, lead.feet.z + lead.headHeight});
        REQUIRE(p.ahead);
        CHECK(p.x >= 0.f);
        CHECK(p.x <= 1.f);
        // Over the blend's second half the lens only closes on the moving target.
        const float g = gap(l.pose.position, target.pose.position);
        if (blend.t() >= 0.5f) CHECK(g <= before + 1e-4f);
        before = g;
        blend.step(kFrame);
        elapsed += kFrame;
    }
    REQUIRE(blend.done());
    CutsceneLead lead = start;
    lead.feet.x += kWalk * elapsed;
    CHECK(sameLens(blend.lens(follow(lead.feet), lead, kAspect), follow(lead.feet)));
}

TEST_CASE("cutscene blend: a cut gives the shot's lens on its first frame") {
    const CutsceneLead lead;
    const CutsceneLens to = faceFrontLeft(lead);
    CutsceneCameraBlend blend;
    blend.begin(CutsceneBlendKind::Cut, follow(lead.feet), 1.35f);
    CHECK(blend.t() == 1.f);
    CHECK(blend.done());
    CHECK(sameLens(blend.lens(to, lead, kAspect), to));
}

TEST_CASE("cutscene blend: the eye and the field of view ease in and out together over 15 and 24 steps") {
    // The lead standing; the orbit in (the follow camera to the face's front left) and back out, at 30 frames a second
    // over 15 steps (0.5 s) and 24 (0.8 s). No series pinned the field of view's old straight line.
    constexpr float kStep = 1.f / 30.f;
    const CutsceneLead lead;
    const CutsceneLens follows = follow(lead.feet), face = faceFrontLeft(lead);
    for (const int n : {15, 24}) {
        for (const bool entry : {true, false}) {
            CAPTURE(n);
            CAPTURE(entry);
            const CutsceneLens& from = entry ? follows : face;
            const CutsceneLens& to = entry ? face : follows;
            CutsceneCameraBlend blend;
            blend.begin(CutsceneBlendKind::Orbit, from, static_cast<float>(n) * kStep);
            float eye[24] = {}, fov[24] = {};
            CutsceneLens before = blend.lens(to, lead, kAspect);
            for (int i = 0; i < n; ++i) {
                blend.step(kStep);
                const CutsceneLens l = blend.lens(to, lead, kAspect);
                eye[i] = gap(l.pose.position, before.pose.position);
                fov[i] = std::fabs(l.fov - before.fov);
                before = l;
            }
            REQUIRE(blend.done());
            CHECK(sameLens(before, to));
            {
                INFO("eye");
                checkEased(eased(eye, n));
            }
            {
                INFO("fov");
                checkEased(eased(fov, n));
            }
        }
    }
}
