#include "ftcore/ArenaLockFrame.h"
#include "ftcore/ExploreCamera.h"
#include "TestAssets.h"
#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

using namespace ftcore;

namespace {

constexpr float kAspect = 16.f / 9.f;

// The REF-CAM 1201 target: the mean shares of seven open-ground walking frames (handoff CAMREF_1201, read on a 0.05
// grid; y here from the bottom, as arenaFramePoint gives it, the table's top-down shares turned over): the head's
// centre 0.365 in and 0.458 down, the shoulder line 0.564 down, the outer shoulders 0.159 apart, the hanging fingertips
// 0.924 down (their frames spread 0.87..0.955), the bottom edge across the thighs.
constexpr float kHeadX = 0.365f;
constexpr float kHeadY = 1.f - 0.458f;
constexpr float kShoulderY = 1.f - 0.564f;
constexpr float kFingertipsY = 1.f - 0.924f;
constexpr float kRefSpan = 0.159f;
// The lowest fingertips the frames show (0.955 down): looking up, the hands stay at least this far in.
constexpr float kLowestFingertipsY = 1.f - 0.955f;
// How far a share may sit from the target's (of the frame's width or height), fixed before any lens was run through it.
constexpr float kTol = 0.03f;
// The frames look about level (within 10 degrees, by eye): the pitches the shares are held at, and the look-up
// pitches the cut is held at.
constexpr float kPitches[] = {-10.f, 0.f, 10.f};
constexpr float kLookUps[] = {10.f, 20.f};

bool sameCamera(const ExploreCamera& a, const ExploreCamera& b) {
    return a.arm == b.arm && a.pivot == b.pivot && a.side == b.side && a.up == b.up && a.fov == b.fov && a.tilt == b.tilt &&
           a.aimArm == b.aimArm && a.aimSide == b.aimSide && a.aimUp == b.aimUp && a.aimFov == b.aimFov &&
           a.closeArm == b.closeArm && a.closeSide == b.closeSide && a.closeSideShare == b.closeSideShare &&
           a.closeUp == b.closeUp && a.closeFov == b.closeFov && a.closeTilt == b.closeTilt && a.roomGrow == b.roomGrow;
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

// The lead's shares under `pose` held to the target's.
void checkStillShares(const ArenaCameraPose& pose, const ExploreLeadPoints& lead) {
    const ExploreLeadShares s = exploreLeadShares(pose, kAspect, lead);
    REQUIRE(s.ahead);
    CHECK(std::fabs(s.headX - kHeadX) <= kTol);
    CHECK(std::fabs(s.headY - kHeadY) <= kTol);
    CHECK(std::fabs(s.shoulderY - kShoulderY) <= kTol);
    CHECK(std::fabs(s.fingertipsY - kFingertipsY) <= kTol);
}

// Close quarters. The lead's body as a box, metres from the floor under the pivot (x ahead of the lead, y right): 0.15 m
// either side of the centre line front to back (the stocky start lead in its jacket, its back taken generously),
// halfWidth either side, floor to the shoulder line. The share of a 48 x 27 grid of rays through the frame that meet it
// is the share of the frame the body fills.
constexpr float kBodyHalfDepth = 0.15f;
constexpr float kInf = std::numeric_limits<float>::infinity();

// Where along o + t d (t >= 0) the ray first meets the body's box; below 0 when it misses.
float hitBody(const float o[3], const float d[3], const ExploreLeadPoints& lead) {
    const float lo[3] = {-kBodyHalfDepth, -lead.halfWidth, 0.f};
    const float hi[3] = {kBodyHalfDepth, lead.halfWidth, lead.shoulder};
    float t0 = 0.f, t1 = kInf;
    for (int k = 0; k < 3; ++k) {
        if (std::fabs(d[k]) < 1e-9f) {
            if (o[k] < lo[k] || o[k] > hi[k]) return -1.f;
            continue;
        }
        float a = (lo[k] - o[k]) / d[k], b = (hi[k] - o[k]) / d[k];
        if (a > b) std::swap(a, b);
        t0 = std::max(t0, a);
        t1 = std::min(t1, b);
        if (t0 > t1) return -1.f;
    }
    return t0;
}

struct CloseRead {
    ArenaFramePoint head, top, shoulder;
    bool headSeen = false; // the line from the lens to the head's centre clear of the body's box
    float fill = 0.f;      // the share of the frame the body's box fills
};

CloseRead readClose(const ArenaCameraPose& pose, const ExploreLeadPoints& lead) {
    CloseRead r;
    r.head = arenaFramePoint(pose, kAspect, {0.f, 0.f, lead.headCentre});
    r.top = arenaFramePoint(pose, kAspect, {0.f, 0.f, lead.height});
    // The top of the right shoulder, toward the back.
    r.shoulder = arenaFramePoint(pose, kAspect, {-0.1f, 0.2f, lead.shoulder});
    const ArenaLensAt l = arenaCameraLens(pose);
    const float o[3] = {l.x, l.y, pose.pivot + l.z};
    const float toHead[3] = {-o[0], -o[1], lead.headCentre - o[2]};
    const float t = hitBody(o, toHead, lead);
    r.headSeen = t < 0.f || t > 1.f;
    constexpr float kRad = 3.14159265f / 180.f;
    const float p = (pose.boomPitch + pose.tilt) * kRad;
    const float th = std::tan(0.5f * pose.fov * kRad), tv = th / kAspect;
    int hit = 0;
    for (int i = 0; i < 48; ++i) {
        for (int j = 0; j < 27; ++j) {
            const float sx = (i + 0.5f) / 48.f * 2.f - 1.f, sy = (j + 0.5f) / 27.f * 2.f - 1.f;
            const float d[3] = {std::cos(p) - std::sin(p) * sy * tv, sx * th, std::sin(p) + std::cos(p) * sy * tv};
            if (hitBody(o, d, lead) >= 0.f) ++hit;
        }
    }
    r.fill = hit / float(48 * 27);
    return r;
}

// The head and the right shoulder in the frame, the head seen past the body and the body filling at most 0.4 of the
// frame (the bounds fixed before the close lens was tuned).
bool readable(const CloseRead& r) {
    return r.head.ahead && r.top.ahead && r.shoulder.ahead && r.head.x > 0.12f && r.head.x < 0.55f && r.head.y > 0.5f &&
           r.head.y < 0.9f && r.top.y < 0.99f && r.shoulder.x > 0.02f && r.shoulder.x < 0.98f && r.shoulder.y > 0.02f &&
           r.shoulder.y < 0.9f && r.headSeen && r.fill <= 0.4f;
}

// How far behind the boom's root the lens sits, level.
float behind(const ArenaCameraPose& pose) { return -arenaCameraLens(pose).x; }

// A spring arm's own pull-in: the whole lens offset scaled down along its line until the lens fits `room` behind.
ArenaCameraPose pulledIn(const ArenaCameraPose& open, float room) {
    float lo = 0.f, hi = 1.f;
    ArenaCameraPose p = open;
    const auto scaled = [&](float m) {
        p.arm = open.arm * m;
        p.side = open.side * m;
        p.up = open.up * m;
    };
    for (int i = 0; i < 40; ++i) {
        const float m = 0.5f * (lo + hi);
        scaled(m);
        if (behind(p) <= room) lo = m;
        else hi = m;
    }
    scaled(lo);
    return p;
}

bool samePose(const ArenaCameraPose& a, const ArenaCameraPose& b) {
    return a.yaw == b.yaw && a.boomPitch == b.boomPitch && a.tilt == b.tilt && a.arm == b.arm && a.pivot == b.pivot &&
           a.side == b.side && a.up == b.up && a.fov == b.fov;
}

// Room behind the boom's root (for the lens's centre, its 12 cm clearance off), metres. The wall still that failed
// (-ExploreFollowShotWall: the lead's root 60 cm off the wall, its back about 45): 0.48, as swept in game. Back to the
// wall of a 2 m corridor, looking across it: 0.88; at 45 degrees to it: 1.24. Down to a lead backed nearly onto a wall,
// and out to where the rig's own lens fits.
constexpr float kRooms[] = {0.40f, 0.48f, 0.55f, 0.63f, 0.75f, 0.88f, 1.0f, 1.3f, 1.8f};
constexpr float kClosePitches[] = {-30.f, -20.f, 0.f, 10.f, 20.f, 30.f};

} // namespace

TEST_CASE("explore camera: the shipped file is the built-in rig and lead") {
    const Shipped s = shipped();
    CHECK(sameCamera(s.cam, ExploreCamera{}));
    CHECK(sameLead(s.lead, ExploreLeadPoints{}));
}

TEST_CASE("explore camera: the lead sits where REF-CAM 1201 puts it, looking about level") {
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
        // Under the hanging fingertips (the middle of the thigh), at or over the knee: the knee at most a hair in the
        // frame, the fingertips in it at least as far as the lowest the REF-CAM 1201 frames show.
        CHECK(sh.cut > s.lead.knee - 0.03f);
        CHECK(sh.cut < s.lead.fingertips);
        CHECK(sh.kneeY < 0.01f);
        CHECK(sh.fingertipsY > kLowestFingertipsY);
    }
}

