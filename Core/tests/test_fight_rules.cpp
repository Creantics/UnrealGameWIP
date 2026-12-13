// A special fight's own rule (FightRules.h, row 2.3): one case per kind, the row's `rule` read and refused, and the
// rows in Data/Battle/encounters.json. Made-up numbers in the cases.

#include "ftcore/Encounter.h"
#include "ftcore/FightRules.h"

#include "AllocCounter.h"
#include "TestAssets.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cstdint>
#include <limits>
#include <string>

using namespace ftcore;

namespace {

FightRuleDef rule(FightRuleKind k, int hits = 0, float seconds = 0.0f, int ward = 0) {
    FightRuleDef d;
    d.kind = k;
    d.hits = hits;
    d.seconds = seconds;
    d.wardHp = ward;
    return d;
}

constexpr const char* kRoster = R"J({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})J";

bool load(const std::string& row, EncounterTable& table, std::string& err) {
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(kRoster, roster));
    return importEncounterTable(R"J({"default": {"enemies": ["brute"]}, "encounters": [)J" + row + "]}", roster, table, &err);
}

} // namespace

TEST_CASE("fight rules: names round-trip, each kind's own number is checked, the others must stay unset") {
    for (std::uint8_t i = 1; i < kFightRuleKinds; ++i) {
        const FightRuleKind k = static_cast<FightRuleKind>(i);
        FightRuleKind back = FightRuleKind::None;
        CHECK(fightRuleFromName(fightRuleName(k), back));
        CHECK(back == k);
    }
    FightRuleKind x = FightRuleKind::None;
    CHECK_FALSE(fightRuleFromName("none", x)); // not a rule a row names
    CHECK(validFightRule(rule(FightRuleKind::Bout, 12)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Bout, 0)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Bout, 12, 30.0f)));
    CHECK(validFightRule(rule(FightRuleKind::Hold, 0, 60.0f)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Hold, 0, 5.0f)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Race, 0, std::numeric_limits<float>::quiet_NaN())));
    CHECK(validFightRule(rule(FightRuleKind::Protect, 0, 0.0f, 400)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Protect)));
    CHECK(validFightRule(rule(FightRuleKind::ByHand)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::ByHand, 1)));
    CHECK(validFightRule(rule(FightRuleKind::Siege, 0, 90.0f, 400)));
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Siege, 0, 90.0f)));      // no ward
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Siege, 0, 0.0f, 400)));  // no clock
    CHECK_FALSE(validFightRule(rule(FightRuleKind::Siege, 3, 90.0f, 400))); // no count
}

TEST_CASE("fight rules: a siege keeps the foes up; its clock wins, unless the ward runs out first") {
    FightRuleRun r;
    r.reset(rule(FightRuleKind::Siege, 0, 10.0f, 100));
    CHECK(r.keepFoesUp());
    FightRuleTick t;
    t.dt = 0.5f;
    t.wardDamage = 4;
    FightRuleEnd end = FightRuleEnd::None;
    int ticks = 0;
    while (end == FightRuleEnd::None && ticks < 100) {
        end = r.tick(t);
        ++ticks;
    }
    CHECK(end == FightRuleEnd::Won); // 20 ticks: the clock; the ward 100 - 80 = 20 left
    CHECK(ticks == 20);
    CHECK(r.ward() == 20);
    CHECK_FALSE(r.keepFoesUp());
    r.reset(rule(FightRuleKind::Siege, 0, 10.0f, 100));
    t.wardDamage = 30;
    end = FightRuleEnd::None;
    ticks = 0;
    while (end == FightRuleEnd::None && ticks < 100) {
        end = r.tick(t);
        ++ticks;
    }
    CHECK(end == FightRuleEnd::Lost); // the fourth blow empties the ward at 2 s
    CHECK(ticks == 4);
    CHECK(r.ward() == 0);
}

TEST_CASE("fight rules: a bout keeps the foes up and ends won at its count of landed blows") {
    FightRuleRun r;
    r.reset(rule(FightRuleKind::Bout, 5));
    CHECK(r.keepFoesUp());
    FightRuleTick t;
    t.dt = 0.1f;
    t.leadBlows = 2;
    CHECK(r.tick(t) == FightRuleEnd::None);
    CHECK(r.seen());
    CHECK(r.tick(t) == FightRuleEnd::None);
    CHECK(r.tick(t) == FightRuleEnd::Won);
    CHECK(r.end() == FightRuleEnd::Won);
    CHECK_FALSE(r.keepFoesUp());
    CHECK(r.tick(t) == FightRuleEnd::None); // once
}

