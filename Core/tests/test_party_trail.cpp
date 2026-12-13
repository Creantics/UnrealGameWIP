#include "ftcore/PartyTrail.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>

using namespace ftcore;

namespace {

float strayLen(Vec2 v) { return std::sqrt(v.x * v.x + v.y * v.y); }

float dist(Vec2 a, Vec2 b) { return std::hypot(b.x - a.x, b.y - a.y); }

// Walks the lead from `from` to `to` in steps of `step` metres, pushing each position.
void walk(PartyTrail& t, Vec2 from, Vec2 to, float step) {
    const float d = dist(from, to);
    const int n = static_cast<int>(std::ceil(d / step));
    for (int i = 1; i <= n; ++i) {
        const float f = static_cast<float>(i) / static_cast<float>(n);
        t.push({from.x + (to.x - from.x) * f, from.y + (to.y - from.y) * f});
    }
}

} // namespace

TEST_CASE("party trail: reset seeds a straight line behind the lead's facing") {
    PartyTrail t;
    t.reset({2.f, 3.f}, {0.f, 2.f}, 3.2f);
    CHECK(t.length() == doctest::Approx(3.25f)); // rounded up to whole samples
    const Vec2 p = t.pointBehind(1.6f);
    CHECK(p.x == doctest::Approx(2.f));
    CHECK(p.y == doctest::Approx(1.4f));
    CHECK(t.pointBehind(0.f).y == doctest::Approx(3.f));

    t.reset({0.f, 0.f}, {}, 1.f); // no facing: behind along -x
    CHECK(t.pointBehind(1.f).x == doctest::Approx(-1.f));
}

TEST_CASE("party trail: a straight walk keeps the followers at exact spacing") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 2.f * PartyTrail::kFollowerSpacing);
    walk(t, {0.f, 0.f}, {10.f, 0.f}, 0.07f);
    for (int i = 1; i <= 2; ++i) {
        const Vec2 p = t.pointBehind(static_cast<float>(i) * PartyTrail::kFollowerSpacing);
        CHECK(p.x == doctest::Approx(10.f - static_cast<float>(i) * PartyTrail::kFollowerSpacing).epsilon(0.001));
        CHECK(p.y == doctest::Approx(0.f));
    }
}

TEST_CASE("party trail: after a turn the follower stays on the path, not on the chord") {
    for (const float step : {0.05f, 0.4f, 1.3f}) { // small frames and long, fast-forwarded ones
        PartyTrail t;
        t.reset({0.f, 0.f}, {1.f, 0.f}, 0.f);
        walk(t, {0.f, 0.f}, {5.f, 0.f}, step);
        walk(t, {5.f, 0.f}, {5.f, 3.f}, step);
        const Vec2 p = t.pointBehind(4.f); // 3 m back to the corner, 1 m more along the first leg
        CHECK(dist(p, {4.f, 0.f}) < PartyTrail::kSampleSpacing);
        CHECK(dist(t.pointBehind(1.f), {5.f, 2.f}) < 0.05f);
    }
}

TEST_CASE("party trail: a short trail answers with its oldest point") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 0.f);
    t.push({0.6f, 0.f});
    CHECK(t.length() == doctest::Approx(0.6f));
    const Vec2 p = t.pointBehind(3.f);
    CHECK(p.x == doctest::Approx(0.f));
    CHECK(p.y == doctest::Approx(0.f));
    t.push({0.6f, 0.f}); // standing still changes nothing
    CHECK(t.pointBehind(0.5f).x == doctest::Approx(0.1f));
}

TEST_CASE("party trail: the ring keeps the newest samples when it overflows") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 0.f);
    walk(t, {0.f, 0.f}, {40.f, 0.f}, 0.1f); // 160 samples into 64
    CHECK(t.samples() == PartyTrail::kCapacity);
    const float kept = static_cast<float>(PartyTrail::kCapacity - 1u) * PartyTrail::kSampleSpacing;
    CHECK(t.length() <= kept + PartyTrail::kSampleSpacing);
    CHECK(t.length() >= kept);
    CHECK(t.pointBehind(3.2f).x == doctest::Approx(36.8f).epsilon(0.001));
    CHECK(t.pointBehind(1000.f).x == doctest::Approx(40.f - t.length()).epsilon(0.001));
}

TEST_CASE("party trail: a jump longer than the trail starts it over, facing the jump") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 2.f);
    t.push({0.f, 50.f});
    CHECK(t.lead().y == doctest::Approx(50.f));
    CHECK(t.length() == doctest::Approx(0.f));
    t.push({0.f, 51.f});
    CHECK(t.pointBehind(1.f).y == doctest::Approx(50.f));

    PartyTrail fresh; // never reset: the first push starts it
    fresh.push({3.f, 4.f});
    CHECK(fresh.pointBehind(2.f).x == doctest::Approx(3.f));
}

