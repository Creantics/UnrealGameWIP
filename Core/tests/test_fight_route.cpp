// Where a story fight plays (FightRoute.h): every row of the truth table, and the one rule that matters most:
// the old Turns screen only when the data says "rhythm". Made-up ids only.

#include "ftcore/Encounter.h"
#include "ftcore/FightRoute.h"

#include "AllocCounter.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <string>

using namespace ftcore;

namespace {

FightWant want(CombatKind c, bool known = true) {
    FightWant w;
    w.combat = c;
    w.known = known;
    return w;
}

constexpr const char* kRoster = R"J({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})J";

} // namespace

TEST_CASE("fight route: the truth table, row by row") {
    struct Row {
        CombatKind combat;
        bool known, hasStage;
        FightPlaced placed;
        bool arena, beat, lineup;
        FightWhere where;
        FightWhy why;
    };
    using P = FightPlaced;
    using W = FightWhere;
    using Y = FightWhy;
    const CombatKind R = CombatKind::Rhythm, A = CombatKind::Arena, B = CombatKind::Beat;
    const Row rows[] = {
        // no row, no default combat: refused whatever else holds
        {R, false, false, P::Placed, true, true, true, W::Refuse, Y::NoRow},
        {A, false, true, P::NoWorld, true, true, true, W::Refuse, Y::NoRow},
        // the data says rhythm: Turns
        {R, true, false, P::Placed, true, true, true, W::BattleDemo, Y::RowSaysRhythm},
        {R, true, false, P::NoWorld, false, false, false, W::BattleDemo, Y::RowSaysRhythm},
        // beat
        {B, true, false, P::Placed, true, true, true, W::BeatMap, Y::None},
        {B, true, false, P::Placed, true, false, true, W::Refuse, Y::NoBeatMap},
        // arena, a bad line-up: refused before anything else
        {A, true, true, P::Placed, true, true, false, W::Refuse, Y::LineupRefused},
        {A, true, false, P::Placed, true, true, false, W::Refuse, Y::LineupRefused},
        // arena on its row's stage, wherever the scene is
        {A, true, true, P::Placed, true, false, true, W::Stage, Y::None},
        {A, true, true, P::NoWorld, true, false, true, W::Stage, Y::None},
        {A, true, true, P::Placed, false, true, true, W::Refuse, Y::NoArenaMap},
        // arena, no stage: in the world when placed (no arena map needed)
        {A, true, false, P::Placed, true, false, true, W::InWorld, Y::None},
        {A, true, false, P::Placed, false, false, true, W::InWorld, Y::None},
        // arena, no stage, not placed: the default stage, the two reasons apart
        {A, true, false, P::NoWorld, true, false, true, W::Stage, Y::NoWorldStage},
        {A, true, false, P::NotBuilt, true, false, true, W::Stage, Y::NotBuiltStage},
        {A, true, false, P::NoWorld, false, true, true, W::Refuse, Y::NoArenaMap},
        {A, true, false, P::NotBuilt, false, true, true, W::Refuse, Y::NoArenaMap},
    };
    for (const Row& r : rows) {
        CAPTURE(static_cast<int>(r.combat));
        CAPTURE(r.known);
        CAPTURE(r.hasStage);
        CAPTURE(static_cast<int>(r.placed));
        CAPTURE(r.arena);
        CAPTURE(r.beat);
        CAPTURE(r.lineup);
        const FightRoute got = routeFight(want(r.combat, r.known), r.hasStage, r.placed, r.arena, r.beat, r.lineup);
        CHECK(got.where == r.where);
        CHECK(got.why == r.why);
        CHECK(got.combat == r.combat);
    }
}

TEST_CASE("fight route: Turns only when the data says rhythm, over every input") {
    for (int c = 0; c < 3; ++c)
        for (int bits = 0; bits < 64; ++bits)
            for (int pl = 0; pl < 3; ++pl) {
                const bool known = (bits & 1) != 0, hasStage = (bits & 2) != 0, arena = (bits & 4) != 0, beat = (bits & 8) != 0,
                           lineup = (bits & 16) != 0;
                const CombatKind kind = static_cast<CombatKind>(c);
                const FightRoute r = routeFight(want(kind, known), hasStage, static_cast<FightPlaced>(pl), arena, beat, lineup);
                CAPTURE(c);
                CAPTURE(bits);
                CAPTURE(pl);
                CHECK((r.where == FightWhere::BattleDemo) == (known && kind == CombatKind::Rhythm));
                CHECK((r.where == FightWhere::Refuse) == (r.why == FightWhy::NoRow || r.why == FightWhy::LineupRefused ||
                                                          r.why == FightWhy::NoArenaMap || r.why == FightWhy::NoBeatMap));
                CHECK_FALSE(fightWhereName(r.where).empty());
                if (r.where == FightWhere::Refuse) CHECK_FALSE(fightWhyText(r.why).empty());
            }
}

TEST_CASE("fight route: what a fight's data asks for: its row by id, else its key, else the default block") {
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(kRoster, roster));
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(importEncounterTable(R"({"default": {"enemies": ["brute"], "combat": "arena", "stage": "ring_a"}, "encounters": [
        {"scene": "t", "fight": "t_f1", "combat": "arena", "stage": "ring_b", "enemies": ["brute"]},
        {"scene": "t", "beat": 4, "combat": "rhythm", "enemies": ["brute"]}]})",
                                         roster, table, &err),
                    err);
    const FightWant byId = fightWant(table, "t_f1", "t", 9, 0);
    CHECK(byId.known);
    CHECK(byId.combat == CombatKind::Arena);
    CHECK(byId.hasStage());
    const FightWant byKey = fightWant(table, "", "t", 4, 0);
    CHECK(byKey.known);
    CHECK(byKey.combat == CombatKind::Rhythm);
    CHECK_FALSE(byKey.hasStage());
    const FightWant byDefault = fightWant(table, "t_f9", "t", 1, 0);
    CHECK(byDefault.known);
    CHECK(byDefault.entry == nullptr);
    CHECK(byDefault.combat == CombatKind::Arena);
    CHECK_FALSE(byDefault.hasStage()); // the default stage is the fallback stage, not a staging order

    EncounterTable plain;
    REQUIRE(importEncounterTable(R"({"default": {"enemies": ["brute"]}})", roster, plain, &err));
    const FightWant none = fightWant(plain, "t_f1", "t", 0, 0);
    CHECK_FALSE(none.known); // no row, no default combat: routeFight refuses it
    CHECK(routeFight(none, false, FightPlaced::Placed, true, true, true).where == FightWhere::Refuse);

    if (!ftcore_test::allocHookInstalled()) return;
    const auto before = ftcore_test::allocStats().count;
    const FightWant w = fightWant(table, "t_f1", "t", 0, 0);
    const FightRoute r = routeFight(w, w.hasStage(), FightPlaced::NoWorld, true, true, true);
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(r.where == FightWhere::Stage);
}