TEST_CASE("explore camera: the measured points give the span scanned in game, and the rig the target's span") {
    // The start lead's span scanned in game at the shot, on the row spanAt projects to (2000 x 1125, y 600 px from the
    // top: x 452..798 at look pitch 10, 449..800 at 20), which the measured points must give within 0.01. The scan was
    // taken through the rig before REF-CAM 1201 (arm 2.3, side 0.57, up 0), so it is held through that lens.
    constexpr float kGameSpan = 0.174f;
    const Shipped s = shipped();
    ExploreCamera scanned = s.cam;
    scanned.arm = 2.3f;
    scanned.side = 0.57f;
    scanned.up = 0.f;
    for (const float pitch : {10.f, 20.f}) {
        CAPTURE(pitch);
        const ExploreLeadShares sh = exploreLeadShares(exploreCameraPose(scanned, 0.f, pitch), kAspect, s.lead);
        REQUIRE(sh.ahead);
        CHECK(std::fabs(sh.spanRight - sh.spanLeft - kGameSpan) <= 0.01f);
    }
    for (const float pitch : kPitches) {
        CAPTURE(pitch);
        const ExploreLeadShares sh = exploreLeadShares(exploreCameraPose(s.cam, 0.f, pitch), kAspect, s.lead);
        REQUIRE(sh.ahead);
        CHECK(std::fabs(sh.spanRight - sh.spanLeft - kRefSpan) <= kTol);
        // The lead left of centre: its right shoulder short of the centre line.
        CHECK(sh.spanRight < 0.45f);
    }
}

