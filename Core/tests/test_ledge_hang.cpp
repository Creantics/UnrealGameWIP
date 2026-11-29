#include "ftcore/LedgeHang.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

using namespace ftcore;

namespace {

constexpr float kStep = 1.f / 60.f;

void run(const LedgeHang& l, LedgeState& s, const LedgeInput& in, float seconds) {
    for (float t = 0.f; t < seconds - 1e-4f; t += kStep) l.step(s, in, kStep);
}

LedgeInput stickAt(float off, float push = 1.f) {
    LedgeInput in;
    in.stick = push;
    in.stickOff = off;
    return in;
}

// Drop to hang on, with placeholder figures (not tuned: hangReach is the lower clip's, which isn't made yet).
constexpr float kPlaceholderHangReach = 60.f;
constexpr float kPlaceholderMaxDrop = 150.f;  // as traversal.maxDrop in movement.json
constexpr float kPlaceholderRollDrop = 250.f; // as landing.rollDrop in movement.json

LedgeHang fromTopOn() {
    LedgeHang l;
    LedgeTuning t;
    t.fromTop = 1.f;
    t.hangReach = kPlaceholderHangReach;
    l.setTuning(t);
    return l;
}

// A walk off the top that lowers into a hang: every condition just inside its bound.
LedgeTopInput walkOff() {
    LedgeTopInput in;
    in.edgeDrop = 150.5f;
    in.lip = true;
    in.speed = 150.f;
    in.crouchHeld = true;
    in.stick = 0.5f;
    in.stickOff = 50.f;
    return in;
}

} // namespace

TEST_CASE("At the catch a body hangs, unless it holds jump and pushes into the face (or hanging is off)") {
    LedgeHang l;
    LedgeState s;
    CHECK(l.canCatch(s));
    CHECK(l.reach(s, LedgeInput{}) == LedgePhase::Hanging);
    CHECK_FALSE(s.through);
    CHECK_FALSE(l.canCatch(s)); // on one already

    LedgeInput held = stickAt(10.f);
    held.jumpHeld = true;
    LedgeState t;
    CHECK(l.reach(t, held) == LedgePhase::Climbing);
    CHECK(t.through);
    // Jump held with no direction, or a direction without jump: it hangs.
    LedgeInput noStick;
    noStick.jumpHeld = true;
    CHECK(l.reach(t, noStick) == LedgePhase::Hanging);
    CHECK(l.reach(t, stickAt(0.f)) == LedgePhase::Hanging);

    LedgeTuning off;
    off.hang = 0.f;
    l.setTuning(off);
    CHECK(l.reach(t, LedgeInput{}) == LedgePhase::Climbing);
    CHECK(t.through);
}

TEST_CASE("A hang climbs on a jump press or the stick into the face, once it has hung minHang") {
    LedgeHang l;
    LedgeState s;
    l.reach(s, LedgeInput{});
    LedgeInput jump;
    jump.jumpPressed = true;
    l.step(s, jump, kStep); // too soon: ignored
    CHECK(s.phase == LedgePhase::Hanging);
    run(l, s, LedgeInput{}, 1.f); // it hangs as long as nothing is asked
    CHECK(s.phase == LedgePhase::Hanging);
    l.step(s, jump, kStep);
    CHECK(s.phase == LedgePhase::Climbing);
    run(l, s, jump, 0.5f);
    CHECK(s.phase == LedgePhase::Climbing); // it climbs on until the host says the clip is done
    l.finish(s);
    CHECK(s.phase == LedgePhase::None);
    CHECK(l.canCatch(s)); // no regrab after a climb

    // The stick: within intoFace of the way in, and pushed far enough.
    LedgeState t;
    l.reach(t, LedgeInput{});
    run(l, t, LedgeInput{}, 0.25f);
    l.step(t, stickAt(60.f), kStep); // too far off the way in
    CHECK(t.phase == LedgePhase::Hanging);
    l.step(t, stickAt(-20.f, 0.3f), kStep); // not pushed far enough
    CHECK(t.phase == LedgePhase::Hanging);
    l.step(t, stickAt(-45.f), kStep);
    CHECK(t.phase == LedgePhase::Climbing);
}

