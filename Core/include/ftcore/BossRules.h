#pragma once

// A boss's own rules beside its BossScript (row 2.2): the special rule each main-path boss fight names that the
// move table cannot say. A boss script file may carry a `rules` block (ArenaBoss.h importBossScript reads it into
// BossScriptDef::rules); the arena host ticks one BossRulesRun beside the BossScript and asks it the rule's
// questions. Header-only, no allocation, plain data. Times in seconds, distances in metres, the arena's ground
// plane (x, y) with the ring centre given by the host.
//
//   BossRulesRun rules; rules.reset(def.rules);
//   dmg = rules.damageAllowed(dmg);                 // Unhurt: a blow never takes hp
//   if (rules.tickClock(dt)) win();                 // SurvivalClock: lasted the clock
//   if (rules.onLeadMove(kind)) counterIt();        // RepeatPunish: the same move kind twice is read and countered
//   bossAt = rules.ringPoint(centre);               // RingPath: where the boss runs on its ring
//   if (rules.outside(lead, centre)) loseExchange(); // EdgeOut: past the push-out or platform edge
//   if (rules.swingHits(lead, partner, centre)) hit(); // SwingHazard: in the swing's sector at its top, outside the partner's ring
//   rules.setHold(on); rules.holdMet();             // HoldToggle: the frame held on a toggle, for long enough
//   rules.seen(BossRule::...)                       // the first time a rule acted, for the run line

#include "ftcore/Explore.h" // Vec2

#include <cmath>
#include <cstdint>
#include <string_view>

namespace ftcore {

enum class BossRule : std::uint8_t { Unhurt, SurvivalClock, RepeatPunish, RingPath, EdgeOut, SwingHazard, HoldToggle }; // append only
inline constexpr std::uint8_t kBossRuleKinds = 7;

// "unhurt", "survival_clock", "repeat_punish", "ring_path", "edge_out", "swing_hazard", "hold_toggle". A literal.
inline const char* bossRuleName(BossRule r) {
    switch (r) {
    case BossRule::Unhurt: return "unhurt";
    case BossRule::SurvivalClock: return "survival_clock";
    case BossRule::RepeatPunish: return "repeat_punish";
    case BossRule::RingPath: return "ring_path";
    case BossRule::EdgeOut: return "edge_out";
    case BossRule::SwingHazard: return "swing_hazard";
    case BossRule::HoldToggle: return "hold_toggle";
    }
    return "unhurt";
}

inline bool bossRuleFromName(std::string_view name, BossRule& out) {
    for (std::uint8_t i = 0; i < kBossRuleKinds; ++i) {
        const BossRule r = static_cast<BossRule>(i);
        if (name == bossRuleName(r)) {
            out = r;
            return true;
        }
    }
    return false;
}

inline constexpr std::uint8_t bossRuleBit(BossRule r) { return static_cast<std::uint8_t>(1u << static_cast<unsigned>(r)); }

struct BossRulesDef {
    std::uint8_t mask = 0;          // bossRuleBit of each rule on
    float survivalSeconds = 0.0f;   // SurvivalClock: 10..900
    float ringRadius = 0.0f;        // RingPath: 2..12 m
    float ringSpeed = 0.0f;         // RingPath: 0.1..3 rad/s
    float edgeRadius = 0.0f;        // EdgeOut: 3..15 m from the centre
    float swingPeriod = 0.0f;       // SwingHazard: 2..20 s from top to top
    float swingTopSeconds = 0.0f;   // SwingHazard: 0.2..3 s the swing stays at its top (the hit time)
    float swingHalfAngle = 0.0f;    // SwingHazard: 0.1..1.6 rad either side of its line
    float safeRadius = 0.0f;        // SwingHazard: 0.5..4 m round the partner where it never hits
    float holdSeconds = 0.0f;       // HoldToggle: 1..120 s of hold the fight needs

