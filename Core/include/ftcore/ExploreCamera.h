#pragma once

// The free-roam (explore) camera's rig: a close third-person shot over the lead's right shoulder, the lead left of
// centre, cut at the thighs. The rig was fitted to the mean shares of seven open-ground walking frames of the REF-CAM
// 1201 gameplay (handoff CAMREF_1201: the head's centre 0.365 in from the left and 0.458 down, the shoulder line 0.564
// down, the outer shoulders 0.159 of the width apart, the hanging fingertips 0.924 down, looking about level); the
// doctest (test_explore_camera.cpp) projects the lead's points through it and holds those shares.
//
// The rig is a spring arm on the lead: the boom pivots `pivot` m over the feet, turns with the player's look (its pitch
// is the control pitch; the lens tilts `tilt` more on top of it), and the lens sits `arm` m back along it, `side` m to
// its right and `up` m up in the boom's frame. Because the lens orbits the pivot, the pivot (near the shoulders) stays
// at the same place in the frame at every look pitch: the shares hold as the player looks up or down.
//
// The aim stance (AimStance.h, right mouse held) blends the lens toward the aimed one (aimArm, aimSide, aimUp, aimFov)
// by its alpha, the pivot and tilt kept: nearer, with the lead still left of the centre reticle. The arena's aim reads
// Data/Battle/aim.json's shoulder instead; this rig's aim is the explore camera's own.
//
// Close quarters (exploreCloseCameraPose): with a wall nearer behind the lead than the lens, the lens does not slide in
// along its own line (a spring arm's pull-in keeps the side offset's share of the arm, so at half a metre the lens is
// straight behind the shoulder blades, the head over the frame's top and the jacket's back filling it). It shortens to
// the room there is and blends, as it does, toward a close lens: over the right shoulder (closeSide, never more than
// closeSideShare of the arm), raised (closeUp), wider (closeFov) and tipped down (closeTilt), fully in at closeArm. A
// wall on the right holds the side offset inside it. The doctest holds the head and the shoulder in the frame, the
// head seen over the shoulder and the body's box filling at most a set share of the frame, from 0.4 m of room up.
//
// The lead's points (ExploreLeadPoints) are measured on the start lead as it stands in game (-ExploreFollowShotMeasure,
// FTExploreCharacter.cpp): its 13 skeletal meshes skinned on the CPU at the shot, from the soles. Body
// Content/Characters/Devin/MH/Real4/BodyHide/TripoRR2/SKM_MHC_DevinReal4_BodyMesh.uasset (sha256 cd435957b0e43514...),
// widest piece Content/Characters/Devin/MH/Real4/Outfit/SK_Devin_Jacket_rr1c3t.uasset (d27484f558d473c3...). The other
// two leads, measured the same way, are held to the same shares in the doctest.
//
// The numbers are in Data/Camera/explore_camera.json (importExploreCamera). Nothing allocates after import.

#include "ftcore/Api.h"
#include "ftcore/ArenaCamera.h"

#include <string>
#include <string_view>