TEST_CASE("explore camera: the other two leads, as measured, hold the REF-CAM 1201 shares too") {
    // Measured in game like the start lead (-ExploreFollowShotMeasure, the two party followers at the same shot), metres
    // over the soles: the mesh's top; midway between it and the head bone; the mean top of the columns 14..30 cm out;
    // the upperarm bones and the width across them; the lowest hand vertex; the calf bones.
    const ExploreLeadPoints second{1.676f, 1.581f, 1.426f, 1.297f, 0.252f, 0.659f, 0.452f};
    const ExploreLeadPoints thirdLead{1.684f, 1.585f, 1.342f, 1.298f, 0.223f, 0.660f, 0.453f};
    const Shipped s = shipped();
    for (const ExploreLeadPoints& lead : {s.lead, second, thirdLead}) {
        CAPTURE(lead.height);
        for (const float pitch : kPitches) {
            CAPTURE(pitch);
            checkStillShares(exploreCameraPose(s.cam, 0.f, pitch), lead);
        }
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

TEST_CASE("explore camera: with room behind and to the right, the close pose is the rig exactly") {
    const Shipped s = shipped();
    for (const float aim : {0.f, 0.5f, 1.f}) {
        for (const float pitch : kClosePitches) {
            CAPTURE(aim);
            CAPTURE(pitch);
            const ArenaCameraPose open = exploreCameraPose(s.cam, aim, pitch);
            CHECK(samePose(exploreCloseCameraPose(s.cam, aim, pitch, kInf, kInf), open));
            CHECK(samePose(exploreCloseCameraPose(s.cam, aim, pitch, behind(open) + 0.01f, open.side + 0.01f), open));
        }
    }
    // Looking along a 2 m corridor (1 m either side, the lens's clearance off): nothing changes.
    CHECK(samePose(exploreCloseCameraPose(s.cam, 0.f, 10.f, kInf, 0.88f), exploreCameraPose(s.cam, 0.f, 10.f)));
}

TEST_CASE("explore camera: near a wall the lens fits the room and keeps the head and shoulder readable") {
    const Shipped s = shipped();
    for (const float aim : {0.f, 1.f}) {
        for (const float pitch : kClosePitches) {
            for (const float room : kRooms) {
                CAPTURE(aim);
                CAPTURE(pitch);
                CAPTURE(room);
                const ArenaCameraPose p = exploreCloseCameraPose(s.cam, aim, pitch, room, kInf);
                CHECK(behind(p) <= room + 1e-4f);
                CHECK(p.arm <= exploreCameraPose(s.cam, aim, pitch).arm);
                const CloseRead r = readClose(p, s.lead);
                CAPTURE(r.head.x);
                CAPTURE(r.head.y);
                CAPTURE(r.top.y);
                CAPTURE(r.fill);
                CHECK(readable(r));
            }
        }
    }
}

TEST_CASE("explore camera: near a wall the spring arm's own pull-in loses the head; the close lens does not") {
    // The wall still that failed: the lens pulled straight in along its line, its side offset shrinking with the arm,
    // so it sits behind the shoulder blades, the head over the top and the jacket's back filling the frame.
    const Shipped s = shipped();
    for (const float pitch : {0.f, 10.f}) {
        for (const float room : {0.48f, 0.63f}) {
            CAPTURE(pitch);
            CAPTURE(room);
            const CloseRead old = readClose(pulledIn(exploreCameraPose(s.cam, 0.f, pitch), room), s.lead);
            CAPTURE(old.top.y);
            CAPTURE(old.fill);
            CHECK_FALSE(readable(old));
            CHECK((old.top.y > 1.f || old.fill > 0.4f));
            CHECK(readable(readClose(exploreCloseCameraPose(s.cam, 0.f, pitch, room, kInf), s.lead)));
        }
    }
}

TEST_CASE("explore camera: a wall on the right holds the side offset inside the room") {
    const Shipped s = shipped();
    // 0.48 m free on the right (a 1.2 m corridor less the clearance), with the back free and to a wall.
    for (const float pitch : kClosePitches) {
        for (const float back : {kInf, 0.63f, 0.48f}) {
            CAPTURE(pitch);
            CAPTURE(back);
            const ArenaCameraPose p = exploreCloseCameraPose(s.cam, 0.f, pitch, back, 0.48f);
            CHECK(p.side <= 0.48f);
            CHECK(behind(p) <= back + 1e-4f);
            CHECK(readable(readClose(p, s.lead)));
        }
    }
    // No room on the right: the lens straight behind.
    CHECK(exploreCloseCameraPose(s.cam, 0.f, 0.f, kInf, 0.f).side == 0.f);
    // A room not a number is none to spare.
    const ArenaCameraPose none = exploreCloseCameraPose(s.cam, 0.f, 0.f, std::nanf(""), std::nanf(""));
    CHECK(none.arm == doctest::Approx(0.1f));
    CHECK(none.side == 0.f);
}

TEST_CASE("explore camera: under a low ceiling the lens stays under it and the head and shoulder readable") {
    // Room over the boom's root (1.34 m over the soles) for the lens's centre, its 12 cm clearance off: ceilings 2.1,
    // 2.3, 2.5 and 2.8 m over the floor. With nothing behind, and backed onto a wall too.
    const Shipped s = shipped();
    for (const float up : {0.64f, 0.84f, 1.04f, 1.34f}) {
        for (const float back : {kInf, 0.88f, 0.48f}) {
            for (const float pitch : kClosePitches) {
                CAPTURE(up);
                CAPTURE(back);
                CAPTURE(pitch);
                ExploreCloseRoom room;
                room.back = back;
                room.up = up;
                const ArenaCameraPose p = exploreCloseCameraPose(s.cam, 0.f, pitch, room);
                const ArenaLensAt l = arenaCameraLens(p);
                CHECK(l.z <= up + 1e-4f);
                CHECK(-l.x <= back + 1e-4f);
                const CloseRead r = readClose(p, s.lead);
                CAPTURE(r.head.x);
                CAPTURE(r.head.y);
                CAPTURE(r.top.y);
                CAPTURE(r.fill);
                CHECK(readable(r));
            }
        }
    }
    // Without the up sweep, looking down under a 2.1 m ceiling, the rig's lens is in it.
    CHECK(arenaCameraLens(exploreCloseCameraPose(s.cam, 0.f, -30.f, kInf, kInf)).z > 0.64f);
    // A ceiling the open lens clears changes nothing.
    ExploreCloseRoom high;
    high.up = 1.34f;
    CHECK(samePose(exploreCloseCameraPose(s.cam, 0.f, 10.f, high), exploreCameraPose(s.cam, 0.f, 10.f)));
}

TEST_CASE("explore camera: a pole angled in behind-right holds the lens on the near side of it") {
    // Room along the back-right diagonal, from a pole a hand behind the shoulder out to one past the rig's lens; with
    // the back free and backed onto a wall.
    const Shipped s = shipped();
    for (const float diag : {0.40f, 0.55f, 0.70f, 0.90f, 1.2f, 1.6f}) {
        for (const float back : {kInf, 0.88f, 0.48f}) {
            for (const float pitch : kClosePitches) {
                CAPTURE(diag);
                CAPTURE(back);
                CAPTURE(pitch);
                ExploreCloseRoom room;
                room.back = back;
                room.backRight = diag;
                const ArenaCameraPose p = exploreCloseCameraPose(s.cam, 0.f, pitch, room);
                const ArenaLensAt l = arenaCameraLens(p);
                CHECK((-l.x + l.y) * 0.70710678f <= diag + 1e-4f);
                CHECK(-l.x <= back + 1e-4f);
                const CloseRead r = readClose(p, s.lead);
                CAPTURE(r.head.x);
                CAPTURE(r.head.y);
                CAPTURE(r.top.y);
                CAPTURE(r.fill);
                CHECK(readable(r));
            }
        }
    }
    // Without the diagonal sweep the rig's lens is past a pole 0.9 m out on the diagonal, though the back and right
    // sweeps both pass it by.
    const ArenaLensAt rig = arenaCameraLens(exploreCloseCameraPose(s.cam, 0.f, 0.f, kInf, kInf));
    CHECK((-rig.x + rig.y) * 0.70710678f > 0.9f);
    // Rooms not a number are none to spare; the five-argument form is the four-room one with plenty up and across.
    ExploreCloseRoom none;
    none.up = std::nanf("");
    none.backRight = std::nanf("");
    CHECK(exploreCloseCameraPose(s.cam, 0.f, 0.f, none).arm == doctest::Approx(0.1f));
    ExploreCloseRoom wall;
    wall.back = 0.63f;
    wall.right = 0.48f;
    CHECK(samePose(exploreCloseCameraPose(s.cam, 0.f, 10.f, wall), exploreCloseCameraPose(s.cam, 0.f, 10.f, 0.63f, 0.48f)));
}

TEST_CASE("explore camera: the room comes back at its rate and goes at once") {
    CHECK(exploreRoomFollow(2.f, 0.5f, 0.016f, 2.f) == 0.5f);
    CHECK(exploreRoomFollow(0.5f, 2.f, 0.1f, 2.f) == doctest::Approx(0.7f));
    CHECK(exploreRoomFollow(1.9f, 2.f, 0.1f, 2.f) == 2.f);
    CHECK(exploreRoomFollow(std::nanf(""), 1.2f, 0.016f, 2.f) == 1.2f);
    CHECK(exploreRoomFollow(0.5f, std::nanf(""), 0.016f, 2.f) == 0.f);
    CHECK(exploreRoomFollow(0.5f, 2.f, -1.f, 2.f) == 0.5f);
    CHECK(exploreRoomFollow(0.5f, kInf, 0.1f, 2.f) == doctest::Approx(0.7f));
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
    refused(R"({"close": {"zoom": 1}})", "explore_camera.close.zoom: not a known tunable");
    refused(R"({"close": {"fov": 150}})", "explore_camera.close.fov: out of range");
    refused(R"({"close": {"arm": 1.6}})", "explore_camera.close.arm: not shorter than the aimed one");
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
