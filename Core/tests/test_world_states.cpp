// World story states (row 2.7): the table's rows, their conditions read through the story's callbacks (flags and
// scenes reached, each held, not held or unknown), the boxes in force, and the box test in the engine frame.
#include "ftcore/WorldStates.h"
#include "ftcore/SceneStart.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <ostream>
#include <string>
#include <string_view>

using namespace ftcore;

namespace {

// Made-up states on made-up maps.
constexpr std::string_view kStates =
    "# made-up states\n"
    "state,when,map,kind,x,y,z,sx,sy,sz,yaw\n"
    "after_turn,sf.f_1,Grey_A,add,100,200,5,10,4,3,0\n"
    "after_turn,sf.f_1,Grey_A,hide,120,200,5,8,8,10,30\n"
    "after_turn,!sf.f_1,Grey_A,add,140,200,5,6,6,6,0\n"
    "ruined,@s30,Grey_B,hide,10,10,0,20,5,9,-45\n"
    "ruined,!@s30,Grey_B,add,10,10,0,20,5,9,-45\n";

// The made-up story: flag sf.f_1 set or not (or unknown), scene s30 reached or not (or unknown).
struct Story {
    MapFlagState flag = MapFlagState::Unset;
    MapFlagState scene = MapFlagState::Unset;
};

MapFlagState readFlag(const void* ctx, std::string_view flag) {
    const Story* s = static_cast<const Story*>(ctx);
    return flag == "sf.f_1" ? s->flag : MapFlagState::Unknown;
}

MapFlagState readScene(const void* ctx, std::string_view scene) {
    const Story* s = static_cast<const Story*>(ctx);
    return scene == "s30" ? s->scene : MapFlagState::Unknown;
}

WorldStateRead reader(const Story& s) {
    WorldStateRead r;
    r.flags.at = &readFlag;
    r.flags.ctx = &s;
    r.sceneReached = &readScene;
    r.sceneCtx = &s;
    return r;
}

bool refused(std::string_view csv, std::string_view why) {
    WorldStateTable t;
    std::string error;
    const bool ok = importWorldStates(csv, t, &error);
    INFO("error: " << error);
    CHECK(t.empty());
    return !ok && error.find(why) != std::string::npos;
}

constexpr std::string_view kHeader = "state,when,map,kind,x,y,z,sx,sy,sz,yaw\n";

} // namespace

TEST_CASE("world states: the table's rows and their conditions") {
    WorldStateTable t;
    std::string error;
    REQUIRE_MESSAGE(importWorldStates(kStates, t, &error), error);
    REQUIRE(t.boxes.size() == 5);
    CHECK(t.boxes[0].state == "after_turn");
    CHECK(t.boxes[0].when.flag == "sf.f_1");
    CHECK_FALSE(t.boxes[0].when.negate);
    CHECK(t.boxes[1].kind == WorldStateBoxKind::Hide);
    CHECK(t.boxes[1].yaw == doctest::Approx(30.0));
    CHECK(t.boxes[2].when.negate);
    CHECK(t.boxes[3].when.scene == "s30");
    CHECK(t.boxes[3].when.flag.empty());
    CHECK(t.boxes[4].when.negate);
    CHECK(t.boxes[3].size[0] == doctest::Approx(20.0));
    CHECK(std::string(worldStateBoxKindName(t.boxes[3].kind)) == "hide");
    // Empty and comment-only texts are empty tables.
    CHECK(importWorldStates("", t, &error));
    CHECK(t.empty());
    CHECK(importWorldStates("# nothing yet\n\n", t, &error));
    CHECK(t.empty());
}

