#include "ftcore/ArenaLockFrame.h"
#include "ftcore/ArenaLook.h"
#include "ftcore/CameraPreset.h"
#include "ftcore/ExploreCamera.h"
#include "TestAssets.h"
#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cmath>
#include <string>

using namespace ftcore;

namespace {

constexpr float kAspect = 16.f / 9.f;

// The reference still's shares (a 2000 x 1125 frame, measured on gridded crops; y here from the bottom, as
// arenaFramePoint gives it): the head's centre at x 650 / y 430 px from the top, the shoulder line at y 530, the outer
// shoulders at x 445 and 795, the fingertips at y 1005, and the bottom edge across the lower thighs.
constexpr float kHeadX = 0.325f;
constexpr float kHeadY = 1.f - 0.382f;
constexpr float kShoulderY = 1.f - 0.471f;
constexpr float kFingertipsY = 1.f - 0.893f;
constexpr float kStillSpan = 0.175f;
// How far a share may sit from the still's (of the frame's width or height), fixed before any lens was run through it.
constexpr float kTol = 0.03f;
// The still looks up: the reference pitches the shares are held at, and the look-up pitches the cut is held at.
constexpr float kPitches[] = {0.f, 10.f, 20.f};
constexpr float kLookUps[] = {10.f, 20.f};

bool sameCamera(const ExploreCamera& a, const ExploreCamera& b) {
    return a.arm == b.arm && a.pivot == b.pivot && a.side == b.side && a.up == b.up && a.fov == b.fov && a.tilt == b.tilt &&
           a.aimArm == b.aimArm && a.aimSide == b.aimSide && a.aimUp == b.aimUp && a.aimFov == b.aimFov;
}

bool sameLead(const ExploreLeadPoints& a, const ExploreLeadPoints& b) {
    return a.height == b.height && a.headCentre == b.headCentre && a.shoulder == b.shoulder && a.spanAt == b.spanAt &&
           a.halfWidth == b.halfWidth && a.fingertips == b.fingertips && a.knee == b.knee;
}

struct Shipped {
    ExploreCamera cam;
    ExploreLeadPoints lead;
};

Shipped shipped() {
    std::string text;
    if (!ftcore_test::readProjectData("Camera/explore_camera.json", text)) FAIL("Data/Camera/explore_camera.json not found");
    Shipped s;
    std::string error;
    if (!importExploreCamera(text, s.cam, s.lead, &error)) FAIL(error);
    return s;
}

// The lead's shares under `pose` held to the still's.
void checkStillShares(const ArenaCameraPose& pose, const ExploreLeadPoints& lead) {
    const ExploreLeadShares s = exploreLeadShares(pose, kAspect, lead);
    REQUIRE(s.ahead);
    INFO("head " << s.headX << " / " << 1.f - s.headY << ", shoulder " << 1.f - s.shoulderY << ", span "
                 << s.spanRight - s.spanLeft << ", fingertips " << 1.f - s.fingertipsY << " (top-down)");
    CHECK(std::fabs(s.headX - kHeadX) <= kTol);
    CHECK(std::fabs(s.headY - kHeadY) <= kTol);
    CHECK(std::fabs(s.shoulderY - kShoulderY) <= kTol);
    CHECK(std::fabs(s.fingertipsY - kFingertipsY) <= kTol);
}

} // namespace

TEST_CASE("explore camera: the shipped file is the built-in rig and lead") {
    const Shipped s = shipped();
    CHECK(sameCamera(s.cam, ExploreCamera{}));
    CHECK(sameLead(s.lead, ExploreLeadPoints{}));
}

TEST_CASE("explore camera: the lead sits where the reference still puts it, looking level or up") {
    const Shipped s = shipped();
    for (const float pitch : kPitches) {
        CAPTURE(pitch);
        checkStillShares(exploreCameraPose(s.cam, 0.f, pitch), s.lead);
    }
}

