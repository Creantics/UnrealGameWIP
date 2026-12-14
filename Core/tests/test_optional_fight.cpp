#include "ftcore/ArenaBoss.h"
#include "ftcore/StoryBoss.h"
#include "ftcore/ArenaFight.h"
#include "ftcore/OptionalFight.h"

#include "BossAutoplay.h"
#include "TestAssets.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace ftcore;

namespace {

// Two made-up worlds, "alpha" (its grey map Grey_A) and "beta" (Grey_B), and two small made-up arena maps, one each.
WorldTable twoWorlds() {
    WorldTable w;
    WorldSpec a;
    a.id = "alpha";
    a.map = "World_A";
    a.grey = "Grey_A";
    a.side = 1000.f;
    WorldSpec b;
    b.id = "beta";
    b.map = "World_B";
    b.grey = "Grey_B";
    b.side = 1000.f;
    w.worlds.push_back(a);
    w.worlds.push_back(b);
    return w;
}

constexpr std::string_view kMaps =
    "map,world,side,station\n"
    "Arena_A,alpha,160,\n"
    "Arena_B,beta,160,\n";

const std::vector<std::string> kKinds{"brute", "skirmisher", "breaker"};

constexpr std::string_view kFights = R"({ "version": 1, "fights": [
    { "id": "opt_01", "world": "alpha", "boss": "boss_a", "enemies": ["brute"] },
    { "id": "opt_02", "world": "alpha", "boss": "boss_b", "enemies": ["brute", "skirmisher"] },
    { "id": "opt_03", "world": "beta", "boss": "boss_c", "enemies": ["breaker"] },
    { "id": "opt_04", "world": "alpha", "boss": "boss_d", "enemies": ["skirmisher", "brute", "brute"] } ] })";

// Two arenas on Arena_A (listed out of fight order), one on Arena_B, one in alpha's own grey map.
constexpr std::string_view kArenas =
    "# made-up arenas\n"
    "arena,fight,map,x,y,z,yaw,ring\n"
    "AR-1,opt_02,Arena_A,40,40,5,90,11\n"
    "AR-2,opt_01,Arena_A,80,40,5,0,13\n"
    "\n"
    "AR-3,opt_03,Arena_B,40,40,5,0,0\n"
    "AR_4,opt_04,Grey_A,500,600,2.5,180,12\n";

MapLinkTable linksFor(const WorldTable& w) {
    MapLinkTable t;
    std::string error;
    REQUIRE_MESSAGE(importMapLinks("", kMaps, "", w, t, &error), error);
    return t;
}

OptionalFightTable fightsFor(const WorldTable& w) {
    OptionalFightTable t;
    std::string error;
    REQUIRE_MESSAGE(importOptionalFights(kFights, kKinds, w, t, &error), error);
    return t;
}

// The arenas table with one line replaced (or, with an empty `with`, dropped).
std::string arenasWith(std::string_view line, std::string_view with) {
    std::string s(kArenas);
    const std::size_t at = s.find(line);
    REQUIRE(at != std::string::npos);
    s.replace(at, line.size() + 1, with.empty() ? std::string() : std::string(with) + "\n");
    return s;
}

bool fightsRefused(std::string_view json, std::string_view why) {
    const WorldTable w = twoWorlds();
    OptionalFightTable t;
    t.fights.push_back(OptionalFight{});
    std::string error;
    const bool ok = importOptionalFights(json, kKinds, w, t, &error);
    CHECK_MESSAGE(error.find(why) != std::string::npos, error);
    return !ok && t.fights.empty();
}

bool arenasRefused(const std::string& csv, std::string_view why) {
    const WorldTable w = twoWorlds();
    const MapLinkTable links = linksFor(w);
    const OptionalFightTable fights = fightsFor(w);
    std::vector<OptionalArena> out(1);
    std::string error;
    const bool ok = importOptionalArenas(csv, fights, links, w, out, &error);
    CHECK_MESSAGE(error.find(why) != std::string::npos, error);
    return !ok && out.empty();
}

} // namespace