TEST_CASE("fight rules: a hold keeps the foes up and its clock running out wins; a race's loses") {
    FightRuleRun hold;
    hold.reset(rule(FightRuleKind::Hold, 0, 10.0f));
    FightRuleRun race;
    race.reset(rule(FightRuleKind::Race, 0, 10.0f));
    CHECK(hold.keepFoesUp());
    CHECK_FALSE(race.keepFoesUp());
    FightRuleTick t;
    t.dt = 0.5f;
    int holdEnds = 0, raceEnds = 0;
    for (int i = 0; i < 30; ++i) {
        if (hold.tick(t) == FightRuleEnd::Won) ++holdEnds;
        if (race.tick(t) == FightRuleEnd::Lost) ++raceEnds;
    }
    CHECK(holdEnds == 1);
    CHECK(raceEnds == 1);
    CHECK(hold.seen());
    FightRuleRun bad;
    bad.reset(rule(FightRuleKind::Hold, 0, 10.0f));
    t.dt = std::numeric_limits<float>::infinity();
    CHECK(bad.tick(t) == FightRuleEnd::None);
    CHECK(bad.clock() == 0.0f);
}

TEST_CASE("fight rules: protect loses when the foes' blows on the ally use up the ward") {
    FightRuleRun r;
    r.reset(rule(FightRuleKind::Protect, 0, 0.0f, 100));
    FightRuleTick t;
    t.dt = 0.1f;
    CHECK(r.tick(t) == FightRuleEnd::None);
    CHECK_FALSE(r.seen());
    t.wardDamage = 60;
    CHECK(r.tick(t) == FightRuleEnd::None);
    CHECK(r.ward() == 40);
    CHECK(r.tick(t) == FightRuleEnd::Lost);
    CHECK(r.ward() == 0);
}

TEST_CASE("fight rules: by hand takes the aim and never ends the fight itself; a bad def is no rule") {
    FightRuleRun r;
    r.reset(rule(FightRuleKind::ByHand));
    CHECK(r.byHand());
    FightRuleTick t;
    t.dt = 1.0f;
    for (int i = 0; i < 100; ++i) CHECK(r.tick(t) == FightRuleEnd::None);
    CHECK(r.seen());
    FightRuleRun bad;
    bad.reset(rule(FightRuleKind::Bout, 0));
    CHECK_FALSE(bad.active());
    CHECK(bad.tick(t) == FightRuleEnd::None);
}

TEST_CASE("fight rules: a row's rule is read, and a bad one is refused with its path") {
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(load(R"J({"scene": "t", "fight": "t_f1", "combat": "arena", "rule": {"kind": "bout", "hits": 12}, "enemies": ["brute"]},
        {"scene": "t", "fight": "t_f2", "combat": "arena", "rule": {"kind": "hold", "seconds": 60}, "enemies": ["brute"]},
        {"scene": "t", "fight": "t_f3", "combat": "arena", "rule": {"kind": "by_hand"}, "enemies": ["brute"]},
        {"scene": "t", "fight": "t_f4", "combat": "arena", "enemies": ["brute"]})J",
                         table, err),
                    err);
    REQUIRE(table.findFight("t_f1"));
    CHECK(table.findFight("t_f1")->rule.kind == FightRuleKind::Bout);
    CHECK(table.findFight("t_f1")->rule.hits == 12);
    CHECK(table.findFight("t_f2")->rule.seconds == doctest::Approx(60.0f));
    CHECK(table.findFight("t_f3")->rule.kind == FightRuleKind::ByHand);
    CHECK(table.findFight("t_f4")->rule.kind == FightRuleKind::None);
    const char* bad[] = {
        R"J({"scene": "t", "fight": "b", "combat": "arena", "rule": {"kind": "dance"}, "enemies": ["brute"]})J",
        R"J({"scene": "t", "fight": "b", "combat": "arena", "rule": {"kind": "bout"}, "enemies": ["brute"]})J",
        R"J({"scene": "t", "fight": "b", "combat": "arena", "rule": {"kind": "hold", "seconds": "long"}, "enemies": ["brute"]})J",
        R"J({"scene": "t", "fight": "b", "combat": "arena", "rule": {"kind": "by_hand", "hits": 3}, "enemies": ["brute"]})J",
        R"J({"scene": "t", "fight": "b", "combat": "arena", "rule": "bout", "enemies": ["brute"]})J",
        R"J({"scene": "t", "fight": "b", "rule": {"kind": "bout", "hits": 3}, "enemies": ["brute"]})J",
    };
    for (const char* row : bad) {
        CAPTURE(row);
        EncounterTable t2;
        std::string e2;
        CHECK_FALSE(load(row, t2, e2));
        CHECK(e2.find(".rule") != std::string::npos);
    }
}