TEST_CASE("party trail: the odometer counts the lead's way along the trail") {
    PartyTrail t;
    CHECK(t.odometer() == doctest::Approx(0.f));
    t.reset({0.f, 0.f}, {1.f, 0.f}, 1.f);
    const float start = t.odometer();
    walk(t, {0.f, 0.f}, {3.f, 0.f}, 0.07f);
    walk(t, {3.f, 0.f}, {3.f, 2.f}, 0.4f);
    CHECK(t.odometer() - start == doctest::Approx(5.f).epsilon(0.02)); // the corner is cut by at most a sample
    // A point behind the lead is where the lead was when the odometer read that much less.
    CHECK(dist(t.pointBehind(1.f), {3.f, 1.f}) < 0.05f);
}

TEST_CASE("party trail: each follower reaches a turn where the lead began it") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 2.f * PartyTrail::kFollowerSpacing);
    std::uint32_t first = 0, second = 0;
    const float a1 = PartyTrail::kFollowerSpacing, a2 = 2.f * PartyTrail::kFollowerSpacing;
    CHECK(t.turnsReached(a1, first) == 0.f);
    walk(t, {0.f, 0.f}, {4.f, 0.f}, 0.05f);
    t.markTurn(90.f); // at x = 4
    Vec2 lead{4.f, 0.f};
    float got1 = 0.f, got2 = 0.f, at1 = -1.f, at2 = -1.f;
    for (int i = 0; i < 120; ++i) {
        const Vec2 next{lead.x, lead.y + 0.05f};
        t.push(next);
        lead = next;
        const float d1 = t.turnsReached(a1, first), d2 = t.turnsReached(a2, second);
        if (d1 != 0.f) { got1 = d1; at1 = lead.y; }
        if (d2 != 0.f) { got2 = d2; at2 = lead.y; }
    }
    CHECK(got1 == 90.f);
    CHECK(got2 == 90.f);
    // Each reaches it once, when the lead is its spacing past the turn (to within a frame's step).
    CHECK(at1 == doctest::Approx(a1).epsilon(0.05));
    CHECK(at2 == doctest::Approx(a2).epsilon(0.05));
    CHECK(t.turnsReached(a1, first) == 0.f);
}

TEST_CASE("party trail: turns reached together sum, a reset forgets them, the ring drops the oldest") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 4.f);
    std::uint32_t next = 0;
    t.markTurn(45.f);
    t.push({0.5f, 0.f});
    t.markTurn(-30.f);
    walk(t, {0.5f, 0.f}, {3.f, 0.f}, 0.1f);
    CHECK(t.turnsReached(1.f, next) == doctest::Approx(15.f));

    std::uint32_t late = 0;
    t.markTurn(90.f);
    t.reset({0.f, 0.f}, {1.f, 0.f}, 4.f);
    walk(t, {0.f, 0.f}, {3.f, 0.f}, 0.1f);
    CHECK(t.turnsReached(1.f, late) == 0.f);

    std::uint32_t slow = 0;
    for (int i = 0; i < static_cast<int>(PartyTrail::kTurns) + 3; ++i) {
        t.markTurn(1.f);
        t.push({3.f + 0.3f * static_cast<float>(i + 1), 0.f});
    }
    walk(t, {3.f + 0.3f * static_cast<float>(PartyTrail::kTurns + 3), 0.f}, {20.f, 0.f}, 0.2f);
    CHECK(t.turnsReached(1.f, slow) == doctest::Approx(static_cast<float>(PartyTrail::kTurns)));
}

TEST_CASE("party trail: jumps are reached where the lead took off, each once") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 4.f);
    std::uint32_t next = 0;
    walk(t, {0.f, 0.f}, {2.f, 0.f}, 0.05f);
    t.markJump(); // at x = 2
    int got = 0;
    float at = -1.f;
    for (int i = 1; i <= 60; ++i) {
        t.push({2.f + 0.05f * static_cast<float>(i), 0.f});
        if (const int n = t.jumpsReached(1.5f, next); n != 0) {
            got += n;
            at = 2.f + 0.05f * static_cast<float>(i);
        }
    }
    CHECK(got == 1);
    CHECK(at == doctest::Approx(3.5f).epsilon(0.02));
    t.markJump();
    t.reset({0.f, 0.f}, {1.f, 0.f}, 4.f); // a reset forgets it
    walk(t, {0.f, 0.f}, {5.f, 0.f}, 0.1f);
    CHECK(t.jumpsReached(1.f, next) == 0);
}