TEST_CASE("optional fights: each fight's world and line-up are read, the line-up also as the host's comma list") {
    const WorldTable w = twoWorlds();
    const OptionalFightTable t = fightsFor(w);
    REQUIRE(t.fights.size() == 4);
    CHECK(t.fights[1].id == "opt_02");
    CHECK(t.fights[1].world == "alpha");
    CHECK(t.fights[1].worldIndex == 0);
    CHECK(t.fights[2].worldIndex == 1);
    CHECK(t.fights[1].enemies == std::vector<std::string>{"brute", "skirmisher"});
    CHECK(t.fights[1].lineup == "brute,skirmisher");
    CHECK(t.fights[1].boss == "boss_b");
    CHECK(t.fights[0].lineup == "brute");
    CHECK(t.fights[3].lineup == "skirmisher,brute,brute");
    CHECK(t.find("opt_03") == 2);
    CHECK(t.find("opt_09") == -1);
}

TEST_CASE("optional fights: a bad table is refused whole, naming the fight") {
    CHECK(fightsRefused(R"({ "fights": [] })", "version"));
    CHECK(fightsRefused(R"({ "version": 1 })", "fights: expected an array"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "Opt-1", "world": "alpha", "boss": "b", "enemies": ["brute"] } ] })",
                        "fights[0].id"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "b", "enemies": ["brute"] },
                                                       { "id": "a", "world": "beta", "boss": "c", "enemies": ["brute"] } ] })",
                        "fight a given twice"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "gamma", "boss": "b", "enemies": ["brute"] } ] })",
                        "fights[0].world"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "b", "enemies": [] } ] })",
                        "fights[0].enemies: expected 1..3"));
    // The boss and at most two grunts.
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "b",
                           "enemies": ["brute", "brute", "brute", "brute"] } ] })",
                        "fights[0].enemies: expected 1..3"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "b", "enemies": ["brute", "dragon"] } ] })",
                        "fights[0].enemies[1]: 'dragon'"));
    // Every fight has exactly one boss of its own.
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "enemies": ["brute"] } ] })", "fights[0].boss"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "", "enemies": ["brute"] } ] })",
                        "fights[0].boss"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "Boss-1", "enemies": ["brute"] } ] })",
                        "fights[0].boss"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "a_boss_id_too_long", "enemies": ["brute"] } ] })",
                        "fights[0].boss"));
    CHECK(fightsRefused(R"({ "version": 1, "fights": [ { "id": "a", "world": "alpha", "boss": "b", "enemies": ["brute"] },
                                                       { "id": "c", "world": "alpha", "boss": "b", "enemies": ["brute"] } ] })",
                        "fights[1].boss: boss b is fight a's too"));
    CHECK(fightsRefused("{ not json", "optional fights: "));
}

TEST_CASE("optional arenas: every fight is linked to one arena on a map of its world") {
    const WorldTable w = twoWorlds();
    const MapLinkTable links = linksFor(w);
    const OptionalFightTable fights = fightsFor(w);
    std::vector<OptionalArena> a;
    std::string error;
    REQUIRE_MESSAGE(importOptionalArenas(kArenas, fights, links, w, a, &error), error);
    REQUIRE(a.size() == 4);
    CHECK(a[0].arena == "AR-1");
    CHECK(a[0].fight == "opt_02");
    CHECK(a[0].fightIndex == 1);
    CHECK(a[0].map == "Arena_A");
    CHECK(a[0].side == doctest::Approx(160.0));
    CHECK(a[0].ring == doctest::Approx(11.0));
    CHECK(a[0].line == 3);
    CHECK(a[2].ring == 0.0);
    CHECK(a[2].line == 6);
    // A world's own grey map takes the world's side.
    CHECK(a[3].map == "Grey_A");
    CHECK(a[3].side == doctest::Approx(1000.0));
}

