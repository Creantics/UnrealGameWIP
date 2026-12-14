// A boss's own rules beside its script (BossRules.h, row 2.2): one case per rule, the validity check, and no
// allocation while a fight runs. Made-up numbers only.

#include "ftcore/ArenaBoss.h"
#include "ftcore/ArenaPilotAids.h"
#include "ftcore/BossRules.h"
#include "ftcore/BossScript.h"
#include "ftcore/Encounter.h"
#include "ftcore/StoryBoss.h"

#include "AllocCounter.h"
#include "BossAutoplay.h"
#include "TestAssets.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

BossRulesDef only(BossRule r) {
    BossRulesDef d;
    d.mask = bossRuleBit(r);
    switch (r) {
    case BossRule::SurvivalClock: d.survivalSeconds = 30.0f; break;
    case BossRule::RingPath: d.ringRadius = 5.0f; d.ringSpeed = 1.0f; break;
    case BossRule::EdgeOut: d.edgeRadius = 6.0f; break;
    case BossRule::SwingHazard:
        d.swingPeriod = 4.0f;
        d.swingTopSeconds = 1.0f;
        d.swingHalfAngle = 0.5f;
        d.safeRadius = 1.5f;
        break;
    case BossRule::HoldToggle: d.holdSeconds = 10.0f; break;
    case BossRule::Unhurt:
    case BossRule::RepeatPunish: break;
    }
    return d;
}

} // namespace

TEST_CASE("boss rules: names round-trip, and each rule alone is a valid def") {
    for (std::uint8_t i = 0; i < kBossRuleKinds; ++i) {
        const BossRule r = static_cast<BossRule>(i);
        BossRule back = BossRule::Unhurt;
        CHECK(bossRuleFromName(bossRuleName(r), back));
        CHECK(back == r);
        CHECK(validBossRules(only(r)));
    }
    BossRule x = BossRule::Unhurt;
    CHECK_FALSE(bossRuleFromName("dance", x));
    CHECK(validBossRules(BossRulesDef{})); // no rule: a plain boss
}

TEST_CASE("boss rules: out-of-range, stray or NaN numbers are refused") {
    BossRulesDef d = only(BossRule::SurvivalClock);
    d.survivalSeconds = 5.0f;
    CHECK_FALSE(validBossRules(d));
    d.survivalSeconds = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(validBossRules(d));
    BossRulesDef stray; // tuning for a rule that is off
    stray.edgeRadius = 6.0f;
    CHECK_FALSE(validBossRules(stray));
    BossRulesDef swing = only(BossRule::SwingHazard);
    swing.swingTopSeconds = swing.swingPeriod; // never off its top
    CHECK_FALSE(validBossRules(swing));
    BossRulesDef bad;
    bad.mask = 0x80; // past the last rule
    CHECK_FALSE(validBossRules(bad));
}

TEST_CASE("boss rules: Unhurt takes no hp, and only an unhurt boss is seen doing it") {
    BossRulesRun r;
    r.reset(only(BossRule::Unhurt));
    CHECK(r.damageAllowed(120) == 0);
    CHECK(r.seen(BossRule::Unhurt));
    BossRulesRun plain;
    plain.reset(BossRulesDef{});
    CHECK(plain.damageAllowed(120) == 120);
    CHECK(plain.damageAllowed(-5) == 0); // never healing
    CHECK_FALSE(plain.seen(BossRule::Unhurt));
}

TEST_CASE("boss rules: the SurvivalClock ends the fight once, when it runs out") {
    BossRulesRun r;
    r.reset(only(BossRule::SurvivalClock));
    int ends = 0;
    for (int i = 0; i < 400; ++i)
        if (r.tickClock(0.1f)) ++ends;
    CHECK(ends == 1);
    CHECK(r.survived());
    CHECK(r.clockLeft() == 0.0f);
    CHECK(r.seen(BossRule::SurvivalClock));
    BossRulesRun bad;
    bad.reset(only(BossRule::SurvivalClock));
    CHECK_FALSE(bad.tickClock(std::numeric_limits<float>::infinity()));
    CHECK_FALSE(bad.tickClock(-1.0f));
    CHECK(bad.clock() == 0.0f);
}

TEST_CASE("boss rules: RepeatPunish counters the same move kind twice in a row, never a change") {
    BossRulesRun r;
    r.reset(only(BossRule::RepeatPunish));
    CHECK_FALSE(r.onLeadMove(1));
    CHECK_FALSE(r.onLeadMove(2));
    CHECK(r.onLeadMove(2));
    CHECK(r.seen(BossRule::RepeatPunish));
    CHECK_FALSE(r.onLeadMove(kBossNoLeadMove));
    CHECK(r.onLeadMove(2)); // no move in between forgets nothing
    BossRulesRun off;
    off.reset(BossRulesDef{});
    off.onLeadMove(3);
    CHECK_FALSE(off.onLeadMove(3));
}

TEST_CASE("boss rules: RingPath runs the boss round its ring, and counters count only from inside it") {
    BossRulesRun r;
    r.reset(only(BossRule::RingPath));
    const Vec2 c{10.0f, 20.0f};
    const Vec2 p0 = r.ringPoint(c);
    CHECK(p0.x == doctest::Approx(15.0f));
    CHECK(p0.y == doctest::Approx(20.0f));
    r.tickClock(3.14159265f / 2.0f); // a quarter turn at 1 rad/s
    const Vec2 p1 = r.ringPoint(c);
    CHECK(p1.x == doctest::Approx(10.0f).epsilon(0.001));
    CHECK(p1.y == doctest::Approx(25.0f));
    CHECK(r.insideRing({12.0f, 20.0f}, c));
    CHECK_FALSE(r.insideRing({16.0f, 20.0f}, c));
    CHECK(r.seen(BossRule::RingPath));
}

