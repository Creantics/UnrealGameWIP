#pragma once

// A story boss's script and rules run beside its arena body (row 2.2). The arena fight plays the stand-in kind's own
// moves; this runs the boss's own script (BossScript.h, Data/Battle/boss_script/<id>.json, named by the fight's
// encounter row) and its rules (BossRules.h) on the same clock, and tells the host what to do to the arena fight each
// tick. Header-only, no allocation after reset. UFTArenaRunner hosts one (FTStoryBossHost); tests drive it directly.
//
// Each tick the host passes the fight time, the boss's arena hp, where the lead, the partner and the ring's centre
// stand, and the lead's move kind if one started; it reads back:
//   - hpFloor: the floor the host sets on the boss's arena body (ArenaFight::setEnemyHpFloor): its whole hp while it is
//     Unhurt and its clock runs; 1 until the script is over (its offer answered, its clock run out) and the frame has
//     been held long enough; 0 after, so the fight can be won;
//   - leadHits: hits the lead takes this tick (a landed move; a rule's: a repeated move, past the edge, the swing at its
//     top), which the host turns into hp (ArenaFight::ruleHurt, which never takes the last hp);
//   - bossAt / steer: the RingPath point the boss is on;
//   - newlySeen: the rules that acted for the first time this tick (one run line each);
//   - events: the script's own events this tick (tells, windows, phases, the end).
// While a window is open its counter is tried: with autoplay always (on the count, by both leads for a carry, the offer
// answered, the frame held from the start); in play when the lead's input gave it (guard, dodge, strike), and for the
// counters with no button of their own. A counter from outside a RingPath ring does not count, so that move lands.
//
// The boss's arena hp loss feeds the script (scaled to the script's hp), so its phases follow the fight. A blow while
// the script's weak point is exposed or unlocked is a crit on the script.

#include "ftcore/BossRules.h"
#include "ftcore/BossScript.h"
#include "ftcore/CombatInputs.h"

#include <algorithm>
#include <cstdint>

namespace ftcore {

// What the script itself shows of a boss's own rule, for the run line of a boss whose special is in its moves: its weak
// point opened (by a counter, a key or a shared blow), its ward threatened (a move that harms it begins), its offer
// answered, its last phase reached.
enum class StoryBossMark : std::uint8_t { WeakPointOpened, WardThreatened, OfferAnswered, LastPhase }; // append only
inline constexpr std::uint8_t kStoryBossMarks = 4;
inline const char* storyBossMarkName(StoryBossMark m) {
    switch (m) {
    case StoryBossMark::WeakPointOpened: return "weak_point_opened";
    case StoryBossMark::WardThreatened: return "ward_threatened";
    case StoryBossMark::OfferAnswered: return "offer_answered";
    case StoryBossMark::LastPhase: return "last_phase";
    }
    return "weak_point_opened";
}
inline constexpr std::uint8_t storyBossMarkBit(StoryBossMark m) {
    return static_cast<std::uint8_t>(1u << static_cast<unsigned>(m));
}

struct StoryBossTick {
    double t = 0.0;            // the fight time
    int bossHp = 0;            // the boss's arena hp now
    Vec2 lead{}, partner{}, centre{};
    bool hasPartner = false;
    std::uint8_t leadMove = kBossNoLeadMove; // a lead move kind that started this tick, else kBossNoLeadMove
    std::uint16_t leadCounters = 0;          // bossCounterBit of each counter the lead's input gave this tick
    bool autoplay = false;
};

inline constexpr std::uint16_t bossCounterBit(BossCounter c) {
    return static_cast<std::uint16_t>(1u << static_cast<unsigned>(c));
}
// The counters a lead gives with a button (guard, dodge, a strike, a strike on the count). The rest (listen, get
// clear, recover, take half, carry together, answer) have no button of their own in the beta: they are taken for
// the lead while the window is open.
inline constexpr std::uint16_t kBossButtonCounters =
    static_cast<std::uint16_t>(bossCounterBit(BossCounter::Guard) | bossCounterBit(BossCounter::Dodge) |
                               bossCounterBit(BossCounter::Strike) | bossCounterBit(BossCounter::StrikeOnCount));

struct StoryBossOut {
    int hpFloor = 0;
    int leadHits = 0;
    Vec2 bossAt{};
    bool steer = false;
    bool over = false;     // the script is over: the boss can fall
    bool lost = false;     // the ward fell this tick
    std::uint8_t newlySeen = 0;
    std::uint8_t newMarks = 0; // storyBossMarkBit of each mark shown for the first time this tick
    BossEvents events{};
};

class StoryBossRun {
public:
    // Starts the def (kept by reference) at t over an arena body of `bossHpMax`. False (and inert) for a bad def or hp.
    bool reset(const BossScriptDef& def, double t, int bossHpMax) {
        def_ = &def;
        hpMax_ = bossHpMax;
        lastHp_ = bossHpMax;
        lastT_ = t;
        edgeAt_ = swingAt_ = -1e9;
        out_ = StoryBossOut{};
        seenBefore_ = 0;
        marks_ = 0;
        rules_.reset(def.rules);
        valid_ = bossHpMax > 0 && script_.reset(def, t);
        return valid_;
    }
    bool valid() const { return valid_; }
    const BossScript& script() const { return script_; }
    const BossRulesRun& rules() const { return rules_; }
    bool over() const { return valid_ && (script_.ended() || rules_.survived()) && rules_.holdMet(); }

