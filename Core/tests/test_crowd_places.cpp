// Crowd stand-ins on the grey worlds (row 2.12): the places table (rows on maps, an until state each may name) and
// when a stand-in is gone (its state has come about, read through the state's own condition, not its "before" rows).
#include "ftcore/CrowdPlaces.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>
#include <string_view>

using namespace ftcore;

namespace {

// Two made-up worlds on made-up maps.
WorldTable twoWorlds() {
    WorldTable w;
    WorldSpec a;
    a.id = "alpha";
    a.map = "World_A";
    a.grey = "Grey_A";
    WorldSpec b;
    b.id = "beta";
    b.map = "World_B";
    b.grey = "Grey_B";
    w.worlds.push_back(a);
    w.worlds.push_back(b);
    return w;
}

constexpr std::string_view kPlaces =
    "# made-up stand-ins\n"
    "world,map,x,y,z,yaw,until\n"
    "alpha,Grey_A,100,200,5,90,-\n"
    "alpha,Grey_A,110,200,5,270,-\n"
    "\n"
    "beta,Grey_B,10.5,-20,0,180,b_fallen\n"
    "beta,Grey_B,12,-20,0,0,b_ruined\n";

// Two made-up states: one written as it comes about (a flag set), one by its "before" rows only (!@scene).
constexpr std::string_view kStates =
    "state,when,map,kind,x,y,z,sx,sy,sz,yaw\n"
    "b_fallen,b_fell,Grey_B,add,0,0,0,2,2,2,0\n"
    "b_ruined,!@scene_late,Grey_B,hide,0,0,0,2,2,2,0\n";

struct FakeStory {
    MapFlagState fell = MapFlagState::Unset;
    MapFlagState late = MapFlagState::Unset; // scene_late reached
};

MapFlagState readFlag(const void* ctx, std::string_view flag) {
    const auto* s = static_cast<const FakeStory*>(ctx);
    return flag == "b_fell" ? s->fell : MapFlagState::Unknown;
}

MapFlagState readScene(const void* ctx, std::string_view scene) {
    const auto* s = static_cast<const FakeStory*>(ctx);
    return scene == "scene_late" ? s->late : MapFlagState::Unknown;
}

WorldStateRead readOf(const FakeStory& s) {
    WorldStateRead r;
    r.flags = MapFlagRead{&readFlag, &s};
    r.sceneReached = &readScene;
    r.sceneCtx = &s;
    return r;
}

} // namespace

TEST_CASE("crowd places: the table reads, each row on its map with its until") {
    CrowdPlaceTable t;
    std::string why;
    REQUIRE_MESSAGE(importCrowdPlaces(kPlaces, twoWorlds(), t, &why), why);
    REQUIRE(t.places.size() == 4);
    CHECK(t.places[0].world == "alpha");
    CHECK(t.places[0].map == "Grey_A");
    CHECK(t.places[0].at[0] == doctest::Approx(100.0));
    CHECK(t.places[0].at[2] == doctest::Approx(5.0));
    CHECK(t.places[1].yaw == doctest::Approx(270.0));
    CHECK(t.places[0].until.empty()); // '-': always there
    CHECK(t.places[2].until == "b_fallen");
    CHECK(crowdPlacesOnMap(t, "Grey_A") == 2);
    CHECK(crowdPlacesOnMap(t, "Grey_B") == 2);
    CHECK(crowdPlacesOnMap(t, "Grey_C") == 0);

    CrowdPlaceTable none;
    CHECK(importCrowdPlaces("", twoWorlds(), none, &why));
    CHECK(none.empty());
}