TEST_CASE("boss rules: EdgeOut loses the exchange past the edge, never inside it") {
    BossRulesRun r;
    r.reset(only(BossRule::EdgeOut));
    const Vec2 c{0.0f, 0.0f};
    CHECK_FALSE(r.outside({5.9f, 0.0f}, c));
    CHECK_FALSE(r.seen(BossRule::EdgeOut));
    CHECK(r.outside({0.0f, -6.5f}, c));
    CHECK(r.seen(BossRule::EdgeOut));
}

TEST_CASE("boss rules: SwingHazard hits in its sector at the top, never in the partner's ring or off the top") {
    BossRulesRun r;
    r.reset(only(BossRule::SwingHazard));
    const Vec2 c{0.0f, 0.0f}, partner{-3.0f, 0.0f};
    r.tickClock(1.0f); // off the top (period 4, top for the last 1 s)
    CHECK_FALSE(r.swingAtTop());
    CHECK_FALSE(r.swingHits({3.0f, 0.0f}, partner, c));
    r.tickClock(2.5f); // 3.5 s: at the top of period 0, the line along +x
    CHECK(r.swingAtTop());
    CHECK(r.swingHits({3.0f, 0.2f}, partner, c));
    CHECK_FALSE(r.swingHits({0.0f, 3.0f}, partner, c));  // outside the sector
    CHECK_FALSE(r.swingHits({-2.0f, 0.5f}, partner, c)); // in the partner's ring
    r.tickClock(4.0f); // 7.5 s: the top of period 1, the line along -x
    CHECK(r.swingHits({-3.0f, 1.0f}, {3.0f, 0.0f}, c));
    CHECK_FALSE(r.swingHits({3.0f, 0.2f}, {-3.0f, 0.0f}, c));
    CHECK(r.seen(BossRule::SwingHazard));
}

TEST_CASE("boss rules: HoldToggle counts time held on a toggle, and the need is met only when long enough") {
    BossRulesRun r;
    r.reset(only(BossRule::HoldToggle));
    CHECK_FALSE(r.holdMet());
    r.toggleHold();
    CHECK(r.holding());
    for (int i = 0; i < 60; ++i) r.tickClock(0.1f);
    r.toggleHold(); // let go: time stops counting
    for (int i = 0; i < 60; ++i) r.tickClock(0.1f);
    CHECK(r.held() == doctest::Approx(6.0f));
    CHECK_FALSE(r.holdMet());
    r.setHold(true);
    for (int i = 0; i < 41; ++i) r.tickClock(0.1f);
    CHECK(r.holdMet());
    CHECK(r.seen(BossRule::HoldToggle));
    BossRulesRun off;
    off.reset(BossRulesDef{});
    CHECK(off.holdMet()); // no rule, no need
}

TEST_CASE("boss rules: a fight's ticks allocate nothing") {
    if (!ftcore_test::allocHookInstalled()) return;
    BossRulesDef d;
    d.mask = static_cast<std::uint8_t>(bossRuleBit(BossRule::Unhurt) | bossRuleBit(BossRule::SurvivalClock) |
                                       bossRuleBit(BossRule::RepeatPunish) | bossRuleBit(BossRule::RingPath) |
                                       bossRuleBit(BossRule::EdgeOut) | bossRuleBit(BossRule::SwingHazard) |
                                       bossRuleBit(BossRule::HoldToggle));
    d.survivalSeconds = 60.0f;
    d.ringRadius = 5.0f;
    d.ringSpeed = 1.0f;
    d.edgeRadius = 8.0f;
    d.swingPeriod = 4.0f;
    d.swingTopSeconds = 1.0f;
    d.swingHalfAngle = 0.5f;
    d.safeRadius = 1.0f;
    d.holdSeconds = 5.0f;
    REQUIRE(validBossRules(d));
    BossRulesRun r;
    const auto before = ftcore_test::allocStats().count;
    r.reset(d);
    r.setHold(true);
    int hits = 0;
    for (int i = 0; i < 1000; ++i) {
        r.tickClock(0.05f);
        hits += r.damageAllowed(10);
        hits += r.onLeadMove(static_cast<std::uint8_t>((i / 2) % 3)) ? 1 : 0;
        const Vec2 b = r.ringPoint({0.0f, 0.0f});
        hits += r.outside({b.x * 2.0f, b.y * 2.0f}, {0.0f, 0.0f}) ? 1 : 0; // 10 m out, past the 8 m edge
        hits += r.swingHits({2.0f, 0.0f}, {-2.0f, 0.0f}, {0.0f, 0.0f}) ? 1 : 0;
    }
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(r.seenMask() == d.mask);
    CHECK(hits >= 0);
}

TEST_CASE("boss rules: a script's rules block loads, and a bad one is refused with its path") {
    const std::string base = R"J({"version": 1, "id": "r", "hp": 100, "lock": {"keys": ["shared_blow"]}, "noWeakPoint": true,
        "moves": [{"id": "a", "counter": "guard", "tell": 1, "window": 0.5, "recover": 1}],
        "offer": {"id": "offer", "counter": "answer", "tell": 2, "window": 6, "recover": 1, "needsAnswer": true},
        "phases": [{"moves": ["a"]}])J";
    const auto load = [&base](const std::string& rules, BossScriptDef& d, std::string& err, std::vector<std::string>& warn) {
        warn.clear();
        return importBossScript(base + rules + "}", d, &err, &warn);
    };
    BossScriptDef d;
    std::string err;
    std::vector<std::string> warn;
    REQUIRE_MESSAGE(load("", d, err, warn), err);
    CHECK(d.rules.mask == 0);
    REQUIRE_MESSAGE(load(R"J(, "rules": {"unhurt": true, "survivalSeconds": 240, "repeatPunish": true,
        "ringPath": {"radius": 5, "speed": 0.8}, "edgeRadius": 6,
        "swing": {"period": 6, "topSeconds": 1, "halfAngle": 0.6, "safeRadius": 1.5}, "holdSeconds": 30})J",
                         d, err, warn),
                    err);
    CHECK(warn.empty());
    CHECK(d.rules.mask == (1u << kBossRuleKinds) - 1u);
    CHECK(d.rules.survivalSeconds == doctest::Approx(240.0f));
    CHECK(d.rules.ringRadius == doctest::Approx(5.0f));
    CHECK(d.rules.swingHalfAngle == doctest::Approx(0.6f));
    CHECK(validBossScript(d));
    CHECK_FALSE(load(R"J(, "rules": {"survivalSeconds": 5})J", d, err, warn));
    CHECK(err.find("rules.survivalSeconds") != std::string::npos);
    CHECK_FALSE(load(R"J(, "rules": {"swing": {"period": 2, "topSeconds": 3, "halfAngle": 0.5, "safeRadius": 1}})J", d, err, warn));
    CHECK(err.find("rules.swing") != std::string::npos);
    CHECK_FALSE(load(R"J(, "rules": {"ringPath": {"radius": 5}})J", d, err, warn));
    CHECK(err.find("rules.ringPath.speed") != std::string::npos);
    CHECK_FALSE(load(R"J(, "rules": [])J", d, err, warn));
    CHECK(err.find("rules: expected an object") != std::string::npos);
    REQUIRE(load(R"J(, "rules": {"dance": true})J", d, err, warn));
    CHECK(warn.size() == 1);
}

