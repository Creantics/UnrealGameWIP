#include "ftcore/LedgeHang.h"

#include <algorithm>
#include <cmath>

namespace ftcore {

bool LedgeHang::canCatch(const LedgeState& s) const {
    return !s.holding() && s.regrab <= 0.f;
}

bool LedgeHang::stickInto(const LedgeInput& in) const {
    return in.stick >= tuning_.stickShare && std::fabs(in.stickOff) <= tuning_.intoFace;
}

bool LedgeHang::stickAway(const LedgeInput& in) const {
    return in.stick >= tuning_.stickShare && std::fabs(in.stickOff) >= 180.f - tuning_.intoFace;
}

bool LedgeHang::canDropToHang(const LedgeState& s, const LedgeTopInput& in, float maxDrop) const {
    return tuning_.fromTop >= 0.5f && tuning_.hangReach >= 0.f && canCatch(s) && in.lip && in.crouchHeld &&
           in.stick >= tuning_.stickShare && std::fabs(in.stickOff) <= tuning_.intoFace &&
           in.speed <= tuning_.topMaxSpeed && in.edgeDrop > maxDrop;
}

void LedgeHang::hangFromTop(LedgeState& s) const {
    s.phase = LedgePhase::Hanging;
    s.time = 0.f;
    s.through = false;
    s.rearm = true;
}

bool LedgeHang::safeFromHang(float edgeDrop, float rollDrop) const {
    return tuning_.hangReach >= 0.f && edgeDrop - tuning_.hangReach <= rollDrop;
}

LedgePhase LedgeHang::reach(LedgeState& s, const LedgeInput& in) const {
    s.through = tuning_.hang < 0.5f || (in.jumpHeld && stickInto(in));
    s.phase = s.through ? LedgePhase::Climbing : LedgePhase::Hanging;
    s.time = 0.f;
    s.rearm = false;
    return s.phase;
}

void LedgeHang::step(LedgeState& s, const LedgeInput& in, float dt) const {
    dt = std::max(dt, 0.f);
    s.regrab = std::max(s.regrab - dt, 0.f);
    switch (s.phase) {
    case LedgePhase::Hanging:
        s.time += dt;
        // Hung from the top, the stick still held out from the walk off: it counts away once it has gone neutral.
        if (s.rearm && in.stick < tuning_.stickShare) s.rearm = false;
        if (s.time < tuning_.minHang) break;
        // A drop asked wins over a climb asked in the same frame: letting go is the safe way out.
        if (in.dropPressed || (!s.rearm && stickAway(in))) {
            s.phase = LedgePhase::Dropping;
            s.time = 0.f;
            s.regrab = tuning_.regrab;
            s.rearm = false;
        } else if (in.jumpPressed || stickInto(in)) {
            s.phase = LedgePhase::Climbing;
            s.time = 0.f;
            s.rearm = false;
        }
        break;
    case LedgePhase::Climbing:
        s.time += dt;
        break;
    case LedgePhase::Dropping:
        // Dropping lasts the one frame it is asked in, so the host sees it once and lets go; the regrab runs
        // from the drop.
        s.phase = LedgePhase::None;
        s.time = 0.f;
        break;
    case LedgePhase::None:
        break;
    }
}

void LedgeHang::finish(LedgeState& s) const {
    if (s.phase == LedgePhase::Climbing || s.phase == LedgePhase::Hanging) {
        s.phase = LedgePhase::None;
        s.time = 0.f;
        s.rearm = false;
    }
}

} // namespace ftcore