TEST_CASE("world states: bad rows are refused, the table left empty") {
    CHECK(refused("state,when,map\n", "header"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,1\n", "11 fields"));
    CHECK(refused(std::string(kHeader) + "a b,sf.x,Grey_A,add,1,2,3,1,1,1,0\n", "state"));
    CHECK(refused(std::string(kHeader) + "a,sf x,Grey_A,add,1,2,3,1,1,1,0\n", "when"));
    CHECK(refused(std::string(kHeader) + "a,@,Grey_A,add,1,2,3,1,1,1,0\n", "when"));
    CHECK(refused(std::string(kHeader) + "a,!,Grey_A,add,1,2,3,1,1,1,0\n", "when"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey A,add,1,2,3,1,1,1,0\n", "map"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,show,1,2,3,1,1,1,0\n", "kind"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,two,3,1,1,1,0\n", "x, y, z"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,0,1,1,0\n", "sizes"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,2001,0\n", "sizes"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,1,400\n", "yaw"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,1,0\n\"q\",sf.x,Grey_A,add,1,2,3,1,1,1,0\n", "quotes"));
    // One state tests one flag or scene.
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,1,0\na,sf.y,Grey_A,add,1,2,3,1,1,1,0\n", "one flag"));
    CHECK(refused(std::string(kHeader) + "a,sf.x,Grey_A,add,1,2,3,1,1,1,0\na,@x,Grey_A,add,1,2,3,1,1,1,0\n", "one flag"));
}

TEST_CASE("world states: a condition holds, doesn't, or can't be told; the map stays as built when unknown") {
    WorldStateTable t;
    std::string error;
    REQUIRE(importWorldStates(kStates, t, &error));
    Story s;
    const WorldStateRead r = reader(s);
    // Before the turn: the "before" box stands; the turn's boxes don't.
    s.flag = MapFlagState::Unset;
    CHECK_FALSE(worldStateBoxApplies(t.boxes[0], r));
    CHECK_FALSE(worldStateBoxApplies(t.boxes[1], r));
    CHECK(worldStateBoxApplies(t.boxes[2], r));
    // After it: the other way round.
    s.flag = MapFlagState::Set;
    CHECK(worldStateBoxApplies(t.boxes[0], r));
    CHECK(worldStateBoxApplies(t.boxes[1], r));
    CHECK_FALSE(worldStateBoxApplies(t.boxes[2], r));
    // Unknown: neither, as written or negated.
    s.flag = MapFlagState::Unknown;
    for (int i = 0; i < 3; ++i) CHECK_FALSE(worldStateBoxApplies(t.boxes[static_cast<std::size_t>(i)], r));
    CHECK(worldStateHolds(t.boxes[2].when, r) == MapFlagState::Unknown);
    // A scene: from it on, before it.
    s.scene = MapFlagState::Unset;
    CHECK_FALSE(worldStateBoxApplies(t.boxes[3], r));
    CHECK(worldStateBoxApplies(t.boxes[4], r));
    s.scene = MapFlagState::Set;
    CHECK(worldStateBoxApplies(t.boxes[3], r));
    CHECK_FALSE(worldStateBoxApplies(t.boxes[4], r));
    s.scene = MapFlagState::Unknown;
    CHECK_FALSE(worldStateBoxApplies(t.boxes[3], r));
    CHECK_FALSE(worldStateBoxApplies(t.boxes[4], r));
    // No reader at all: nothing holds.
    CHECK(worldStateHolds(t.boxes[0].when, WorldStateRead{}) == MapFlagState::Unknown);
    CHECK(worldStateHolds(t.boxes[3].when, WorldStateRead{}) == MapFlagState::Unknown);
}

TEST_CASE("world states: the box test turns with the box, in the engine frame") {
    const double size[3] = {10.0, 4.0, 3.0}; // m
    const double centre[3] = {1000.0, 2000.0, 500.0}; // cm
    const auto covers = [&](double yaw, double x, double y, double z) {
        const double p[3] = {x, y, z};
        return worldStateBoxCovers(centre, yaw, size, p);
    };
    // Unturned: 5 m either way along x, 2 m along y, 1.5 m up and down; faces included.
    CHECK(covers(0.0, 1000.0, 2000.0, 500.0));
    CHECK(covers(0.0, 1500.0, 2000.0, 500.0));
    CHECK_FALSE(covers(0.0, 1501.0, 2000.0, 500.0));
    CHECK(covers(0.0, 1000.0, 2200.0, 650.0));
    CHECK_FALSE(covers(0.0, 1000.0, 2201.0, 500.0));
    CHECK_FALSE(covers(0.0, 1000.0, 2000.0, 651.0));
    // Turned 90 degrees: its long side runs along y.
    CHECK(covers(90.0, 1000.0, 2490.0, 500.0));
    CHECK_FALSE(covers(90.0, 1490.0, 2000.0, 500.0));
    // Turned 45: a point 4.9 m out along the turned facing is in; the same distance along x is not.
    const double d = 490.0 / std::sqrt(2.0);
    CHECK(covers(45.0, 1000.0 + d, 2000.0 + d, 500.0));
    CHECK_FALSE(covers(45.0, 1490.0, 2000.0, 500.0));
    // A plan box (centre, yaw) through planStartToEngine: its centre is in it; a point 4 m out along its plan facing too.
    const EngineStart e = planStartToEngine(PlanStart{100.0, 200.0, 5.0, 30.0}, 1000.0);
    const double ec[3] = {e.x, e.y, e.z};
    const EngineStart ahead = planStartToEngine(PlanStart{100.0 + 4.0 * std::cos(30.0 * 3.14159265358979 / 180.0),
                                                          200.0 + 4.0 * std::sin(30.0 * 3.14159265358979 / 180.0), 5.0, 0.0},
                                                1000.0);
    const double ap[3] = {ahead.x, ahead.y, ahead.z};
    CHECK(worldStateBoxCovers(ec, e.yaw, size, ec));
    CHECK(worldStateBoxCovers(ec, e.yaw, size, ap));
    // 4 m across the facing is out (the box is 4 m wide: 2 m either side).
    const EngineStart across = planStartToEngine(PlanStart{100.0 - 4.0 * std::sin(30.0 * 3.14159265358979 / 180.0),
                                                           200.0 + 4.0 * std::cos(30.0 * 3.14159265358979 / 180.0), 5.0, 0.0},
                                                 1000.0);
    const double cp[3] = {across.x, across.y, across.z};
    CHECK_FALSE(worldStateBoxCovers(ec, e.yaw, size, cp));
}

TEST_CASE("world states: reading the story and testing boxes allocates nothing") {
    WorldStateTable t;
    std::string error;
    REQUIRE(importWorldStates(kStates, t, &error));
    Story s;
    s.flag = MapFlagState::Set;
    s.scene = MapFlagState::Set;
    const WorldStateRead r = reader(s);
    const double c[3] = {0.0, 0.0, 0.0}, size[3] = {1.0, 1.0, 1.0}, p[3] = {100.0, 100.0, 100.0}; // 1 m out of a 1 m box
    if (!ftcore_test::allocHookInstalled()) return;
    const auto before = ftcore_test::allocStats().count;
    int held = 0;
    for (int k = 0; k < 100; ++k)
        for (const WorldStateBox& b : t.boxes) held += worldStateBoxApplies(b, r) ? 1 : 0;
    held += worldStateBoxCovers(c, 15.0, size, p) ? 1 : 0;
    CHECK(ftcore_test::allocStats().count == before);
    CHECK(held == 300);
}

TEST_CASE("a scene start's after-tick check: it holds movement input from the set-down until it reads") {
    const std::size_t before = ftcore_test::allocStats().count;
    ftcore::StartFloorCheck c;
    CHECK_FALSE(c.waiting());
    CHECK_FALSE(c.holdsMoveInput()); // no set-down: the pilot moves freely
    c.moved();                       // a movement update with no check waiting counts nothing
    CHECK(c.moves == 0);
    c.begin(34.9, 2.0);
    CHECK(c.holdsMoveInput()); // from the set-down: no movement input, the pilot's included
    CHECK_FALSE(c.due(34.9));  // the lead's movement has not ticked since
    c.moved();                 // the one movement update after the set-down, made with no input
    CHECK(c.moves == 1);
    CHECK(c.holdsMoveInput()); // still held until the host's tick reads the line
    CHECK(c.due(35.4));
    c.end();
    CHECK_FALSE(c.holdsMoveInput()); // read: the pilot moves on
    CHECK_FALSE(c.due(35.4));
    // No movement update in the wait: due at the fault's time, held until then.
    c.begin(10.0, 2.0);
    CHECK_FALSE(c.due(11.99));
    CHECK(c.holdsMoveInput());
    CHECK(c.due(12.0));
    c.end();
    // A new set-down starts its count again.
    c.begin(20.0, 2.0);
    c.moved();
    c.begin(21.0, 2.0);
    CHECK(c.moves == 0);
    CHECK_FALSE(c.due(21.0));
    CHECK(ftcore_test::allocStats().count == before);
}

TEST_CASE("a scene start's set-down: the floor under it within reach, none in reach, a start under its floor") {
    // Solhaven 110's shape: the start 0.70 m over its floor.
    const ftcore::StartFloor over = ftcore::startFloorPick(7.06, true, 6.36);
    CHECK(over.found);
    CHECK(over.feet == doctest::Approx(6.36));
    CHECK(over.gap == doctest::Approx(0.70));
    // None: no hit, or a hit past the reach (2 m under): the start as given, gap 0, not found.
    const ftcore::StartFloor none = ftcore::startFloorPick(7.06, false, 0.0);
    CHECK_FALSE(none.found);
    CHECK(none.feet == doctest::Approx(7.06));
    CHECK(none.gap == doctest::Approx(0.0));
    const ftcore::StartFloor far = ftcore::startFloorPick(7.06, true, 7.06 - ftcore::kStartFloorBelow - 0.01);
    CHECK_FALSE(far.found);
    CHECK(far.feet == doctest::Approx(7.06));
    // At the reach's ends: in.
    CHECK(ftcore::startFloorPick(7.06, true, 7.06 - ftcore::kStartFloorBelow).found);
    CHECK(ftcore::startFloorPick(7.06, true, 7.06 + ftcore::kStartFloorAbove).found);
    // A start 0.2 m under its floor: the feet go up onto it, the gap negative.
    const ftcore::StartFloor under = ftcore::startFloorPick(4.16, true, 4.36);
    CHECK(under.found);
    CHECK(under.feet == doctest::Approx(4.36));
    CHECK(under.gap == doctest::Approx(-0.20));
    // On the floor: gap 0.
    CHECK(ftcore::startFloorPick(4.36, true, 4.36).gap == doctest::Approx(0.0));
}

TEST_CASE("a field fight's floor: the lead's floor in reach, else the ground; the hand-back needs the fight's floor") {
    const auto before = ftcore_test::allocStats().count;
    // A lead on a deck 12 m over the street: the deck under its feet is the fight's floor, not the street.
    const ftcore::FieldFightFloor deck = ftcore::fieldFightFloorPick(42.02, true, 42.0, 30.0);
    CHECK(deck.from == ftcore::FieldFloorFrom::LeadFloor);
    CHECK(deck.z == doctest::Approx(42.0));
    // On the street the lead's floor is the street.
    const ftcore::FieldFightFloor street = ftcore::fieldFightFloorPick(30.0, true, 30.0, 30.0);
    CHECK(street.from == ftcore::FieldFloorFrom::LeadFloor);
    CHECK(street.z == doctest::Approx(30.0));
    // No floor in reach under the feet (no hit, or one past the reach): the ground under the zone.
    const ftcore::FieldFightFloor none = ftcore::fieldFightFloorPick(42.02, false, 0.0, 30.0);
    CHECK(none.from == ftcore::FieldFloorFrom::Ground);
    CHECK(none.z == doctest::Approx(30.0));
    const ftcore::FieldFightFloor far = ftcore::fieldFightFloorPick(42.02, true, 42.02 - ftcore::kStartFloorBelow - 0.01, 30.0);
    CHECK(far.from == ftcore::FieldFloorFrom::Ground);
    CHECK(far.z == doctest::Approx(30.0));
    // The hand-back: on the deck, in; past its edge (the street 12 m under), out; nothing under, out.
    CHECK(ftcore::fieldHandBackOnFloor(42.0, true, 42.0));
    CHECK(ftcore::fieldHandBackOnFloor(42.0, true, 42.0 - ftcore::kStartFloorBelow));
    CHECK_FALSE(ftcore::fieldHandBackOnFloor(42.0, true, 30.0));
    CHECK_FALSE(ftcore::fieldHandBackOnFloor(42.0, false, 0.0));
    CHECK(ftcore_test::allocStats().count == before);
}
TEST_CASE("world states: a hide row hides a piece whose centre is in it, keeps a larger one, and passes the rest") {
    // A 4 x 4 x 6 m volume, as a ruin's hide row; pieces as cm centres and their largest half-extent.
    const double size[3] = {4.0, 4.0, 6.0};
    const double centre[3] = {1000.0, 2000.0, 300.0};
    const auto call = [&](double x, double y, double z, double half) {
        const double p[3] = {x, y, z};
        return worldStatePieceCall(centre, 0.0, size, p, half);
    };
    // An instance of a 1 m crate at the middle: hidden.
    CHECK(call(1000.0, 2000.0, 50.0, 50.0) == WorldStatePieceCall::Hide);
    // A pillar 6 m tall, its half 300 cm: as large as the volume, hidden.
    CHECK(call(1100.0, 1900.0, 300.0, 300.0) == WorldStatePieceCall::Hide);
    // The ground slab under it: centre inside, but larger than the volume: kept.
    CHECK(call(1000.0, 2000.0, 0.0, 5000.0) == WorldStatePieceCall::Kept);
    // A piece 2.01 m out: outside.
    CHECK(call(1201.0, 2000.0, 300.0, 50.0) == WorldStatePieceCall::Outside);
    // Turned 45 degrees: a piece 1.9 m out along the turned facing is in; the box's corner along x is not.
    const double d = 190.0 / std::sqrt(2.0);
    const double turned[3] = {1000.0 + d, 2000.0 + d, 300.0};
    CHECK(worldStatePieceCall(centre, 45.0, size, turned, 50.0) == WorldStatePieceCall::Hide);
    const double corner[3] = {1195.0, 2195.0, 300.0};
    CHECK(worldStatePieceCall(centre, 45.0, size, corner, 50.0) == WorldStatePieceCall::Outside);
    // A bad extent is never hidden.
    CHECK(call(1000.0, 2000.0, 50.0, std::numeric_limits<double>::quiet_NaN()) == WorldStatePieceCall::Kept);
}

TEST_CASE("world states: an instance at zero scale is hidden already; any other scale is shown") {
    const double zero[3] = {0.0, 0.0, 0.0};
    const double tiny[3] = {1e-5, -1e-5, 0.0};
    const double flat[3] = {1.0, 1.0, 0.0}; // a flattened piece is still drawn
    const double one[3] = {1.0, 1.0, 1.0};
    CHECK(worldStateInstanceHidden(zero));
    CHECK(worldStateInstanceHidden(tiny));
    CHECK_FALSE(worldStateInstanceHidden(flat));
    CHECK_FALSE(worldStateInstanceHidden(one));
}

TEST_CASE("world states: a hidden instance's collision is called gone only after a control trace met it") {
    using namespace ftcore;
    CHECK(worldStateProbeCall(true, false) == WorldStateProbeCall::Gone);    // met, then not: the body went
    CHECK(worldStateProbeCall(true, true) == WorldStateProbeCall::Stays);    // still met: the collision stayed
    CHECK(worldStateProbeCall(false, true) == WorldStateProbeCall::Stays);   // met only after: it is there now
    CHECK(worldStateProbeCall(false, false) == WorldStateProbeCall::Untold); // never met: the trace missed it
}
