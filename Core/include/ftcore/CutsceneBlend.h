#pragma once

// The camera's way from play into a cutscene's first shot and back out, as REF-CAM 1201 moves it: the frame stays
// full 16:9 on both sides (no bars, no fade), and the entry is one of two kinds, chosen per scene:
//   - orbit: the live camera swings around the lead into the shot's first pose over about 1.35 s, eased in and out,
//     coming in or going out as it swings, the lead's head kept in the frame the whole way;
//   - cut: a hard cut on a frame where the lead's motion carries across (the scene picks the frame).
// The exit runs the same orbit from the last shot's pose to the live follow camera over about 0.5 s. The follow camera
// is re-evaluated every frame (the player steers the lead from the exit's start), so the blend's target moves and the
// blend converges on it.
//
// The orbit is taken in the lead's frame, not the world's: the lens's bearing around the lead's feet, its level
// distance from them and its height over them are eased, the bearing the shorter way round unless the scene names a
// side; the point the lens looks at is eased between the two poses' look points, both taken relative to the lead; the
// field of view is eased too. Every channel takes the one weight, a quintic smootherstep, so all of them start and stop
// together without a jolt. So the lens swings around the lead instead of cutting a chord through it.
// If the lead's head would leave the frame, the swing's distance is let out (up to 3 times) until it is in, and failing
// that the look point turns toward the head.
//
//   ftcore::CutsceneCameraBlend blend;
//   blend.begin(ftcore::CutsceneBlendKind::Orbit, liveLens, times.entry);   // liveLens: exploreCutsceneLens(rig pose, feet)
//   every frame: blend.step(dt); lens = blend.lens(shotFirstLens, lead, aspect);
//   on the exit: blend.begin(Orbit, lastShotLens, times.exit), and every frame
//                lens = blend.lens(exploreCutsceneLens(rig pose this frame, feet this frame), lead this frame, aspect)
//
// Metres, z up, Unreal's axes (x forward at yaw 0, y right). Nothing allocates.

#include "ftcore/Api.h"
#include "ftcore/ArenaCamera.h"
#include "ftcore/ArenaLockFrame.h"
#include "ftcore/Cutscene.h"

#include <cstdint>

namespace ftcore {

// A lens in the world: where it stands, the point it looks at (never the same point), and its horizontal field of view
// in degrees. No roll.
struct CutsceneLens {
    CameraPose pose;
    float fov = 70.f;
};

enum class CutsceneBlendKind : std::uint8_t { Orbit, Cut };

// The blend lengths, seconds, read off REF-CAM 1201: the orbit into the first shot, and the swing back to play.
struct CutsceneBlendTimes {
    float entry = 1.35f;
    float exit = 0.5f;
};

// The lead the orbit turns about: its feet (the floor under it) and its head's centre over them.
struct CutsceneLead {
    CutsceneVec3 feet;
    float headHeight = 1.579f;
};

// The explore rig's pose (exploreCameraPose: the lead-relative spring arm) as a lens in the world, the lead's feet at
// `feet`: the lens where arenaCameraLens puts it, looking along the pose's yaw and pitch (boom plus tilt) at the point
// on that line level with the lead (never nearer than 0.5 m).
FTCORE_API CutsceneLens exploreCutsceneLens(const ArenaCameraPose& pose, const CutsceneVec3& feet);

// Where `at` lands in `lens`'s frame, `aspect` wide per unit of height (as arenaFramePoint: x 0 left, y 0 bottom;
// `ahead` false behind the lens).
FTCORE_API ArenaFramePoint cutsceneLensPoint(const CutsceneLens& lens, float aspect, const CutsceneVec3& at);

class CutsceneCameraBlend {
public:
    // From `from` over `seconds` (0 or less, or not a number: done at once). A cut is done at once whatever the length.
    // `turn` names the orbit's side: 0 the shorter way round, > 0 the bearing growing (counter-clockwise seen from
    // above), < 0 shrinking.
    FTCORE_API void begin(CutsceneBlendKind kind, const CutsceneLens& from, float seconds, float turn = 0.f);
    // Moves the clock on `dt` seconds (not a number or below 0: none). Within 0.1 ms of the end, it is the end.
    FTCORE_API void step(float dt);
    // 0..1 through the blend: exactly 1 at its end, 1 for a cut from its first frame.
    FTCORE_API float t() const;
    bool done() const { return t() >= 1.f; }
    // The lens this frame toward `to`, with the lead where it stands this frame: `from` exactly at t 0, `to` exactly at
    // t 1.
    FTCORE_API CutsceneLens lens(const CutsceneLens& to, const CutsceneLead& lead, float aspect) const;

private:
    CutsceneBlendKind kind_ = CutsceneBlendKind::Cut;
    CutsceneLens from_{};
    float seconds_ = 0.f;
    float elapsed_ = 0.f;
    float turn_ = 0.f;
};

} // namespace ftcore
