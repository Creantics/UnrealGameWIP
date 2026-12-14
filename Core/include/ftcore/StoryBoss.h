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
//
// The weak point's key (row 2.2): once a counter has the point exposed, the point's own key kind is offered for the lead
// (offerPointKey): a shared blow, the lock's clause read, or a refusal held. A solo fight has no partner to share a blow,
// no clause to find and no refusal to hold, so the beta takes the key for the lead as it takes the counters with no
// button of their own; in play only after the lead's own counter. Each key kind unlocks its point the same way.
//
// The unattended autopilot (a driver for unattended runs, never a player's fight): `hold` tells it to keep its blows off the boss while this phase's weak point has
// not yet opened (exposed or unlocked) and the phase has a move that opens it, so it counters, unlocks and crits in
// every phase instead of draining the stand-in past the phase first. The game gates nothing on it: a player hits when
// they like.
// An unhurt boss on a SurvivalClock takes no hp: a blow on its unlocked weak point (StoryBossTick::blows, counted by the
// host even when the floor held it) is a crit that takes kUnhurtCritShare of the clock off (BossRulesRun::creditClock),
// the boss template's rule. Nothing pierces unhurt while its clock runs. Once the clock is out the rule lifts: the
// blows feed the script, its later phases enter on its health as written, and it ends on its answered offer.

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
    int blows = 0;             // blows the leads landed on the boss's body this tick, those its hp floor held included
};

// The share of an unhurt boss's SurvivalClock that one crit on its unlocked weak point takes off.
inline constexpr float kUnhurtCritShare = 0.1f;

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
    bool hold = false;     // the unattended autopilot keeps its blows off: this phase's weak point has not opened yet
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
        phaseOpened_ = false;
        rules_.reset(def.rules);
        valid_ = bossHpMax > 0 && script_.reset(def, t);
        return valid_;
    }
    bool valid() const { return valid_; }
    const BossScript& script() const { return script_; }
    const BossRulesRun& rules() const { return rules_; }
    // Over: the script ended (its offer answered), or the SurvivalClock of a boss that is not unhurt ran out. An
    // unhurt boss's clock only lifts the rule: its script then runs on, its later phases entering on its health, to
    // its offer. The frame held long enough either way.
    bool over() const {
        return valid_ && (script_.ended() || (rules_.survived() && !rules_.has(BossRule::Unhurt))) && rules_.holdMet();
    }

    const StoryBossOut& tick(const StoryBossTick& in) {
        const BossEvents none{};
        out_.leadHits = 0;
        out_.lost = false;
        out_.hold = false;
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
        rules_.blowsLanded(in.blows); // the unhurt rule refused them: seen, with no hp lost

        // The script's own clock.
        const BossEvents& ev = script_.update(in.t);
        for (const BossEvent& e : ev) out_.events.push(e);
        for (const BossEvent& e : ev) {
            if (e.type == BossEventType::PhaseChanged) phaseOpened_ = false;
            if (e.type == BossEventType::Exposed || e.type == BossEventType::Unlocked) phaseOpened_ = true;
            if (e.type == BossEventType::Landed) ++out_.leadHits;
            if (e.type == BossEventType::Lost) out_.lost = true;
            if (e.type == BossEventType::Exposed || e.type == BossEventType::Unlocked) mark(StoryBossMark::WeakPointOpened);
            if (e.type == BossEventType::Tell && script_.move(e.move).harmsWard) mark(StoryBossMark::WardThreatened);
            if (e.type == BossEventType::Ended) mark(StoryBossMark::OfferAnswered);
            if (e.type == BossEventType::PhaseChanged && e.value + 1 == static_cast<int>(def_->phaseCount))
                mark(StoryBossMark::LastPhase);
        }
        if (script_.state() == BossState::Window) tryCounter(in);

        // An unhurt boss on a clock: a blow on its unlocked point is a crit that moves the win forward.
        if (in.blows > 0 && rules_.has(BossRule::Unhurt) && rules_.has(BossRule::SurvivalClock) && !rules_.survived() &&
            script_.unlocked()) {
            for (int b = 0; b < in.blows && !rules_.survived(); ++b) {
                rules_.creditClock(kUnhurtCritShare * def_->rules.survivalSeconds);
                BossEvent crit;
                crit.type = BossEventType::Crit;
                crit.move = script_.current();
                crit.at = in.t;
                out_.events.push(crit);
            }
        }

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
        out_.hold = !out_.over && !phaseOpened_ && !script_.exposed() && !script_.unlocked() && phaseOpens(script_.phase());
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
        offerPointKey(in.t);
    }

    // Whether phase p has a move whose counter exposes or unlocks the weak point.
    bool phaseOpens(std::size_t p) const {
        if (p >= def_->phaseCount) return false;
        const BossPhaseDef& ph = def_->phases[p];
        for (std::uint8_t i = 0; i < ph.moveCount; ++i) {
            const BossMoveDef& m = def_->moves[ph.moves[i]];
            if (m.exposeSeconds > 0.0f || m.unlocksOnCounter) return true;
        }
        return false;
    }

    // The point's own key, offered once a counter has it exposed (or while it is unlocked, to keep it open).
    void offerPointKey(double t) {
        if (!(script_.exposed() || script_.unlocked())) return;
        const UnlockKey key = bossUnlockKey(def_->key);
        if (key == kUnlockSharedBlow)
            script_.sharedBlow(t);
        else
            script_.offerKey(key, t, key == kUnlockReadClause ? def_->lock.clause : static_cast<std::uint16_t>(0));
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
    bool phaseOpened_ = false; // the weak point has opened (exposed or unlocked) in this phase
    std::uint8_t seenBefore_ = 0;
    std::uint8_t marks_ = 0;
};

} // namespace ftcore
