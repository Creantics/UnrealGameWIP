#include "ftcore/PartyRide.h"

#include <doctest/doctest.h>

using namespace ftcore;

TEST_CASE("party ride: riding wins over held, and a rider's followers are hidden and not walked") {
    CHECK(followerMode(false, false) == FollowerMode::Walk);
    CHECK(followerMode(false, true) == FollowerMode::Held);
    CHECK(followerMode(true, false) == FollowerMode::Riding);
    CHECK(followerMode(true, true) == FollowerMode::Riding);

    CHECK(followersWalked(FollowerMode::Walk));
    CHECK_FALSE(followersWalked(FollowerMode::Held));
    CHECK_FALSE(followersWalked(FollowerMode::Riding));

    // Riding hides them whatever the party toggle and the lens say.
    CHECK(followerHidden(FollowerMode::Riding, false, false));
    CHECK(followerHidden(FollowerMode::Riding, true, true));
    // On foot: hidden only by the toggle or the lens.
    CHECK_FALSE(followerHidden(FollowerMode::Walk, false, false));
    CHECK(followerHidden(FollowerMode::Walk, true, false));
    CHECK(followerHidden(FollowerMode::Walk, false, true));
    CHECK_FALSE(followerHidden(FollowerMode::Held, false, false));
}

TEST_CASE("party ride: the watch counts the frames ridden and the follower frames shown, per ride") {
    RideWatch w;
    CHECK_FALSE(w.riding());
    w.frame(2); // not riding: not counted
    CHECK(w.tally().frames == 0);

    w.begin();
    CHECK(w.riding());
    for (int i = 0; i < 100; ++i) w.frame(0);
    const RideTally clean = w.end();
    CHECK_FALSE(w.riding());
    CHECK(clean.frames == 100);
    CHECK(clean.shownFrames == 0);
    CHECK(clean.rides == 1);

    // A ride with followers showing: each visible follower on each frame counts; a bad count is none.
    w.begin();
    w.begin(); // the same ride
    w.frame(2);
    w.frame(1);
    w.frame(-3);
    w.frame(0);
    const RideTally shown = w.end();
    CHECK(shown.frames == 4);
    CHECK(shown.shownFrames == 3);
    CHECK(shown.rides == 2);

    // After getting out, frames are not counted, and a second end gives the same tally.
    w.frame(5);
    const RideTally again = w.end();
    CHECK(again.frames == 4);
    CHECK(again.shownFrames == 3);
}
