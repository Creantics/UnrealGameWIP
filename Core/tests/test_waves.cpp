// Fights in waves (row 2.4): the row's `waves` read and refused, waveIds, the carried wave string, and the rows in
// Data/Battle/encounters.json. Made-up rows in the cases.

#include "ftcore/ArenaLineup.h"
#include "ftcore/Encounter.h"

#include "AllocCounter.h"
#include "TestAssets.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace ftcore;

namespace {

constexpr const char* kRoster =
    R"J({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]},)J"
    R"J( {"id": "maw_pup", "stats": {"maxHp": 60, "attack": 8}, "skills": [{"id": "bite", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})J";

bool importRow(const std::string& row, EnemyRoster& roster, EncounterTable& table, std::string& err) {
    REQUIRE(importEnemyRoster(kRoster, roster));
    return importEncounterTable(R"J({"default": {"enemies": ["brute"]}, "encounters": [)J" + row + "]}", roster, table, &err);
}

} // namespace

TEST_CASE("waves: a row's later waves are read at the row's tier, and carried as ids") {
    EnemyRoster roster;
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(importRow(R"J({"scene": "s1", "fight": "s1_f1", "tier": 2, "combat": "arena", "enemies": ["brute", "brute", "brute"],)J"
                              R"J( "waves": [["maw_pup", "maw_pup", "maw_pup"], ["brute"]]},)J"
                              R"J( {"scene": "s1", "fight": "s1_f2", "combat": "arena", "enemies": ["brute"]})J",
                              roster, table, err),
                    err);
    const EncounterEntry* e = table.findFight("s1_f1");
    REQUIRE(e);
    REQUIRE(e->waves.size() == 2);
    CHECK(e->lineup.enemies.size() == 3);
    CHECK(e->waves[0].enemies.size() == 3);
    CHECK(e->waves[1].enemies.size() == 1);
    CHECK(e->waves[0].tier == 2);
    CHECK(e->waves[1].tier == 2);
    std::string ids;
    CHECK(waveIds(roster, e->waves, ids));
    CHECK(ids == "maw_pup,maw_pup,maw_pup;brute");
    CHECK(lineupWaveCount(ids) == 2);
    CHECK(lineupWave(ids, 0) == "maw_pup,maw_pup,maw_pup");
    CHECK(lineupWave(ids, 1) == "brute");
    const EncounterEntry* one = table.findFight("s1_f2");
    REQUIRE(one);
    CHECK(one->waves.empty());
    CHECK(waveIds(roster, one->waves, ids)); // none: true, empty
    CHECK(ids.empty());
    CHECK(lineupWaveCount(ids) == 0);
}