TEST_CASE("optional arenas: a map's arenas come in table order, and the floor's middle goes to the engine frame") {
    const WorldTable w = twoWorlds();
    const MapLinkTable links = linksFor(w);
    const OptionalFightTable fights = fightsFor(w);
    std::vector<OptionalArena> a;
    REQUIRE(importOptionalArenas(kArenas, fights, links, w, a));
    std::vector<std::size_t> order;
    CHECK(optionalArenasOn(a, "Arena_A", order) == 2);
    CHECK(order == std::vector<std::size_t>{0, 1});
    CHECK(fights.fights[static_cast<std::size_t>(a[order[0]].fightIndex)].lineup == "brute,skirmisher");
    CHECK(optionalArenasOn(a, "Arena_B", order) == 1);
    CHECK(order == std::vector<std::size_t>{2});
    CHECK(optionalArenasOn(a, "Arena_C", order) == 0);
    CHECK(order.empty());
    // (40, 40) on a 160 m square: 40 m west and 40 m south of its middle; the engine's Y points south.
    const EngineStart e = planStartToEngine(a[0].at, a[0].side);
    CHECK(e.x == doctest::Approx(-4000.0));
    CHECK(e.y == doctest::Approx(4000.0));
    CHECK(e.z == doctest::Approx(500.0));
    CHECK(e.yaw == doctest::Approx(-90.0));
}

TEST_CASE("optional arenas: a bad row, or a fight with no arena, refuses the whole table") {
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", ""), "fight opt_03 has no arena"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_01,Arena_B,40,40,5,0,0"), "line 6"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_01,Arena_A,40,90,5,0,0"),
                        "fight opt_01 has a second arena"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-2,opt_03,Arena_B,40,40,5,0,0"), "arena AR-2 given twice"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_09,Arena_B,40,40,5,0,0"),
                        "fight 'opt_09' is not an optional fight"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_A,40,90,5,0,0"),
                        "map Arena_A is not in fight opt_03's world beta"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_X,40,40,5,0,0"), "map 'Arena_X'"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,40,40,5,0,3"), "ring is not 0 or 6..80"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,40,40,5,0,81"), "ring is not 0 or 6..80"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,200,40,5,0,0"), "outside the map's plan square"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,40,40,five,0,0"), "z is not a number"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,40,40,5,400,0"), "yaw"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR-3,opt_03,Arena_B,40,40,5,0"), "want 8 columns, got 7"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "AR 3,opt_03,Arena_B,40,40,5,0,0"), "not an arena id"));
    CHECK(arenasRefused(arenasWith("AR-3,opt_03,Arena_B,40,40,5,0,0", "\"AR-3\",opt_03,Arena_B,40,40,5,0,0"), "quotes"));
    CHECK(arenasRefused(arenasWith("arena,fight,map,x,y,z,yaw,ring", "arena,fight,map,x,y,z,yaw"), "the header"));
}

TEST_CASE("optional arenas: an empty table links no fight, so it is refused while fights wait; no fights and no arenas is fine") {
    const WorldTable w = twoWorlds();
    const MapLinkTable links = linksFor(w);
    const OptionalFightTable fights = fightsFor(w);
    std::vector<OptionalArena> a;
    std::string error;
    CHECK_FALSE(importOptionalArenas("# nothing yet\n", fights, links, w, a, &error));
    CHECK(error.find("fight opt_01 has no arena") != std::string::npos);
    const OptionalFightTable none;
    CHECK(importOptionalArenas("", none, links, w, a, &error));
    CHECK(a.empty());
}