TEST_CASE("party trail: each point keeps the lead's speed as it passed") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 2.f);
    CHECK(t.speedBehind(1.f) < 0.f); // the seeded trail: unknown
    for (int i = 1; i <= 40; ++i) t.push({0.1f * static_cast<float>(i), 0.f}, i <= 20 ? 2.f : 5.f);
    CHECK(t.speedBehind(0.f) == doctest::Approx(5.f));
    CHECK(t.speedBehind(1.f) == doctest::Approx(5.f));
    CHECK(t.speedBehind(3.f) == doctest::Approx(2.f));
    CHECK(t.speedBehind(4.5f) < 0.f); // back on the seed
}

namespace {

// A lead on a scripted run for PartySlot: its position along a path and speed each frame.
struct Lead {
    PartyTrail trail;
    PartySlot slot;
    Vec2 pos{0.f, 0.f};
    float speed = 0.f;
    float t = 0.f;
    static constexpr float kDt = 1.f / 60.f;

    Lead() {
        trail.reset(pos, {1.f, 0.f}, 6.f);
        slot.reset(trail);
    }
    // One frame heading `dir` (degrees) toward speed `want` at 10 m/s^2.
    void step(float dirDeg, float want) {
        const float dv = 10.f * kDt;
        speed = want > speed ? std::min(want, speed + dv) : std::max(want, speed - dv);
        const float r = dirDeg * 3.14159265f / 180.f;
        pos = {pos.x + std::cos(r) * speed * kDt, pos.y + std::sin(r) * speed * kDt};
        trail.push(pos, speed);
        // Braking to a stand, it says how far it has left (as the game's lead does).
        slot.step(trail, speed, kDt, want <= 0.f && speed > 0.f ? speed * speed / 20.f : -1.f);
        t += kDt;
    }
};

} // namespace

TEST_CASE("party slot: on a steady run it holds its place behind and to the side") {
    Lead l;
    for (int i = 0; i < 600; ++i) l.step(0.f, 4.5f);
    const PartySlotTuning k = l.slot.tuning();
    // In its place behind where the lead was a beat ago, give or take the slack.
    const float place = k.spacing + 4.5f * k.delay;
    CHECK(l.slot.arc() >= place - 0.05f);
    CHECK(l.slot.arc() <= place + k.slack + 0.05f);
    CHECK(l.slot.position().y == doctest::Approx(k.side).epsilon(0.02));
    CHECK(l.slot.speed() == doctest::Approx(4.5f).epsilon(0.01));
}

TEST_CASE("party slot: it sets off after the lead and stops after it, never closer than its gaps") {
    Lead l;
    for (int i = 0; i < 60; ++i) l.step(0.f, 0.f); // both standing
    float leadMoved = -1.f, slotMoved = -1.f;
    float minGap = 1e9f, minArc = 1e9f;
    for (int i = 0; i < 180; ++i) {
        l.step(0.f, 4.5f);
        if (leadMoved < 0.f && l.speed > 0.5f) leadMoved = l.t;
        if (slotMoved < 0.f && l.slot.speed() > 0.5f) slotMoved = l.t;
    }
    CHECK(slotMoved - leadMoved >= l.slot.tuning().delay); // a beat late, at least the delay
    CHECK(l.slot.wantSpeed() == doctest::Approx(4.5f).epsilon(0.05));
    CHECK(l.slot.stopDistance() < 0.f);
    float leadStood = -1.f, slotStood = -1.f;
    float stopSaid = -1.f, stopFrom = 0.f, slotFrom = 0.f;
    for (int i = 0; i < 300; ++i) {
        l.step(0.f, 0.f);
        if (stopSaid < 0.f && l.slot.stopDistance() > 0.f) {
            stopSaid = l.slot.stopDistance();
            slotFrom = l.trail.odometer() - l.slot.arc();
        }
        stopFrom = l.trail.odometer() - l.slot.arc();
        if (leadStood < 0.f && l.speed < 0.05f) leadStood = l.t;
        if (slotStood < 0.f && l.slot.speed() < 0.05f) slotStood = l.t;
        minGap = std::min(minGap, dist(l.slot.position(), l.pos));
        minArc = std::min(minArc, l.slot.arc());
    }
    CHECK(slotStood - leadStood >= l.slot.tuning().delay); // arrives late
    REQUIRE(stopSaid > 0.f); // it said it was stopping, and about how far it would go
    CHECK(stopFrom - slotFrom == doctest::Approx(stopSaid).epsilon(0.35));
    CHECK(l.slot.wantSpeed() == 0.f);
    CHECK(minGap >= l.slot.tuning().minGap);
    CHECK(minArc >= l.slot.tuning().minArc - 1e-3f);
    // It comes to rest a little inside its place (a late stop overruns), never past its gaps.
    CHECK(l.slot.arc() >= l.slot.tuning().minArc + 0.2f);
    CHECK(l.slot.arc() <= l.slot.tuning().spacing + l.slot.tuning().slack + 0.05f);
}