TEST_CASE("explore camera: looking up, the bottom edge cuts the lead at the thighs") {
    const Shipped s = shipped();
    for (const float pitch : kLookUps) {
        CAPTURE(pitch);
        const ExploreLeadShares sh = exploreLeadShares(exploreCameraPose(s.cam, 0.f, pitch), kAspect, s.lead);
        REQUIRE(sh.ahead);
        INFO("cut at " << sh.cut << " m, knee y " << sh.kneeY << ", fingertips y " << sh.fingertipsY);
        // Under the hanging fingertips (the middle of the thigh), at or over the knee: the knee at most a hair in the
        // frame, the fingertips well in it.
        CHECK(sh.cut > s.lead.knee - 0.03f);
        CHECK(sh.cut < s.lead.fingertips);
        CHECK(sh.kneeY < 0.01f);
        CHECK(sh.fingertipsY > 0.05f);
    }
}

TEST_CASE("explore camera: the shoulder span is the lead's, narrower than the still's caped figure") {
    // The still's figure wears a cape with pauldrons (0.175 of the width across them); the arm is not shortened to buy
    // that, which would lift the head and shoulders off their shares. A 0.44 m span spans about 0.14.
    const Shipped s = shipped();
    for (const float pitch : kPitches) {
        CAPTURE(pitch);
        const ExploreLeadShares sh = exploreLeadShares(exploreCameraPose(s.cam, 0.f, pitch), kAspect, s.lead);
        REQUIRE(sh.ahead);
        const float span = sh.spanRight - sh.spanLeft;
        CHECK(span > 0.12f);
        CHECK(span < 0.16f);
        CHECK(span < kStillSpan);
        // The lead on the left third: its right shoulder short of the centre line.
        CHECK(sh.spanRight < 0.45f);
    }
}

TEST_CASE("explore camera: the pivot holds its place in the frame at every look pitch") {
    const Shipped s = shipped();
    const ArenaPoint3 pivot{0.f, 0.f, s.cam.pivot};
    const ArenaFramePoint level = arenaFramePoint(exploreCameraPose(s.cam, 0.f, 0.f), kAspect, pivot);
    REQUIRE(level.ahead);
    for (float pitch = -40.f; pitch <= 40.f; pitch += 10.f) {
        CAPTURE(pitch);
        const ArenaFramePoint at = arenaFramePoint(exploreCameraPose(s.cam, 0.f, pitch), kAspect, pivot);
        REQUIRE(at.ahead);
        CHECK(at.x == doctest::Approx(level.x).epsilon(1e-4));
        CHECK(at.y == doctest::Approx(level.y).epsilon(1e-4));
    }
}

TEST_CASE("explore camera: aimed, the lens comes in and the lead stays in frame left of the reticle") {
    const Shipped s = shipped();
    CHECK(s.cam.aimArm < s.cam.arm);
    CHECK(s.cam.aimFov < s.cam.fov);
    for (const float aim : {0.25f, 0.5f, 0.75f, 1.f}) {
        for (const float pitch : {-20.f, 0.f, 20.f}) {
            CAPTURE(aim);
            CAPTURE(pitch);
            const ExploreLeadShares sh = exploreLeadShares(exploreCameraPose(s.cam, aim, pitch), kAspect, s.lead);
            REQUIRE(sh.ahead);
            CHECK(sh.headX > 0.15f);
            CHECK(sh.headX < 0.4f);
            CHECK(sh.headY > 0.5f);
            CHECK(sh.headY < 0.9f);
            // The centre reticle clear of the body's right side.
            CHECK(sh.spanRight < 0.45f);
        }
    }
    // The blend's ends are the two lenses exactly.
    const ArenaCameraPose off = exploreCameraPose(s.cam, 0.f, 5.f);
    const ArenaCameraPose full = exploreCameraPose(s.cam, 1.f, 5.f);
    CHECK(off.arm == s.cam.arm);
    CHECK(off.fov == s.cam.fov);
    CHECK(full.arm == s.cam.aimArm);
    CHECK(full.side == s.cam.aimSide);
    CHECK(full.up == s.cam.aimUp);
    CHECK(full.fov == s.cam.aimFov);
    CHECK(full.pivot == s.cam.pivot);
    CHECK(full.boomPitch == 5.f);
    // Out of range or NaN, the aim is held to 0..1.
    CHECK(exploreCameraPose(s.cam, 2.f, 0.f).arm == s.cam.aimArm);
    CHECK(exploreCameraPose(s.cam, std::nanf(""), 0.f).arm == s.cam.arm);
}