    bool has(BossRule r) const { return (mask & bossRuleBit(r)) != 0; }
};

inline bool bossRulesIn(float v, float lo, float hi) { return v >= lo && v <= hi; } // false for NaN

// Each rule on has its numbers in range, and each rule off has none set (no stray tuning). SurvivalClock needs
// Unhurt or not: an unhurt boss with no clock can only end by its offer, which the BossScript checks.
inline bool validBossRules(const BossRulesDef& d) {
    if (d.mask >= (1u << kBossRuleKinds)) return false;
    const auto pair = [&d](BossRule r, bool inRange, bool anySet) { return d.has(r) ? inRange : !anySet; };
    return pair(BossRule::SurvivalClock, bossRulesIn(d.survivalSeconds, 10.0f, 900.0f), d.survivalSeconds != 0.0f) &&
           pair(BossRule::RingPath, bossRulesIn(d.ringRadius, 2.0f, 12.0f) && bossRulesIn(d.ringSpeed, 0.1f, 3.0f),
                d.ringRadius != 0.0f || d.ringSpeed != 0.0f) &&
           pair(BossRule::EdgeOut, bossRulesIn(d.edgeRadius, 3.0f, 15.0f), d.edgeRadius != 0.0f) &&
           pair(BossRule::SwingHazard,
                bossRulesIn(d.swingPeriod, 2.0f, 20.0f) && bossRulesIn(d.swingTopSeconds, 0.2f, 3.0f) &&
                    d.swingTopSeconds < d.swingPeriod && bossRulesIn(d.swingHalfAngle, 0.1f, 1.6f) &&
                    bossRulesIn(d.safeRadius, 0.5f, 4.0f),
                d.swingPeriod != 0.0f || d.swingTopSeconds != 0.0f || d.swingHalfAngle != 0.0f || d.safeRadius != 0.0f) &&
           pair(BossRule::HoldToggle, bossRulesIn(d.holdSeconds, 1.0f, 120.0f), d.holdSeconds != 0.0f);
}

inline constexpr std::uint8_t kBossNoLeadMove = 0xFF;

class BossRulesRun {
public:
    void reset(const BossRulesDef& def) {
        def_ = def;
        clock_ = 0.0f;
        credit_ = 0.0f;
        held_ = 0.0f;
        holding_ = false;
        lastMove_ = kBossNoLeadMove;
        seen_ = 0;
        survived_ = false;
    }

    const BossRulesDef& def() const { return def_; }
    bool has(BossRule r) const { return def_.has(r); }
    // A rule has acted at least once this fight (the run line's "rule seen").
    bool seen(BossRule r) const { return (seen_ & bossRuleBit(r)) != 0; }
    std::uint8_t seenMask() const { return seen_; }
    float clock() const { return clock_; }

    // Unhurt: a blow takes nothing (and is seen) until a SurvivalClock has run out; then the rule lifts and the blow
    // is as given, so the script runs on to its later phases. Otherwise the blow as given. Negative damage is never
    // healing.
    int damageAllowed(int damage) {
        if (damage <= 0) return 0;
        if (!has(BossRule::Unhurt) || survived_) return damage;
        mark(BossRule::Unhurt);
        return 0;
    }

    // Blows that landed on the boss's body while Unhurt stands are blows it refused, and the rule is seen. The arena's
    // hp floor holds the boss at its full hp while the rule stands, so no hp is lost for damageAllowed to refuse: the
    // blows themselves tell. Nothing once the clock has lifted the rule, nor for a boss without it.
    void blowsLanded(int blows) {
        if (blows > 0 && has(BossRule::Unhurt) && !survived_) mark(BossRule::Unhurt);
    }

    // Time passes (dt seconds; a bad dt is no time). True on the one tick the SurvivalClock runs out: the party lasted.
    bool tickClock(float dt) {
        if (!(dt > 0.0f) || !std::isfinite(dt)) return false;
        clock_ += dt;
        if (holding_ && has(BossRule::HoldToggle)) {
            held_ += dt;
            mark(BossRule::HoldToggle);
        }
        if (!has(BossRule::SurvivalClock) || survived_) return false;
        mark(BossRule::SurvivalClock);
        if (clock_ + credit_ >= def_.survivalSeconds) {
            survived_ = true;
            return true;
        }
        return false;
    }
    // A crit on the unlocked weak point of a boss on a SurvivalClock moves the fight's win forward by `seconds` (the
    // boss template's rule: in a fight won without damage, a hit on the weak point brings the win nearer). The clock
    // itself, which the ring and the swing run on, is not moved. True on the one call that runs the clock out.
    bool creditClock(float seconds) {
        if (!(seconds > 0.0f) || !std::isfinite(seconds) || !has(BossRule::SurvivalClock) || survived_) return false;
        credit_ += seconds;
        if (clock_ + credit_ >= def_.survivalSeconds) {
            survived_ = true;
            return true;
        }
        return false;
    }
    float clockCredit() const { return credit_; }
    bool survived() const { return survived_; }
    float clockLeft() const {
        const float spent = clock_ + credit_;
        return has(BossRule::SurvivalClock) ? (spent >= def_.survivalSeconds ? 0.0f : def_.survivalSeconds - spent) : 0.0f;
    }

