#include "ftcore/PlaceClass.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace ftcore;

namespace {
PlaceStep st(const char* scene, int beat, int step, const char* kind, bool own = false, const char* world = "") {
    PlaceStep s;
    s.scene = scene;
    s.beat = beat;
    s.step = step;
    s.kind = placeStepKind(kind);
    s.ownStart = own;
    s.ownWorld = world;
    return s;
}
PlaceRowKey row(const char* scene, int beat, int step, const char* map = "m_one") {
    PlaceRowKey k;
    k.scene = scene;
    k.beat = beat;
    k.step = step;
    k.map = map;
    return k;
}
} // namespace

TEST_CASE("places verdict: each step kind takes a row or not, by the step host's rules") {
    CHECK(placeStepKind("PLAY") == PlaceStepKind::Field);
    CHECK(placeStepKind("CMB") == PlaceStepKind::Fight);
    CHECK(placeStepKind("CG") == PlaceStepKind::Cg);
    CHECK(placeStepKind("MINI") == PlaceStepKind::Screen);
    CHECK(placeStepKind("qte") == PlaceStepKind::Screen);
    CHECK(placeStepKind("nonsense") == PlaceStepKind::Unknown);
    CHECK(placeRowUse(PlaceStepKind::Field, false, "", "w_one") == PlaceRowUse::Opens);
    CHECK(placeRowUse(PlaceStepKind::Fight, false, "", "w_one") == PlaceRowUse::Opens);
    CHECK(placeRowUse(PlaceStepKind::Cg, false, "", "w_one") == PlaceRowUse::Opens);
    CHECK(placeRowUse(PlaceStepKind::FightStaged, false, "", "w_one") == PlaceRowUse::KindIgnores);
    CHECK(placeRowUse(PlaceStepKind::CgHop, false, "", "w_one") == PlaceRowUse::KindIgnores);
    CHECK(placeRowUse(PlaceStepKind::Screen, false, "", "w_one") == PlaceRowUse::KindIgnores);
    CHECK(placeRowUse(PlaceStepKind::Unknown, false, "", "w_one") == PlaceRowUse::KindIgnores);
    CHECK(placeRowUse(PlaceStepKind::Field, true, "", "w_one") == PlaceRowUse::OwnStart);         // its own start wins
    CHECK(placeRowUse(PlaceStepKind::Field, false, "w_two", "w_one") == PlaceRowUse::OtherWorld); // named another world
    CHECK(placeRowUse(PlaceStepKind::Field, false, "w_one", "w_one") == PlaceRowUse::Opens);
}

TEST_CASE("places verdict: a row is classed opens, goal only, dead or no step") {
    const std::vector<PlaceStep> steps{
        st("s1", 1, 0, "PLAY"), st("s1", 1, 1, "MINI"), // the mini's row is the field step's where-next goal
        st("s1", 2, 0, "CMB"),                          // a fight in place
        st("s1", 3, 0, "CG"), st("s1", 3, 1, "PLAY", true), // a field step with its own start
        st("s2", 1, 0, "MINI"),                          // a mini with no field step before it
        st("s2", 2, 0, "PLAY", false, "w_two"),         // names another world
    };
    const std::vector<PlaceRowKey> rows{row("s1", 1, 1), row("s1", 2, 0), row("s1", 3, 1), row("s2", 1, 0), row("s2", 2, 0), row("s3", 1, 0)};
    const PlaceRowVerdict mini = placeRowVerdict(rows, 0, "w_one", steps);
    CHECK(mini.cls == PlaceRowClass::GoalOnly);
    CHECK(mini.ignored == 1);
    CHECK(placeRowVerdict(rows, 1, "w_one", steps).cls == PlaceRowClass::Opens);
    const PlaceRowVerdict own = placeRowVerdict(rows, 2, "w_one", steps);
    CHECK(own.cls == PlaceRowClass::Dead); // the field steps before it have nearer rows on its map
    CHECK(own.ownStart == 1);
    CHECK(own.goals == 0);
    CHECK(placeRowVerdict(rows, 3, "w_one", steps).cls == PlaceRowClass::Dead);
    const PlaceRowVerdict other = placeRowVerdict(rows, 4, "w_one", steps);
    CHECK(other.cls == PlaceRowClass::Dead);
    CHECK(other.otherWorld == 1);
    CHECK(placeRowVerdict(rows, 4, "w_two", steps).cls == PlaceRowClass::Opens);
    CHECK(placeRowVerdict(rows, 5, "w_one", steps).cls == PlaceRowClass::NoStep);
    CHECK(std::string(placeRowClassName(PlaceRowClass::GoalOnly)) == "goal_only");
}