TEST_CASE("explore camera: a bad file is refused and changes nothing") {
    const auto refused = [](const char* json, const char* why) {
        ExploreCamera cam;
        cam.arm = 3.f;
        ExploreLeadPoints lead;
        lead.height = 1.7f;
        std::string error;
        CHECK_FALSE(importExploreCamera(json, cam, lead, &error));
        CHECK(error == why);
        CHECK(cam.arm == 3.f);
        CHECK(lead.height == 1.7f);
    };
    refused(R"([1])", "explore_camera: not an object");
    refused(R"({"lens": {}})", "explore_camera.lens: not a known section");
    refused(R"({"rig": {"zoom": 1}})", "explore_camera.rig.zoom: not a known tunable");
    refused(R"({"rig": {"arm": "far"}})", "explore_camera.rig.arm: not a number");
    refused(R"({"rig": {"fov": 150}})", "explore_camera.rig.fov: out of range");
    refused(R"({"aim": 2})", "explore_camera.aim: not an object");
    refused(R"({"rig": {"arm": 1.0}, "aim": {"arm": 1.6}})", "explore_camera.aim.arm: longer than the rig's");
    refused(R"({"lead": {"knee": 0.7}})", "explore_camera.lead: points out of order");
    refused(R"({"lead": {"halfWidth": 0.01}})", "explore_camera.lead.halfWidth: out of range");
    // A key absent keeps its value.
    ExploreCamera cam;
    ExploreLeadPoints lead;
    std::string error;
    CHECK(importExploreCamera(R"({"version": 1, "rig": {"arm": 2.0}})", cam, lead, &error));
    CHECK(cam.arm == 2.f);
    CHECK(cam.fov == ExploreCamera{}.fov);
}

TEST_CASE("explore camera: the arena's Close preset misses the reference still's shares, so Classic stays the default") {
    // Close (Data/Battle/camera_presets.json) run through the same projection and lead, at its lock pitch and looking
    // level or up as the arena's look splits it (the boom to 15 degrees, the lens tilting the rest). Its lens sits
    // 0.1 m higher on a pivot that is not the explore rig's, and it cuts higher: the lead sits lower in the frame, the
    // shoulder line under the still's by more than the tolerance at every pitch. Were Close retuned to meet the still,
    // this case fails, and the Settings default (Settings.h, Classic) is worth reopening.
    std::string text;
    if (!ftcore_test::readProjectData("Battle/camera_presets.json", text)) FAIL("Data/Battle/camera_presets.json not found");
    CameraPresets presets;
    std::string error;
    if (!importCameraPresets(text, presets, &error)) FAIL(error);
    const ZoneCamera& z = presets.close.rig;
    ArenaCameraPose rig;
    rig.arm = z.arm;
    rig.pivot = z.pivot;
    rig.side = z.side;
    rig.up = z.up;
    rig.fov = z.fov;
    const ExploreLeadPoints lead = shipped().lead;
    for (const float pitch : {z.lockPitch, 0.f, 10.f, 20.f}) {
        CAPTURE(pitch);
        const ExploreLeadShares s = exploreLeadShares(arenaPoseAtPitch(kArenaLook, rig, pitch), kAspect, lead);
        REQUIRE(s.ahead);
        INFO("close at " << pitch << ": head " << s.headX << " / " << 1.f - s.headY << ", shoulder " << 1.f - s.shoulderY
                            << ", span " << s.spanRight - s.spanLeft << ", fingertips " << 1.f - s.fingertipsY << " (top-down)");
        CHECK(std::fabs(s.shoulderY - kShoulderY) > kTol);
        CHECK(s.shoulderY < kShoulderY); // lower in the frame than the still's
    }
}