    // RepeatPunish: the lead's move kind (any small id the host uses). True when it repeats the last one: the boss
    // has read it and counters. A kind of kBossNoLeadMove is no move and forgets nothing.
    bool onLeadMove(std::uint8_t kind) {
        if (kind == kBossNoLeadMove) return false;
        const bool repeat = kind == lastMove_;
        lastMove_ = kind;
        if (!has(BossRule::RepeatPunish) || !repeat) return false;
        mark(BossRule::RepeatPunish);
        return true;
    }

    // RingPath: where the boss stands on its ring at the clock now, round `centre`. The centre when the rule is off.
    Vec2 ringPoint(Vec2 centre) {
        if (!has(BossRule::RingPath)) return centre;
        mark(BossRule::RingPath);
        const float a = def_.ringSpeed * clock_;
        return {centre.x + def_.ringRadius * std::cos(a), centre.y + def_.ringRadius * std::sin(a)};
    }
    // RingPath: a counter counts only from inside the ring (the lead within its radius of the centre).
    bool insideRing(Vec2 lead, Vec2 centre) const {
        if (!has(BossRule::RingPath)) return true;
        return dist(lead, centre) <= def_.ringRadius;
    }

    // EdgeOut: the lead stands past the edge (a push-out or a platform's end): the exchange is lost.
    bool outside(Vec2 lead, Vec2 centre) {
        if (!has(BossRule::EdgeOut) || !(dist(lead, centre) > def_.edgeRadius)) return false;
        mark(BossRule::EdgeOut);
        return true;
    }

    // SwingHazard: the swing is at its top for swingTopSeconds of each period, along a line that turns half a circle
    // each period. True when the lead is in its sector then, outside the partner's safe ring.
    bool swingAtTop() const {
        if (!has(BossRule::SwingHazard)) return false;
        const float t = std::fmod(clock_, def_.swingPeriod);
        return t >= def_.swingPeriod - def_.swingTopSeconds;
    }
    bool swingHits(Vec2 lead, Vec2 partner, Vec2 centre) {
        if (!swingAtTop()) return false;
        mark(BossRule::SwingHazard);
        if (dist(lead, partner) <= def_.safeRadius) return false;
        const float k = std::floor(clock_ / def_.swingPeriod);
        const float line = 3.14159265f * std::fmod(k, 2.0f); // 0 or pi: one side of the room, then the other
        const float dx = lead.x - centre.x, dy = lead.y - centre.y;
        if (dx == 0.0f && dy == 0.0f) return true; // under the swing's pivot
        float off = std::atan2(dy, dx) - line;
        while (off > 3.14159265f) off -= 6.2831853f;
        while (off < -3.14159265f) off += 6.2831853f;
        return std::fabs(off) <= def_.swingHalfAngle;
    }

    // HoldToggle: the hold is a toggle, not a held button: each press flips it; time held counts while on.
    void toggleHold() { holding_ = !holding_; }
    void setHold(bool on) { holding_ = on; }
    bool holding() const { return holding_; }
    float held() const { return held_; }
    bool holdMet() const { return !has(BossRule::HoldToggle) || held_ >= def_.holdSeconds; }

private:
    static float dist(Vec2 a, Vec2 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
    void mark(BossRule r) { seen_ = static_cast<std::uint8_t>(seen_ | bossRuleBit(r)); }

    BossRulesDef def_{};
    float clock_ = 0.0f;
    float credit_ = 0.0f; // creditClock: seconds the weak point's crits took off the SurvivalClock
    float held_ = 0.0f;
    bool holding_ = false;
    bool survived_ = false;
    std::uint8_t lastMove_ = kBossNoLeadMove;
    std::uint8_t seen_ = 0;
};

} // namespace ftcore