namespace ftcore {

struct ExploreCamera {
    float arm = 2.48f;   // m, the lens behind the pivot along the boom
    float pivot = 1.34f; // m over the feet: the boom's root
    float side = 0.47f;  // m, right of the boom
    float up = 0.17f;    // m, up in the boom's frame
    float fov = 70.f;    // degrees, horizontal
    float tilt = 0.f;    // degrees, the lens's pitch on top of the boom's
    float aimArm = 1.6f; // the aimed lens (the aim stance's alpha blends toward it)
    float aimSide = 0.45f;
    float aimUp = 0.1f;
    float aimFov = 62.f;
    float closeArm = 0.7f;        // m: at this arm or shorter, the close lens is fully in
    float closeSide = 0.4f;       // m, right of the boom
    float closeSideShare = 0.6f;  // the side offset at most this share of the arm
    float closeUp = 0.2f;         // m, up in the boom's frame
    float closeFov = 92.f;        // degrees, horizontal
    float closeTilt = -3.f;       // degrees on top of the boom's pitch
    float roomGrow = 2.f;         // m/s: how fast room given back to the lens is taken (lost room is given up at once)
};

// The lead's points the shares are taken at, metres over the soles (halfWidth: the outer shoulder's distance from the
// body's centre line, at spanAt), as measured (see above).
struct ExploreLeadPoints {
    float height = 1.686f;     // the mesh's top (the hair groom not counted)
    float headCentre = 1.579f; // midway between the mesh's top and the head bone (147.2 cm)
    float shoulder = 1.403f;   // the shoulder line: the mean top of the columns 14..30 cm out from the centre line
    float spanAt = 1.283f;     // the shoulder joints (upperarm bones 128.4 / 128.2 cm)
    float halfWidth = 0.282f;  // 0.563 m across the jacket's sleeves at spanAt
    float fingertips = 0.670f; // the lowest hand vertex, arms hanging
    float knee = 0.434f;       // the knee joints (calf bones 44.0 / 42.7 cm)
};

// Where the lead's points land, as shares of the frame (x 0 left, y 0 bottom, as arenaFramePoint). `cut` is the
// height on the body (m over the feet) the frame's bottom edge crosses (0 when the feet are in the frame, or the
// lead is not ahead). `ahead` false when a point is behind the lens (the rest then 0).
struct ExploreLeadShares {
    float headX = 0.f;
    float headY = 0.f;
    float shoulderY = 0.f;
    float spanLeft = 0.f;
    float spanRight = 0.f;
    float fingertipsY = 0.f;
    float kneeY = 0.f;
    float cut = 0.f;
    bool ahead = false;
};

// The rig as a pose (ArenaCameraPose: the same projection as the arena's) at the control pitch `controlPitch`
// (degrees, + up; the boom's pitch) and aim `aim` (0..1, the stance's alpha; held to that range, NaN 0), yaw 0.
FTCORE_API ArenaCameraPose exploreCameraPose(const ExploreCamera& cam, float aim, float controlPitch);

// exploreCameraPose with `roomBack` m free behind the boom's root (level, along the boom's yaw: how far the lens's centre
// may go, its clearance taken off) and `roomRight` m free to its right. With room for the rig's lens it is that pose
// exactly; with less, the arm is the longest whose lens fits (never under 0.1 m) and the lens blends toward the close
// one by how far the arm came in (see above), its side offset held inside roomRight. A room not a number counts as
// none to spare (0); one past the rig's reach as plenty.
FTCORE_API ArenaCameraPose exploreCloseCameraPose(const ExploreCamera& cam, float aim, float controlPitch, float roomBack, float roomRight);

// The room around the boom's root, metres, each for the lens's centre (its clearance off), as swept from the root: `back`
// and `right` level along the boom's yaw; `up` straight up (to a ceiling); `backRight` level along the diagonal between
// back and right (an angled pole, a door's edge). Each sweep holds the lens on its side of the plane square to the sweep
// at the distance it met: so for the diagonal, the lens's distance behind plus its side offset at most backRight times
// the square root of 2. Not a number counts as none to spare (0); a room past the rig's reach as plenty.
struct ExploreCloseRoom {
    float back = 1e30f;
    float right = 1e30f;
    float up = 1e30f;
    float backRight = 1e30f;
};

// exploreCloseCameraPose fitted to all four rooms: the longest arm whose lens is inside each (never under 0.1 m), the
// close lens blended in by how far the arm came in. Under a ceiling the close lens's raise (closeUp) gives way first,
// never lower than the open lens's own offset; the arm shortens for the rest. The five-argument form is this with the
// up and diagonal rooms plenty.
FTCORE_API ArenaCameraPose exploreCloseCameraPose(const ExploreCamera& cam, float aim, float controlPitch, const ExploreCloseRoom& room);

// The room the lens keeps this frame: `measured` at once when it is less than `held`, otherwise `held` grown by `grow`
// m/s over `dt` s up to `measured`, so the lens does not snap back out as a wall falls away. A held room not a number
// (the first frame) takes the measured one.
FTCORE_API float exploreRoomFollow(float held, float measured, float dt, float grow);

// The lead standing at the pivot, facing away from the lens at yaw 0, seen by `pose` in a frame `aspect` wide per unit
// of height.
FTCORE_API ExploreLeadShares exploreLeadShares(const ArenaCameraPose& pose, float aspect, const ExploreLeadPoints& lead);

// Reads Data/Camera/explore_camera.json over `cam` and `lead` (a key absent keeps its value):
//   {"version": 1, "rig": {"arm": 2.3, ...}, "aim": {"arm": 1.6, ...}, "close": {"arm": 0.7, ...},
//    "lead": {"height": 1.68, ...}}
// False with a reason in `error`, and both unchanged, on a bad file: not JSON, not an object, an unknown section or
// key, a value not a number or out of its range (rig arm 0.5..10, pivot 0.3..3, side -2..2, up -1..2, fov 30..120,
// tilt -45..45; aim arm 0.3..10, side -2..2, up -1..2, fov 20..120; close arm 0.2..3, side -2..2, sideShare 0..2, up
// -1..2, fov 30..120, tilt -45..45, grow 0.1..20; lead heights 0..2.5, halfWidth 0.05..0.6), an aimed arm longer than
// the rig's, a close arm not shorter than the aimed one, or lead points out of order (knee < fingertips < spanAt <
// shoulder < headCentre < height).
FTCORE_API bool importExploreCamera(std::string_view json, ExploreCamera& cam, ExploreLeadPoints& lead, std::string* error);

} // namespace ftcore