TEST_CASE("fight rules: the special fights in Data/Battle/encounters.json carry their rules") {
    std::string enemiesText, encountersText;
    REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", enemiesText));
    REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", encountersText));
    EnemyRoster roster;
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(importEnemyRoster(enemiesText, roster, &err), err);
    REQUIRE_MESSAGE(importEncounterTable(encountersText, roster, table, &err), err);
    const struct {
        const char* fight;
        FightRuleKind kind;
    } want[] = {{"111_f1", FightRuleKind::Bout},    {"204_f1", FightRuleKind::Bout},    {"302_f1", FightRuleKind::Bout},
                {"303_f1", FightRuleKind::Bout},    {"303_f2", FightRuleKind::Hold},    {"407_f1", FightRuleKind::Siege},
                {"408_f1", FightRuleKind::Protect}, {"212_f1", FightRuleKind::Protect}, {"112_f1", FightRuleKind::Race},
                {"307_f1", FightRuleKind::ByHand}};
    std::uint8_t kinds = 0;
    for (const auto& w : want) {
        CAPTURE(w.fight);
        const EncounterEntry* e = table.findFight(w.fight);
        REQUIRE(e);
        CHECK(e->rule.kind == w.kind);
        CHECK(validFightRule(e->rule));
        CHECK(e->boss.empty()); // a special fight is not a boss fight: the two never share a fight
        kinds = static_cast<std::uint8_t>(kinds | (1u << static_cast<unsigned>(w.kind)));
    }
    CHECK(kinds == static_cast<std::uint8_t>(((1u << kFightRuleKinds) - 1u) & ~1u)); // every kind but None
}

TEST_CASE("fight rules: a fight's ticks allocate nothing") {
    if (!ftcore_test::allocHookInstalled()) return;
    FightRuleRun r;
    FightRuleTick t;
    t.dt = 0.02f;
    t.leadBlows = 1;
    t.wardDamage = 1;
    const auto before = ftcore_test::allocStats().count;
    int ends = 0;
    for (std::uint8_t k = 1; k < kFightRuleKinds; ++k) {
        FightRuleDef d = rule(static_cast<FightRuleKind>(k));
        if (d.kind == FightRuleKind::Bout) d.hits = 50;
        if (d.kind == FightRuleKind::Hold || d.kind == FightRuleKind::Race) d.seconds = 10.0f;
        if (d.kind == FightRuleKind::Protect) d.wardHp = 300;
        if (d.kind == FightRuleKind::Siege) {
            d.seconds = 10.0f;
            d.wardHp = 300;
        }
        r.reset(d);
        for (int i = 0; i < 1000; ++i) ends += r.tick(t) != FightRuleEnd::None ? 1 : 0;
    }
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(ends == 5); // every kind but by_hand ends once
}

TEST_CASE("fight rules: only a hold and a siege are won by outlasting the clock") {
    using namespace ftcore;
    CHECK(fightRuleOutlasts(FightRuleKind::Hold));
    CHECK(fightRuleOutlasts(FightRuleKind::Siege));
    CHECK_FALSE(fightRuleOutlasts(FightRuleKind::Bout)); // keeps the foes up too, but is won by blows
    CHECK_FALSE(fightRuleOutlasts(FightRuleKind::Race));
    CHECK_FALSE(fightRuleOutlasts(FightRuleKind::Protect));
    CHECK_FALSE(fightRuleOutlasts(FightRuleKind::ByHand));
    CHECK_FALSE(fightRuleOutlasts(FightRuleKind::None));
}