TEST_CASE("party slot: through a corner it goes no faster than the lead went there") {
    Lead l;
    for (int i = 0; i < 240; ++i) l.step(0.f, 4.5f);
    // The lead slows to 2 m/s through a 90 degree corner over a second, then runs on.
    float heading = 0.f;
    for (int i = 0; i < 60; ++i) {
        heading += 1.5f;
        l.step(heading, 2.f);
    }
    for (int i = 0; i < 240; ++i) l.step(heading, 4.5f);
    // Replay: where the lead went slowly the follower did too (checked through the run above).
    Lead r;
    float worst = 0.f;
    for (int i = 0; i < 240; ++i) r.step(0.f, 4.5f);
    heading = 0.f;
    for (int i = 0; i < 300; ++i) {
        if (i < 60) heading += 1.5f;
        r.step(heading, i < 60 ? 2.f : 4.5f);
        const float there = r.trail.speedBehind(r.slot.arc());
        if (there >= 0.f) worst = std::max(worst, r.slot.speed() - (there * (1.f + r.slot.tuning().catchUp) + r.slot.tuning().catchUpMin));
    }
    CHECK(worst <= 0.05f);
}

TEST_CASE("party slot: where the path doubles back past the lead, it holds its place") {
    Lead l;
    for (int i = 0; i < 120; ++i) l.step(0.f, 3.f);
    // A tight hairpin to the left, then the lead stands just beside the way it came.
    float heading = 0.f;
    for (int i = 0; i < 40; ++i) {
        heading += 4.5f;
        l.step(heading, 2.f);
    }
    for (int i = 0; i < 30; ++i) l.step(180.f, 2.f);
    float closest = 1e9f;
    Vec2 last = l.slot.position();
    for (int i = 0; i < 240; ++i) {
        l.step(180.f, 0.f);
        const float d = dist(l.slot.position(), l.pos);
        // Within minGap it may only hold or move away.
        if (d < l.slot.tuning().minGap - 1e-3f) CHECK(d >= dist(last, l.pos) - 1e-3f);
        closest = std::min(closest, d);
        last = l.slot.position();
    }
    CHECK(closest >= l.slot.tuning().minGap - 1e-3f);
}

TEST_CASE("party slot: a lead running back past it pushes it aside without stopping it") {
    Lead l;
    for (int i = 0; i < 240; ++i) l.step(0.f, 4.5f);
    // A 135-degree turn in a third of a second, then on: the lead sweeps back along the follower's side.
    float heading = 0.f, closest = 1e9f, slowest = 1e9f;
    for (int i = 0; i < 20; ++i) {
        heading += 135.f / 20.f;
        l.step(heading, 4.5f);
        closest = std::min(closest, dist(l.slot.position(), l.pos));
        slowest = std::min(slowest, l.slot.speed());
    }
    for (int i = 0; i < 60; ++i) {
        l.step(heading, 4.5f);
        closest = std::min(closest, dist(l.slot.position(), l.pos));
        slowest = std::min(slowest, l.slot.speed());
    }
    CHECK(closest >= l.slot.tuning().minGap - 1e-3f);
    CHECK(slowest > 1.f); // it never stands to wait
    // And it goes on along the path after the lead, at its pace.
    for (int i = 0; i < 180; ++i) l.step(heading, 4.5f);
    CHECK(l.slot.speed() == doctest::Approx(4.5f).epsilon(0.05));
    CHECK(l.slot.arc() <= l.slot.tuning().spacing + 4.5f * l.slot.tuning().delay + l.slot.tuning().slack + 0.1f);
}

TEST_CASE("party trail: the arc nearest a point") {
    PartyTrail t;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 6.f);
    CHECK(t.arcNearest({-2.f, 0.5f}) == doctest::Approx(2.f));
    CHECK(t.arcNearest({-3.3f, -1.f}) == doctest::Approx(3.3f));
    CHECK(t.arcNearest({3.f, 0.f}) == 0.f);                          // ahead of the lead: the lead
    CHECK(t.arcNearest({-10.f, 0.f}) == doctest::Approx(t.length())); // past the end: the oldest point
}

namespace {

// A trail and a slot with the lead standing at the origin facing +x: the slot's own place is `spacing`
// behind the lead and `side` to its right, at (-1.2, 1).
struct Left {
    PartyTrail trail;
    PartySlot slot;
    static constexpr float kDt = 1.f / 60.f;

    explicit Left(Vec2 standing) {
        trail.reset({0.f, 0.f}, {1.f, 0.f}, 6.f);
        slot.resetAt(trail, standing);
    }
    Vec2 place() { return {-slot.tuning().spacing, slot.tuning().side}; }
    // One frame with the lead standing; returns how far the slot moved.
    float step() {
        const Vec2 from = slot.position();
        trail.push({0.f, 0.f}, 0.f);
        slot.step(trail, 0.f, kDt);
        return dist(from, slot.position());
    }
};

} // namespace