    const StoryBossOut& tick(const StoryBossTick& in) {
        const BossEvents none{};
        out_.leadHits = 0;
        out_.lost = false;
        out_.newlySeen = 0;
        out_.newMarks = 0;
        out_.events = none;
        if (!valid_) return out_;
        const float dt = static_cast<float>(std::max(0.0, in.t - lastT_));
        lastT_ = std::max(lastT_, in.t);
        if (in.autoplay && rules_.has(BossRule::HoldToggle) && !rules_.holding()) rules_.setHold(true);
        rules_.tickClock(dt);

        // The arena's hp loss, as the script's.
        const int lost = lastHp_ - in.bossHp;
        lastHp_ = in.bossHp;
        if (lost > 0) {
            const int amount = std::max(1, static_cast<int>(static_cast<long long>(lost) * def_->hp / hpMax_));
            const bool weak = script_.exposed() || script_.unlocked();
            script_.hit(rules_.damageAllowed(amount), weak, in.t);
        }

        // The script's own clock.
        const BossEvents& ev = script_.update(in.t);
        for (const BossEvent& e : ev) out_.events.push(e);
        for (const BossEvent& e : ev) {
            if (e.type == BossEventType::Landed) ++out_.leadHits;
            if (e.type == BossEventType::Lost) out_.lost = true;
            if (e.type == BossEventType::Exposed || e.type == BossEventType::Unlocked) mark(StoryBossMark::WeakPointOpened);
            if (e.type == BossEventType::Tell && script_.move(e.move).harmsWard) mark(StoryBossMark::WardThreatened);
            if (e.type == BossEventType::Ended) mark(StoryBossMark::OfferAnswered);
            if (e.type == BossEventType::PhaseChanged && e.value + 1 == static_cast<int>(def_->phaseCount))
                mark(StoryBossMark::LastPhase);
        }
        if (script_.state() == BossState::Window) tryCounter(in);

        // The rules on the lead.
        if (in.leadMove != kBossNoLeadMove && rules_.onLeadMove(in.leadMove)) ++out_.leadHits;
        if (rules_.has(BossRule::EdgeOut) && in.t - edgeAt_ >= 1.0 && rules_.outside(in.lead, in.centre)) {
            edgeAt_ = in.t;
            ++out_.leadHits;
        }
        if (rules_.has(BossRule::SwingHazard) && in.t - swingAt_ >= def_->rules.swingTopSeconds &&
            rules_.swingHits(in.lead, in.hasPartner ? in.partner : Vec2{1e9f, 1e9f}, in.centre)) {
            swingAt_ = in.t;
            ++out_.leadHits;
        }
        out_.steer = rules_.has(BossRule::RingPath);
        out_.bossAt = rules_.ringPoint(in.centre);

        out_.over = over();
        if (out_.over)
            out_.hpFloor = 0;
        else if (rules_.has(BossRule::Unhurt) && !rules_.survived())
            out_.hpFloor = hpMax_;
        else
            out_.hpFloor = 1;
        const std::uint8_t seen = rules_.seenMask();
        out_.newlySeen = static_cast<std::uint8_t>(seen & ~seenBefore_);
        seenBefore_ = seen;
        return out_;
    }

    std::uint8_t marks() const { return marks_; }

private:
    void mark(StoryBossMark m) {
        const std::uint8_t bit = storyBossMarkBit(m);
        if ((marks_ & bit) == 0) out_.newMarks = static_cast<std::uint8_t>(out_.newMarks | bit);
        marks_ = static_cast<std::uint8_t>(marks_ | bit);
    }

    // The open window's counter: by autoplay, by the lead's input, or taken for the lead when it has no button.
    void tryCounter(const StoryBossTick& in) {
        const BossMoveDef& m = script_.move(script_.current());
        const std::uint16_t bit = bossCounterBit(m.counter);
        if (!in.autoplay && (kBossButtonCounters & bit) != 0 && (in.leadCounters & bit) == 0) return;
        if (!rules_.insideRing(in.lead, in.centre)) return; // countered from outside the ring: it lands
        // An unhurt boss on a clock ends by its clock: its offer waits until the clock has run out.
        if (script_.current() == kBossOffer && rules_.has(BossRule::SurvivalClock) && !rules_.survived()) return;
        if (m.needsAnswer) script_.answer(in.t);
        if (m.needsWatch) script_.setWatched(true, in.t);
        if (m.counter == BossCounter::CarryTogether) script_.counter(m.counter, kLeadB, in.t, true);
        script_.counter(m.counter, kLeadA, in.t, true);
        if (script_.exposed() || script_.unlocked()) script_.sharedBlow(in.t);
    }

    const BossScriptDef* def_ = nullptr;
    BossScript script_{};
    BossRulesRun rules_{};
    StoryBossOut out_{};
    double lastT_ = 0.0;
    double edgeAt_ = -1e9;
    double swingAt_ = -1e9;
    int hpMax_ = 0;
    int lastHp_ = 0;
    bool valid_ = false;
    std::uint8_t seenBefore_ = 0;
    std::uint8_t marks_ = 0;
};

} // namespace ftcore