TEST_CASE("crowd places: bad rows are refused and leave the table empty") {
    const WorldTable w = twoWorlds();
    const std::string_view bad[] = {
        "world,map,x,y,z,yaw\nalpha,Grey_A,1,2,3,0\n",            // the old header
        "world,map,x,y,z,yaw,until\ngamma,Grey_A,1,2,3,0,-\n",    // not a world
        "world,map,x,y,z,yaw,until\nalpha,Grey_A,1,two,3,0,-\n",  // not a number
        "world,map,x,y,z,yaw,until\nalpha,Grey_A,1,2,3,400,-\n",  // yaw out of range
        "world,map,x,y,z,yaw,until\nalpha,Grey_A,1,2,3,0\n",      // a field short
        "world,map,x,y,z,yaw,until\nalpha,Grey_A,1,2,3,0,no way\n", // until not an id
    };
    for (const std::string_view csv : bad) {
        CrowdPlaceTable t;
        t.places.resize(1);
        std::string why;
        CHECK_FALSE(importCrowdPlaces(csv, w, t, &why));
        CHECK(t.empty());
        CHECK_FALSE(why.empty());
    }
}

TEST_CASE("crowd places: every until must name a state") {
    CrowdPlaceTable t;
    REQUIRE(importCrowdPlaces(kPlaces, twoWorlds(), t, nullptr));
    WorldStateTable states;
    REQUIRE(importWorldStates(kStates, states, nullptr));
    std::string why;
    CHECK(checkCrowdUntil(t, states, &why));

    WorldStateTable fewer;
    REQUIRE(importWorldStates("state,when,map,kind,x,y,z,sx,sy,sz,yaw\nb_fallen,b_fell,Grey_B,add,0,0,0,2,2,2,0\n", fewer, nullptr));
    CHECK_FALSE(checkCrowdUntil(t, fewer, &why));
    CHECK(why.find("b_ruined") != std::string::npos);
}

TEST_CASE("crowd places: a stand-in is gone once its state has come about") {
    CrowdPlaceTable t;
    REQUIRE(importCrowdPlaces(kPlaces, twoWorlds(), t, nullptr));
    WorldStateTable states;
    REQUIRE(importWorldStates(kStates, states, nullptr));
    FakeStory story;
    const WorldStateRead read = readOf(story);

    // Before either turn: everyone stands.
    for (const CrowdPlace& p : t.places) CHECK(crowdPlaceGone(p, states, read) == MapFlagState::Unset);

    // The flag set: the first state has come about.
    story.fell = MapFlagState::Set;
    CHECK(crowdPlaceGone(t.places[2], states, read) == MapFlagState::Set);
    CHECK(crowdPlaceGone(t.places[3], states, read) == MapFlagState::Unset);
    CHECK(crowdPlaceGone(t.places[0], states, read) == MapFlagState::Unset); // '-' never goes

    // The second state is written only by its "before" rows (!@scene_late): it comes about once the scene is reached,
    // not while its rows hold.
    story.late = MapFlagState::Set;
    CHECK(crowdPlaceGone(t.places[3], states, read) == MapFlagState::Set);

    // The story can't say: the stand-in stays.
    story.fell = MapFlagState::Unknown;
    CHECK(crowdPlaceGone(t.places[2], states, read) == MapFlagState::Unknown);

    // A state the table doesn't have: Unknown (it stays).
    CrowdPlace stray = t.places[2];
    stray.until = "no_such_state";
    CHECK(crowdPlaceGone(stray, states, read) == MapFlagState::Unknown);
}

TEST_CASE("crowd places: reading them on a map allocates nothing") {
    CrowdPlaceTable t;
    REQUIRE(importCrowdPlaces(kPlaces, twoWorlds(), t, nullptr));
    WorldStateTable states;
    REQUIRE(importWorldStates(kStates, states, nullptr));
    FakeStory story;
    story.fell = MapFlagState::Set;
    const WorldStateRead read = readOf(story);
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    int gone = 0;
    for (const CrowdPlace& p : t.places) gone += crowdPlaceGone(p, states, read) == MapFlagState::Set ? 1 : 0;
    const int onB = crowdPlacesOnMap(t, "Grey_B");
    if (counting) CHECK(ftcore_test::allocStats().count == before);
    CHECK(gone == 1);
    CHECK(onB == 2);
}
