#include "ftcore/DefeatPrompt.h"

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <limits>

using namespace ftcore;

TEST_CASE("defeat prompt: asked only for a player's lost story fight that can be retried") {
    CHECK(defeatPromptWanted(true, false, false, false, false));
    CHECK_FALSE(defeatPromptWanted(false, false, false, false, false)); // a standalone fight
    CHECK_FALSE(defeatPromptWanted(true, true, false, false, false));   // won
    CHECK_FALSE(defeatPromptWanted(true, false, true, false, false));   // the autopilot
    CHECK_FALSE(defeatPromptWanted(true, false, false, true, false));   // a spar that cannot be lost
    CHECK_FALSE(defeatPromptWanted(true, false, false, false, true));   // a loss branch goes on
}

TEST_CASE("defeat prompt: Retry is the default and input waits for the delay") {
    DefeatPrompt p;
    CHECK_FALSE(p.ready());
    CHECK(p.confirm() == DefeatChoice::None); // closed
    p.begin();
    CHECK(p.open);
    CHECK(p.cursor == 0);
    p.move(1);
    CHECK(p.cursor == 0); // too soon
    CHECK(p.confirm() == DefeatChoice::None);
    CHECK(p.open);
    p.tick(kDefeatPromptInputDelay * 0.5f);
    CHECK_FALSE(p.ready());
    p.tick(kDefeatPromptInputDelay * 0.5f);
    CHECK(p.ready());
    CHECK(p.confirm() == DefeatChoice::Retry);
    CHECK_FALSE(p.open);
    CHECK(p.picked == DefeatChoice::Retry);
    CHECK(p.confirm() == DefeatChoice::None); // closed again; picked stays
    CHECK(p.picked == DefeatChoice::Retry);
}

TEST_CASE("defeat prompt: the cursor wraps both ways and picks Quit to Title") {
    DefeatPrompt p;
    p.begin();
    p.tick(1.f);
    p.move(1);
    CHECK(p.cursor == 1);
    p.move(1);
    CHECK(p.cursor == 0);
    p.move(-1);
    CHECK(p.cursor == 1);
    p.move(0);
    CHECK(p.cursor == 1);
    CHECK(p.confirm() == DefeatChoice::QuitToTitle);
    CHECK(std::strcmp(defeatChoiceName(p.picked), "Quit to Title") == 0);
    // A new defeat starts over at Retry.
    p.begin();
    CHECK(p.picked == DefeatChoice::None);
    CHECK(p.cursor == 0);
    CHECK(p.age == 0.f);
    CHECK(DefeatPrompt::item(0) == DefeatChoice::Retry);
    CHECK(DefeatPrompt::item(1) == DefeatChoice::QuitToTitle);
}

TEST_CASE("defeat prompt: a broken clock never opens input") {
    DefeatPrompt p;
    p.begin();
    p.tick(std::numeric_limits<float>::quiet_NaN());
    p.tick(-5.f);
    p.tick(std::numeric_limits<float>::infinity());
    CHECK(p.age == 0.f);
    CHECK_FALSE(p.ready());
    p.tick(0.7f);
    CHECK(p.ready());
    CHECK(std::isfinite(p.age));
    p.open = false;
    p.tick(1.f); // closed: the age stays
    CHECK(p.age == doctest::Approx(0.7f));
}