TEST_CASE("boss scripts: every arena row that names a boss script loads it without warnings") {
    std::string enemiesText, encountersText;
    REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", enemiesText));
    REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", encountersText));
    EnemyRoster roster;
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(importEnemyRoster(enemiesText, roster, &err), err);
    REQUIRE_MESSAGE(importEncounterTable(encountersText, roster, table, &err), err);
    int named = 0;
    std::uint8_t rulesSeen = 0;
    for (const EncounterEntry& e : table.entries) {
        if (e.boss.empty()) continue;
        ++named;
        CAPTURE(e.fight);
        CHECK(e.combat == CombatKind::Arena);
        std::string text;
        REQUIRE_MESSAGE(ftcore_test::readProjectData("Battle/boss_script/" + e.boss + ".json", text),
                        "no Data/Battle/boss_script file for the row");
        BossScriptDef d;
        std::vector<std::string> warnings;
        REQUIRE_MESSAGE(importBossScript(text, d, &err, &warnings), err);
        CHECK(warnings.empty());
        CHECK(std::string(d.id()) == e.boss);
        CHECK(d.moveCount >= 3); // row 2.2: three moves at least, and a weak point
        CHECK(d.lock.keys != 0);
        rulesSeen = static_cast<std::uint8_t>(rulesSeen | d.rules.mask);
    }
    CHECK(named >= 25);
    CHECK(rulesSeen == (1u << kBossRuleKinds) - 1u); // every rule is some boss's own
}
namespace {

BossScriptDef storyDef(const std::string& rules) {
    const std::string json = R"J({"version": 1, "id": "s", "hp": 1000, "restSeconds": 0.5,
        "lock": {"keys": ["shared_blow"], "openSeconds": 3},
        "moves": [{"id": "a", "counter": "guard", "tell": 0.5, "window": 0.5, "recover": 0.5, "exposeSeconds": 2},
                  {"id": "b", "counter": "get_clear", "tell": 0.5, "window": 0.5, "recover": 0.5},
                  {"id": "c", "counter": "dodge", "tell": 0.5, "window": 0.5, "recover": 0.5}],
        "offer": {"id": "offer", "counter": "answer", "tell": 0.5, "window": 3, "recover": 0.5, "needsAnswer": true},
        "phases": [{"moves": ["a", "b", "c"]}, {"enterAt": 0.5, "moves": ["a", "c"]}])J" + rules + "}";
    BossScriptDef d;
    std::string err;
    REQUIRE_MESSAGE(importBossScript(json, d, &err), err);
    return d;
}

} // namespace

TEST_CASE("story boss: autoplay counters every window, the phases follow the arena hp, and the offer ends it") {
    const BossScriptDef def = storyDef("");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    int hits = 0;
    bool sawPhase = false;
    for (int i = 0; i < 6000 && !run.over(); ++i) {
        in.t = i * 0.02;
        if (i % 50 == 0 && in.bossHp > 1) in.bossHp -= 20; // the autopilot's blows on the stand-in
        const StoryBossOut& o = run.tick(in);
        hits += o.leadHits;
        for (const BossEvent& e : o.events)
            if (e.type == BossEventType::PhaseChanged) sawPhase = true;
        CHECK(o.hpFloor == (run.over() ? 0 : 1));
    }
    CHECK(run.over());
    CHECK(run.script().ended());
    CHECK(sawPhase);
    CHECK(hits == 0); // every window countered
    in.t += 0.02;
    run.tick(in); // the answer's own events come out on the next tick
    CHECK(run.marks() == (storyBossMarkBit(StoryBossMark::WeakPointOpened) | storyBossMarkBit(StoryBossMark::OfferAnswered) |
                          storyBossMarkBit(StoryBossMark::LastPhase)));
}

