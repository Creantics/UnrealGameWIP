#pragma once

#include <cmath>

// When a still from the capture tool may be shot: once no shader compiles and, under full texture load, no texture is
// still streaming in, for a quiet window of both seconds and frames, after a minimum wait, and never later than a cap.
// The capture tool feeds it one sample a tick. No engine types, no heap.

namespace ftcore {

struct StillSettleTuning {
    float minWait = 2.0f;    // seconds from the first sample before any shot; an explicit wait replaces it
    float quietFor = 1.0f;   // seconds of quiet needed...
    int quietFrames = 30;    // ...and at least this many quiet frames
    float cap = 90.0f;       // the longest it waits: then it shoots and says it did not settle
};

struct SettleSample {
    int shaderJobs = 0;        // shader jobs still to compile
    int texturesWanting = 0;   // textures the streamer still wants to stream in
    int wantingId = 0;         // the streamer's count id: it advances each time the streamer recounts
    float dt = 0.0f;           // the tick's seconds
};

enum class SettleState : unsigned char { Waiting, Settled, CapReached };

struct StillSettle {
    bool fullLoad = true;      // false when texture streaming is not waited on (profiles)
    bool started = false;
    float waited = 0.0f;       // seconds since the first sample
    float quiet = 0.0f;        // seconds of the current quiet run
    int quietRun = 0;          // frames of the current quiet run
    int busyId = 0;            // the streamer's count id when it was last busy (or at the first sample)
    SettleState state = SettleState::Waiting;
};

// One tick. A sample is busy when a shader job remains, or under full load when a texture still wants streaming or
// the streamer has not recounted since it was last busy. The first sample records the id as busy, so under full load
// quiet starts only after a recount. Busy ends the quiet run. Settled when waited >= minWait,
// quiet >= quietFor and quietRun >= quietFrames; CapReached when waited >= cap first. Settled and CapReached hold.
// A dt that is not finite, negative, or over 1 s counts as 0 s (one frame still counts).
inline SettleState stepSettle(StillSettle& s, const SettleSample& in, const StillSettleTuning& t = {}) {
    if (s.state != SettleState::Waiting) {
        return s.state;
    }
    const float dt = (std::isfinite(in.dt) && in.dt >= 0.0f && in.dt <= 1.0f) ? in.dt : 0.0f;
    bool busy = in.shaderJobs > 0;
    if (s.fullLoad) {
        // Not recounted since it was last busy (or never yet): a 0 from the streamer is not trusted.
        busy = busy || !s.started || in.texturesWanting > 0 || in.wantingId == s.busyId;
    }
    s.started = true;
    s.waited += dt;
    if (busy) {
        s.quiet = 0.0f;
        s.quietRun = 0;
        s.busyId = in.wantingId;
    } else {
        s.quiet += dt;
        ++s.quietRun;
    }
    if (s.waited >= t.minWait && s.quiet >= t.quietFor && s.quietRun >= t.quietFrames) {
        s.state = SettleState::Settled;
    } else if (s.waited >= t.cap) {
        s.state = SettleState::CapReached;
    }
    return s.state;
}

// For the next eye of a batch: the state starts over, fullLoad kept.
inline void resetSettle(StillSettle& s) {
    const bool fullLoad = s.fullLoad;
    s = StillSettle{};
    s.fullLoad = fullLoad;
}

} // namespace ftcore
