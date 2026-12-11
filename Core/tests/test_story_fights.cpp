// The whole-story fight check (checkStoryFights, FightRoute.h): on a made-up fixture (tests/data/story_fights, ids
// only), and on a private story folder when FTCORE_STORY_DIR names one (skipped otherwise; ids and counts only).

#include "ftcore/Encounter.h"
#include "ftcore/FightRoute.h"
#include "ftcore/StoryDatabase.h"
#include "ftcore/StoryImport.h"
#include "ftcore/StoryState.h"
#include "ftcore/WorldLayout.h"

#include "TestAssets.h"

#include <ostream> // doctest prints std::string_view through operator<<
#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ftcore;

namespace {

constexpr const char* kRoster = R"J({"enemies": [{"id": "brute", "stats": {"maxHp": 100, "attack": 10}, "skills": [{"id": "hit", "power": 1.0, "notes": 3, "difficulty": 1.0}]}]})J";

bool readFile(const std::string& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}

std::string envText(const char* name) {
    std::string value;
#ifdef _MSC_VER
    char* raw = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&raw, &length, name) == 0 && raw != nullptr) value = raw;
    std::free(raw);
#else
    if (const char* raw = std::getenv(name)) value = raw;
#endif
    return value;
}

// story.json and scenes/<id>.json under `dir`, as the game loads a story folder.
bool loadStory(const std::string& dir, StoryDatabase& db, std::string& error) {
    std::string storyText;
    if (!readFile(dir + "/story.json", storyText)) {
        error = "no story.json";
        return false;
    }
    std::vector<std::string> ids;
    if (!storySceneIds(storyText, ids, &error)) return false;
    std::vector<std::string> texts(ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i)
        if (!readFile(dir + "/scenes/" + ids[i] + ".json", texts[i])) {
            error = "cannot read scenes/" + ids[i] + ".json";
            return false;
        }
    const std::vector<std::string_view> views(texts.begin(), texts.end());
    return importStory(storyText, views, db, &error);
}

std::string fixtureDir() {
#if defined(FTCORE_CORE_TEST_DATA_DIR)
    return std::string(FTCORE_CORE_TEST_DATA_DIR) + "/story_fights";
#else
    return "tests/data/story_fights";
#endif
}

} // namespace

TEST_CASE("story fights: the fixture passes whole, and each fault is named") {
    StoryDatabase db;
    std::string err;
    REQUIRE_MESSAGE(loadStory(fixtureDir(), db, err), err);
    EnemyRoster roster;
    REQUIRE(importEnemyRoster(kRoster, roster));
    std::string encText, worldText;
    REQUIRE(readFile(fixtureDir() + "/encounters.json", encText));
    REQUIRE(readFile(fixtureDir() + "/worlds.json", worldText));
    EncounterTable enc;
    REQUIRE_MESSAGE(importEncounterTable(encText, roster, enc, &err), err);
    WorldTable worlds;
    REQUIRE_MESSAGE(importWorldTable(worldText, worlds, &err), err);

    std::string report;
    CHECK_MESSAGE(checkStoryFights(db, enc, worlds, report), report);
    CHECK(report.empty());

    // A fight row gone: its step is named.
    EncounterTable less = enc;
    less.entries.erase(less.entries.begin() + 1);
    report.clear();
    CHECK_FALSE(checkStoryFights(db, less, worlds, report));
    CHECK(report.find("t01 beat 3 step 0 fight t01_f2: no fight row for this id") != std::string::npos);

    // A row that says rhythm: not arena or beat.
    EncounterTable turns = enc;
    turns.entries[0].combat = CombatKind::Rhythm;
    report.clear();
    CHECK_FALSE(checkStoryFights(db, turns, worlds, report));
    CHECK(report.find("t01_f1: its row's combat is not arena or beat") != std::string::npos);

    // An unstaged arena fight in a scene no world places.
    EncounterTable unstaged = enc;
    unstaged.entries[3].stage.clear();
    report.clear();
    CHECK_FALSE(checkStoryFights(db, unstaged, worlds, report));
    CHECK(report.find("t02 beat 0 step 0 fight t02_f1: an in-world arena fight in a scene no world places") != std::string::npos);

    // A default block cannot stand in for a missing fight id: the step must name one.
    EncounterTable byDefault;
    REQUIRE(importEncounterTable(R"({"default": {"enemies": ["brute"], "combat": "arena", "stage": "ring_a"}})", roster, byDefault, &err));
    report.clear();
    CHECK_FALSE(checkStoryFights(db, byDefault, worlds, report));
    CHECK(report.find("no fight row for this id") != std::string::npos);
}

