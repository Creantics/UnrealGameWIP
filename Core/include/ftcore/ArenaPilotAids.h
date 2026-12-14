#pragma once

// Aids for the arena's unattended autopilot (a driver for unattended runs, never a player's fight). Header-only, no
// allocation:
//   - arenaHostHoldDone: how long a finished fight's result stays up before the field comes back; under autoplay it
//     also waits for the last knockout's ragdoll to settle, up to kArenaAutoKoSettleCap from the result;
//   - arenaQuitHoldDone: when an unattended run's exit at the result may go: once no knockout body is still settling,
//     or the game's own settle cap plus kArenaQuitSettleMargin after the result;
//   - pilotHeavyPick: the foe the autopilot presses heavy at (the arena's own autopilot never presses heavy, so a
//     heavy's knock-back is never thrown): the nearest living, non-boss, hurtable foe in the heavy's reach, at most
//     once every kPilotHeavyEvery seconds;
//   - BossRuleProbe: a test-only probe that makes the autopilot err once the way a boss's rule punishes (step past
//     the EdgeOut ring, or start the same move twice running for RepeatPunish), so the rule is seen acting in a run;
//     then it hands the stick back and the fight goes on to be won.

#include "ftcore/Explore.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ftcore {

// The result's hold (s): a player's, the autopilot's, and the most the autopilot waits on a knockout's settle.
inline constexpr double kArenaHostHoldSeconds = 3.0;
inline constexpr double kArenaAutoHoldSeconds = 1.0;
inline constexpr double kArenaAutoKoSettleCap = 2.5;

// Whether a finished fight's hold is over, `age` seconds after its result. Under autoplay it holds at least
// kArenaAutoHoldSeconds, and while a knockout's ragdoll is still settling (`koSettling`) up to kArenaAutoKoSettleCap.
inline bool arenaHostHoldDone(double age, bool autoplay, bool koSettling) {
    if (!(age >= 0.0)) return false;
    if (!autoplay) return age >= kArenaHostHoldSeconds;
    if (age < kArenaAutoHoldSeconds) return false;
    return !koSettling || age >= kArenaAutoKoSettleCap;
}

// The exit at the result of a run that quits on finish waits past the game's settle cap (`settleCap`, s) by this much at
// most, so each knockout body has printed its settled or not-settled line before the run ends.
inline constexpr double kArenaQuitSettleMargin = 1.0;

// Whether that exit may go, `age` seconds after the result: at once when no knockout body is settling, else when none is
// left or at `settleCap` + kArenaQuitSettleMargin. A bad age waits; a bad cap never holds the exit.
inline bool arenaQuitHoldDone(double age, bool koSettling, double settleCap) {
    if (!(age >= 0.0)) return false;
    if (!koSettling) return true;
    if (!(settleCap >= 0.0)) return true;
    return age >= settleCap + kArenaQuitSettleMargin;
}

// The autopilot's heavy: at most this often (s).
inline constexpr double kPilotHeavyEvery = 4.0;

struct PilotHeavyFoe {
    bool alive = false;
    bool boss = false;    // a boss is never thrown (its own script moves it)
    bool unhurt = false;  // a foe that takes no hp takes no throw
    bool between = true;  // between its own moves (not mid-swing, not down): the press would stand
    float gap = 0.f;      // centre to centre (m)
    float reach = 0.f;    // the heavy's range plus the foe's body radius (m)
};

// The foe to press heavy at now, or -1: none due (the last press under kPilotHeavyEvery ago; lastAt < 0 is never),
// or none living, non-boss, hurtable, between moves and in reach. The nearest wins.
inline int pilotHeavyPick(const PilotHeavyFoe* foes, std::size_t n, double now, double lastAt) {
    if (!foes || !std::isfinite(now)) return -1;
    if (lastAt >= 0.0 && now < lastAt + kPilotHeavyEvery) return -1;
    int best = -1;
    float bestGap = 0.f;
    for (std::size_t i = 0; i < n; ++i) {
        const PilotHeavyFoe& f = foes[i];
        if (!f.alive || f.boss || f.unhurt || !f.between || !(f.gap <= f.reach)) continue;
        if (best < 0 || f.gap < bestGap) {
            best = static_cast<int>(i);
            bestGap = f.gap;
        }
    }
    return best;
}

// What the probe makes the autopilot do for a rule.
enum class BossRuleProbeKind : std::uint8_t { None, EdgeOut, RepeatPunish };

