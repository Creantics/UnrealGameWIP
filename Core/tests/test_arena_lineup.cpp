// Route B's line-up pick (ArenaLineup.h): a step's own line-up, else the zone's bosses, else the host wave; a step's
// line-up plays whole or not at all. Made-up ids, plus the shipped arena table's kinds.

#include "ftcore/ArenaLineup.h"
#include "ftcore/Encounter.h"

#include "AllocCounter.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace ftcore;

namespace {
const std::vector<std::string> kTable = {"brute", "maw_pup", "kite_boss", "hulk"};
constexpr const char* kWave[] = {"brute", "maw_pup", "kite_boss"};
const std::vector<std::string> kNoBosses;
} // namespace

TEST_CASE("arena line-up: a step's line-up is the fight, in order, duplicates kept") {
    const ArenaLineupPick p = pickArenaLineup("maw_pup,maw_pup,maw_pup,maw_pup", kNoBosses, kWave, kTable, 5);
    CHECK(p.from == LineupFrom::Step);
    CHECK(p.refusal == LineupRefusal::None);
    REQUIRE(p.count == 4);
    for (int i = 0; i < 4; ++i) CHECK(p.kind[static_cast<std::size_t>(i)] == 1);
    const ArenaLineupPick one = pickArenaLineup("brute", kNoBosses, kWave, kTable, 5);
    CHECK(one.refusal == LineupRefusal::None);
    REQUIRE(one.count == 1);
    CHECK(one.kind[0] == 0);
}

TEST_CASE("arena line-up: the step's line-up wins over the zone's bosses") {
    const std::vector<std::string> bosses = {"hulk"};
    const ArenaLineupPick p = pickArenaLineup("brute", bosses, kWave, kTable, 5);
    CHECK(p.from == LineupFrom::Step);
    REQUIRE(p.count == 1);
    CHECK(p.kind[0] == 0); // brute, not the zone's hulk
}

TEST_CASE("arena line-up: a step's line-up with a kind the arena lacks is refused whole") {
    const std::vector<std::string> bosses = {"hulk"};
    // "shade" is a roster enemy (enemies.json) with no arena kind: refused, and the zone's boss does not stand in.
    const ArenaLineupPick p = pickArenaLineup("shade", bosses, kWave, kTable, 5);
    CHECK(p.refusal == LineupRefusal::MissingKind);
    CHECK(p.count == 0);
    CHECK(p.missing == "shade");
    const ArenaLineupPick after = pickArenaLineup("brute,shade", bosses, kWave, kTable, 5); // no partial line-up
    CHECK(after.refusal == LineupRefusal::MissingKind);
    CHECK(after.count == 0);
    CHECK(after.missing == "shade");
}

TEST_CASE("arena line-up: too many, and empty items, are refused") {
    CHECK(pickArenaLineup("brute,brute,brute,brute,brute,brute", kNoBosses, kWave, kTable, 5).refusal == LineupRefusal::TooMany);
    CHECK(pickArenaLineup("brute,brute,brute", kNoBosses, kWave, kTable, 2).refusal == LineupRefusal::TooMany);
    CHECK(pickArenaLineup("brute,brute,brute,brute,brute,brute,brute", kNoBosses, kWave, kTable, 99).refusal ==
          LineupRefusal::TooMany); // never past kMaxArenaEnemies
    const ArenaLineupPick spaced = pickArenaLineup("maw_pup, maw_pup", kNoBosses, kWave, kTable, 5);
    CHECK(spaced.refusal == LineupRefusal::None);
    CHECK(spaced.count == 2);
    for (const char* bad : {"brute,", ",brute", "brute,,brute", " "}) {
        CAPTURE(bad);
        const ArenaLineupPick p = pickArenaLineup(bad, kNoBosses, kWave, kTable, 5);
        CHECK(p.refusal == LineupRefusal::MissingKind);
        CHECK(p.missing.empty());
        CHECK(p.count == 0);
    }
}

TEST_CASE("arena line-up: an id only in the arena table cannot be a story row's enemy") {
    // The other list: a row's enemies resolve against the roster first, so an arena-only kind is refused at load.
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(R"({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})", roster));
    EncounterTable table;
    std::string err;
    CHECK_FALSE(importEncounterTable(R"({"default": {"enemies": ["brute"]}, "encounters": [
        {"scene": "t", "fight": "t_f1", "combat": "arena", "enemies": ["kite_boss"]}]})",
                                     roster, table, &err));
    CHECK(err.find("encounters[0].enemies") != std::string::npos);
}

TEST_CASE("arena line-up: with no step, the zone's bosses, else the wave; missing kinds skipped") {
    const std::vector<std::string> bosses = {"hulk", "brute"};
    const ArenaLineupPick z = pickArenaLineup("", bosses, kWave, kTable, 5);
    CHECK(z.from == LineupFrom::ZoneBosses);
    REQUIRE(z.count == 2);
    CHECK(z.kind[0] == 3);
    CHECK(z.kind[1] == 0);
    const ArenaLineupPick w = pickArenaLineup("", kNoBosses, kWave, kTable, 5);
    CHECK(w.from == LineupFrom::HostWave);
    CHECK(w.count == 3);
    const std::vector<std::string> some = {"ghost", "brute"};
    const ArenaLineupPick s = pickArenaLineup("", some, kWave, kTable, 5); // today's behaviour: skipped, the rest kept
    CHECK(s.refusal == LineupRefusal::None);
    CHECK(s.count == 1);
    CHECK(s.skipped == 1);
    CHECK(s.missing == "ghost");
    const std::vector<std::string> none = {"ghost", "wraith"};
    CHECK(pickArenaLineup("", none, kWave, kTable, 5).refusal == LineupRefusal::Empty);
    CHECK(pickArenaLineup("", bosses, kWave, kTable, 1).skipped == 1); // past the cap: skipped
}

TEST_CASE("arena line-up: picking does not allocate") {
    if (!ftcore_test::allocHookInstalled()) return;
    const std::vector<std::string> bosses = {"hulk"};
    const auto before = ftcore_test::allocStats().count;
    const ArenaLineupPick a = pickArenaLineup("maw_pup,brute", bosses, kWave, kTable, 5);
    const ArenaLineupPick b = pickArenaLineup("", bosses, kWave, kTable, 5);
    const ArenaLineupPick c = pickArenaLineup("shade", bosses, kWave, kTable, 5);
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(a.count == 2);
    CHECK(b.count == 1);
    CHECK(c.refusal == LineupRefusal::MissingKind);
}
