#pragma once

// A special fight's own rule (row 2.3): fights that are not plain fights. An arena encounter row may carry a `rule`
// (Encounter.h EncounterEntry::rule); the arena host runs one FightRuleRun beside the fight and does what it says.
// Header-only, no allocation, plain data.
//
//   bout:     the fight ends at a count of the lead's landed blows, not at 0 hp (the foes are kept up until then);
//   hold:     the party holds for `seconds` (a gate, a siege): the foes are kept up, and the clock running out wins;
//   protect:  someone the party keeps (the fight's ally body): the ward's hp, drained by the foes' blows on the ally;
//             it running out loses the fight; the fight is won as usual;
//   race:     the fight is won as usual, but within `seconds` (a race, a chase): the clock running out loses it;
//   by_hand:  the lead fights by hand: no aimed shot (the gun's light is the kit's own chain);
//   siege:    a hold that also keeps someone: the foes are kept up, the clock running out wins, and the ward running
//             out (as protect) loses first.
//
// The host reads back, each tick: whether the foes are kept up (their hp floor 1), whether the fight ends now (won or
// lost), and the rule's first act (one run line).

#include <cmath>
#include <cstdint>
#include <string_view>

namespace ftcore {

enum class FightRuleKind : std::uint8_t { None, Bout, Hold, Protect, Race, ByHand, Siege }; // append only
inline constexpr std::uint8_t kFightRuleKinds = 7;

// "none", "bout", "hold", "protect", "race", "by_hand", "siege". A literal.
inline const char* fightRuleName(FightRuleKind k) {
    switch (k) {
    case FightRuleKind::None: return "none";
    case FightRuleKind::Bout: return "bout";
    case FightRuleKind::Hold: return "hold";
    case FightRuleKind::Protect: return "protect";
    case FightRuleKind::Race: return "race";
    case FightRuleKind::ByHand: return "by_hand";
    case FightRuleKind::Siege: return "siege";
    }
    return "none";
}

inline bool fightRuleFromName(std::string_view name, FightRuleKind& out) {
    for (std::uint8_t i = 1; i < kFightRuleKinds; ++i) {
        const FightRuleKind k = static_cast<FightRuleKind>(i);
        if (name == fightRuleName(k)) {
            out = k;
            return true;
        }
    }
    return false;
}

struct FightRuleDef {
    FightRuleKind kind = FightRuleKind::None;
    int hits = 0;         // Bout: 1..99 landed blows
    float seconds = 0.0f; // Hold, Race, Siege: 10..900
    int wardHp = 0;       // Protect, Siege: 1..100000
};

// A fight won by outlasting its clock with the foes kept up (a hold, a siege): the autopilot holds out there
// (ArenaFight::setAutopilotHolds). Not a bout (won by blows) or a race (lost on the clock).
inline bool fightRuleOutlasts(FightRuleKind k) { return k == FightRuleKind::Hold || k == FightRuleKind::Siege; }

inline bool fightRuleIn(float v, float lo, float hi) { return v >= lo && v <= hi; } // false for NaN

// The kind's own number in range and the others unset.
inline bool validFightRule(const FightRuleDef& d) {
    switch (d.kind) {
    case FightRuleKind::None:
    case FightRuleKind::ByHand: return d.hits == 0 && d.seconds == 0.0f && d.wardHp == 0;
    case FightRuleKind::Bout: return d.hits >= 1 && d.hits <= 99 && d.seconds == 0.0f && d.wardHp == 0;
    case FightRuleKind::Hold:
    case FightRuleKind::Race: return fightRuleIn(d.seconds, 10.0f, 900.0f) && d.hits == 0 && d.wardHp == 0;
    case FightRuleKind::Protect: return d.wardHp >= 1 && d.wardHp <= 100000 && d.hits == 0 && d.seconds == 0.0f;
    case FightRuleKind::Siege:
        return fightRuleIn(d.seconds, 10.0f, 900.0f) && d.wardHp >= 1 && d.wardHp <= 100000 && d.hits == 0;
    }
    return false;
}

enum class FightRuleEnd : std::uint8_t { None, Won, Lost };

struct FightRuleTick {
    float dt = 0.0f;        // seconds since the last tick
    int leadBlows = 0;      // the lead's blows that landed on a foe this tick
    int wardDamage = 0;     // hp the foes' blows took from the ally this tick
};

class FightRuleRun {
public:
    void reset(const FightRuleDef& def) {
        def_ = validFightRule(def) ? def : FightRuleDef{};
        clock_ = 0.0f;
        blows_ = 0;
        ward_ = def_.wardHp;
        end_ = FightRuleEnd::None;
        seen_ = false;
    }

    FightRuleKind kind() const { return def_.kind; }
    bool active() const { return def_.kind != FightRuleKind::None; }
    // The foes stay up (hp floor 1) until the rule ends the fight: a bout runs to its count, a hold and a siege to
    // their clock.
    bool keepFoesUp() const {
        return end_ == FightRuleEnd::None && (def_.kind == FightRuleKind::Bout || def_.kind == FightRuleKind::Hold ||
                                              def_.kind == FightRuleKind::Siege);
    }
    // The lead may not aim a shot.
    bool byHand() const { return def_.kind == FightRuleKind::ByHand; }
    float clock() const { return clock_; }
    int blows() const { return blows_; }
    int ward() const { return ward_; }
    FightRuleEnd end() const { return end_; }
    bool seen() const { return seen_; }

    // One tick. Returns the end it reached this tick (None while it goes on, and after it has ended).
    FightRuleEnd tick(const FightRuleTick& in) {
        if (!active() || end_ != FightRuleEnd::None) return FightRuleEnd::None;
        if (in.dt > 0.0f && std::isfinite(in.dt)) clock_ += in.dt;
        switch (def_.kind) {
        case FightRuleKind::Bout:
            if (in.leadBlows > 0) {
                blows_ += in.leadBlows;
                seen_ = true;
            }
            if (blows_ >= def_.hits) end_ = FightRuleEnd::Won;
            break;
        case FightRuleKind::Hold:
            seen_ = true;
            if (clock_ >= def_.seconds) end_ = FightRuleEnd::Won;
            break;
        case FightRuleKind::Race:
            seen_ = true;
            if (clock_ >= def_.seconds) end_ = FightRuleEnd::Lost;
            break;
        case FightRuleKind::Protect:
            if (in.wardDamage > 0) {
                ward_ = ward_ > in.wardDamage ? ward_ - in.wardDamage : 0;
                seen_ = true;
            }
            if (ward_ <= 0) end_ = FightRuleEnd::Lost;
            break;
        case FightRuleKind::ByHand:
            seen_ = true;
            break;
        case FightRuleKind::Siege:
            seen_ = true;
            if (in.wardDamage > 0) ward_ = ward_ > in.wardDamage ? ward_ - in.wardDamage : 0;
            if (ward_ <= 0)
                end_ = FightRuleEnd::Lost; // the one kept is lost before the clock can save the fight
            else if (clock_ >= def_.seconds)
                end_ = FightRuleEnd::Won;
            break;
        case FightRuleKind::None: break;
        }
        return end_;
    }

private:
    FightRuleDef def_{};
    float clock_ = 0.0f;
    int blows_ = 0;
    int ward_ = 0;
    FightRuleEnd end_ = FightRuleEnd::None;
    bool seen_ = false;
};

} // namespace ftcore