TEST_CASE("places verdict: a beat's row covers its steps without their own, a scene's row the steps without a nearer one") {
    const std::vector<PlaceStep> steps{st("s1", 1, 0, "CG"), st("s1", 1, 1, "PLAY"), st("s1", 2, 0, "CMB"), st("s1", 3, 0, "MINI")};
    const std::vector<PlaceRowKey> rows{row("s1", -1, -1), row("s1", 1, -1), row("s1", 1, 1)};
    const PlaceRowVerdict scene = placeRowVerdict(rows, 0, "w_one", steps);
    CHECK(scene.covered == 2); // beat 2's fight and beat 3's mini; beat 1 has its own row
    CHECK(scene.opens == 1);
    CHECK(scene.cls == PlaceRowClass::Opens);
    const PlaceRowVerdict beat = placeRowVerdict(rows, 1, "w_one", steps);
    CHECK(beat.covered == 1); // step 0 only: step 1 has its own row
    CHECK(beat.opens == 1);
    const PlaceRowVerdict step = placeRowVerdict(rows, 2, "w_one", steps);
    CHECK(step.covered == 1);
    CHECK(step.cls == PlaceRowClass::Opens);
    // Another step's row in a beat with no beat row leaves the beat's other steps to the scene's row.
    const std::vector<PlaceRowKey> rows2{row("s1", -1, -1), row("s1", 1, 1)};
    const PlaceRowVerdict scene2 = placeRowVerdict(rows2, 0, "w_one", steps);
    CHECK(scene2.covered == 3); // beat 1 step 0, beat 2, beat 3
    CHECK(scene2.opens == 2);   // the CG and the fight
}

TEST_CASE("places verdict: a row with no step of its own is the where-next goal of the field step before it, on its map") {
    const std::vector<PlaceStep> steps{st("s1", 4, 0, "PLAY"), st("s1", 9, 0, "PLAY")};
    // Step 1 of beat 4 is no step (a dialogue after the walk): its row is the field step's goal.
    const std::vector<PlaceRowKey> rows{row("s1", 4, 0), row("s1", 4, 1), row("s1", 6, 1), row("s1", 9, 0, "m_two"), row("s1", 9, 1, "m_two")};
    const PlaceRowVerdict goal = placeRowVerdict(rows, 1, "w_one", steps);
    CHECK(goal.covered == 0);
    CHECK(goal.goals == 1);
    CHECK(goal.goalsUnsure == 0);
    CHECK(goal.cls == PlaceRowClass::GoalOnly);
    // A later row on the same map behind it is no field step's first: no step, no goal.
    CHECK(placeRowVerdict(rows, 2, "w_one", steps).cls == PlaceRowClass::NoStep);
    // On the second field step's own map.
    CHECK(placeRowVerdict(rows, 4, "w_one", steps).cls == PlaceRowClass::GoalOnly);
    // A field step with no row of its own plays on its world's map: its goal is counted, unsure.
    const std::vector<PlaceRowKey> bare{row("s1", 4, 1)};
    const PlaceRowVerdict unsure = placeRowVerdict(bare, 0, "w_one", steps);
    CHECK(unsure.goals == 1);
    CHECK(unsure.goalsUnsure == 1);
}
