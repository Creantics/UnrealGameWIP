#include "ftcore/CreditsRoll.h"
#include "ftcore/JournalPage.h"

#include <doctest/doctest.h>

#include <limits>

using namespace ftcore;

TEST_CASE("journal page: the current scene and the ones before it, newest first") {
    const JournalPage none = journalPage(10, kJournalNone);
    CHECK(none.current == kJournalNone);
    CHECK(none.recentCount == 0);
    CHECK(journalPage(10, 10).current == kJournalNone); // out of range
    CHECK(journalPage(0, 0).current == kJournalNone);   // no story

    const JournalPage first = journalPage(10, 0);
    CHECK(first.current == 0);
    CHECK(first.recentCount == 0);

    const JournalPage third = journalPage(10, 2);
    CHECK(third.current == 2);
    REQUIRE(third.recentCount == 2);
    CHECK(third.recent[0] == 1);
    CHECK(third.recent[1] == 0);

    const JournalPage late = journalPage(73, 40);
    CHECK(late.current == 40);
    REQUIRE(late.recentCount == kJournalRecent);
    for (std::uint32_t i = 0; i < kJournalRecent; ++i) CHECK(late.recent[i] == 39 - i);
}

TEST_CASE("credits roll: rises from below the view until the last line leaves the top") {
    CreditsRoll c;
    CHECK_FALSE(c.finished(500.f, 1080.f)); // not begun
    c.begin();
    CHECK(c.columnTop(1080.f) == doctest::Approx(1080.f));
    c.tick(2.f);
    CHECK(c.rise() == doctest::Approx(2.f * kCreditsSpeed));
    CHECK(c.columnTop(1080.f) == doctest::Approx(1080.f - 2.f * kCreditsSpeed));
    CHECK_FALSE(c.finished(500.f, 1080.f));
    const float total = (500.f + 1080.f) / kCreditsSpeed;
    c.tick(total - 2.f - 0.01f);
    CHECK_FALSE(c.finished(500.f, 1080.f));
    c.tick(0.02f);
    CHECK(c.finished(500.f, 1080.f));
}

TEST_CASE("credits roll: a press skips only after the skip delay; a broken clock is ignored") {
    CreditsRoll c;
    CHECK_FALSE(c.press()); // not begun
    c.begin();
    c.tick(std::numeric_limits<float>::quiet_NaN());
    c.tick(-1.f);
    c.tick(std::numeric_limits<float>::infinity());
    CHECK(c.age == 0.f);
    CHECK_FALSE(c.press());
    c.tick(kCreditsSkipAfter * 0.5f);
    CHECK_FALSE(c.press());
    CHECK_FALSE(c.finished(5000.f, 1080.f));
    c.tick(kCreditsSkipAfter);
    CHECK(c.press());
    CHECK(c.finished(5000.f, 1080.f));
    c.begin(); // a new roll starts unskipped
    CHECK_FALSE(c.skipped);
    CHECK_FALSE(c.finished(5000.f, 1080.f));
}