TEST_CASE("optional fights: the shipped table reads against the shipped arena kinds and worlds, and moves no story fight") {
    std::string text;
    std::string err;
    if (!ftcore_test::readProjectData("Battle/arena.json", text)) FAIL("Data/Battle/arena.json not found");
    ArenaTable arena;
    REQUIRE_MESSAGE(importArenaTable(text, arena, &err), err);
    if (!ftcore_test::readProjectData("Field/worlds.json", text)) FAIL("Data/Field/worlds.json not found");
    WorldTable worlds;
    REQUIRE_MESSAGE(importWorldTable(text, worlds, &err), err);
    if (!ftcore_test::readProjectData("Battle/optional_fights.json", text)) FAIL("Data/Battle/optional_fights.json not found");
    OptionalFightTable fights;
    REQUIRE_MESSAGE(importOptionalFights(text, arena.enemyIds, worlds, fights, &err), err);
    CHECK(fights.fights.size() == 32); // the 32 own-place arenas: 22 on arena maps, 10 in the worlds
    // Every fight's one boss: a script that loads, with its moves, two phases or more, a weak point and a rule of its own.
    for (const OptionalFight& f : fights.fights) {
        INFO("fight ", f.id, ", boss ", f.boss);
        std::string script;
        REQUIRE(ftcore_test::readProjectData("Battle/boss_script/" + f.boss + ".json", script));
        BossScriptDef def;
        std::string why;
        REQUIRE_MESSAGE(importBossScript(script, def, &why), why);
        CHECK(def.id() == f.boss);
        CHECK(def.moveCount >= 2);
        CHECK(def.phaseCount >= 2);
        bool exposes = false;
        for (std::uint8_t m = 0; m < def.moveCount; ++m) exposes = exposes || def.moves[m].exposeSeconds > 0.f || def.moves[m].unlocksOnCounter;
        CHECK_MESSAGE(exposes, "no move opens the weak point");
        CHECK(def.lock.keys != 0);
        CHECK(def.critMultiplier > 1.f);
        CHECK_MESSAGE(def.rules.mask != 0, "no special rule");
        // At most two grunts beside the boss; the boss's stand-in is in the arena table.
        CHECK(f.enemies.size() <= 3);
    }
    // No optional fight shares an id with a story fight (encounters.json), so no story count or lookup can take one.
    if (!ftcore_test::readProjectData("Battle/encounters.json", text)) FAIL("Data/Battle/encounters.json not found");
    JsonDocument doc;
    REQUIRE(doc.parse(text));
    const JsonValue rows = doc.root()["encounters"];
    for (std::uint32_t i = 0; i < rows.size(); ++i) {
        const std::string_view id = rows[i]["fight"].string();
        CHECK_MESSAGE(fights.find(id) < 0, id);
    }
}

TEST_CASE("optional fights: a fight counts as its boss beaten only when built, its script started and won; the run quits 0 only when every boss is") {
    CHECK(optionalFightEnd(true, true, true) == OptionalEnd::Beaten);
    CHECK(optionalFightEnd(true, true, false) == OptionalEnd::Lost);
    CHECK(optionalFightEnd(true, false, true) == OptionalEnd::ScriptRefused);
    CHECK(optionalFightEnd(true, false, false) == OptionalEnd::ScriptRefused);
    CHECK(optionalFightEnd(false, false, false) == OptionalEnd::Refused);
    CHECK(optionalFightEnd(false, true, true) == OptionalEnd::Refused);
    CHECK(std::string(optionalEndName(OptionalEnd::Beaten)) == "BEATEN");
    CHECK(std::string(optionalEndName(OptionalEnd::ScriptRefused)).find("SCRIPT REFUSED") == 0);
    CHECK(optionalRunStatus(3, 3) == 0);
    CHECK(optionalRunStatus(3, 2) == 1);
    CHECK(optionalRunStatus(0, 0) == 1); // a map with no optional fight proves nothing
    CHECK(optionalRunStatus(1, 1) == 0);
}