TEST_CASE("story boss: a move that harms the ward shows the ward rule as soon as it begins") {
    const std::string json = R"J({"version": 1, "id": "w", "hp": 1000, "wardLimit": 3, "restSeconds": 0.5,
        "lock": {"keys": ["shared_blow"]}, "noWeakPoint": true,
        "moves": [{"id": "a", "counter": "guard", "tell": 0.5, "window": 0.5, "recover": 0.5, "harmsWard": true},
                  {"id": "b", "counter": "dodge", "tell": 0.5, "window": 0.5, "recover": 0.5},
                  {"id": "c", "counter": "listen", "tell": 0.5, "window": 0.5, "recover": 0.5}],
        "offer": {"id": "offer", "counter": "answer", "tell": 0.5, "window": 3, "recover": 0.5, "needsAnswer": true},
        "phases": [{"moves": ["a", "b", "c"]}, {"enterAt": 0.5, "moves": ["a"]}]})J";
    BossScriptDef def;
    std::string err;
    REQUIRE_MESSAGE(importBossScript(json, def, &err), err);
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.bossHp = 400;
    std::uint8_t marks = 0;
    bool lost = false;
    for (int i = 0; i < 2000 && !lost; ++i) { // in play with no input: the ward's move lands, three times
        in.t = i * 0.02;
        const StoryBossOut& o = run.tick(in);
        marks = static_cast<std::uint8_t>(marks | o.newMarks);
        lost = o.lost;
    }
    CHECK((marks & storyBossMarkBit(StoryBossMark::WardThreatened)) != 0);
    CHECK(lost);
    CHECK(run.script().wardHarm() == 3);
    CHECK(std::string(storyBossMarkName(StoryBossMark::LastPhase)) == "last_phase");
}

TEST_CASE("story boss: in play a button counter needs the lead's input; the rest are taken for the lead") {
    const BossScriptDef def = storyDef("");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.bossHp = 400;
    int landed = 0, countered = 0;
    for (int i = 0; i < 1000; ++i) {
        in.t = i * 0.02;
        const StoryBossOut& o = run.tick(in);
        landed += o.leadHits;
        for (const BossEvent& e : o.events)
            if (e.type == BossEventType::Countered) {
                ++countered;
                CHECK(e.value == static_cast<int>(BossCounter::GetClear)); // only the move with no button
            }
    }
    CHECK(landed > 0);    // the guard and dodge moves landed: no input
    CHECK(countered > 0); // get_clear was taken for the lead
    StoryBossRun guarded;
    REQUIRE(guarded.reset(def, 0.0, 400));
    in.leadCounters = static_cast<std::uint16_t>(bossCounterBit(BossCounter::Guard) | bossCounterBit(BossCounter::Dodge));
    int guardedHits = 0;
    for (int i = 0; i < 1000; ++i) {
        in.t = i * 0.02;
        guardedHits += guarded.tick(in).leadHits;
    }
    CHECK(guardedHits == 0);
}

TEST_CASE("story boss: an unhurt boss holds its whole hp until its clock runs out, then its script runs on to its offer") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"unhurt": true, "survivalSeconds": 20})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    std::uint8_t seen = 0;
    for (int i = 0; i <= 1010; ++i) { // a little past 20 s: float sums of dt
        in.t = i * 0.02;
        const StoryBossOut& o = run.tick(in);
        seen = static_cast<std::uint8_t>(seen | o.newlySeen);
        if (in.t < 19.9) CHECK(o.hpFloor == 400);
    }
    CHECK(run.rules().survived());
    CHECK((seen & bossRuleBit(BossRule::SurvivalClock)) != 0);
    // The clock is out: the rule lifts, but the fight is not over. The script is still in its first phase.
    CHECK_FALSE(run.over());
    CHECK(run.script().phase() == 0);
    CHECK(run.script().hp() == 1000);
    CHECK(run.tick(in).hpFloor == 1);
    // Blows now feed the script: its next phase enters on its health, and its offer ends it.
    bool sawPhase = false;
    int i = 1011;
    for (; i < 20000 && !run.over(); ++i) {
        in.t = i * 0.02;
        if (i % 50 == 0 && in.bossHp > 1) in.bossHp -= 20;
        const StoryBossOut& o = run.tick(in);
        for (const BossEvent& e : o.events)
            if (e.type == BossEventType::PhaseChanged && e.value == 1) sawPhase = true;
        if (!run.over()) CHECK(o.hpFloor == 1);
    }
    CHECK(sawPhase);
    CHECK(run.script().ended());
    CHECK(run.over());
    CHECK(run.tick(in).hpFloor == 0);
}

TEST_CASE("story boss: an unhurt boss whose floor holds its hp sees the rule at the first blow that lands") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"unhurt": true, "survivalSeconds": 20})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.bossHp = 400; // the floor holds it: no hp is ever lost
    int unhurtLines = 0;
    for (int i = 0; i < 100; ++i) { // two seconds with no blow: not seen
        in.t = i * 0.02;
        if ((run.tick(in).newlySeen & bossRuleBit(BossRule::Unhurt)) != 0) ++unhurtLines;
    }
    CHECK(unhurtLines == 0);
    CHECK_FALSE(run.rules().seen(BossRule::Unhurt));
    for (int i = 100; i < 200; ++i) { // a blow every tenth tick: seen once, at the first
        in.t = i * 0.02;
        in.blows = i % 10 == 0 ? 1 : 0;
        const StoryBossOut& o = run.tick(in);
        if ((o.newlySeen & bossRuleBit(BossRule::Unhurt)) != 0) {
            ++unhurtLines;
            CHECK(i == 100);
        }
        CHECK(o.hpFloor == 400);
    }
    CHECK(unhurtLines == 1);
    CHECK(run.rules().seen(BossRule::Unhurt));

    // Blows after the clock has lifted the rule are not refusals: a run with none before then never sees it.
    StoryBossRun late;
    REQUIRE(late.reset(def, 0.0, 400));
    StoryBossTick quiet;
    quiet.bossHp = 400;
    for (int i = 0; i <= 1010 && !late.rules().survived(); ++i) {
        quiet.t = i * 0.02;
        late.tick(quiet);
    }
    REQUIRE(late.rules().survived());
    quiet.t += 0.02;
    quiet.blows = 3;
    CHECK((late.tick(quiet).newlySeen & bossRuleBit(BossRule::Unhurt)) == 0);
    CHECK_FALSE(late.rules().seen(BossRule::Unhurt));

    // A boss without the rule never sees it, blows or not.
    const BossScriptDef plainDef = storyDef(R"J(, "rules": {"survivalSeconds": 20})J");
    StoryBossRun plain;
    REQUIRE(plain.reset(plainDef, 0.0, 400));
    StoryBossTick hit;
    hit.bossHp = 400;
    hit.blows = 2;
    hit.t = 0.5;
    CHECK((plain.tick(hit).newlySeen & bossRuleBit(BossRule::Unhurt)) == 0);
}

