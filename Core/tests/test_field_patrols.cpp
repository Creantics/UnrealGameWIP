// Open-world enemies (row 2.8): each world's minor story fights put up 3 to 5 arena kinds, every one of them both in
// the arena table and in the roster, every one fought; the field patrols (Data/Field/patrols.json) cross a step's walk
// and open a fight in place with their world's kinds; and the patrol's guard meets a walk to the goal.
#include "ftcore/FieldPatrols.h"

#include "ftcore/ArenaFight.h"
#include "ftcore/ArenaLineup.h"
#include "ftcore/Encounter.h"
#include "ftcore/WorldLayout.h"

#include "AllocCounter.h"
#include "TestAssets.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <ostream>
#include <set>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

struct Shipped {
    EnemyRoster roster;
    EncounterTable encounters;
    WorldTable worlds;
    ArenaTable arena;
    FieldPatrolTable patrols;
};

const Shipped& shipped() {
    static const Shipped s = [] {
        Shipped out;
        std::string text, err;
        REQUIRE(ftcore_test::readProjectData("Battle/enemies.json", text));
        REQUIRE_MESSAGE(importEnemyRoster(text, out.roster, &err), err);
        REQUIRE(ftcore_test::readProjectData("Battle/encounters.json", text));
        REQUIRE_MESSAGE(importEncounterTable(text, out.roster, out.encounters, &err), err);
        REQUIRE(ftcore_test::readProjectData("Field/worlds.json", text));
        REQUIRE_MESSAGE(importWorldTable(text, out.worlds, &err), err);
        REQUIRE(ftcore_test::readProjectData("Battle/arena.json", text));
        REQUIRE_MESSAGE(importArenaTable(text, out.arena, &err), err);
        REQUIRE(ftcore_test::readProjectData("Field/patrols.json", text));
        REQUIRE_MESSAGE(importFieldPatrols(text, out.patrols, &err), err);
        return out;
    }();
    return s;
}

std::string worldOfScene(const WorldTable& worlds, const std::string& scene) {
    for (const WorldScene& s : worlds.scenes)
        if (s.scene == scene) return worlds.worlds[s.world].id;
    return std::string();
}

bool refused(const std::string& json, const char* why) {
    FieldPatrolTable t;
    std::string error;
    const bool ok = importFieldPatrols(json, t, &error);
    INFO("error: " << error);
    CHECK(t.rows.empty());
    return !ok && error.find(why) != std::string::npos;
}

std::string onePatrol(const std::string& row) { return R"({"version": 1, "patrols": [)" + row + "]}"; }

} // namespace

TEST_CASE("field patrols: each world's minor fights put up 3 to 5 arena kinds, each one fought") {
    const Shipped& s = shipped();
    std::map<std::string, std::set<std::string>> kinds;
    for (const EncounterEntry& e : s.encounters.entries) {
        if (e.fight.empty() || !e.boss.empty()) continue;
        const std::string world = worldOfScene(s.worlds, e.scene);
        if (world.empty()) continue;
        std::vector<const EncounterLineup*> all{&e.lineup};
        for (const EncounterLineup& w : e.waves) all.push_back(&w);
        for (const EncounterLineup* l : all)
            for (const std::size_t i : l->enemies) {
                const std::string& id = s.roster.enemies[i].id;
                CAPTURE(e.fight);
                CAPTURE(id);
                CHECK(std::find(s.arena.enemyIds.begin(), s.arena.enemyIds.end(), id) != s.arena.enemyIds.end());
                kinds[world].insert(id);
            }
    }
    REQUIRE(kinds.size() == 3);
    for (const auto& [world, set] : kinds) {
        CAPTURE(world);
        CHECK(set.size() >= 3);
        CHECK(set.size() <= 5);
        // A boss is never a minor fight's foe.
        for (const char* boss : {"kite_boss", "stone_bearer", "white_glove", "dummy"}) CHECK(set.count(boss) == 0);
    }
    // The worlds differ: no two put up the same kinds.
    CHECK(kinds["solhaven"] != kinds["lattice"]);
    CHECK(kinds["lattice"] != kinds["unwritten"]);
    CHECK(kinds["solhaven"] != kinds["unwritten"]);
}

TEST_CASE("field patrols: one patrol per world, its foes its world's kinds, each line-up one the arena plays") {
    const Shipped& s = shipped();
    std::map<std::string, std::set<std::string>> kinds;
    for (const EncounterEntry& e : s.encounters.entries) {
        if (e.fight.empty() || !e.boss.empty()) continue;
        const std::string world = worldOfScene(s.worlds, e.scene);
        for (const std::size_t i : e.lineup.enemies) kinds[world].insert(s.roster.enemies[i].id);
        for (const EncounterLineup& w : e.waves)
            for (const std::size_t i : w.enemies) kinds[world].insert(s.roster.enemies[i].id);
    }
    std::set<std::string> worlds;
    for (const FieldPatrolRow& r : s.patrols.rows) {
        CAPTURE(r.scene);
        CHECK(worldOfScene(s.worlds, r.scene) == r.world);
        worlds.insert(r.world);
        for (const std::string& k : r.enemies) CHECK(kinds[r.world].count(k) == 1);
        std::string lineup;
        fieldPatrolLineup(r, lineup);
        const char* const none[] = {"brute"};
        const ArenaLineupPick pick = pickArenaLineup(lineup, {}, none, s.arena.enemyIds, kMaxArenaEnemies);
        CHECK(pick.refusal == LineupRefusal::None);
        CHECK(pick.from == LineupFrom::Step);
        CHECK(pick.count == r.enemies.size());
    }
    CHECK(worlds == std::set<std::string>{"lattice", "solhaven", "unwritten"});
}