TEST_CASE("party slot: left standing at its own place, it stays there") {
    Left l({-1.2f, 1.f});
    CHECK(dist(l.slot.position(), l.place()) < 1e-4f);
    float moved = 0.f;
    for (int i = 0; i < 60; ++i) moved += l.step();
    CHECK(moved < 1e-3f);
    CHECK(l.slot.arc() == doctest::Approx(l.slot.tuning().spacing));
}

TEST_CASE("party slot: left standing off to the side, it walks back to its place without a jump") {
    const Vec2 standing{-1.2f, 3.f};
    Left l(standing);
    CHECK(dist(l.slot.position(), standing) < 1e-4f); // nothing moves it at the reset
    float fastest = 0.f;
    for (int i = 0; i < 180; ++i) fastest = std::max(fastest, l.step() / Left::kDt);
    CHECK(fastest <= l.slot.tuning().rejoin + 1e-3f);
    CHECK(fastest >= l.slot.tuning().rejoin - 1e-3f); // it walks, rather than creeping in
    CHECK(dist(l.slot.position(), l.place()) < 0.01f);
    CHECK(l.slot.speed() == 0.f); // along the trail it never moved
}

TEST_CASE("party slot: left standing well back on the trail, it comes up to its place") {
    const Vec2 standing{-4.2f, 1.f};
    Left l(standing);
    CHECK(l.slot.arc() == doctest::Approx(4.2f));
    CHECK(dist(l.slot.position(), standing) < 1e-4f);
    float fastest = 0.f;
    for (int i = 0; i < 300; ++i) fastest = std::max(fastest, l.step() / Left::kDt);
    CHECK(fastest <= l.slot.tuning().maxSpeed);
    CHECK(l.slot.arc() >= l.slot.tuning().minArc);
    CHECK(l.slot.arc() <= l.slot.tuning().spacing + l.slot.tuning().slack + 0.05f);
    CHECK(l.slot.speed() < 0.05f);
}

TEST_CASE("party slot: left standing ahead of the lead, it comes round beside it, never nearer than its gap") {
    Left l({2.f, 0.f});
    CHECK(l.slot.arc() == 0.f);
    float closest = 1e9f, fastest = 0.f;
    for (int i = 0; i < 240; ++i) {
        fastest = std::max(fastest, l.step() / Left::kDt);
        closest = std::min(closest, dist(l.slot.position(), {0.f, 0.f}));
    }
    CHECK(closest >= l.slot.tuning().minGap - 1e-3f);
    CHECK(fastest <= l.slot.tuning().rejoin + 0.5f);
    // Beside the lead, on its side of the way the trail runs.
    CHECK(l.slot.position().y > 0.5f);
    // Once the lead sets off, it falls in behind.
    Lead r;
    r.slot.resetAt(r.trail, {2.f, 0.f});
    for (int i = 0; i < 600; ++i) r.step(0.f, 4.5f);
    CHECK(r.slot.speed() == doctest::Approx(4.5f).epsilon(0.02));
    CHECK(r.slot.position().y == doctest::Approx(r.slot.tuning().side).epsilon(0.02));
}

namespace {

// A body let go `off` its place at `bodySpeed` along +x, its place going on along +x at `placeSpeed`: each frame the
// place moves, then the body eases back with easeStray.
struct LetGo {
    static constexpr float kDt = 1.f / 60.f;
    PartyStrayTuning tuning;
    float placeSpeed = 0.f;
    float placeX = 0.f;
    Vec2 stray;
    Vec2 rate;
    Vec2 velocity; // the body's, over the last frame

    LetGo(Vec2 off, float bodySpeed, float speed) : placeSpeed(speed), stray(off), rate{bodySpeed - speed, 0.f}, velocity{bodySpeed, 0.f} {}
    bool back() const { return stray.x == 0.f && stray.y == 0.f; }
    // One frame; returns how much the body's velocity changed by over it, per second.
    float step() {
        const Vec2 was = stray;
        placeX += placeSpeed * kDt;
        // Where the body was, from its place now.
        easeStray(stray, rate, {was.x - placeSpeed * kDt, was.y}, {1.f, 0.f}, kDt, tuning);
        const Vec2 now{placeSpeed + (stray.x - was.x) / kDt, (stray.y - was.y) / kDt};
        const float change = std::hypot(now.x - velocity.x, now.y - velocity.y) / kDt;
        velocity = now;
        return change;
    }
};

// FTPartyFollower's ease before the rate was limited, in metres: the gap closed with a 0.4 s time constant at up to
// 2 m/s, waiting within 3 m ahead, back on its place within a centimetre.
Vec2 oldEase(Vec2 stray, Vec2 from, Vec2 way, float dt) {
    if (stray.x == 0.f && stray.y == 0.f) return stray;
    const float decay = std::exp(-dt / 0.4f) - 1.f;
    Vec2 change{stray.x * decay, stray.y * decay};
    const float most = 2.f * dt, len = std::hypot(change.x, change.y);
    if (len > most) change = {change.x / len * most, change.y / len * most};
    Vec2 next{stray.x + change.x, stray.y + change.y};
    const float back = (next.x - from.x) * way.x + (next.y - from.y) * way.y;
    if (back < 0.f && next.x * way.x + next.y * way.y > 0.f && std::hypot(next.x, next.y) < 3.f) next = {next.x - way.x * back, next.y - way.y * back};
    return std::hypot(next.x, next.y) < 0.01f ? Vec2{} : next;
}

} // namespace