TEST_CASE("story boss: a boss on a clock that is not unhurt is over when its clock runs out") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"survivalSeconds": 20})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    for (int i = 0; i <= 1010; ++i) {
        in.t = i * 0.02;
        run.tick(in);
    }
    CHECK(run.over());
    CHECK(run.tick(in).hpFloor == 0);
}

TEST_CASE("story boss: 106_f1 under autoplay: its clock lifts unhurt, then phases 2 and 3 enter on its health, in order") {
    std::string text, err;
    REQUIRE(ftcore_test::readProjectData("Battle/boss_script/106_f1.json", text));
    BossScriptDef def;
    REQUIRE_MESSAGE(importBossScript(text, def, &err), err);
    REQUIRE(def.phaseCount == 3);
    REQUIRE(def.rules.has(BossRule::Unhurt));
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    int floor = 400;
    bool hold = false;
    int phases[3] = {0, 0, 0};
    int lastPhase = 0;
    bool inOrder = true;
    double clockOut = -1.0;
    int i = 0;
    for (; i < 900 * 50 && !run.over(); ++i) {
        in.t = i * 0.02;
        in.blows = 0;
        if (i % 50 == 0 && !hold) { // the arena autopilot: a blow a second, never under the floor
            in.bossHp = std::max(in.bossHp - 20, std::max(floor, 1));
            in.blows = 1;
        }
        const StoryBossOut& o = run.tick(in);
        floor = o.hpFloor;
        hold = o.hold;
        if (clockOut < 0.0 && run.rules().survived()) clockOut = in.t;
        for (const BossEvent& e : o.events)
            if (e.type == BossEventType::PhaseChanged) {
                REQUIRE(e.value >= 0);
                REQUIRE(e.value < 3);
                ++phases[e.value];
                inOrder = inOrder && e.value == lastPhase + 1;
                lastPhase = e.value;
            }
    }
    CHECK(run.over());
    CHECK(run.script().ended());
    CHECK(clockOut > 0.0);
    CHECK(phases[1] == 1);
    CHECK(phases[2] == 1);
    CHECK(inOrder);
    MESSAGE("106_f1 autoplay: clock out at ", clockOut, " s (crits take a tenth of it each), over at ", i * 0.02, " s");
}

TEST_CASE("story boss: the edge and the repeated move cost the lead a hit, each rule seen once") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"edgeRadius": 6, "repeatPunish": true})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    in.lead = {7.0f, 0.0f}; // past the edge
    int hits = 0;
    std::uint8_t seen = 0;
    for (int i = 0; i < 100; ++i) { // 2 s: two edge hits, a second apart
        in.t = i * 0.02;
        const StoryBossOut& o = run.tick(in);
        hits += o.leadHits;
        seen = static_cast<std::uint8_t>(seen | o.newlySeen);
    }
    CHECK(hits == 2);
    in.lead = {0.0f, 0.0f};
    in.t = 2.1;
    in.leadMove = 4;
    CHECK(run.tick(in).leadHits == 0);
    in.t = 2.2;
    const StoryBossOut& again = run.tick(in);
    CHECK(again.leadHits == 1);
    seen = static_cast<std::uint8_t>(seen | again.newlySeen);
    CHECK(seen == static_cast<std::uint8_t>(bossRuleBit(BossRule::EdgeOut) | bossRuleBit(BossRule::RepeatPunish)));
}

TEST_CASE("story boss: a frame that must be held keeps the boss up until it is held long enough") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"unhurt": true, "survivalSeconds": 10, "holdSeconds": 30})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    for (int i = 0; i <= 1000; ++i) { // 20 s: the clock is out, the hold is not
        in.t = i * 0.02;
        run.tick(in);
    }
    CHECK_FALSE(run.over());
    CHECK(run.tick(in).hpFloor == 1);
    for (int i = 1001; i <= 1600; ++i) {
        in.t = i * 0.02;
        run.tick(in);
    }
    CHECK(run.rules().holdMet());
    CHECK_FALSE(run.over()); // held long enough; an unhurt boss's script still runs on to its offer
    for (int i = 1601; i < 20000 && !run.over(); ++i) {
        in.t = i * 0.02;
        if (i % 50 == 0 && in.bossHp > 1) in.bossHp -= 20;
        run.tick(in);
    }
    CHECK(run.over());
}

TEST_CASE("story boss: a fight's ticks allocate nothing") {
    if (!ftcore_test::allocHookInstalled()) return;
    const BossScriptDef def = storyDef(R"J(, "rules": {"ringPath": {"radius": 5, "speed": 1},
        "swing": {"period": 4, "topSeconds": 1, "halfAngle": 0.5, "safeRadius": 1}})J");
    StoryBossRun run;
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    in.lead = {2.0f, 0.0f};
    const auto before = ftcore_test::allocStats().count;
    REQUIRE(run.reset(def, 0.0, 400));
    int hits = 0;
    for (int i = 0; i < 3000; ++i) {
        in.t = i * 0.02;
        if (i % 40 == 0 && in.bossHp > 1) in.bossHp -= 10;
        const StoryBossOut& o = run.tick(in);
        hits += o.leadHits;
        CHECK(o.steer);
    }
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(hits > 0); // the swing at its top, the lead in its sector, no partner
}
TEST_CASE("story boss: each key kind unlocks its weak point under autoplay, and a blow on it then crits") {
    const char* const keys[] = {R"J("lock": {"keys": ["shared_blow"], "openSeconds": 3})J",
                                R"J("lock": {"keys": ["read_clause"], "clause": 1, "openSeconds": 3}, "key": "read")J",
                                R"J("lock": {"keys": ["refusal"], "openSeconds": 3}, "key": "refusal")J"};
    for (const char* lock : keys) {
        INFO(lock);
        const std::string json = std::string(R"J({"version": 1, "id": "k", "hp": 1000, "restSeconds": 0.5, )J") + lock + R"J(,
            "moves": [{"id": "a", "counter": "guard", "tell": 0.5, "window": 0.5, "recover": 0.5, "exposeSeconds": 2},
                      {"id": "b", "counter": "dodge", "tell": 0.5, "window": 0.5, "recover": 0.5}],
            "offer": {"id": "offer", "counter": "answer", "tell": 0.5, "window": 3, "recover": 0.5, "needsAnswer": true},
            "phases": [{"moves": ["a", "b"]}, {"enterAt": 0.5, "moves": ["a", "b"]}]})J";
        BossScriptDef def;
        std::string err;
        REQUIRE_MESSAGE(importBossScript(json, def, &err), err);
        const ftcore_test::BossAutoplay r = ftcore_test::driveBossAutoplay(def, 300.0);
        CHECK(r.over);
        CHECK(r.exposed);
        CHECK(r.unlocks > 0);
        CHECK(r.crits > 0);
    }
}

