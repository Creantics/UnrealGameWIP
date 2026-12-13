#pragma once

// The party following its lead on the field: a trail of the lead's ground positions, and the point
// a given distance behind the lead along it.
//
//   ftcore::PartyTrail trail;
//   trail.reset(leadPos, leadFacing, 2 * PartyTrail::kFollowerSpacing);   // at spawn
//   trail.push(leadPos);                                                  // every frame
//   follower i stands at trail.pointBehind((i + 1) * PartyTrail::kFollowerSpacing);
//
// A follower is placed, not steered: it is the point that far behind along the path the lead
// walked, so it moves exactly when and as fast as the lead did and can't fall further behind.
// The trail is sampled by distance, not time, so a long frame (a fast-forwarded run) still gives
// a path with the corners in it. Positions are metres on the ground plane. Fixed capacity: nothing
// here allocates.
//
// The lead's turns and jumps ride the trail too: markTurn or markJump where the lead begins one, and
// each follower, as its point reaches that spot, gets it from turnsReached or jumpsReached and plays
// the same there. Each sample also keeps the lead's speed as it passed, for PartySlot.
//
// PartySlot is one follower's place in the party, moving along the trail on its own: it keeps about
// `spacing` behind where the lead was a beat (`delay`) ago and `side` metres to one side of the path,
// so it sets off, slows and stops a beat after the lead (and with the lead's acceleration), goes no faster through a stretch than
// the lead did there (plus a bounded catch-up), and never comes nearer the lead than `minGap`: where
// the path doubles back past the lead it holds its place on the path, and a lead coming back past
// it pushes it aside, without either stopping it.

#include "ftcore/Api.h"
#include "ftcore/Explore.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace ftcore {

class PartyTrail {
public:
    static constexpr std::size_t kCapacity = 64;   // samples kept; older ones fall off
    static constexpr float kSampleSpacing = 0.25f; // metres between samples
    static constexpr float kFollowerSpacing = 1.6f; // metres between party members along the trail
    static constexpr std::size_t kMaxFollowers = 3;
    static constexpr std::size_t kTurns = 8; // turns kept; older ones fall off

    // Starts over at `lead`, with a straight trail of `seedLength` metres behind it, opposite
    // `facing` (+x when the facing is zero), so followers start in a line rather than on the lead.
    FTCORE_API void reset(Vec2 lead, Vec2 facing, float seedLength);
    // The lead's new position and ground speed (m/s; below 0 unknown). A move longer than the whole
    // trail starts it over, facing the move.
    FTCORE_API void push(Vec2 lead, float speed = -1.f);

    // The point `arc` metres behind the lead along the trail (on its segments, not at a sample).
    // Past the end of the trail: its oldest point. Zero or less: the lead.
    FTCORE_API Vec2 pointBehind(float arc) const;
    // Metres from the lead back to the oldest point.
    FTCORE_API float length() const;
    // How far the lead has come along the trail (metres, from wherever it began; it goes on counting
    // through a reset). A point `arc` behind the lead is at odometer() - arc.
    FTCORE_API float odometer() const;

    // The lead begins a turn by `delta` degrees where it is now. A reset forgets the turns marked.
    FTCORE_API void markTurn(float delta);
    // The turns the point `arc` behind the lead has reached since `next` (0 at first; the call moves
    // it past them): their degrees summed, 0 when none.
    FTCORE_API float turnsReached(float arc, std::uint32_t& next) const;
    // The lead jumps where it is now; jumpsReached counts those the point `arc` behind has reached
    // since `next`, as turnsReached does.
    FTCORE_API void markJump();
    FTCORE_API int jumpsReached(float arc, std::uint32_t& next) const;
    // The lead's speed as it passed the point `arc` behind it (m/s), below 0 where unknown (the
    // seeded trail, or pushes without a speed).
    FTCORE_API float speedBehind(float arc) const;
    // How far behind the lead along the trail its point nearest `p` is (metres; 0 at the lead).
    FTCORE_API float arcNearest(Vec2 p) const;

