// Import replace guard: a re-import stops when an earlier texture or material came from another version of the file,
// unless the replace switch is given (written before the wrapper; invented values only).
#include "ftcore/ImportReplace.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <cstring>
#include <initializer_list>

using namespace ftcore;

namespace {

ReplaceEarlier recorded(std::uint64_t h) {
    ReplaceEarlier e;
    e.hashRecorded = true;
    e.recorded = h;
    return e;
}

ReplaceTally tally(int same, int changed, int unrecorded) {
    ReplaceTally t;
    for (int i = 0; i < same; ++i) t.add(ReplaceState::Same);
    for (int i = 0; i < changed; ++i) t.add(ReplaceState::Changed);
    for (int i = 0; i < unrecorded; ++i) t.add(ReplaceState::Unrecorded);
    return t;
}

} // namespace

TEST_CASE("import replace: the source hash is FNV-1a 64 over the file's bytes") {
    CHECK(importSourceHash("", 0) == 14695981039346656037ull);
    CHECK(importSourceHash("a", 1) == 0xaf63dc4c8601ec8cull);
    const unsigned char one[3] = {1, 2, 3};
    const unsigned char two[3] = {1, 2, 4};
    CHECK(importSourceHash(one, 3) != importSourceHash(two, 3));
}

TEST_CASE("import replace: an earlier asset is the same file, another version, or unrecorded") {
    CHECK(replaceStateOf(recorded(42), 42) == ReplaceState::Same);
    CHECK(replaceStateOf(recorded(42), 43) == ReplaceState::Changed);
    ReplaceEarlier none;
    CHECK(replaceStateOf(none, 0) == ReplaceState::Unrecorded);  // no record is never a match, even against 0
    CHECK(replaceStateOf(none, 42) == ReplaceState::Unrecorded);
}

TEST_CASE("import replace: a first import, or one over the same file's assets, goes ahead") {
    CHECK(replaceAction(tally(0, 0, 0), false, false) == ReplaceAction::Import);
    CHECK(replaceAction(tally(3, 0, 0), false, false) == ReplaceAction::Import);
}

TEST_CASE("import replace: a changed or unrecorded earlier asset stops the import without the switch") {
    CHECK(replaceAction(tally(2, 1, 0), false, false) == ReplaceAction::Stop);
    CHECK(replaceAction(tally(0, 0, 1), false, false) == ReplaceAction::Stop);
    CHECK(replaceAction(tally(5, 1, 1), false, false) == ReplaceAction::Stop);
}

TEST_CASE("import replace: the replace switch deletes the earlier assets first, so the import makes them anew") {
    CHECK(replaceAction(tally(2, 1, 0), true, false) == ReplaceAction::DeleteThenImport);
    CHECK(replaceAction(tally(0, 0, 4), true, false) == ReplaceAction::DeleteThenImport);
    // Nothing to replace: the switch changes nothing.
    CHECK(replaceAction(tally(0, 0, 0), true, false) == ReplaceAction::Import);
    CHECK(replaceAction(tally(3, 0, 0), true, false) == ReplaceAction::Import);
}

TEST_CASE("import replace: the fresh switch always deletes what is there, and nothing when nothing is") {
    CHECK(replaceAction(tally(3, 0, 0), false, true) == ReplaceAction::DeleteThenImport);
    CHECK(replaceAction(tally(0, 2, 0), false, true) == ReplaceAction::DeleteThenImport);
    CHECK(replaceAction(tally(0, 0, 0), false, true) == ReplaceAction::Import);
}

TEST_CASE("import replace: after the delete, anything earlier left on disk or in memory stops the run") {
    CHECK(replaceDeleteHeld(0, 0));
    CHECK_FALSE(replaceDeleteHeld(1, 0));
    CHECK_FALSE(replaceDeleteHeld(0, 1));
}

TEST_CASE("import replace: only what the import in place made is stamped; a kept asset after a delete stops the run") {
    CHECK(replaceStampOf(true, ReplaceAction::DeleteThenImport) == ReplaceStamp::Stamp);
    CHECK(replaceStampOf(true, ReplaceAction::Import) == ReplaceStamp::Stamp);
    CHECK(replaceStampOf(false, ReplaceAction::DeleteThenImport) == ReplaceStamp::Stop);
    CHECK(replaceStampOf(false, ReplaceAction::Import) == ReplaceStamp::Skip);
}

TEST_CASE("import replace: the tally counts each state; every state has its text") {
    const ReplaceTally t = tally(2, 3, 4);
    CHECK(t.same == 2);
    CHECK(t.changed == 3);
    CHECK(t.unrecorded == 4);
    CHECK(t.earlier() == 9);
    for (const ReplaceState s : {ReplaceState::Same, ReplaceState::Changed, ReplaceState::Unrecorded}) {
        const char* text = replaceStateText(s);
        REQUIRE(text != nullptr);
        CHECK(std::strlen(text) > 0);
    }
}

TEST_CASE("import replace: judging allocates nothing") {
    const ftcore_test::AllocStats before = ftcore_test::allocStats();
    ReplaceTally t;
    t.add(replaceStateOf(recorded(7), 8));
    const ReplaceAction a = replaceAction(t, false, false);
    const ftcore_test::AllocStats after = ftcore_test::allocStats();
    CHECK(a == ReplaceAction::Stop);
    CHECK(after.count == before.count);
}