TEST_CASE("waves: a row's waves are refused where they cannot play") {
    const char* rows[] = {
        R"J({"scene": "s1", "fight": "s1_f1", "enemies": ["brute"], "waves": [["brute"]]})J", // not an arena fight
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "boss": "s1_f1", "enemies": ["brute"], "waves": [["brute"]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "rule": {"kind": "hold", "seconds": 60}, "enemies": ["brute"], "waves": [["brute"]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "rule": {"kind": "bout", "hits": 12}, "enemies": ["brute"], "waves": [["brute"]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": []})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": [["brute"], ["brute"], ["brute"], ["brute"]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": "brute"})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": [[]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": [["brute", "brute", "brute", "brute", "brute", "brute"]]})J",
        R"J({"scene": "s1", "fight": "s1_f1", "combat": "arena", "enemies": ["brute"], "waves": [["brute", "wolf"]]})J",
    };
    for (const char* row : rows) {
        CAPTURE(row);
        EnemyRoster roster;
        EncounterTable table;
        std::string err;
        CHECK_FALSE(importRow(row, roster, table, err));
        CHECK(err.find(".waves") != std::string::npos);
    }
}

TEST_CASE("waves: waveIds refuses an index outside the roster; the wave string is read without allocating") {
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(kRoster, roster));
    std::vector<EncounterLineup> waves(2);
    waves[0].enemies = {0, 1};
    waves[1].enemies = {99};
    std::string ids = "stale";
    CHECK_FALSE(waveIds(roster, waves, ids));
    CHECK(ids.empty());
    waves[1].enemies.clear(); // an empty wave never plays either
    CHECK_FALSE(waveIds(roster, waves, ids));

    const std::string_view carried = "a,b; c ;d";
    const auto before = ftcore_test::allocStats().count;
    const std::size_t n = lineupWaveCount(carried);
    const std::string_view w0 = lineupWave(carried, 0), w1 = lineupWave(carried, 1), w2 = lineupWave(carried, 2),
                           w3 = lineupWave(carried, 3);
    if (ftcore_test::allocHookInstalled()) CHECK(ftcore_test::allocStats().count == before);
    CHECK(n == 3);
    CHECK(w0 == "a,b");
    CHECK(w1 == "c");
    CHECK(w2 == "d");
    CHECK(w3.empty());
    CHECK(lineupWaveCount("") == 0);
    CHECK(lineupWaveCount("   ") == 0);
    CHECK(lineupWaveCount("brute") == 1);
    CHECK(lineupWave("brute", 0) == "brute");
}

TEST_CASE("waves: the fights in Data/Battle/encounters.json play at the script's counts, waves of at most 5") {
    std::string enemiesText, encountersText;
    REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", enemiesText));
    REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", encountersText));
    EnemyRoster roster;
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(importEnemyRoster(enemiesText, roster, &err), err);
    REQUIRE_MESSAGE(importEncounterTable(encountersText, roster, table, &err), err);
    // The fights the script sends more than 5 foes at: every one in waves, and all of its foes come.
    const struct {
        const char* fight;
        std::size_t waves; // after the first
        std::size_t foes;  // in all
    } capped[] = {{"109_f1", 1, 6}, {"112_f1", 2, 9}, {"115_f1", 1, 6}, {"212_f1", 2, 9}, {"313_f1", 2, 9}};
    for (const auto& c : capped) {
        CAPTURE(c.fight);
        const EncounterEntry* e = table.findFight(c.fight);
        REQUIRE(e);
        CHECK(e->combat == CombatKind::Arena);
        CHECK(e->waves.size() == c.waves);
        std::size_t foes = e->lineup.enemies.size();
        for (const EncounterLineup& w : e->waves) foes += w.enemies.size();
        CHECK(foes == c.foes);
        std::string ids;
        CHECK(waveIds(roster, e->waves, ids));
        CHECK(lineupWaveCount(ids) == c.waves);
    }
    // A few counts by the rule (three of each kind where the script gives none; a singular name is one).
    const struct {
        const char* fight;
        std::size_t foes;
    } counts[] = {{"102_f1", 3}, {"105_f1", 1}, {"202_f1", 3}, {"303_f2", 5}, {"307_f1", 4}, {"407_f1", 3}, {"408_f1", 3}};
    for (const auto& c : counts) {
        CAPTURE(c.fight);
        const EncounterEntry* e = table.findFight(c.fight);
        REQUIRE(e);
        CHECK(e->lineup.enemies.size() == c.foes);
        CHECK(e->waves.empty());
    }
    std::size_t withWaves = 0;
    for (const EncounterEntry& e : table.entries) {
        CAPTURE(e.fight);
        if (e.waves.empty()) continue;
        ++withWaves;
        CHECK(e.boss.empty());
        CHECK(e.rule.kind != FightRuleKind::Hold);
        CHECK(e.rule.kind != FightRuleKind::Bout);
        CHECK(e.waves.size() <= kMaxFightWaves);
        for (const EncounterLineup& w : e.waves) CHECK(w.enemies.size() <= kMaxLineupEnemies);
    }
    CHECK(withWaves == std::size(capped));
}