TEST_CASE("story fights: a battle step with no id, and more ids than steps, are named") {
    StoryDatabase db;
    std::string err;
    const char* story = R"({"format": 1, "title": "T", "start": "u1", "flags": [], "chapters": [{"id": "c", "title": "C", "scenes": ["u1"]}]})";
    const char* scene = R"({"id": "u1", "title": "U", "beats": [
        {"type": "gameplay", "kind": "CMB", "text": "[x]", "params": {"mode": "CMB"}},
        {"type": "gameplay", "kind": "PLAY", "text": "[y]", "params": {"mode": "PLAY", "fight": "u1_f9"}}]})";
    const std::vector<std::string_view> scenes = {scene};
    REQUIRE_MESSAGE(importStory(story, scenes, db, &err), err);
    EncounterTable enc;
    WorldTable worlds;
    std::string report;
    CHECK_FALSE(checkStoryFights(db, enc, worlds, report));
    CHECK(report.find("u1 beat 0 step 0: a battle step with no fight id") != std::string::npos);
    CHECK(report.find("u1 beat 1 step 1 fight u1_f9: more fight ids than battle steps") != std::string::npos);
}

TEST_CASE("story fights: the private story folder, when FTCORE_STORY_DIR names one") {
    // FTCORE_STORY_DIR: a folder holding story/ (story.json, scenes/) and, optionally, data/encounters.json,
    // data/worlds.json and data/enemies.json; any of those missing is read from this repo's Data/.
    const std::string dir = envText("FTCORE_STORY_DIR");
    if (dir.empty()) {
        MESSAGE("FTCORE_STORY_DIR not set; skipping");
        return;
    }
    StoryDatabase db;
    std::string err;
    REQUIRE_MESSAGE(loadStory(dir + "/story", db, err), err);
    const auto read = [&](const std::string& rel, const std::string& projectRel, std::string& out) {
        return readFile(dir + "/data/" + rel, out) || ftcore_test::readProjectData(projectRel, out);
    };
    std::string rosterText, encText, worldText;
    REQUIRE(read("enemies.json", "Battle/enemies.json", rosterText));
    REQUIRE(read("encounters.json", "Battle/encounters.json", encText));
    REQUIRE(read("worlds.json", "Field/worlds.json", worldText));
    EnemyRoster roster;
    REQUIRE_MESSAGE(importEnemyRoster(rosterText, roster, &err), err);
    EncounterTable enc;
    REQUIRE_MESSAGE(importEncounterTable(encText, roster, enc, &err), err);
    WorldTable worlds;
    REQUIRE_MESSAGE(importWorldTable(worldText, worlds, &err), err);
    std::string report;
    CHECK_MESSAGE(checkStoryFights(db, enc, worlds, report), report);
    MESSAGE("story fights checked: " << db.sceneCount() << " scenes");
}

TEST_CASE("story registry: every scene of the story folder must be one its registry can open") {
    StoryDatabase db;
    std::string err;
    REQUIRE_MESSAGE(loadStory(fixtureDir(), db, err), err);
    const char* csv = "slot,id,kind,max,default,mut,set_scenes,gate,read_scenes,fallback,derive\n1,f_one,EV,1,0,once,t01,-,t02,-,-\n";
    std::string report;
    // No registry in the folder: the state runs on an empty one and opens no scene, so a fight there plays unbound.
    CHECK_FALSE(checkStoryRegistry(db, FactRegistry{}, report));
    CHECK(report.find("the registry lists no scenes") != std::string::npos);
    CHECK(report.find("t01: not in the registry's scene list") != std::string::npos);
    FactRegistry all;
    REQUIRE_MESSAGE(importStoryRegistry(csv, R"({ "version": 2, "scenes": ["t01", "t02", "t03"] })", all, &err), err);
    report.clear();
    CHECK_MESSAGE(checkStoryRegistry(db, all, report), report);
    FactRegistry some;
    REQUIRE_MESSAGE(importStoryRegistry(csv, R"({ "version": 2, "scenes": ["t01", "t02"] })", some, &err), err);
    report.clear();
    CHECK_FALSE(checkStoryRegistry(db, some, report));
    CHECK(report == "t03: not in the registry's scene list; the story state cannot open it\n");
}

TEST_CASE("story registry: the private story folder carries its own registry, when FTCORE_STORY_DIR names one") {
    const std::string dir = envText("FTCORE_STORY_DIR");
    if (dir.empty()) {
        MESSAGE("FTCORE_STORY_DIR not set; skipping");
        return;
    }
    StoryDatabase db;
    std::string err;
    REQUIRE_MESSAGE(loadStory(dir + "/story", db, err), err);
    // The game reads the registry from the story folder itself (UFTStoryStateSubsystem::LoadRegistry(StoryDir)).
    std::string csv, json;
    FactRegistry reg;
    if (readFile(dir + "/story/story_facts.csv", csv) && readFile(dir + "/story/story_tuning.json", json))
        CHECK_MESSAGE(importStoryRegistry(csv, json, reg, &err), err);
    std::string report;
    CHECK_MESSAGE(checkStoryRegistry(db, reg, report), report);
}