TEST_CASE("optional fights: autoplay takes every shipped optional boss through its script, its weak point unlocked and a crit landed, well inside the run's 600 s cap") {
    std::string fightsText, why;
    REQUIRE(ftcore_test::readProjectData("Battle/optional_fights.json", fightsText));
    double longest = 0.0;
    double heldMost = 0.0, heldAll = 0.0;
    int bosses = 0;
    // Every boss the shipped table names (the table's own checks are the case above).
    for (std::size_t at = fightsText.find("\"boss\": \""); at != std::string::npos; at = fightsText.find("\"boss\": \"", at + 1)) {
        const std::size_t from = at + 9;
        const std::string boss = fightsText.substr(from, fightsText.find('"', from) - from);
        ++bosses;
        INFO("boss ", boss);
        std::string script;
        REQUIRE(ftcore_test::readProjectData("Battle/boss_script/" + boss + ".json", script));
        BossScriptDef def;
        REQUIRE_MESSAGE(importBossScript(script, def, &why), why);
        const ftcore_test::BossAutoplay r = ftcore_test::driveBossAutoplay(def, 600.0);
        CHECK(r.over);
        CHECK(r.phaseChanged);
        CHECK(r.exposed);    // a countered move exposed the weak point
        CHECK(r.unlocks > 0); // its own key kind unlocked it
        CHECK(r.crits > 0);   // and a blow on it landed as a crit
        CHECK(r.seconds < 300.0); // half the cap: room for a lost try and the walk-on
        longest = std::max(longest, r.seconds);
        heldMost = std::max(heldMost, r.heldSeconds);
        heldAll += r.heldSeconds;
    }
    CHECK(bosses == 32);
    MESSAGE("optional bosses ", bosses, "; longest script under autoplay: ", longest, " s; the autopilot held at most ", heldMost, " s, ", heldAll, " s in all");
}