    Vec2 lead() const { return lead_; }
    std::size_t samples() const { return count_; }

private:
    // Sample k back from the newest (0 = newest).
    Vec2 sample(std::size_t k) const { return ring_[(newest_ + kCapacity - k) % kCapacity]; }
    float sampleSpeed(std::size_t k) const { return speed_[(newest_ + kCapacity - k) % kCapacity]; }
    void add(Vec2 p, float speed);

    std::array<Vec2, kCapacity> ring_{};
    std::array<float, kCapacity> speed_{};
    std::size_t newest_ = 0;
    std::size_t count_ = 0;
    std::uint32_t laid_ = 0; // samples added in all
    Vec2 lead_;

    struct Turn {
        float at = 0.f; // the odometer where it began
        float delta = 0.f;
    };
    std::array<Turn, kTurns> turns_{};
    std::uint32_t turnCount_ = 0; // turns marked in all
    std::uint32_t turnBase_ = 0;  // the first still on this trail (after the last reset)
    static constexpr std::size_t kJumps = 4;
    std::array<float, kJumps> jumps_{}; // the odometer at each
    std::uint32_t jumpCount_ = 0;
    std::uint32_t jumpBase_ = 0;
    float leadSpeed_ = -1.f;
};

struct PartySlotTuning {
    float spacing = 1.2f;    // metres behind where the lead was `delay` ago, along the trail (about
                             // spacing + speed * delay behind the lead itself)
    float side = 1.0f;       // metres to the side of the path (+ right of the way it goes, - left)
    float minGap = 1.0f;     // never nearer the lead than this (metres, straight line)
    float minArc = 0.9f;     // nor nearer along the trail
    float delay = 0.2f;      // seconds: it keeps its place behind the lead as it was this long ago (a beat
                             // behind on starts and stops)...
    float react = 0.25f;     // ...and eases toward the lead's speed then this slowly
    float gain = 1.2f;       // 1/s: how hard it closes a gap that has opened...
    float slack = 0.15f;     // ...past this (metres), so the lead gets a step ahead before it reacts
    float settle = 4.f;      // m/s^2: the braking it plans for, coming into its place behind a standing lead
    float accel = 10.f;      // m/s^2, speeding up
    float decel = 10.f;      // m/s^2, braking
    float catchUp = 0.15f;   // through a stretch, at most this share faster than the lead went there...
    float catchUpMin = 0.6f; // ...plus this (m/s), so a stretch the lead crept along doesn't stall it
    float maxSpeed = 9.f;    // m/s
    float sideTime = 0.35f;  // seconds: how fast the side offset swings round as the path bends
    float rejoin = 2.f;      // m/s: how fast it walks back to its place from where resetAt found it standing
};

class PartySlot {
public:
    // Puts it `tuning().spacing` behind the trail's lead, standing.
    FTCORE_API void reset(const PartyTrail& trail);
    // Puts it standing at `standing` (left there by something else, a cutscene say): on the trail at the point
    // nearest it, and the rest of the way to its side of the path it walks off at `rejoin`, easing in, so it
    // takes up the trail from where it stands without a jump.
    FTCORE_API void resetAt(const PartyTrail& trail, Vec2 standing);
    // One frame: the lead's ground speed now (m/s), the frame time, and while the lead is braking to a
    // stand, how far it has left to go (metres; below 0 when it isn't). Hearing that a beat later, the
    // follower plans its own stop to stand `spacing` behind where the lead will.
    FTCORE_API void step(const PartyTrail& trail, float leadSpeed, float dt, float leadStop = -1.f);

    Vec2 position() const { return pos_; }
    // Metres behind the lead along the trail (for turnsReached and jumpsReached).
    float arc() const { return arc_; }
    float speed() const { return speed_; }
    // Where its speed is heading, for the animation's starts and stops: the speed it is
    // speeding up or easing toward (m/s), or 0 when it is coming to a stand, with the
    // distance it will take (metres; -1 while it isn't stopping).
    float wantSpeed() const { return want_ > kStanding ? want_ : 0.f; }
    FTCORE_API float stopDistance() const;
    PartySlotTuning& tuning() { return tuning_; }

private:
    Vec2 sideOffset(const PartyTrail& trail, float arc) const;
    // The lead's odometer and speed `delay` seconds ago, from the samples kept.
    struct Heard {
        float odometer = 0.f;
        float speed = 0.f;
        float stop = -1.f;
    };
    Heard heard(float odometer, float leadSpeed, float leadStop, float dt);

