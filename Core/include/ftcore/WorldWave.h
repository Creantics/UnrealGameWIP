#pragma once

// The world wave: travel between worlds as one front that starts at a point and spreads through the place, so every
// object changes where it stands and the camera never cuts.
//
// A wave starts at startTime with a prelude (a thin streak rising at the origin) of `prelude` seconds. Then a spherical
// front grows from the origin. With tau the time since the prelude ended, its radius is
//   tau <= 0          r = 0
//   r < fastRadius    r = fastSpeed * tau                          (fastRadius is reached at tau1 = fastRadius / fastSpeed)
//   after tau1        r = fastRadius + slowSpeed * u + (fastSpeed - slowSpeed) * easeTime * (1 - exp(-u / easeTime)),
//                     u = tau - tau1
// so the speed eases from fastSpeed to slowSpeed with no jump at the join, and the radius stops at maxRadius (settled).
// The front is a band, bandAtOrigin wide at r = 0, widening linearly to bandAtFar at bandFarRadius and held there.
//
// classifyWorldWave says which side of the front a point is on: beyond the front (d > r) the world the wave leaves
// (Old); behind the band's inner edge (d < r - w) the world it brings (New); between them the Band, with a value running
// 0 at the outer edge to 1 at the inner edge (in either direction; the value is geometric). Reverse swaps the sides:
// the sphere holds the Old world and New lies beyond the front. The ink material draws the New side, so a Reverse wave
// run over a settled Forward one opens the first world out again from its point.
//
// updateWorldWave steps a small state with the time and the viewer (camera and listener, one point) and returns the
// frame and the cues that fired, each once and in the order Prelude, FrontPassedListener, Settled:
//   Prelude              the first step at or after startTime
//   FrontPassedListener  the outer edge has reached the viewer (r > d)
//   Settled              the radius has reached maxRadius
// cameraInside is geometric (inside the sphere, whatever the direction): 0 until the band's inner edge passes the
// viewer, then a linear ramp to 1 over insideRamp seconds from the moment it passed (found between the two steps that
// straddle it, so a fixed-step capture and a live run agree). Once passed it stays passed. A host that switches the
// sky and fog for the New world uses cameraInside for Forward and 1 - cameraInside for Reverse.
//
// The two worlds need not match. Every placed thing carries a WorldTag: Both (the same thing in either world; never cut,
// it only takes the new world's look), OldOnly (only in the first world) or NewOnly (only in the second). "Old" and
// "New" name the worlds (the first, the second), not the travel, so a Reverse wave brings the OldOnly things back in
// and cuts the NewOnly ones away. worldTagState says, for a tag at a classified point, whether the thing is drawn there,
// how far the cut has gone (cutValue: 0 whole, 1 gone; it runs across the band) and whether its collision is on.
//
// updateWorldWaveThing tracks one tagged thing (a pivot and a footprint radius) through a wave. Its collision follows
// the tag collisionDelay seconds after the front's outer edge passes the pivot. A thing the wave brings in (drawn on the
// inner side, not on the outer) never pushes a pawn: when the front reaches the thing's near side with a lead or the
// player inside its footprint, the thing is held (not drawn, no collision) until the footprint is clear, then cuts in
// on its own front, which sweeps from the near side to the far side plus a band at slowSpeed; its collision comes on
// collisionDelay after that front passes the pivot. Collision that would come on while a pawn is in the footprint waits
// until the pawn has left it.
//
// Bad input never runs a wave and never moves the clock back:
//   beginWorldWave checks the parameters (checkWorldWaveParams) and refuses a wave with a non-finite origin or start time,
//   a zero, negative or non-finite fastSpeed, slowSpeed or maxRadius, or any other non-finite or negative value; the
//   state is then left not running and the reason is returned. updateWorldWave runs the same check and, on bad
//   parameters, returns an inactive frame with no cues.
//   Restart rule: beginWorldWave on a running state starts the wave over from zero (the old wave's cues, crossing and
//   clock are dropped). The host puts its own things back first.
//   Time: a non-finite time, or a time before the last step's, is taken as the last step's time (a step of 0); the
//   wave's clock never runs backward once it has started. WorldWaveStep::time is the time the step used; pass it to
//   updateWorldWaveThing.
//   Viewer: a non-finite viewer is taken as the last finite one; with none yet, as the origin, so the cues fire by time
//   alone (FrontPassedListener as soon as the front moves) and are never lost.
//   A tracked thing with a non-finite pivot or radius is never reached: it keeps the state the side beyond the front
//   gives it.
//
// Units: metres and seconds. Plain C++20, deterministic, no allocation.