TEST_CASE("field patrols: bad rows are refused") {
    const std::string good = R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["brute"]})";
    FieldPatrolTable t;
    std::string error;
    REQUIRE_MESSAGE(importFieldPatrols(onePatrol(good), t, &error), error);
    REQUIRE(t.rows.size() == 1);
    CHECK(t.rows[0].ahead == doctest::Approx(kFieldPatrolAhead));
    CHECK(t.rows[0].width == doctest::Approx(kFieldPatrolWidth));
    CHECK(t.find("101", 3, 0) == &t.rows[0]);
    CHECK(t.find("101", 3, 1) == nullptr);
    CHECK(refused(R"({"version": 2, "patrols": []})", "version"));
    CHECK(refused(R"({"version": 1, "patrols": [], "x": 1})", "unknown key"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": []})"), "enemies"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["a","b","c","d","e","f"]})"), "enemies"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["Brute"]})"), "arena kind"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 64, "enemies": ["brute"]})"), "step"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["brute"], "ahead": 2})"), ".ahead"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["brute"], "width": 1})"), ".width"));
    CHECK(refused(onePatrol(R"({"world": "w", "scene": "101", "beat": 3, "step": 0, "enemies": ["brute"], "from": 1})"), "unknown key"));
    CHECK(refused(onePatrol(good + "," + good), "a second patrol"));
}

TEST_CASE("field patrols: the guard holds the way ahead, and the unattended walk at it is caught") {
    FieldPatrolRow row;
    row.enemies = {"brute"};
    const Vec2 start{10.f, 20.f}, facing{0.f, 1.f};
    const GuardSpec g = fieldPatrolGuard(row, start, facing);
    REQUIRE(g.routeCount == 2);
    // Across the way, kFieldPatrolAhead out: y 28, x 10 -+ 5.
    CHECK(g.route[0].y == doctest::Approx(20.f + kFieldPatrolAhead));
    CHECK(g.route[1].y == doctest::Approx(20.f + kFieldPatrolAhead));
    CHECK(std::fabs(g.route[0].x - g.route[1].x) == doctest::Approx(2.f * kFieldPatrolWidth));
    CHECK((g.route[0].x + g.route[1].x) * 0.5f == doctest::Approx(10.f));
    // A facing of any length; none at all gives a sentry at the start.
    CHECK(fieldPatrolGuard(row, start, {0.f, 7.f}).route[1].y == doctest::Approx(g.route[1].y));
    CHECK(fieldPatrolGuard(row, start, {0.f, 0.f}).routeCount == 1);
    // The unattended run walks at the guard (3.3 m/s) and is caught, whatever the patrol's phase when the walk begins.
    // (A player may slip past while it looks away; the step's goal doesn't count until the guard is beaten.)
    for (const bool atGuard : {true}) {
        for (const float late : {0.f, 1.5f, 3.f, 4.5f, 6.f, 8.f}) {
            GuardSet guards;
            REQUIRE(guards.add(g) == 0);
            for (float t = 0.f; t < late; t += 0.05f) guards.step({-100.f, -100.f}, ~0u, 0.05f);
            Vec2 p = start;
            int caught = -1;
            float t = 0.f;
            for (; t < 30.f && caught < 0; t += 0.05f) {
                const Vec2 to = atGuard ? guards.position(0) : Vec2{start.x, start.y + 40.f};
                const float dx = to.x - p.x, dy = to.y - p.y, d = std::sqrt(dx * dx + dy * dy);
                const float stepLen = std::fmin(3.3f * 0.05f, d);
                if (d > 1e-4f) p = {p.x + dx / d * stepLen, p.y + dy / d * stepLen};
                caught = guards.step(p, ~0u, 0.05f);
            }
            CAPTURE(atGuard);
            CAPTURE(late);
            CHECK(caught == 0);
            CHECK(t < 15.f);
        }
    }
}
TEST_CASE("field patrols: the guard and the line-up allocate nothing once a string is reserved") {
    FieldPatrolRow row;
    row.enemies = {"brute", "spitter"};
    std::string lineup;
    lineup.reserve(64);
    if (!ftcore_test::allocHookInstalled()) return;
    const auto before = ftcore_test::allocStats().count;
    const GuardSpec g = fieldPatrolGuard(row, {0.f, 0.f}, {0.f, 1.f});
    fieldPatrolLineup(row, lineup);
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(g.routeCount == 2);
    CHECK(lineup == "brute,spitter");
}
TEST_CASE("field patrols: on the nav path the guard paces along the lead's way, ahead m in, round a bend") {
    FieldPatrolRow row;
    row.ahead = 8.f;
    row.width = 5.f;
    // A path that goes 6 m east, then turns north: the guard's middle is 2 m up the north leg.
    const Vec2 bent[] = {{0.f, 0.f}, {6.f, 0.f}, {6.f, 20.f}};
    bool on = false;
    const GuardSpec g = fieldPatrolGuardOnPath(row, bent, 3, Vec2{1.f, 0.f}, &on);
    CHECK(on);
    REQUIRE(g.routeCount == 2);
    // The far end 13 m along (7 m up the north leg), the near end 4 m along (on the east leg): both on the path.
    CHECK(g.route[0].x == doctest::Approx(6.f));
    CHECK(g.route[0].y == doctest::Approx(7.f));
    CHECK(g.route[1].x == doctest::Approx(4.f));
    CHECK(g.route[1].y == doctest::Approx(0.f));
    // Facing back down the north leg, toward the lead's way in.
    CHECK(g.facing.x == doctest::Approx(0.f));
    CHECK(g.facing.y == doctest::Approx(-1.f));
    // The facing rule would have put it 8 m east, out past the bend, 5 m either side: off this path.
    const GuardSpec across = fieldPatrolGuard(row, bent[0], Vec2{1.f, 0.f});
    CHECK(across.route[0].x == doctest::Approx(8.f));
}