TEST_CASE("A hang drops on a crouch press or the stick pulled away, and no ledge is caught for regrab after") {
    LedgeHang l;
    LedgeState s;
    l.reach(s, LedgeInput{});
    run(l, s, LedgeInput{}, 0.25f);
    l.step(s, stickAt(90.f), kStep); // sideways: neither in nor away
    CHECK(s.phase == LedgePhase::Hanging);
    l.step(s, stickAt(150.f), kStep);
    CHECK(s.phase == LedgePhase::Dropping); // seen once by the host...
    CHECK_FALSE(l.canCatch(s));
    l.step(s, LedgeInput{}, kStep);
    CHECK(s.phase == LedgePhase::None); // ...and handed back the next step
    CHECK_FALSE(l.canCatch(s));
    run(l, s, LedgeInput{}, 0.45f);
    CHECK_FALSE(l.canCatch(s));
    run(l, s, LedgeInput{}, 0.06f);
    CHECK(l.canCatch(s));

    // Crouch drops; asked with a climb in the same step, the drop wins.
    LedgeState t;
    l.reach(t, LedgeInput{});
    run(l, t, LedgeInput{}, 0.25f);
    LedgeInput both = stickAt(0.f);
    both.jumpPressed = true;
    both.dropPressed = true;
    l.step(t, both, kStep);
    CHECK(t.phase == LedgePhase::Dropping);
    CHECK(t.regrab == doctest::Approx(0.5f));
}