TEST_CASE("party stray: let go slower than its place, its speed builds from the clip's rather than jumping") {
    // A catch's exit: 1.45 m/s, 5 m behind a place going on at 5 m/s.
    LetGo g({-5.f, 0.f}, 1.45f, 5.f);
    float worst = 0.f, fastest = 0.f, ahead = -1e9f, firstSpeed = 0.f, atHalf = 0.f;
    int frames = 0, within = -1;
    for (; frames < 600 && !g.back(); ++frames) {
        worst = std::max(worst, g.step());
        if (frames == 0) firstSpeed = g.velocity.x;
        if (frames == 29) atHalf = g.velocity.x;
        fastest = std::max(fastest, std::hypot(g.velocity.x, g.velocity.y));
        ahead = std::max(ahead, g.stray.x);
        if (within < 0 && std::hypot(g.stray.x, g.stray.y) < 0.01f) within = frames;
    }
    // It goes on from the clip's speed, speeding up no faster than the lead does (the old ease: to 7 m/s in a frame).
    CHECK(firstSpeed == doctest::Approx(1.45f + g.tuning.accel * LetGo::kDt).epsilon(0.001));
    CHECK(atHalf == doctest::Approx(1.45f + g.tuning.accel * 0.5f).epsilon(0.01));
    CHECK(worst <= g.tuning.accel + 0.01f);
    // No faster than its place's pace plus a walk back, and onto its place without passing it.
    CHECK(fastest <= 5.f + g.tuning.speed + 1e-3f);
    CHECK(ahead <= 0.f);
    // Within a centimetre in under 4.7 s (the old ease: 3.85 s), and back on it with no jolt.
    CHECK(within >= 0);
    CHECK(within < 282);
    CHECK(g.back());
    CHECK(g.rate.x == 0.f);
}

TEST_CASE("party stray: let go ahead of a standing place, it brakes to a stand and waits for it, never going back") {
    // A vault's exit: 4.6 m/s, a metre ahead of a place at a stand.
    LetGo g({1.f, 0.f}, 4.6f, 0.f);
    float worst = 0.f, backward = 0.f;
    for (int i = 0; i < 90; ++i) {
        worst = std::max(worst, g.step());
        backward = std::min(backward, g.velocity.x);
        if (i == 20) CHECK(g.velocity.x > 0.f); // braking for 0.46 s, as the lead brakes
    }
    CHECK(g.velocity.x == 0.f);
    CHECK(g.stray.x == doctest::Approx(1.f + 4.6f * 4.6f / (2.f * g.tuning.accel)).epsilon(0.03));
    // The place sets off (at 5 m/s^2 to 1.5 m/s): the body waits for it to come up, then goes on with it.
    int frames = 0;
    for (; frames < 900 && !g.back(); ++frames) {
        g.placeSpeed = std::min(1.5f, g.placeSpeed + 5.f * LetGo::kDt);
        worst = std::max(worst, g.step());
        backward = std::min(backward, g.velocity.x);
    }
    CHECK(worst <= g.tuning.accel + 0.01f);
    CHECK(backward > -1e-3f);
    CHECK(g.back());
    CHECK(frames < 300);
}

TEST_CASE("party stray: on its place it stays; let go on it, it eases from the rate it was let go with") {
    Vec2 stray, rate;
    easeStray(stray, rate, {}, {1.f, 0.f}, 1.f / 60.f);
    CHECK(stray.x == 0.f);
    CHECK(rate.x == 0.f);
    LetGo g({0.f, 0.f}, 2.f, 5.f);
    g.step();
    CHECK(g.stray.x < 0.f);
    CHECK(g.velocity.x == doctest::Approx(2.f + g.tuning.accel * LetGo::kDt).epsilon(0.001));
    int frames = 0;
    for (; frames < 600 && !g.back(); ++frames) g.step();
    CHECK(g.back());
}