    PartySlotTuning tuning_;
    float at_ = 0.f;  // its own odometer reading along the trail
    float arc_ = 0.f;
    float speed_ = 0.f;
    float leadLag_ = 0.f;
    float want_ = 0.f;
    static constexpr float kStanding = 0.05f; // m/s
    static constexpr std::size_t kHeard = 32; // lead speeds kept for the delay
    std::array<float, kHeard> heardSpeed_{};
    std::array<float, kHeard> heardOdo_{};
    std::array<float, kHeard> heardStop_{};
    std::array<float, kHeard> heardAt_{};
    std::size_t heardNewest_ = 0;
    std::size_t heardCount_ = 0;
    float clock_ = 0.f;
    float heardMark_ = 0.f; // when the newest sample began
    bool stopping_ = false;  // coming to a stand where it planned...
    float stopDecel_ = 0.f;  // ...at this braking (m/s^2)...
    float stopRoom_ = 0.f;   // ...this far on
    Vec2 offset_;
    Vec2 stray_; // how far it stands off its place (resetAt), still to walk off
    Vec2 pos_;
};

// A follower let go off its place on the move (by a traversal that carried it, or held short of a face it may yet catch)
// easing back onto it. It closes the gap with a time constant, no faster than a walk back; ahead of its place the way it
// was going, it waits for its place to come on rather than going back over what it went over; and the rate it closes at
// (its velocity less its place's) changes no faster than a person speeds up or brakes, so a body let go at a clip's exit
// speed goes on from that speed rather than jumping to its place's pace plus its way back. Near its place it closes no
// slower than a body braking gently to a stop on it would, so it gets there rather than creeping ever closer.
struct PartyStrayTuning {
    float time = 0.4f;  // seconds: the gap's time constant...
    float speed = 2.f;  // ...closing it no faster than this (m/s)
    float wait = 3.f;   // metres: ahead of its place within this, it waits for it
    float accel = 10.f; // m/s^2: the most its rate changes by in a second, about the lead's own speeding up and braking;
                        // 0 or less: no limit, the rate goes to the gap's at once (and `land` is not used)
    float land = 0.25f; // m/s^2: it closes no slower than a body braking this hard to stop on its place (from about 8 cm
                        // off, by default); 0 or less: by the time constant all the way
    float maxRate = 8.f; // m/s: the fastest its rate back ever is, about a sprint, whatever it was let go with or eased to;
                         // 0 or less: no cap
};

// One frame of it: `stray` (from its place to the body, metres) and `rate` (how fast that changes, m/s) are updated;
// `from` is where the body was last frame, from its place now, and `way` the way it was going when let go (unit). Back
// on its place (within a hundredth of a millimetre and slower than 0.1 m/s; with no limit on its rate, within a
// centimetre), both are zero, and there they stay.
FTCORE_API void easeStray(Vec2& stray, Vec2& rate, Vec2 from, Vec2 way, float dt, const PartyStrayTuning& tuning = {});

// Whether a follower walks the lead's own path instead of its slot: its slot inside something solid (a wall, a rock)
// while the path at its place is clear puts it on the path; it goes back to its slot only once the slot has been clear
// for `clearHold` seconds together, so a slot that grazes a solid frame by frame doesn't flip it back and forth. On the
// path it eases there (easeStray, toward the path point), never jumps.
struct PartyPathTuning {
    float clearHold = 0.3f; // seconds the slot is clear before it goes back onto it
};

class PartyPathChoice {
public:
    // One frame: `slotSolid` its slot tests inside something solid, `pathClear` the lead's path at its place doesn't.
    // True while it is on the path.
    FTCORE_API bool step(bool slotSolid, bool pathClear, float dt, const PartyPathTuning& tuning = {});
    bool onPath() const { return on_; }
    void reset() {
        on_ = false;
        clearFor_ = 0.f;
    }

private:
    bool on_ = false;
    float clearFor_ = 0.f; // how long its slot has been clear, on the path
};

} // namespace ftcore
