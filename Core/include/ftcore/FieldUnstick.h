#pragma once

// Getting the lead out of places it can't walk out of: a slope too steep to stand on and a wedge (a wall against a
// steep bank) it falls into and can't leave.
//
// Each host frame: where the body is and what it stands on. On a slope steeper than the walkable limit the lead
// slides down it (sliding(), slideDir(): the host pushes the body downhill at slideSpeed and may still jump). While on
// walkable ground the position goes into a small ring of recent safe points, one every ringSpacing metres. Two
// rescues step the lead back to a safe point (the newest one at least backoff metres away, else the oldest): no
// walkable ground and under stuckMove metres of net movement (height counted) for stuckTime seconds, or falling (in
// the air, not on any ground) for longer than fallTime. A rescue fades the screen for fadeTime seconds (fade()).

#include "ftcore/Api.h"
#include "ftcore/ArenaFight.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace ftcore {

struct UnstickRules {
    float walkableZ = 0.7071f; // a floor's normal z (cos of the slope) at or over which it is walkable (45 degrees)
    float slideSpeed = 4.f;    // m/s down a too-steep slope
    float stuckTime = 1.5f;
    float stuckMove = 0.5f;
    float fallTime = 4.f;
    float ringSpacing = 1.f;
    float backoff = 1.5f;
    float fadeTime = 0.35f;
    float slideAccel = 8.f;    // 1/s, how fast the slide's pace is reached (share of the shortfall per second)
    float teleportJump = 3.f;  // m moved in one frame that counts as a teleport: the ring starts over
    // The perch rule (OR:72392): a safe point is kept only if a line straight down from the body's axis meets walkable
    // ground within axisDropMax m under the feet, so a body perched on a lip with its axis past the edge never enters
    // the ring. 0 turns the rule off. Not read from unstick.json: the host sets it from the body's own step height, so
    // there is one copy of that figure, the movement's.
    float axisDropMax = 0.f;
};

// Reads Data/Movement/unstick.json (the tunables above by name; axisDropMax is not one of them). Absent keys keep
// `out`'s values; false and `out` unchanged on a parse error, an unknown key or a value out of range.
FTCORE_API bool importUnstickRules(std::string_view json, UnstickRules& out, std::string* error = nullptr);

struct UnstickPoint {
    Vec2 at;
    float z = 0.f;
};

class FTCORE_API FieldUnstick {
public:
    static constexpr std::uint8_t kRing = 8;

    void setRules(const UnstickRules& r) { rules_ = r; }
    const UnstickRules& rules() const { return rules_; }
    // Forgets the ring and the timers (a teleport the host made, a map change).
    void reset();

    // One frame. onGround: the body touches some floor (walking or resting on a slope); floorNormal: that floor's
    // normal (x, y on the ground, z up; unit); inAir: the body is falling or jumping. Returns true on the frame a
    // rescue fires; rescueTo() is then where to put the feet.
    // floorWalkable: the host's own verdict on the floor (1 walkable, 0 not, -1 none: the normal decides). A floor the
    // host calls unwalkable stays so whatever its normal (a ledge's lip can show an upward normal). dt <= 0 changes
    // nothing. A move over teleportJump in one frame starts the ring over.
    // axisDrop: how far (m) under the feet a line straight down from the axis met walkable ground; negative when the
    // host did not measure it this frame, a large value when the line met none. With axisDropMax over 0 a walkable
    // frame enters the ring only with 0 <= axisDrop <= axisDropMax (it still counts as safe ground for the timers).
    bool tick(float dt, Vec2 at, float z, bool onGround, Vec2 floorNormalXY, float floorNormalZ, bool inAir,
              int floorWalkable = -1, float axisDrop = -1.f);
    // True when a walkable frame at (at, z) would add a ring point (it is ringSpacing from the newest one, or the
    // ring is empty): the host measures axisDrop only then, so the line runs about once a metre, not every frame.
    bool pushDue(Vec2 at, float z) const;
    // Every point the ring has taken since the start (never reset), the newest one and the drop it was kept with
    // (negative with the rule off): the host's switched print of each push.
    std::uint32_t pushCount() const { return pushes_; }
    const UnstickPoint& newestPoint() const { return ring_[(head_ + kRing - 1) % kRing]; }
    float newestDrop() const { return newestDrop_; }
    // Walkable frames whose due point the perch rule refused, since the start (never reset).
    std::uint32_t perchRefusals() const { return refusals_; }
    // While sliding: the ground velocity (m/s) pushed downhill toward slideSpeed by slideAccel; otherwise `vel`.
    Vec2 slideVelocity(Vec2 vel, float dt) const;

    // Sliding down a too-steep floor this frame, and the downhill way (unit on the ground).
    bool sliding() const { return sliding_; }
    Vec2 slideDir() const { return slideDir_; }
    const UnstickPoint& rescueTo() const { return rescueTo_; }
    // 1 at the rescue, fading to 0 over fadeTime: the host's screen fade.
    float fade() const { return fadeLeft_ > 0.f && rules_.fadeTime > 0.f ? fadeLeft_ / rules_.fadeTime : 0.f; }
    std::uint8_t safeCount() const { return count_; }
    // Seconds without walkable ground and seconds in the air, as counted now.
    float stuckFor() const { return stuckFor_; }
    float fallingFor() const { return fallFor_; }

private:
    void push(Vec2 at, float z, float axisDrop);
    bool rescue(Vec2 at);

    UnstickRules rules_{};
    UnstickPoint ring_[kRing] = {};
    std::uint8_t head_ = 0; // the next slot
    std::uint8_t count_ = 0;
    float stuckFor_ = 0.f;
    float fallFor_ = 0.f;
    Vec2 anchor_{};
    float anchorZ_ = 0.f;
    bool anchored_ = false;
    bool sliding_ = false;
    Vec2 slideDir_{};
    UnstickPoint rescueTo_{};
    float fadeLeft_ = 0.f;
    Vec2 lastAt_{};
    float lastZ_ = 0.f;
    bool hasLast_ = false;
    std::uint32_t pushes_ = 0;
    std::uint32_t refusals_ = 0;
    float newestDrop_ = -1.f;
};

} // namespace ftcore