TEST_CASE("story boss: autoplay takes every main-path boss through its script, with its weak point unlocked and a crit landed") {
    std::string enemiesText, encountersText, err;
    REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", enemiesText));
    REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", encountersText));
    EnemyRoster roster;
    EncounterTable table;
    REQUIRE_MESSAGE(importEnemyRoster(enemiesText, roster, &err), err);
    REQUIRE_MESSAGE(importEncounterTable(encountersText, roster, table, &err), err);
    std::vector<std::string> done;
    double longest = 0.0;
    double heldMost = 0.0, heldAll = 0.0;
    int noPoint = 0;
    for (const EncounterEntry& e : table.entries) {
        if (e.boss.empty()) continue;
        bool seen = false;
        for (const std::string& d : done) seen = seen || d == e.boss;
        if (seen) continue;
        done.push_back(e.boss);
        INFO("fight ", e.fight, ", boss ", e.boss);
        std::string text;
        REQUIRE(ftcore_test::readProjectData("Battle/boss_script/" + e.boss + ".json", text));
        BossScriptDef def;
        REQUIRE_MESSAGE(importBossScript(text, def, &err), err);
        const ftcore_test::BossAutoplay r = ftcore_test::driveBossAutoplay(def, 900.0);
        CHECK(r.over);
        longest = std::max(longest, r.seconds);
        heldMost = std::max(heldMost, r.heldSeconds);
        heldAll += r.heldSeconds;
        if (def.noWeakPoint) {
            // Its entry gives it no weak point: it is won by lasting its clock (script loaded, rule seen, clock survived).
            ++noPoint;
            CHECK_FALSE(ftcore_test::scriptOpensPoint(def));
            CHECK(def.rules.survivalSeconds > 0.0f);
            CHECK(r.unlocks == 0);
            CHECK(r.crits == 0);
            continue;
        }
        CHECK(r.unlocks > 0); // by its own key once exposed, or by a move that unlocks it on its counter
        CHECK(r.crits > 0);   // the autopilot held its blows until the point opened, then landed one on it
        CHECK(r.phasesOpened > 0);
    }
    CHECK(done.size() >= 25);
    MESSAGE("main-path bosses without a weak point, by their entry: ", noPoint);
    MESSAGE("main-path bosses ", done.size(), "; longest script under autoplay: ", longest, " s; the autopilot held at most ", heldMost, " s, ", heldAll, " s in all");
}

