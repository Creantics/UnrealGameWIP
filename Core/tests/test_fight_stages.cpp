// A fight in two stages (FightRoute.h fightStageCount, fightWantAtStage, fightStageAfter; Encounter's `then`): an arena
// stage, then the Beat stage on the Beat map, with the arena win kept as a checkpoint. Made-up ids only.

#include "ftcore/Encounter.h"
#include "ftcore/FightRoute.h"
#include "ftcore/StoryChain.h"

#include "AllocCounter.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cstdint>
#include <string>

using namespace ftcore;

namespace {

constexpr const char* kRoster = R"J({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})J";

bool load(const char* json, EncounterTable& table, std::string& err) {
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(kRoster, roster));
    return importEncounterTable(json, roster, table, &err);
}

} // namespace

TEST_CASE("fight stages: a row's `then` reads as the Beat stage after its arena stage") {
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(load(R"({"default": {"enemies": ["brute"]}, "encounters": [
        {"scene": "t", "fight": "t_f1", "combat": "arena", "then": "beat", "enemies": ["brute"]},
        {"scene": "t", "fight": "t_f2", "combat": "arena", "enemies": ["brute"]}]})",
                         table, err),
                    err);
    const EncounterEntry* two = table.findFight("t_f1");
    REQUIRE(two);
    CHECK(two->hasThen);
    CHECK(two->thenCombat == CombatKind::Beat);
    const EncounterEntry* one = table.findFight("t_f2");
    REQUIRE(one);
    CHECK_FALSE(one->hasThen);
}

TEST_CASE("fight stages: a `then` that is not beat, or on a fight that is not arena, is refused") {
    const char* bad[] = {
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "arena", "then": "arena", "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "arena", "then": "rhythm", "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "arena", "then": "dance", "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "arena", "then": 1, "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "beat", "then": "beat", "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "combat": "rhythm", "then": "beat", "enemies": ["brute"]}]})",
        R"({"default": {"enemies": ["brute"]}, "encounters": [{"scene": "t", "fight": "t_f1", "then": "beat", "enemies": ["brute"]}]})",
    };
    for (const char* json : bad) {
        CAPTURE(json);
        EncounterTable table;
        std::string err;
        CHECK_FALSE(load(json, table, err));
        CHECK(err.find(".then") != std::string::npos);
    }
}

TEST_CASE("fight stages: stage 0 routes as the arena row, stage 1 to the Beat map") {
    EncounterTable table;
    std::string err;
    REQUIRE_MESSAGE(load(R"({"default": {"enemies": ["brute"]}, "encounters": [
        {"scene": "t", "fight": "t_f1", "combat": "arena", "stage": "ring_a", "then": "beat", "enemies": ["brute"]},
        {"scene": "t", "fight": "t_f2", "combat": "arena", "enemies": ["brute"]}]})",
                         table, err),
                    err);
    const FightWant want = fightWant(table, "t_f1", "t", 0, 0);
    REQUIRE(want.known);
    CHECK(fightStageCount(want) == 2);

    const FightWant first = fightWantAtStage(want, 0);
    CHECK(first.combat == CombatKind::Arena);
    const FightRoute r0 = routeFight(first, first.hasStage(), FightPlaced::Placed, true, true, true);
    CHECK(r0.where == FightWhere::Stage);
    CHECK(r0.combat == CombatKind::Arena);

    const FightWant second = fightWantAtStage(want, 1);
    CHECK(second.combat == CombatKind::Beat);
    CHECK(second.entry == want.entry); // the same row: its fight id and line-up go with it
    const FightRoute r1 = routeFight(second, second.hasStage(), FightPlaced::Placed, true, true, true);
    CHECK(r1.where == FightWhere::BeatMap);
    CHECK(r1.combat == CombatKind::Beat);
    // The Beat stage needs the Beat map: refused, loudly, when it isn't built.
    const FightRoute r1NoMap = routeFight(second, second.hasStage(), FightPlaced::Placed, true, false, true);
    CHECK(r1NoMap.where == FightWhere::Refuse);
    CHECK(r1NoMap.why == FightWhy::NoBeatMap);
    // A stage past the last plays the last.
    CHECK(fightWantAtStage(want, 7).combat == CombatKind::Beat);

    // A one-stage row, and the default block standing in, stay one stage whatever index is asked.
    const FightWant plain = fightWant(table, "t_f2", "t", 0, 0);
    CHECK(fightStageCount(plain) == 1);
    CHECK(fightWantAtStage(plain, 1).combat == CombatKind::Arena);
    FightWant byDefault;
    byDefault.combat = CombatKind::Arena;
    byDefault.known = true;
    CHECK(fightStageCount(byDefault) == 1);
    CHECK(fightWantAtStage(byDefault, 1).combat == CombatKind::Arena);

    if (!ftcore_test::allocHookInstalled()) return;
    const auto before = ftcore_test::allocStats().count;
    const FightWant w = fightWantAtStage(fightWant(table, "t_f1", "t", 0, 0), 1);
    const FightRoute r = routeFight(w, w.hasStage(), FightPlaced::Placed, true, true, true);
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(r.where == FightWhere::BeatMap);
}

TEST_CASE("fight stages: a won stage with another after it opens that one; anything else finishes") {
    using N = FightStageNext;
    CHECK(fightStageAfter(true, true, 0, 2) == N::NextStage);
    CHECK(fightStageAfter(true, true, 1, 2) == N::Finish); // the last stage won: the step is won
    CHECK(fightStageAfter(true, false, 0, 2) == N::Finish); // a lost arena stage: judgeStep retries it
    CHECK(fightStageAfter(true, false, 1, 2) == N::Finish); // a lost Beat stage: judgeStep retries it
    CHECK(fightStageAfter(true, true, 0, 1) == N::Finish);  // a one-stage fight
    CHECK(fightStageAfter(false, true, 0, 2) == N::Finish); // not a fight
    CHECK(fightStageAfter(true, true, 255, 2) == N::Finish); // past the last: never wraps
}

TEST_CASE("fight stages: the checkpoint: a lost Beat stage retries the Beat stage, never the arena one") {
    // The caller's loop, as the step host runs it: the stage index survives a retry and is cleared when the step ends.
    const std::uint8_t count = 2;
    std::uint8_t stage = 0;
    std::uint32_t retries = 0;
    int arenaPlays = 0, beatPlays = 0;
    // arena won, Beat lost twice, Beat won
    const bool results[] = {true, false, false, true};
    bool stepDone = false;
    for (bool won : results) {
        (stage == 0 ? arenaPlays : beatPlays) += 1;
        if (fightStageAfter(true, won, stage, count) == FightStageNext::NextStage) {
            ++stage; // the arena win is kept
            retries = 0;
            continue;
        }
        const StepVerdict v = judgeStep(true, won, LossRule::Retry, false, retries, 0);
        if (v == StepVerdict::Retry) {
            ++retries; // the same stage opens again
            continue;
        }
        CHECK(v == StepVerdict::Advance);
        stepDone = true;
        stage = 0;
    }
    CHECK(stepDone);
    CHECK(arenaPlays == 1);
    CHECK(beatPlays == 3);
    CHECK(stage == 0);
}