#include "ftcore/Api.h"

#include <cstdint>
#include <string_view>

namespace ftcore {

struct WaveVec3 {
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
};

enum class WaveDirection : std::uint8_t {
    Forward,  // the world the wave brings is inside the sphere
    Reverse,  // it is outside: the sphere holds the world the wave leaves
};

// How the front is drawn (the shader's WorldWaveOrigin.w): the old refraction band, ink in water (A), or a blot dissolve
// (B). Part of the wave's definition; the values are the shader's.
enum class WaveFront : std::uint8_t {
    Band = 0,
    Ink = 1,
    Blots = 2,
};

// A light the second world keeps (every other emissive dies there): a sphere, metres; radius 0 is none.
struct WaveKeepLight {
    WaveVec3 centre;
    float radius = 0.f;
};
inline constexpr int kWaveKeepLights = 2;
// The second world a wave's definition brings unless it names another (the one second world the proof has).
inline constexpr const char* kWaveDefaultToWorld = "unwritten";

struct WorldWaveParams {
    WaveVec3 origin;                              // metres
    double startTime = 0.0;                       // seconds, on the host's wave clock
    float prelude = 0.3f;                         // the streak's time before the front moves
    float fastSpeed = 40.f;                       // m/s up to fastRadius ...
    float fastRadius = 30.f;
    float slowSpeed = 25.f;                       // ... easing to this beyond
    float easeTime = 0.5f;                        // the ease's time constant (k)
    float bandAtOrigin = 1.5f;                    // the band's width at r = 0 ...
    float bandAtFar = 4.f;                        // ... widening linearly to this ...
    float bandFarRadius = 60.f;                   // ... at this radius, then held
    float maxRadius = 400.f;
    float insideRamp = 0.25f;                     // cameraInside's ramp once the inner edge has passed the viewer
    float collisionDelay = 0.2f;                  // a tagged thing's collision follows its tag this long after the front
    // The front's ragged tongues reach ahead of the outer edge by up to this share of the band's width: a thing the
    // wave brings in is drawn once the tongues' reach (r + tongueLead * w) meets its near side, so the material's tear
    // can reach it. The classification and the cues keep the outer edge r.
    float tongueLead = 0.f;
    WaveDirection direction = WaveDirection::Forward;
    WaveFront front = WaveFront::Ink;             // ink in water unless a wave's definition picks another
    WaveKeepLight keep[kWaveKeepLights];          // the composed lights; none by default
    // The world the wave brings: its world id (a string with static storage; the host reads it, Core does not), whose
    // looks.json entry the wave wears is worldWaveLookId's. The world it leaves is the one whose look the map has when
    // the wave starts (the host's).
    const char* toWorld = kWaveDefaultToWorld;
    // The origin may follow a moving point (a bone, a hand) for the wave's first followSeconds, kept to 0..0.3 s (a NaN
    // is refused); 0 never follows. While it follows it travels at most followMaxSpeed m/s (above 0). It latches, and
    // holds from then on, at followSeconds or on the step the radius first leaves 0, whichever comes first.
    float followSeconds = 0.f;
    float followMaxSpeed = 6.f;
};

// The street preset: the wave run through a street at walking scale, a front that rises up the buildings it meets, the
// change reaching 60 m about 2.2 s after the prelude (2.5 s after the start), with a wide ragged band whose tongues
// reach a band's width ahead. Origin, start time and direction are the host's.
FTCORE_API WorldWaveParams streetWaveParams();

// The world ids a wave may bring (the worlds in Data/Look/looks.json: solhaven, lattice, unwritten), each a string
// literal with static storage; nullptr for any other id (empty included). WorldWaveParams::toWorld is set only from
// these, never from a pointer into a cue or other short-lived buffer.
FTCORE_API const char* worldWaveWorldId(std::string_view id);

// The looks.json entry a wave into World wears: the world's own, except where that look needs what a wave does not lay.
// The Unwritten's own look is a flat dome, a drawn sky only the look subsystem puts in (FTScene::SetSkyDome), so a wave
// into the Unwritten wears kWaveUnwrittenLook, its overcast day. A static-storage id; nullptr for any id
// worldWaveWorldId refuses.
inline constexpr const char* kWaveUnwrittenLook = "unwritten_overcast";
FTCORE_API const char* worldWaveLookId(std::string_view world);

// The wave's clock, in seconds: game time, or a set time while a host holds it (a fixed-step capture). A release goes
// on from the held time while a wave is set (an offset on game time, so the front never jumps), else back to game
// time. Only a release of a held clock changes the offset, so a second release while a wave runs keeps it; the offset
// lasts until a frame ends with no wave set and the clock not held (settle).
struct WorldWaveClock {
    void hold(double seconds) {
        held = true;
        heldAt = seconds;
    }
    void release(double gameNow, bool waveSet) {
        if (!held) {
            return;
        }
        offset = waveSet ? heldAt - gameNow : 0.0;
        held = false;
    }
    double now(double gameNow) const { return held ? heldAt : gameNow + offset; }
    void settle(bool waveSet) {
        if (!waveSet && !held) {
            offset = 0.0;
        }
    }
    bool held = false;
    double heldAt = 0.0;
    double offset = 0.0;
};

struct CutsceneWaveCue; // Cutscene.h
// A cutscene's wave cue as the wave's params: its preset's ("street": streetWaveParams), the world it brings through
// worldWaveWorldId (a static-storage id, not the cue's buffer), and Reverse when the cue says so. Origin and start
// time stay the host's. False, out untouched, for an unknown preset or world.
FTCORE_API bool worldWaveParamsForCue(const CutsceneWaveCue& cue, WorldWaveParams& out);

struct WorldWaveFrame {
    float radius = 0.f;           // the outer edge, metres
    float bandWidth = 0.f;        // metres; the inner edge is radius - bandWidth
    float preludeProgress = 0.f;  // 0 at startTime to 1 when the front starts to move
    float cameraInside = 0.f;     // 0..1 (updateWorldWave only; evaluateWorldWave leaves it 0)
    WaveDirection direction = WaveDirection::Forward;
    bool active = false;          // started and not yet settled
    bool settled = false;         // the radius has reached maxRadius
};

enum class WaveSide : std::uint8_t { Old, Band, New };

struct WaveClass {
    WaveSide side = WaveSide::Old;
    float band = 0.f;  // geometric: (r - d) / w in the band, 0 beyond the front, 1 inside the inner edge
};

// The cues, as bits of the mask updateWorldWave returns.
enum class WorldWaveCue : std::uint8_t {
    Prelude = 1u << 0,
    FrontPassedListener = 1u << 1,
    Settled = 1u << 2,
};
inline constexpr int kWorldWaveCueCount = 3;

constexpr std::uint8_t worldWaveCueBit(WorldWaveCue cue) { return static_cast<std::uint8_t>(cue); }
constexpr bool hasWorldWaveCue(std::uint8_t mask, WorldWaveCue cue) { return (mask & worldWaveCueBit(cue)) != 0; }
// "Prelude", "FrontPassedListener", "Settled" (a log's name for the cue).
FTCORE_API const char* worldWaveCueName(WorldWaveCue cue);

// Why a wave did not start (None: it did).
enum class WorldWaveRefusal : std::uint8_t {
    None,
    BadOrigin,     // a non-finite origin
    BadStartTime,  // a non-finite start time
    BadSpeed,      // fastSpeed or slowSpeed zero, negative or non-finite
    BadMaxRadius,  // maxRadius zero, negative or non-finite
    BadShape,      // another value (prelude, fastRadius, easeTime, the band, insideRamp, collisionDelay, tongueLead)
                   // negative or non-finite, a NaN followSeconds, or followMaxSpeed zero, negative or non-finite
    NotResident,   // the host says what the wave crosses into is not loaded (beginWorldWave's resident)
                   // NotResident refuses only the wave's start (streaming not ready); it is not a WorldTag or WaveClass.
};
// "None", "BadOrigin", ..., "not_resident" (a log's name for the reason).
FTCORE_API const char* worldWaveRefusalName(WorldWaveRefusal refusal);
// The first reason these parameters cannot run a wave, or None.
FTCORE_API WorldWaveRefusal checkWorldWaveParams(const WorldWaveParams& params);

struct WorldWaveState {
    bool running = false;      // begun (beginWorldWave) and not refused; updateWorldWave does not need it
    bool preludeFired = false;
    bool frontFired = false;
    bool settledFired = false;
    bool crossed = false;      // the inner edge has passed the viewer
    bool hasLast = false;
    double crossTime = 0.0;
    double lastTime = 0.0;
    float lastMargin = 0.f;    // (r - w) - d at the last step: the inner edge's lead on the viewer
    bool hasViewer = false;
    WaveVec3 lastViewer;       // the last finite viewer
    // The origin in use: params.origin until a followed point has moved it (updateWorldWave's originNow), then the
    // followed one. Pass it, not params.origin, to classifyWorldWave and to the host's own distances.
    WaveVec3 origin;
    bool originLatched = false;  // the origin holds from here on; cleared only by the next begin
    bool originMoved = false;    // a followed point has moved the origin off params.origin
    float frontSpeed = 0.f;      // m/s: the rate of the shaders' reach (radius + tongueLead * band) at the last step
};

// The origin a wave measures from: the state's once a followed point has moved it, else params.origin (so a state
// never stepped, or stepped only on bad parameters, still gives the right one).
FTCORE_API WaveVec3 worldWaveOrigin(const WorldWaveState& state, const WorldWaveParams& params);

struct WorldWaveStep {
    WorldWaveFrame frame;
    std::uint8_t cues = 0;  // WorldWaveCue bits fired by this step
    double time = 0.0;      // the time this step used (see the time rule above)
};

// Starts a wave on state: a fresh state, running, when the parameters pass checkWorldWaveParams; otherwise the state
// is left not running (its old wave, if any, ended) and the reason is returned. On a running state it starts over from
// zero (the restart rule). `resident`: the host has what the wave crosses into loaded. When it has not, and the
// parameters pass, the answer is NotResident and the state is not touched (a running wave runs on).
FTCORE_API WorldWaveRefusal beginWorldWave(WorldWaveState& state, const WorldWaveParams& params, bool resident = true);

// The radius at tau seconds after the prelude, clamped to [0, maxRadius].
FTCORE_API float worldWaveRadiusAt(const WorldWaveParams& params, float tau);
// The band's width at a radius.
FTCORE_API float worldWaveBandWidth(const WorldWaveParams& params, float radius);
// The frame at time t (on the host's wave clock), without the viewer: cameraInside is 0.
FTCORE_API WorldWaveFrame evaluateWorldWave(const WorldWaveParams& params, double time);
// One step: the frame at time t with the viewer's cameraInside, and the cues that fired. Steps go forward in time (an
// earlier or non-finite time is held at the last step's); a new wave starts from a fresh state (beginWorldWave, or
// WorldWaveState{}).
// originNow: the point the origin follows (see followSeconds), or null. Until the origin latches it moves toward a
// finite originNow by at most followMaxSpeed over the part of the step before the latch; a non-finite one is ignored.
// Null, the step is today's: the origin is params.origin. The state's frontSpeed is the reach's rate at this step, 0
// when the clock is held (the same time as the last step), before the front moves, once it has settled, and on a step
// that returns early (bad parameters or time, a time before the start). Every step seeds the state's origin from
// params.origin until a followed point has moved it.
FTCORE_API WorldWaveStep updateWorldWave(WorldWaveState& state, const WorldWaveParams& params, double time,
                                         const WaveVec3& viewer, const WaveVec3* originNow = nullptr);
// Which side of the front a point is on (see the note above).
FTCORE_API WaveClass classifyWorldWave(const WorldWaveFrame& frame, const WaveVec3& origin, const WaveVec3& point);

// The constants the host gives the wave's shaders for a frame, in their units (cm), from the same state the
// classification uses, so the pixels and the gameplay agree on which world a point is in. The shaders' band runs from
// the inner edge (radius - bandWidth) to the tongues' reach (radius + tongueLead * bandWidth): reachCm is that reach and
// spanCm the whole span, so the tear's tongues can run ahead of the outer edge the cues use.
struct WorldWaveShaderConstants {
    float originCm[3] = {0.f, 0.f, 0.f};
    float front = 0.f;    // WaveFront's value
    float reachCm = 0.f;  // 0 before the front moves
    float spanCm = 0.f;
    float reverse = 0.f;  // 1 for Reverse
    float keepCm[kWaveKeepLights][4] = {};  // xyz centre, w radius (0 off)
    // The reach's rate of change, cm/s: 0 while the clock is held or the front is still (the shaders take at least 1).
    float frontSpeedCm = 0.f;
};
// From the parameters alone: originCm is params.origin and frontSpeedCm 0.
FTCORE_API WorldWaveShaderConstants worldWaveShaderConstants(const WorldWaveParams& params, const WorldWaveFrame& frame);
// After updateWorldWave on `state`: originCm is the state's origin (a followed one too) and frontSpeedCm the state's
// frontSpeed in cm/s; the rest as above.
FTCORE_API WorldWaveShaderConstants worldWaveShaderConstants(const WorldWaveState& state, const WorldWaveParams& params,
                                                             const WorldWaveFrame& frame);
// The shaders' side of a point (metres) from those constants, tongues set aside: inside the inner edge the side the wave
// brings, beyond the reach the side it leaves, the span between them the band (its value (reach - d) / span). Agrees with
// classifyWorldWave everywhere but the tongues' lead ahead of the outer edge, which the shaders draw as band and the
// classification keeps on the side the wave leaves.
// An approximation of FTWaveSecond in Plugins/FTLook/Shaders/Private/Wave/Common.ush, kept by hand: the doctest checks
// only this mirror, not the HLSL.
FTCORE_API WaveClass classifyWorldWaveShader(const WorldWaveShaderConstants& constants, const WaveVec3& point);

// Which world a placed thing belongs to. The values are the ones the materials read (see the host's slot constants).
enum class WorldTag : std::uint8_t {
    Both = 0,     // in both worlds: never cut, collision always on
    OldOnly = 1,  // only in the first world
    NewOnly = 2,  // only in the second world
};

struct WorldTagState {
    bool drawn = true;
    float cutValue = 0.f;  // 0 whole .. 1 cut away; between them only in the band
    bool collisionOn = true;
};

// A tagged thing at a classified point. In the band the cut runs with the share of the band the new world has taken
// (the band value for Forward, 1 - band for Reverse). OldOnly keeps collision until it is on the New side; NewOnly has
// collision only there. (A host flips collision with the delay updateWorldWaveThing adds; this is the instant rule.)
FTCORE_API WorldTagState worldTagState(WorldTag tag, const WaveClass& where, WaveDirection direction);

// One tagged thing's tracked state through a wave. Set pivot, radius and tag; leave the rest as default when the wave
// starts.
struct WorldWaveThing {
    WaveVec3 pivot;                 // metres
    float radius = 0.f;             // the footprint's bounding radius, metres
    WorldTag tag = WorldTag::Both;
    bool collisionKnown = false;    // the first step reports the collision as changed
    bool collisionOn = false;
    bool arrived = false;           // the outer edge has reached the near side (d - radius)
    bool passed = false;            // the outer edge has passed the pivot
    double passTime = 0.0;
    bool held = false;
    bool released = false;          // was held; now cuts in on its own front
    double releaseTime = 0.0;
    bool localPassed = false;
    double localPassTime = 0.0;
    bool localDone = false;
};

struct WorldWaveThingStep {
    // The host shows the thing at all (its shadows, distance field and bounce light too, which a material's clip does
    // not reach): false while held, before the front reaches a thing the wave brings in, and once a thing the wave takes
    // away is wholly behind the band's inner edge (r - w > d + radius). Between those the material's cut draws it.
    bool drawn = true;
    bool localFront = false;        // true: cut on localRadius, not the wave's radius
    float localRadius = 0.f;        // metres from the wave's origin, when localFront
    bool collisionOn = false;
    bool collisionChanged = false;  // the host flips the thing's collision this step
    bool held = false;
};

// One step for a tracked thing, after updateWorldWave for the same time. pawnInFootprint: a lead or the player overlaps
// the thing's footprint now. It measures from `origin`: the state's overload passes the state's origin in use (a
// followed one too, as the shader constants and the cues use); the overload without one passes params.origin.
FTCORE_API WorldWaveThingStep updateWorldWaveThing(WorldWaveThing& thing, const WorldWaveParams& params,
                                                   const WaveVec3& origin, const WorldWaveFrame& frame, double time,
                                                   bool pawnInFootprint);
FTCORE_API WorldWaveThingStep updateWorldWaveThing(WorldWaveThing& thing, const WorldWaveState& state,
                                                   const WorldWaveParams& params, const WorldWaveFrame& frame,
                                                   double time, bool pawnInFootprint);
FTCORE_API WorldWaveThingStep updateWorldWaveThing(WorldWaveThing& thing, const WorldWaveParams& params,
                                                   const WorldWaveFrame& frame, double time, bool pawnInFootprint);

} // namespace ftcore