TEST_CASE("party stray: near its place it lands on it, braking no harder than land, rather than creeping ever closer") {
    // 5 cm behind a place going on at 5 m/s, at its pace: about as long as braking at `land` to stop on it takes.
    LetGo g({-0.05f, 0.f}, 5.f, 5.f);
    float hardest = 0.f;
    int frames = 0;
    for (; frames < 600 && !g.back(); ++frames) {
        const float change = g.step();
        if (frames > 0) hardest = std::max(hardest, change); // the first sets it going
    }
    CHECK(g.back());
    CHECK(static_cast<float>(frames) * LetGo::kDt == doctest::Approx(std::sqrt(2.f * 0.05f / g.tuning.land)).epsilon(0.1));
    CHECK(hardest <= 2.f * g.tuning.land + 0.01f);
    // On it, it stays.
    for (int i = 0; i < 120; ++i) g.step();
    CHECK(g.back());
    // With no landing it eases by the time constant alone: still about a centimetre off by then.
    LetGo slow({-0.05f, 0.f}, 5.f, 5.f);
    slow.tuning.land = 0.f;
    for (int i = 0; i < frames; ++i) slow.step();
    CHECK(slow.stray.x < -0.009f);
}

TEST_CASE("party stray: with no limit on its rate, it eases as it did before, step for step") {
    PartyStrayTuning old;
    old.accel = 0.f;
    // Behind and to the side of a place going on at 4 m/s, then ahead of one creeping at 0.5 m/s (it waits).
    const struct {
        Vec2 off;
        float placeSpeed;
    } cases[] = {{{-3.f, 1.f}, 4.f}, {{1.5f, -0.3f}, 0.5f}};
    for (const auto& c : cases) {
        Vec2 stray = c.off, want = c.off, rate{5.f, 0.f};
        const float dt = 1.f / 60.f;
        for (int i = 0; i < 400; ++i) {
            const Vec2 from{stray.x - c.placeSpeed * dt, stray.y};
            want = oldEase(want, from, {1.f, 0.f}, dt);
            easeStray(stray, rate, from, {1.f, 0.f}, dt, old);
            CHECK(stray.x == doctest::Approx(want.x).epsilon(1e-5));
            CHECK(stray.y == doctest::Approx(want.y).epsilon(1e-5));
            stray = want;
        }
        CHECK(stray.x == 0.f);
    }
}

TEST_CASE("party stray: a rate far above a sprint is capped at maxRate at once, and the gap grows no faster") {
    // A one-frame jump of 1.3 m at 1/120 s turned into a rate back (about 156 m/s), as a snap onto the lead's path made.
    const float dt = 1.f / 120.f;
    PartyStrayTuning k;
    Vec2 stray{1.3f, 0.f}, rate{156.f, 0.f};
    const float start = 1.3f;
    easeStray(stray, rate, {0.f, 0.f}, {-1.f, 0.f}, dt, k);
    CHECK(strayLen(rate) <= k.maxRate + 1e-4f);
    float worstRate = strayLen(rate), worstGap = strayLen(stray);
    for (int i = 1; i < 120; ++i) {
        const Vec2 from = stray;
        easeStray(stray, rate, from, {-1.f, 0.f}, dt, k);
        worstRate = std::max(worstRate, strayLen(rate));
        worstGap = std::max(worstGap, strayLen(stray));
    }
    CHECK(worstRate <= k.maxRate + 1e-4f);
    CHECK(worstGap <= start + k.maxRate * 1.f + 1e-3f);
    // A huge one (16,600 m/s, a 116 m jump in 7 ms) the same.
    Vec2 far{116.f, 0.f}, fast{16600.f, 0.f};
    easeStray(far, fast, {0.f, 0.f}, {-1.f, 0.f}, 0.007f, k);
    CHECK(strayLen(fast) <= k.maxRate + 1e-4f);
    CHECK(strayLen(far) <= 116.f + k.maxRate * 0.007f + 1e-3f);
}

TEST_CASE("party path choice: a slot that flickers solid and clear frame by frame stays on the path; clear for 0.3 s it comes back") {
    const float dt = 1.f / 120.f;
    PartyPathChoice c;
    CHECK_FALSE(c.step(false, true, dt));
    // Solid with the path blocked too: it stays on its slot.
    CHECK_FALSE(c.step(true, false, dt));
    CHECK(c.step(true, true, dt));
    int flips = 0;
    bool was = c.onPath();
    for (int i = 0; i < 240; ++i) {
        const bool on = c.step(i % 2 == 0, true, dt);
        flips += on != was ? 1 : 0;
        was = on;
    }
    CHECK(flips == 0);
    CHECK(c.onPath());
    // Solid once more (the flicker ended on a clear frame), then clear: not before 0.3 s, then back on its slot.
    CHECK(c.step(true, true, dt));
    int frames = 0;
    while (c.step(false, true, dt) && frames < 200) ++frames;
    CHECK(static_cast<float>(frames + 1) * dt >= PartyPathTuning{}.clearHold - 1e-4f);
    CHECK(static_cast<float>(frames + 1) * dt <= PartyPathTuning{}.clearHold + dt + 1e-4f);
    CHECK_FALSE(c.onPath());
    // Clear for a little less than that, then solid again: it never left.
    CHECK(c.step(true, true, dt));
    for (int i = 0; i < 30; ++i) CHECK(c.step(false, true, dt));
    CHECK(c.step(true, true, dt));
}

