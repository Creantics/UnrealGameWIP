#pragma once

// The free-roam (explore) camera's rig: a close third-person shot over the lead's right shoulder, the lead on the left
// third, cut at the thighs. The rig was fitted to the shares of a reference still (the head's centre about a third in
// from the left and 0.38 down, the shoulder line 0.47 down, the frame's bottom edge across the lower thighs); the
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
// The lead's points (ExploreLeadPoints) are stated assumptions for a 1.68 m lead (head centre, shoulder line, the outer
// shoulders, fingertips, knee), as shares of a standing body: the doctest projects these, not a mesh.
//
// The numbers are in Data/Camera/explore_camera.json (importExploreCamera). Nothing allocates after import.

#include "ftcore/Api.h"
#include "ftcore/ArenaCamera.h"

#include <string>
#include <string_view>

namespace ftcore {

struct ExploreCamera {
    float arm = 2.3f;    // m, the lens behind the pivot along the boom
    float pivot = 1.34f; // m over the feet: the boom's root
    float side = 0.57f;  // m, right of the boom
    float up = 0.f;      // m, up in the boom's frame
    float fov = 70.f;    // degrees, horizontal
    float tilt = 0.f;    // degrees, the lens's pitch on top of the boom's
    float aimArm = 1.6f; // the aimed lens (the aim stance's alpha blends toward it)
    float aimSide = 0.45f;
    float aimUp = 0.1f;
    float aimFov = 62.f;
};

// The lead's points the shares are taken at, metres over the feet (halfWidth: the outer shoulder's distance from the
// body's centre line, at spanAt). A standing 1.68 m body in clothes.
struct ExploreLeadPoints {
    float height = 1.68f;
    float headCentre = 1.57f; // 0.935 of the height
    float shoulder = 1.374f;  // the shoulder line (acromion), 0.818
    float spanAt = 1.327f;    // where the outer shoulders are taken (the deltoids), 0.79
    float halfWidth = 0.218f; // 0.13: 0.44 m across the deltoids in clothes
    float fingertips = 0.638f; // arms hanging, 0.38
    float knee = 0.479f;      // 0.285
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

// The lead standing at the pivot, facing away from the lens at yaw 0, seen by `pose` in a frame `aspect` wide per unit
// of height.
FTCORE_API ExploreLeadShares exploreLeadShares(const ArenaCameraPose& pose, float aspect, const ExploreLeadPoints& lead);

// Reads Data/Camera/explore_camera.json over `cam` and `lead` (a key absent keeps its value):
//   {"version": 1, "rig": {"arm": 2.3, ...}, "aim": {"arm": 1.6, ...}, "lead": {"height": 1.68, ...}}
// False with a reason in `error`, and both unchanged, on a bad file: not JSON, not an object, an unknown section or
// key, a value not a number or out of its range (rig arm 0.5..10, pivot 0.3..3, side -2..2, up -1..2, fov 30..120,
// tilt -45..45; aim arm 0.3..10, side -2..2, up -1..2, fov 20..120; lead heights 0..2.5, halfWidth 0.05..0.6), an
// aimed arm longer than the rig's, or lead points out of order (knee < fingertips < spanAt < shoulder < headCentre <
// height).
FTCORE_API bool importExploreCamera(std::string_view json, ExploreCamera& cam, ExploreLeadPoints& lead, std::string* error);

} // namespace ftcore