TEST_CASE("story boss: the autopilot is told to hold until the phase's weak point opens, and an unhurt boss's crit moves its clock on") {
    // A phase whose point has not opened: hold. Once a counter opens it: strike.
    const BossScriptDef def = storyDef(R"J(, "rules": {"unhurt": true, "survivalSeconds": 100})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    CHECK(run.tick(in).hold);
    bool opened = false;
    int crits = 0;
    double at = 0.0;
    for (int i = 1; i < 10000 && !run.rules().survived(); ++i) {
        in.t = i * 0.02;
        in.blows = (i % 50 == 0) ? 1 : 0;
        const StoryBossOut& o = run.tick(in);
        if (!run.rules().survived()) CHECK(o.hpFloor == 400); // nothing pierces unhurt: its whole hp holds until the clock is out
        for (const BossEvent& e : o.events) {
            if (e.type == BossEventType::Unlocked) opened = true;
            if (e.type == BossEventType::Crit) ++crits;
        }
        if (opened) CHECK_FALSE(o.hold);
        at = in.t;
    }
    CHECK(opened);
    CHECK(crits > 0);
    CHECK(run.rules().survived());
    CHECK(at < 99.0); // each crit took a tenth of the 100 s clock off
}

TEST_CASE("boss rules: the game's edge_out and repeat_punish bosses act on the lead's errors, with their own numbers") {
    const char* const edgeBosses[] = {"212_f2", "308_f1"};
    for (const char* id : edgeBosses) {
        INFO(id);
        std::string text, err;
        REQUIRE(ftcore_test::readProjectData(std::string("Battle/boss_script/") + id + ".json", text));
        BossScriptDef def;
        REQUIRE_MESSAGE(importBossScript(text, def, &err), err);
        REQUIRE(def.rules.has(BossRule::EdgeOut));
        BossRulesRun r;
        r.reset(def.rules);
        const Vec2 c{3.0f, -2.0f};
        const float e = def.rules.edgeRadius;
        CHECK_FALSE(r.outside({c.x + e - 0.1f, c.y}, c));
        CHECK_FALSE(r.seen(BossRule::EdgeOut));
        CHECK(r.outside({c.x, c.y - e - 0.1f}, c));
        CHECK(r.seen(BossRule::EdgeOut));
    }
    std::string text, err;
    REQUIRE(ftcore_test::readProjectData("Battle/boss_script/310_f1.json", text));
    BossScriptDef def;
    REQUIRE_MESSAGE(importBossScript(text, def, &err), err);
    REQUIRE(def.rules.has(BossRule::RepeatPunish));
    BossRulesRun r;
    r.reset(def.rules);
    CHECK_FALSE(r.onLeadMove(0)); // a string's first light
    CHECK_FALSE(r.onLeadMove(1)); // its second: a change
    CHECK_FALSE(r.seen(BossRule::RepeatPunish));
    CHECK_FALSE(r.onLeadMove(0)); // a fresh string: a change from the last
    CHECK(r.onLeadMove(0));       // the same first move twice running: punished
    CHECK(r.seen(BossRule::RepeatPunish));
}

namespace {

// A lead that walks along the stick at 4 m/s and runs a light's move for 0.6 s; the arena's attack ids.
struct ProbeLead {
    Vec2 pos{};
    double busyUntil = -1.0;
    std::uint8_t nextMove = 0;
    double lastEnd = -10.0;
    std::uint8_t step(const BossRuleProbeOut& o, double t, double dt) {
        if (o.steer) {
            pos.x += o.stick.x * 4.0f * static_cast<float>(dt);
            pos.y += o.stick.y * 4.0f * static_cast<float>(dt);
        }
        if (o.pressLight && t >= busyUntil) {
            const std::uint8_t m = t - lastEnd <= 0.3 ? nextMove : 0; // within the chain gap a press goes on the string
            busyUntil = t + 0.6;
            lastEnd = busyUntil;
            nextMove = static_cast<std::uint8_t>((m + 1) % 3);
            return m;
        }
        return kBossNoLeadMove;
    }
    bool idle(double t) const { return t >= busyUntil; }
};

} // namespace

TEST_CASE("boss rule probe: EdgeOut: the lead steps past the edge once, the rule acts, and the lead comes back in") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"edgeRadius": 6})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    BossRuleProbe probe;
    probe.reset(BossRuleProbeKind::EdgeOut, 6.0f, 2.0);
    ProbeLead lead;
    lead.pos = {1.0f, 0.0f};
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    int hits = 0;
    bool seenLine = false;
    bool steeredBeforeStart = false;
    for (int i = 0; i < 1000 && probe.stage() != BossRuleProbeStage::Done && probe.stage() != BossRuleProbeStage::GaveUp; ++i) {
        in.t = i * 0.02;
        BossRuleProbeIn pi;
        pi.t = in.t;
        pi.lead = lead.pos;
        pi.leadIdle = lead.idle(in.t);
        pi.ruleSeen = run.rules().seen(BossRule::EdgeOut);
        const BossRuleProbeOut o = probe.step(pi);
        if (in.t < 2.0 && o.active) steeredBeforeStart = true;
        lead.step(o, in.t, 0.02);
        in.lead = lead.pos;
        const StoryBossOut& b = run.tick(in);
        hits += b.leadHits;
        if ((b.newlySeen & bossRuleBit(BossRule::EdgeOut)) != 0) seenLine = true;
    }
    CHECK_FALSE(steeredBeforeStart);
    CHECK(probe.stage() == BossRuleProbeStage::Done);
    CHECK(seenLine);
    CHECK(hits >= 1);
    CHECK(hits <= 2); // one step out: a hit, at most one more on the way back
    CHECK(std::sqrt(lead.pos.x * lead.pos.x + lead.pos.y * lead.pos.y) <= 5.0f + 0.1f);
    // Done: the stick is the autopilot's again.
    BossRuleProbeIn pi;
    pi.t = 100.0;
    CHECK_FALSE(probe.step(pi).active);
}

TEST_CASE("boss rule probe: RepeatPunish: two string starts running punish the lead once, then the probe lets go") {
    const BossScriptDef def = storyDef(R"J(, "rules": {"repeatPunish": true})J");
    StoryBossRun run;
    REQUIRE(run.reset(def, 0.0, 400));
    BossRuleProbe probe;
    probe.reset(BossRuleProbeKind::RepeatPunish, 0.0f, 1.0, 0.4); // the lead's chain gap 0.3 s, and a margin
    ProbeLead lead;
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    int hits = 0;
    bool seenLine = false;
    for (int i = 0; i < 1000 && probe.stage() != BossRuleProbeStage::Done && probe.stage() != BossRuleProbeStage::GaveUp; ++i) {
        in.t = i * 0.02;
        BossRuleProbeIn pi;
        pi.t = in.t;
        pi.leadIdle = lead.idle(in.t);
        pi.ruleSeen = run.rules().seen(BossRule::RepeatPunish);
        const BossRuleProbeOut o = probe.step(pi);
        in.leadMove = lead.step(o, in.t, 0.02);
        const StoryBossOut& b = run.tick(in);
        hits += b.leadHits;
        if ((b.newlySeen & bossRuleBit(BossRule::RepeatPunish)) != 0) seenLine = true;
    }
    CHECK(probe.stage() == BossRuleProbeStage::Done);
    CHECK(seenLine);
    CHECK(hits == 1);
    CHECK(probe.presses() == 2);
    // Pressed inside the chain gap instead, the second press goes on the string: a change, never punished.
    BossRuleProbe hasty;
    hasty.reset(BossRuleProbeKind::RepeatPunish, 0.0f, 1.0, 0.0);
    ProbeLead l2;
    BossRulesRun r2;
    r2.reset(def.rules);
    bool punished = false;
    for (int i = 0; i < 200 && hasty.presses() < 2; ++i) {
        BossRuleProbeIn pi;
        pi.t = i * 0.02;
        pi.leadIdle = l2.idle(pi.t);
        const std::uint8_t m = l2.step(hasty.step(pi), pi.t, 0.02);
        if (m != kBossNoLeadMove) punished = r2.onLeadMove(m) || punished;
    }
    CHECK(hasty.presses() == 2);
    CHECK_FALSE(punished);
}