TEST_CASE("party path choice and ease driven together through solid and clear runs do not grow") {
    // The follower's place is its slot; the lead's path point sits 1.3 m to its side. Runs of solid and clear frames of
    // 1 to 47 frames at 1/120 s, as a slot grazing walls does. On the path it eases toward the path point, off it back
    // toward its slot: never further off than the path point is (but for a braking's overshoot), nor faster than maxRate.
    const float dt = 1.f / 120.f;
    const Vec2 path{-1.3f, 0.4f};
    PartyStrayTuning k;
    PartyPathChoice c;
    Vec2 stray, rate;
    float worstGap = 0.f, worstRate = 0.f;
    std::uint32_t seed = 12345u;
    int run = 0;
    bool solid = false;
    for (int i = 0; i < 6000; ++i) {
        if (run-- <= 0) {
            seed = seed * 1664525u + 1013904223u;
            run = 1 + static_cast<int>((seed >> 16) % 47u);
            solid = !solid;
        }
        const bool on = c.step(solid, true, dt);
        const Vec2 target = on ? path : Vec2{};
        Vec2 off{stray.x - target.x, stray.y - target.y};
        const float len = strayLen(off);
        const Vec2 way = len > 0.f ? Vec2{-off.x / len, -off.y / len} : Vec2{1.f, 0.f};
        easeStray(off, rate, off, way, dt, k);
        stray = {off.x + target.x, off.y + target.y};
        worstGap = std::max(worstGap, strayLen(stray));
        worstRate = std::max(worstRate, strayLen(rate));
    }
    CHECK(worstGap <= strayLen(path) + 0.3f); // a braking's overshoot at most (2 m/s at 10 m/s^2: 0.2 m)
    CHECK(worstRate <= k.maxRate + 1e-4f);
}

TEST_CASE("party stray: with no way to wait along, it follows a target that moves back across where it overshot") {
    // 0.2 m past its target (a braking's overshoot), the target then moving at 0.5 m/s back the other way relative to the slot
    // (the path bending across): with a way to wait along fixed toward the old target, the ease holds it and the gap opens; with
    // none (as the follower sets it when it goes onto the lead's path or back), it keeps with the target.
    const float dt = 1.f / 120.f;
    PartyStrayTuning k;
    for (const Vec2 way : {Vec2{1.f, 0.f}, Vec2{}}) {
        Vec2 target, body{0.2f, 0.f}, rate;
        float worst = 0.f;
        for (int i = 0; i < 240; ++i) {
            const Vec2 last = body;
            target.x -= 0.5f * dt;
            Vec2 off{body.x - target.x, body.y - target.y};
            easeStray(off, rate, {last.x - target.x, last.y - target.y}, way, dt, k);
            body = {off.x + target.x, off.y + target.y};
            worst = std::max(worst, strayLen(off));
        }
        if (way.x != 0.f) {
            CHECK(worst > 1.f);
        } else {
            CHECK(worst < 0.3f);
        }
    }
}

TEST_CASE("party trail allocates nothing") {
    PartyTrail t;
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    t.reset({0.f, 0.f}, {1.f, 0.f}, 3.2f);
    PartySlot slot;
    slot.reset(t);
    slot.resetAt(t, {-1.f, 2.f});
    float sum = t.arcNearest({-1.f, 2.f});
    std::uint32_t next = 0, jumps = 0;
    Vec2 stray, rate;
    PartyPathChoice path;
    for (int i = 0; i < 2000; ++i) {
        const float a = static_cast<float>(i) * 0.01f;
        t.push({a * 3.f, std::sin(a) * 4.f}, 3.f);
        if (i % 100 == 0) t.markTurn(10.f);
        if (i % 300 == 0) t.markJump();
        slot.step(t, 3.f, 1.f / 60.f);
        if (i % 400 == 0) stray = {-2.f, 1.f};
        easeStray(stray, rate, {stray.x - 0.05f, stray.y}, {1.f, 0.f}, 1.f / 60.f);
        sum += stray.x + (path.step(i % 7 < 3, true, 1.f / 60.f) ? 1.f : 0.f);
        sum += t.pointBehind(1.6f).x + t.pointBehind(3.2f).y + t.length() + t.turnsReached(1.6f, next) + slot.position().x
            + static_cast<float>(t.jumpsReached(1.6f, jumps)) + t.speedBehind(2.f);
    }
    const auto after = ftcore_test::allocStats().count;
    CHECK(sum != 0.f);
    if (counting) CHECK(after == before);
}
