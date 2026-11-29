#include "ftcore/MoveTuning.h"

#include "TestAssets.h"

#include <doctest/doctest.h>

#include <string>

using namespace ftcore;

TEST_CASE("The shipped Data/Movement/movement.json reads, and every move's section is in it") {
    std::string text;
    if (!ftcore_test::readProjectData("Movement/movement.json", text)) FAIL("Data/Movement/movement.json not found");
    MoveTuning t;
    std::string error;
    CHECK_MESSAGE(importMoveTuning(text, t, &error), error);
    CHECK(text.find("\"slide\"") != std::string::npos);
    CHECK(text.find("\"traversal\"") != std::string::npos);
    CHECK(text.find("\"landing\"") != std::string::npos);
    // The slide's jump cancel and the landing roll's press window are tuned there.
    CHECK(text.find("\"jumpFrom\"") != std::string::npos);
    CHECK(text.find("\"pressWindow\"") != std::string::npos);
    CHECK(text.find("\"dodge\"") != std::string::npos);
    // The file's numbers are the built-in defaults: tuning starts from the code's values.
    CHECK(t.dodge.invulnEnd == DodgeTuning{}.invulnEnd);
    CHECK(t.dodge.staminaCost == DodgeTuning{}.staminaCost);
    CHECK(t.dodge.shortSpeed == DodgeTuning{}.shortSpeed);
    CHECK(text.find("\"ledge\"") != std::string::npos);
    CHECK(t.ledge.hang == LedgeTuning{}.hang);
    CHECK(t.ledge.regrab == LedgeTuning{}.regrab);
    // Drop to hang ships off, with no hangReach (it waits for the lower clip).
    CHECK(text.find("\"fromTop\"") != std::string::npos);
    CHECK(t.ledge.fromTop == 0.f);
    CHECK(t.ledge.hangReach < 0.f);
    CHECK(t.ledge.topMaxSpeed == LedgeTuning{}.topMaxSpeed);
}

TEST_CASE("Drop to hang's tunables: read and bounded; fromTop 1 is refused without a hangReach") {
    MoveTuning t;
    std::string error;
    // Placeholder figures, not tuned.
    REQUIRE(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 1, "hangReach": 60, "topMaxSpeed": 120}})", t, &error));
    CHECK(t.ledge.fromTop == 1.f);
    CHECK(t.ledge.hangReach == 60.f);
    CHECK(t.ledge.topMaxSpeed == 120.f);

    MoveTuning u;
    u.ledge.regrab = 0.7f;
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 1}})", u, &error));
    CHECK(error == "ledge.hangReach: needed with fromTop 1");
    CHECK(u.ledge.fromTop == 0.f); // refused: nothing changed
    CHECK(u.ledge.regrab == 0.7f);
    // Turned on in this file, a hangReach kept from an earlier read doesn't count: the file must give it.
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 1}})", t, &error));
    CHECK(error == "ledge.hangReach: needed with fromTop 1");
    // On from an earlier read with its hangReach, a file that touches neither reads.
    CHECK(importMoveTuning(R"({"version": 1, "ledge": {"regrab": 0.4}})", t, &error));
    // On in tuning built in code with no hangReach, a file that touches neither is refused too.
    MoveTuning v;
    v.ledge.fromTop = 1.f;
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"regrab": 0.4}})", v, &error));
    CHECK(error == "ledge.hangReach: needed with fromTop 1");
    // fromTop 0 needs none.
    MoveTuning w;
    CHECK(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 0}})", w, &error));
    // Bounds.
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 2, "hangReach": 60}})", w, &error));
    CHECK(error == "ledge.fromTop: out of range");
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"fromTop": 1, "hangReach": -1}})", w, &error));
    CHECK(error == "ledge.hangReach: out of range");
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"hangReach": 501}})", w, &error));
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ledge": {"topMaxSpeed": 1001}})", w, &error));
    CHECK(error == "ledge.topMaxSpeed: out of range");
}

TEST_CASE("A member left out keeps its default; one given is read") {
    MoveTuning t;
    std::string error;
    REQUIRE(importMoveTuning(R"({"version": 1, "slide": {"friction": 300, "jumpCarry": 0.9}, "landing": {"rollDrop": 200}})", t, &error));
    CHECK(t.slide.friction == 300.f);
    CHECK(t.slide.jumpCarry == doctest::Approx(0.9f));
    CHECK(t.slide.outSpeed == SlideTuning{}.outSpeed);
    CHECK(t.traversal.rollMinSpeed == TraversalTuning{}.rollMinSpeed);
    CHECK(t.landing.rollDrop == 200.f);
    CHECK(t.landing.rollMinAir == LandingTuning{}.rollMinAir);
    // An empty file of the right version changes nothing.
    MoveTuning same = t;
    REQUIRE(importMoveTuning(R"({"version": 1})", same));
    CHECK(same.slide.friction == 300.f);
}

TEST_CASE("A misspelt tunable, a number out of range, a wrong type or version is refused and changes nothing") {
    MoveTuning t;
    t.slide.friction = 123.f;
    std::string error;
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "slide": {"friction": 300, "frction": 1}})", t, &error));
    CHECK(error == "slide.frction: not a known tunable");
    CHECK(t.slide.friction == 123.f);
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "slide": {"friction": -1}})", t, &error));
    CHECK(error == "slide.friction: out of range");
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "traversal": {"rollMinSpeed": "fast"}})", t, &error));
    CHECK(error == "traversal.rollMinSpeed: not a number");
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "ladder": {}})", t, &error));
    CHECK(error == "ladder: not a known tunable");
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "slide": 3})", t, &error));
    CHECK_FALSE(importMoveTuning(R"({"version": 2})", t, &error));
    CHECK_FALSE(importMoveTuning(R"({"version": 1, "slide": {"minEntryRate": 2, "maxEntryRate": 1}})", t, &error));
    CHECK_FALSE(importMoveTuning("{", t, &error));
    CHECK(t.slide.friction == 123.f);
}