struct BossRuleProbeIn {
    double t = 0.0;       // the fight time
    Vec2 lead{}, centre{};
    bool leadIdle = false; // the lead does nothing (no attack, dodge or stun): a press now starts a fresh string
    bool ruleSeen = false; // the boss's run has seen the rule act
};

struct BossRuleProbeOut {
    bool active = false;      // the probe has the stick: the autopilot's own presses are off
    bool steer = false;       // move along `stick` (unit)
    Vec2 stick{};
    bool pressLight = false;  // one light press this tick (a string's first move)
};

// The probe's stages: waiting for its start, erring, coming back (EdgeOut), done (seen) or given up.
enum class BossRuleProbeStage : std::uint8_t { Wait, Err, Back, Done, GaveUp };

class BossRuleProbe {
public:
    // How long it tries before it gives up (s), and how far inside the edge it comes back to (m).
    static constexpr double kGiveUpAfter = 12.0;
    static constexpr float kBackInside = 1.0f;

    // `idleGap`: how long the lead stands idle before a RepeatPunish press, past the light string's chain gap
    // (ArenaFighter::chainGap), so each press starts a fresh string with the same first move.
    void reset(BossRuleProbeKind kind, float edgeRadius, double startAt, double idleGap = 0.5) {
        kind_ = kind;
        edge_ = edgeRadius;
        startAt_ = startAt;
        idleGap_ = idleGap > 0.0 ? idleGap : 0.0;
        idleSince_ = -1.0;
        stage_ = kind == BossRuleProbeKind::None ? BossRuleProbeStage::Done : BossRuleProbeStage::Wait;
        presses_ = 0;
        lastPressAt_ = 0.0;
        busySince_ = false;
    }
    BossRuleProbeKind kind() const { return kind_; }
    BossRuleProbeStage stage() const { return stage_; }
    int presses() const { return presses_; }

    BossRuleProbeOut step(const BossRuleProbeIn& in) {
        BossRuleProbeOut o;
        if (stage_ == BossRuleProbeStage::Wait) {
            if (!(in.t >= startAt_)) return o;
            stage_ = BossRuleProbeStage::Err;
        }
        if (stage_ == BossRuleProbeStage::Err && in.t >= startAt_ + kGiveUpAfter) stage_ = BossRuleProbeStage::GaveUp;
        if (stage_ == BossRuleProbeStage::Done || stage_ == BossRuleProbeStage::GaveUp) return o;
        o.active = true;
        const Vec2 out{in.lead.x - in.centre.x, in.lead.y - in.centre.y};
        const float dist = std::sqrt(out.x * out.x + out.y * out.y);
        if (kind_ == BossRuleProbeKind::EdgeOut) {
            if (stage_ == BossRuleProbeStage::Err && in.ruleSeen) stage_ = BossRuleProbeStage::Back;
            if (stage_ == BossRuleProbeStage::Back && dist <= edge_ - kBackInside) {
                stage_ = BossRuleProbeStage::Done;
                o.active = false;
                return o;
            }
            o.steer = true;
            const Vec2 away = dist > 1e-3f ? Vec2{out.x / dist, out.y / dist} : Vec2{1.f, 0.f};
            o.stick = stage_ == BossRuleProbeStage::Err ? away : Vec2{-away.x, -away.y};
            return o;
        }
        // RepeatPunish: two string starts in a row, each from idle, so the same first move starts twice running.
        if (in.ruleSeen) {
            stage_ = BossRuleProbeStage::Done;
            o.active = false;
            return o;
        }
        if (!in.leadIdle) {
            busySince_ = true;
            idleSince_ = -1.0;
            return o;
        }
        if (idleSince_ < 0.0) idleSince_ = in.t;
        // Idle past the chain gap: press, once after each press's move has run (a fresh string), or again a second
        // after a press that started nothing.
        if (in.t - idleSince_ >= idleGap_ && (presses_ == 0 || busySince_ || in.t >= lastPressAt_ + 1.0)) {
            o.pressLight = true;
            ++presses_;
            lastPressAt_ = in.t;
            busySince_ = false;
        }
        return o;
    }

private:
    BossRuleProbeKind kind_ = BossRuleProbeKind::None;
    BossRuleProbeStage stage_ = BossRuleProbeStage::Done;
    float edge_ = 0.f;
    double startAt_ = 0.0;
    int presses_ = 0;
    double lastPressAt_ = 0.0;
    double idleGap_ = 0.5;
    double idleSince_ = -1.0;
    bool busySince_ = false;
};

} // namespace ftcore
