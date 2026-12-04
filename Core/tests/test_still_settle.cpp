// When a still may be shot: each case names the rule it pins (written before the code).
#include "ftcore/StillSettle.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

using namespace ftcore;

namespace {

constexpr float kFrame = 1.0f / 60.0f;

// Steps quiet frames (no shader job, no texture wanting, the streamer recounting each frame) until the state changes
// or n frames pass; returns the frames stepped.
int runQuiet(StillSettle& s, const StillSettleTuning& t, int n, int& id) {
    for (int i = 0; i < n; ++i) {
        if (stepSettle(s, SettleSample{0, 0, ++id, kFrame}, t) != SettleState::Waiting) {
            return i + 1;
        }
    }
    return n;
}

} // namespace

TEST_CASE("still settle: a quiet view settles at the minimum wait, not before") {
    StillSettleTuning t; StillSettle s; int id = 0;
    const int frames = runQuiet(s, t, 100000, id);
    CHECK(s.state == SettleState::Settled);
    CHECK(s.waited >= t.minWait);
    CHECK(s.waited < t.minWait + 2.0f * kFrame);
    CHECK(frames == doctest::Approx(t.minWait / kFrame).epsilon(0.02));
}

TEST_CASE("still settle: a shader job starts the quiet window over") {
    StillSettleTuning t;
    StillSettle b; int bid = 0;
    for (int i = 0; i < 60 * 3; ++i) stepSettle(b, SettleSample{1, 0, ++bid, kFrame}, t);   // 3 s compiling
    CHECK(b.state == SettleState::Waiting);
    CHECK(b.quiet == 0.0f);
    const int after = runQuiet(b, t, 100000, bid);
    CHECK(b.state == SettleState::Settled);
    CHECK(after * kFrame >= t.quietFor);                       // the quiet window counted from the last job
    CHECK(after * kFrame < t.quietFor + 2.0f * kFrame);
}

TEST_CASE("still settle: under full load a texture still wanting keeps it waiting; with full load off it is ignored") {
    StillSettleTuning t; int id = 0;
    StillSettle on;
    for (int i = 0; i < 60 * 10; ++i) stepSettle(on, SettleSample{0, 3, ++id, kFrame}, t);
    CHECK(on.state == SettleState::Waiting);
    StillSettle off; off.fullLoad = false; int id2 = 0;
    int i = 0;
    for (; i < 60 * 10 && stepSettle(off, SettleSample{0, 3, ++id2, kFrame}, t) == SettleState::Waiting; ++i) {}
    CHECK(off.state == SettleState::Settled);
}

TEST_CASE("still settle: a streaming count not recounted since it was busy is not quiet") {
    StillSettleTuning t; StillSettle s; int id = 7;
    stepSettle(s, SettleSample{0, 2, id, kFrame}, t);           // busy at id 7
    for (int i = 0; i < 60 * 10; ++i) stepSettle(s, SettleSample{0, 0, id, kFrame}, t);   // 0 wanting, same id
    CHECK(s.state == SettleState::Waiting);
    CHECK(s.quiet == 0.0f);
    const int after = runQuiet(s, t, 100000, id);              // the streamer recounts: quiet counts from here
    CHECK(s.state == SettleState::Settled);
    CHECK(after * kFrame >= t.quietFor);
}

TEST_CASE("still settle: quiet needs both its seconds and its frames") {
    StillSettleTuning t; t.minWait = 0.0f; StillSettle s; int id = 0;
    CHECK(stepSettle(s, SettleSample{0, 0, ++id, 0.9f}, t) == SettleState::Waiting);   // the first sample: busy (no recount yet)
    CHECK(stepSettle(s, SettleSample{0, 0, ++id, 0.9f}, t) == SettleState::Waiting);   // 0.9 s quiet in one frame of 30
    CHECK(stepSettle(s, SettleSample{0, 0, ++id, 0.9f}, t) == SettleState::Waiting);   // 1.8 s quiet, 2 frames of 30
    const int more = runQuiet(s, t, 100000, id);
    CHECK(s.quietRun == t.quietFrames);
    CHECK(more == t.quietFrames - 2);
}

TEST_CASE("still settle: busy to the cap ends at the cap and never settles") {
    StillSettleTuning t; StillSettle s; int id = 0;
    SettleState last = SettleState::Waiting;
    int n = 0;
    while (last == SettleState::Waiting && n < 100000) { last = stepSettle(s, SettleSample{4, 9, ++id, kFrame}, t); ++n; }
    CHECK(last == SettleState::CapReached);
    CHECK(s.waited >= t.cap);
    CHECK(s.waited < t.cap + 2.0f * kFrame);
    CHECK(stepSettle(s, SettleSample{0, 0, ++id, kFrame}, t) == SettleState::CapReached);   // it holds
}

TEST_CASE("still settle: an explicit delay is a floor, so a 15 s run still waits 15 s") {
    StillSettleTuning t; t.minWait = 15.0f; StillSettle s; int id = 0;
    runQuiet(s, t, 100000, id);
    CHECK(s.state == SettleState::Settled);
    CHECK(s.waited >= 15.0f);
    CHECK(s.waited < 15.0f + 2.0f * kFrame);
}

TEST_CASE("still settle: a bad frame time counts as no time, and the frame still counts") {
    StillSettleTuning t; StillSettle s; s.fullLoad = false; int id = 0;   // full load off: the first sample is quiet too
    const float bad[] = {std::numeric_limits<float>::quiet_NaN(), -1.0f, std::numeric_limits<float>::infinity(), 5.0f};
    for (const float dt : bad) stepSettle(s, SettleSample{0, 0, ++id, dt}, t);
    CHECK(s.waited == 0.0f);
    CHECK(s.quiet == 0.0f);
    CHECK(s.quietRun == 4);
    CHECK(s.state == SettleState::Waiting);
}

TEST_CASE("still settle: at start-up a count that is never recounted holds it under full load, not with it off") {
    StillSettleTuning t; int id = 3;
    StillSettle on;
    for (int i = 0; i < 60 * 10; ++i) stepSettle(on, SettleSample{0, 0, id, kFrame}, t);   // 0 wanting, the id never moves
    CHECK(on.state == SettleState::Waiting);
    StillSettle off; off.fullLoad = false;
    int n = 0;
    while (n < 60 * 10 && stepSettle(off, SettleSample{0, 0, id, kFrame}, t) == SettleState::Waiting) ++n;
    CHECK(off.state == SettleState::Settled);
}

TEST_CASE("still settle: settled holds, and a reset starts the next eye over with full load kept") {
    StillSettleTuning t; StillSettle s; s.fullLoad = false; int id = 0;
    runQuiet(s, t, 100000, id);
    REQUIRE(s.state == SettleState::Settled);
    CHECK(stepSettle(s, SettleSample{5, 5, ++id, kFrame}, t) == SettleState::Settled);
    resetSettle(s);
    CHECK(s.state == SettleState::Waiting);
    CHECK(s.waited == 0.0f);
    CHECK(s.quietRun == 0);
    CHECK_FALSE(s.fullLoad);
}

TEST_CASE("still settle: stepping allocates nothing") {
    StillSettleTuning t; StillSettle s; int id = 0;
    const std::uint64_t before = ftcore_test::allocStats().count;
    for (int i = 0; i < 6000; ++i) stepSettle(s, SettleSample{i % 7 == 0 ? 1 : 0, i % 11 == 0 ? 2 : 0, ++id, kFrame}, t);
    CHECK(ftcore_test::allocStats().count - before == 0);
}