namespace {
OptionalArena inPlayArena(const char* arena, const char* fight, const char* map, double x, double y, double z, double ring, double yaw = 0.0) {
    OptionalArena a;
    a.arena = arena;
    a.fight = fight;
    a.map = map;
    a.at.x = x;
    a.at.y = y;
    a.at.z = z;
    a.at.yaw = yaw;
    a.side = 1000.0;
    a.ring = ring;
    return a;
}
double dist2d(const EngineStart& a, const EngineStart& b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
} // namespace

TEST_CASE("optional fights in play: the beaten list holds each id once, and only whole ids") {
    std::string list;
    CHECK_FALSE(optionalBeaten(list, "opt_01"));
    CHECK(optionalMarkBeaten(list, "opt_01"));
    CHECK(optionalMarkBeaten(list, "opt_10"));
    CHECK(list == "opt_01,opt_10");
    CHECK(optionalBeaten(list, "opt_01"));
    CHECK(optionalBeaten(list, "opt_10"));
    CHECK_FALSE(optionalBeaten(list, "opt_1"));   // a part of an id is not the id
    CHECK_FALSE(optionalBeaten(list, "opt_010"));
    CHECK_FALSE(optionalBeaten(list, ""));
    CHECK_FALSE(optionalMarkBeaten(list, "opt_01")); // once
    CHECK_FALSE(optionalMarkBeaten(list, ""));
    CHECK_FALSE(optionalMarkBeaten(list, "a,b"));
    CHECK(list == "opt_01,opt_10");
}

TEST_CASE("optional fights in play: the mark stands just inside the ring's edge, behind the way the arena faces, facing in") {
    const OptionalArena a = inPlayArena("BA-A", "opt_a", "Test_Map_One", 100.0, 200.0, 5.0, 10.0);
    const EngineStart c = planStartToEngine(a.at, a.side);
    const EngineStart m = optionalMarkPoint(a);
    CHECK(dist2d(m, c) / 100.0 == doctest::Approx(10.0 - kOptionalMarkInsideM)); // inside the ring, at its edge
    CHECK(m.z == doctest::Approx(c.z));
    // Behind the facing: the way from the mark to the middle is the arena's own facing, and the lead faces it.
    const double toMiddle = std::atan2(c.y - m.y, c.x - m.x) * 180.0 / 3.14159265358979323846;
    CHECK(std::cos((toMiddle - c.yaw) * 3.14159265358979323846 / 180.0) == doctest::Approx(1.0));
    CHECK(std::cos((m.yaw - c.yaw) * 3.14159265358979323846 / 180.0) == doctest::Approx(1.0));
    // Another facing turns the mark with it.
    const OptionalArena r = inPlayArena("BA-R", "opt_r", "Test_Map_One", 100.0, 200.0, 5.0, 10.0, 90.0);
    const EngineStart cr = planStartToEngine(r.at, r.side);
    const EngineStart mr = optionalMarkPoint(r);
    const double toMiddleR = std::atan2(cr.y - mr.y, cr.x - mr.x) * 180.0 / 3.14159265358979323846;
    CHECK(std::cos((toMiddleR - cr.yaw) * 3.14159265358979323846 / 180.0) == doctest::Approx(1.0));
    CHECK(dist2d(mr, cr) / 100.0 == doctest::Approx(10.0 - kOptionalMarkInsideM));
    // A ring of 0 has its mark by the smallest ring.
    const OptionalArena z = inPlayArena("BA-Z", "opt_z", "Test_Map_One", 300.0, 200.0, 0.0, 0.0);
    CHECK(dist2d(optionalMarkPoint(z), planStartToEngine(z.at, z.side)) / 100.0 == doctest::Approx(kOptionalRingMin - kOptionalMarkInsideM));
}

TEST_CASE("optional fights in play: a mark is in reach only near it, on this map, while its fight is not beaten; inside the ring is not at the mark") {
    std::vector<OptionalArena> arenas;
    arenas.push_back(inPlayArena("BA-A", "opt_a", "Test_Map_One", 100.0, 200.0, 5.0, 10.0));
    arenas.push_back(inPlayArena("BA-B", "opt_b", "Test_Map_Two", 100.0, 200.0, 5.0, 10.0));
    arenas.push_back(inPlayArena("BA-C", "opt_c", "Test_Map_One", 300.0, 200.0, 0.0, 12.0, 90.0));
    std::vector<std::size_t> onMap;
    REQUIRE(optionalArenasOn(arenas, "Test_Map_One", onMap) == 2);
    const EngineStart ma = optionalMarkPoint(arenas[0]);
    const EngineStart mc = optionalMarkPoint(arenas[2]);
    const EngineStart ca = planStartToEngine(arenas[0].at, arenas[0].side);

    CHECK(optionalMarkAt(arenas, onMap, "", ma.x, ma.y, ma.z) == 0);
    CHECK(optionalMarkAt(arenas, onMap, "", mc.x, mc.y, mc.z) == 2);
    CHECK(optionalMarkAt(arenas, onMap, "", ma.x + 150.0, ma.y, ma.z) == 0);   // 1.5 m off: in reach
    CHECK(optionalMarkAt(arenas, onMap, "", ma.x + 250.0, ma.y, ma.z) == -1);  // 2.5 m off: not
    CHECK(optionalMarkAt(arenas, onMap, "", ma.x, ma.y, ma.z + 250.0) == 0);   // 2.5 m up
    CHECK(optionalMarkAt(arenas, onMap, "", ma.x, ma.y, ma.z + 400.0) == -1);  // 4 m up
    CHECK(optionalMarkAt(arenas, onMap, "", ca.x, ca.y, ca.z) == -1);          // the ring's middle: no mark there
    CHECK(optionalMarkAt(arenas, onMap, "opt_a", ma.x, ma.y, ma.z) == -1);     // beaten: no mark
    CHECK(optionalMarkAt(arenas, onMap, "opt_c", ma.x, ma.y, ma.z) == 0);      // another's win leaves it
    std::vector<std::size_t> onTwo;
    REQUIRE(optionalArenasOn(arenas, "Test_Map_Two", onTwo) == 1);
    CHECK(optionalMarkAt(arenas, onTwo, "", ma.x, ma.y, ma.z) == 1);           // the other map's arena, same plan point
    CHECK(optionalMarkAt(arenas, {}, "", ma.x, ma.y, ma.z) == -1);
}