TEST_CASE("boss rule probe: no rule to probe does nothing, and a rule never seen gives up") {
    BossRuleProbe none;
    none.reset(BossRuleProbeKind::None, 0.0f, 0.0);
    BossRuleProbeIn pi;
    pi.t = 5.0;
    CHECK_FALSE(none.step(pi).active);
    BossRuleProbe edge;
    edge.reset(BossRuleProbeKind::EdgeOut, 6.0f, 1.0);
    pi.t = 1.0;
    CHECK(edge.step(pi).active);
    pi.t = 1.0 + BossRuleProbe::kGiveUpAfter;
    CHECK_FALSE(edge.step(pi).active);
    CHECK(edge.stage() == BossRuleProbeStage::GaveUp);
}

TEST_CASE("autopilot heavy: the nearest living, non-boss, hurtable foe in reach, at most every 4 s") {
    PilotHeavyFoe foes[4];
    foes[0] = {true, true, false, true, 1.0f, 3.0f};  // the boss: never
    foes[1] = {true, false, false, true, 2.5f, 3.0f}; // in reach
    foes[2] = {true, false, false, true, 1.5f, 3.0f}; // nearer: wins
    foes[3] = {false, false, false, true, 0.5f, 3.0f}; // down: never
    CHECK(pilotHeavyPick(foes, 4, 10.0, -1.0) == 2);
    CHECK(pilotHeavyPick(foes, 4, 10.0, 7.0) == -1); // pressed 3 s ago
    CHECK(pilotHeavyPick(foes, 4, 11.0, 7.0) == 2);
    foes[2].unhurt = true;
    CHECK(pilotHeavyPick(foes, 4, 11.0, 7.0) == 1);
    foes[1].between = false; // mid-swing: the press would not stand
    CHECK(pilotHeavyPick(foes, 4, 11.0, 7.0) == -1);
    foes[1].between = true;
    foes[1].gap = 3.5f; // out of reach
    CHECK(pilotHeavyPick(foes, 4, 11.0, 7.0) == -1);
    CHECK(pilotHeavyPick(nullptr, 0, 11.0, -1.0) == -1);
}

TEST_CASE("arena hold: autoplay waits for the last knockout to settle, up to its cap; a player's hold is fixed") {
    CHECK_FALSE(arenaHostHoldDone(0.5, true, false));
    CHECK(arenaHostHoldDone(1.0, true, false));
    CHECK_FALSE(arenaHostHoldDone(1.01, true, true)); // the knockout still settling
    CHECK_FALSE(arenaHostHoldDone(2.4, true, true));
    CHECK(arenaHostHoldDone(2.5, true, true)); // its cap
    CHECK(arenaHostHoldDone(1.6, true, false)); // settled at 1.6 s
    CHECK_FALSE(arenaHostHoldDone(2.9, false, false));
    CHECK(arenaHostHoldDone(3.0, false, true));
    CHECK_FALSE(arenaHostHoldDone(std::numeric_limits<double>::quiet_NaN(), true, false));
}

TEST_CASE("arena quit hold: the exit at the result waits for knockout bodies to settle, up to the settle cap plus its margin") {
    CHECK(arenaQuitHoldDone(0.0, false, 10.0));        // none settling: the exit goes at the result
    CHECK_FALSE(arenaQuitHoldDone(0.0, true, 10.0));   // the last kill's body still falling
    CHECK_FALSE(arenaQuitHoldDone(10.99, true, 10.0));
    CHECK(arenaQuitHoldDone(11.0, true, 10.0));        // the cap plus the margin
    CHECK(arenaQuitHoldDone(1.84, false, 10.0));       // settled at 1.84 s
    CHECK(kArenaQuitSettleMargin == 1.0);
    CHECK_FALSE(arenaQuitHoldDone(-0.01, false, 10.0));
    CHECK_FALSE(arenaQuitHoldDone(std::numeric_limits<double>::quiet_NaN(), false, 10.0));
    CHECK(arenaQuitHoldDone(0.0, true, std::numeric_limits<double>::quiet_NaN())); // a bad cap never holds the exit
    CHECK(arenaQuitHoldDone(0.0, true, -1.0));
}

TEST_CASE("boss scripts: a weak point is opened by some move unless the boss says noWeakPoint, and then none may open one") {
    const std::string head = R"J({"version": 1, "id": "w", "hp": 1000, "restSeconds": 0.5, "lock": {"keys": ["shared_blow"], "openSeconds": 3}, )J";
    const std::string tail = R"J(
        "offer": {"id": "offer", "counter": "answer", "tell": 0.5, "window": 3, "recover": 0.5, "needsAnswer": true},
        "phases": [{"moves": ["a", "b"]}, {"enterAt": 0.5, "moves": ["a", "b"]}]})J";
    const std::string opens = R"J("moves": [{"id": "a", "counter": "guard", "tell": 0.5, "window": 0.5, "recover": 0.5, "exposeSeconds": 2},
                  {"id": "b", "counter": "dodge", "tell": 0.5, "window": 0.5, "recover": 0.5}],)J";
    const std::string shut = R"J("moves": [{"id": "a", "counter": "guard", "tell": 0.5, "window": 0.5, "recover": 0.5},
                  {"id": "b", "counter": "dodge", "tell": 0.5, "window": 0.5, "recover": 0.5}],)J";
    BossScriptDef d;
    std::string err;
    CHECK(importBossScript(head + opens + tail, d, &err));
    CHECK_FALSE(d.noWeakPoint);
    CHECK(importBossScript(head + R"J("noWeakPoint": true, )J" + shut + tail, d, &err));
    CHECK(d.noWeakPoint);
    CHECK_FALSE(importBossScript(head + shut + tail, d, &err));
    CHECK(err.find("no move exposes or unlocks") != std::string::npos);
    CHECK_FALSE(importBossScript(head + R"J("noWeakPoint": true, )J" + opens + tail, d, &err));
    CHECK(err.find("noWeakPoint") != std::string::npos);
}