TEST_CASE("Drop to hang: a slow walk off the top, crouch held, the stick out over the edge, lowers into a hang") {
    const LedgeHang l = fromTopOn();
    LedgeState s;
    CHECK(l.canDropToHang(s, walkOff(), kPlaceholderMaxDrop));
    // Each condition just past its bound.
    LedgeTopInput in = walkOff();
    in.edgeDrop = kPlaceholderMaxDrop; // at maxDrop a step down is the move
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in = walkOff();
    in.lip = false;
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in = walkOff();
    in.crouchHeld = false;
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in = walkOff();
    in.speed = 150.5f;
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in = walkOff();
    in.stick = 0.49f;
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in = walkOff();
    in.stickOff = 50.5f;
    CHECK_FALSE(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    in.stickOff = -50.f; // either side of the way out
    CHECK(l.canDropToHang(s, in, kPlaceholderMaxDrop));
    // Off: fromTop 0 (the shipped value), or no hangReach given.
    LedgeHang off;
    CHECK_FALSE(off.canDropToHang(s, walkOff(), kPlaceholderMaxDrop));
    LedgeTuning noReach;
    noReach.fromTop = 1.f;
    off.setTuning(noReach);
    CHECK_FALSE(off.canDropToHang(s, walkOff(), kPlaceholderMaxDrop));
    LedgeTuning reachOnly; // a hangReach given, but fromTop 0: still off
    reachOnly.hangReach = kPlaceholderHangReach;
    off.setTuning(reachOnly);
    CHECK_FALSE(off.canDropToHang(s, walkOff(), kPlaceholderMaxDrop));
    // Not while on a ledge, nor while the regrab runs.
    LedgeState on;
    l.hangFromTop(on);
    CHECK_FALSE(l.canDropToHang(on, walkOff(), kPlaceholderMaxDrop));
    LedgeState after;
    after.regrab = 0.1f;
    CHECK_FALSE(l.canDropToHang(after, walkOff(), kPlaceholderMaxDrop));
}

TEST_CASE("Drop to hang: from the top it hangs, then climbs or drops by a caught ledge's rules") {
    const LedgeHang l = fromTopOn();
    LedgeState s;
    s.through = true;
    l.hangFromTop(s);
    CHECK(s.phase == LedgePhase::Hanging);
    CHECK_FALSE(s.through);
    CHECK(s.time == 0.f);
    LedgeInput jump;
    jump.jumpPressed = true;
    l.step(s, jump, kStep); // too soon: ignored
    CHECK(s.phase == LedgePhase::Hanging);
    run(l, s, LedgeInput{}, 0.25f);
    l.step(s, jump, kStep);
    CHECK(s.phase == LedgePhase::Climbing);
    l.finish(s);
    CHECK(s.phase == LedgePhase::None);

    LedgeState t;
    l.hangFromTop(t);
    run(l, t, LedgeInput{}, 0.25f);
    LedgeInput crouch;
    crouch.dropPressed = true;
    l.step(t, crouch, kStep);
    CHECK(t.phase == LedgePhase::Dropping);
    CHECK(t.regrab == doctest::Approx(0.5f));
}

TEST_CASE("Drop to hang: the stick held out from the walk off doesn't drop it until it has gone neutral once") {
    const LedgeHang l = fromTopOn();
    LedgeState s;
    l.hangFromTop(s);
    const LedgeInput out = stickAt(180.f); // away from the face: the way the walk off pushed it
    run(l, s, out, 1.f);
    CHECK(s.phase == LedgePhase::Hanging); // held all along: no drop
    CHECK(s.rearm);
    l.step(s, stickAt(180.f, 0.5f), kStep); // at stickShare it is still out: not rearmed, no drop
    CHECK(s.phase == LedgePhase::Hanging);
    CHECK(s.rearm);
    l.step(s, stickAt(180.f, 0.49f), kStep); // under stickShare: rearmed
    CHECK_FALSE(s.rearm);
    CHECK(s.phase == LedgePhase::Hanging);
    l.step(s, out, kStep);
    CHECK(s.phase == LedgePhase::Dropping);
    // Gone neutral during minHang counts too; then away drops once minHang is past.
    LedgeState t;
    l.hangFromTop(t);
    l.step(t, LedgeInput{}, kStep);
    CHECK_FALSE(t.rearm);
    run(l, t, out, 0.25f);
    CHECK(t.phase == LedgePhase::None); // dropped after minHang, then handed back
    CHECK_FALSE(l.canCatch(t));
    // A crouch press drops at once, rearm or not.
    LedgeState u;
    l.hangFromTop(u);
    run(l, u, out, 0.25f);
    LedgeInput crouchOut = out;
    crouchOut.dropPressed = true;
    l.step(u, crouchOut, kStep);
    CHECK(u.phase == LedgePhase::Dropping);
    // A caught ledge doesn't rearm: away drops once minHang is past.
    LedgeState v;
    v.rearm = true;
    l.reach(v, LedgeInput{});
    CHECK_FALSE(v.rearm);
    run(l, v, LedgeInput{}, 0.25f);
    l.step(v, out, kStep);
    CHECK(v.phase == LedgePhase::Dropping);
}

TEST_CASE("Drop to hang: letting go is safe when the drop less hangReach is at most rollDrop (placeholder figures)") {
    const LedgeHang l = fromTopOn();
    const float atBound = kPlaceholderRollDrop + kPlaceholderHangReach; // 310 cm
    CHECK(l.safeFromHang(atBound - 1.f, kPlaceholderRollDrop));
    CHECK(l.safeFromHang(atBound, kPlaceholderRollDrop));
    CHECK_FALSE(l.safeFromHang(atBound + 1.f, kPlaceholderRollDrop));
    // No hangReach given: never safe.
    LedgeHang none;
    CHECK_FALSE(none.safeFromHang(0.f, kPlaceholderRollDrop));
}

TEST_CASE("Hanging doesn't allocate") {
    LedgeHang l;
    LedgeState s;
    const auto before = ftcore_test::allocStats().count;
    for (int i = 0; i < 3000; ++i) {
        LedgeInput in = stickAt(static_cast<float>(i % 360) - 180.f, (i % 7) / 6.f);
        in.jumpPressed = i % 11 == 0;
        in.dropPressed = i % 13 == 0;
        in.jumpHeld = i % 2 == 0;
        if (l.canCatch(s)) l.reach(s, in);
        l.step(s, in, kStep);
        if (s.phase == LedgePhase::Climbing && s.time > 0.5f) l.finish(s);
    }
    const LedgeHang top = fromTopOn();
    LedgeState d;
    for (int i = 0; i < 3000; ++i) {
        LedgeTopInput walk = walkOff();
        walk.stickOff = static_cast<float>(i % 120) - 60.f;
        LedgeInput in = stickAt(static_cast<float>(i % 360) - 180.f, (i % 7) / 6.f);
        in.dropPressed = i % 13 == 0;
        if (top.canDropToHang(d, walk, kPlaceholderMaxDrop)) top.hangFromTop(d);
        top.step(d, in, kStep);
        (void)top.safeFromHang(static_cast<float>(i % 400), kPlaceholderRollDrop);
        if (d.phase == LedgePhase::Climbing && d.time > 0.5f) top.finish(d);
    }
    CHECK(ftcore_test::allocStats().count == before);
}