TEST_CASE("field patrols: a nav path shorter than ahead puts the guard at its end; none falls back to the facing") {
    FieldPatrolRow row;
    row.ahead = 8.f;
    row.width = 5.f;
    const Vec2 shortPath[] = {{0.f, 0.f}, {0.f, 6.f}};
    bool on = false;
    const GuardSpec g = fieldPatrolGuardOnPath(row, shortPath, 2, Vec2{0.f, 1.f}, &on);
    CHECK(on);
    REQUIRE(g.routeCount == 2);
    CHECK(g.route[0].y == doctest::Approx(6.f)); // the far end and the middle at the path's end
    CHECK(g.route[1].y == doctest::Approx(4.f)); // the near end at half of ahead
    // Shorter than half of ahead: a sentry at its end.
    const Vec2 stub[] = {{0.f, 0.f}, {0.f, 3.f}};
    const GuardSpec s = fieldPatrolGuardOnPath(row, stub, 2, Vec2{0.f, 1.f}, &on);
    CHECK(on);
    CHECK(s.routeCount == 1);
    CHECK(s.route[0].y == doctest::Approx(3.f));
    // No path: one point, a path of no length, or none at all: the facing rule, and onPath false.
    const Vec2 one[] = {{2.f, 3.f}};
    const GuardSpec f1 = fieldPatrolGuardOnPath(row, one, 1, Vec2{1.f, 0.f}, &on);
    CHECK_FALSE(on);
    const GuardSpec want = fieldPatrolGuard(row, Vec2{2.f, 3.f}, Vec2{1.f, 0.f});
    CHECK(f1.routeCount == want.routeCount);
    CHECK(f1.route[0].x == doctest::Approx(want.route[0].x));
    CHECK(f1.route[0].y == doctest::Approx(want.route[0].y));
    const Vec2 still[] = {{2.f, 3.f}, {2.f, 3.f}};
    fieldPatrolGuardOnPath(row, still, 2, Vec2{1.f, 0.f}, &on);
    CHECK_FALSE(on);
    fieldPatrolGuardOnPath(row, nullptr, 0, Vec2{1.f, 0.f}, &on);
    CHECK_FALSE(on);
}

TEST_CASE("field patrols: a point along a path: its ends clamp, a zero-length leg is stepped over") {
    const Vec2 p[] = {{0.f, 0.f}, {3.f, 4.f}, {3.f, 4.f}, {3.f, 10.f}};
    Vec2 at{}, dir{};
    REQUIRE(pathPointAt(p, 4, 2.5f, at, dir));
    CHECK(at.x == doctest::Approx(1.5f));
    CHECK(at.y == doctest::Approx(2.f));
    CHECK(dir.x == doctest::Approx(0.6f));
    REQUIRE(pathPointAt(p, 4, 8.f, at, dir));
    CHECK(at.x == doctest::Approx(3.f));
    CHECK(at.y == doctest::Approx(7.f));
    CHECK(dir.y == doctest::Approx(1.f));
    REQUIRE(pathPointAt(p, 4, 100.f, at, dir));
    CHECK(at.y == doctest::Approx(10.f));
    REQUIRE(pathPointAt(p, 4, -3.f, at, dir));
    CHECK(at.x == doctest::Approx(0.f));
    CHECK_FALSE(pathPointAt(p, 1, 1.f, at, dir));
}
