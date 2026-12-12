// Placeholder music for every moment (row 2.11): which placeholder plays (the menus over a fight over a world), the
// story's music or silence holding a moment, and the duck under dialogue.
#include "ftcore/MusicPlaceholder.h"

#include "AllocCounter.h"

#include <doctest/doctest.h>

#include <ostream>
#include <string>

using namespace ftcore;

namespace {

MusicMoment worldAt(int w) {
    MusicMoment m;
    m.world = w;
    return m;
}

} // namespace

TEST_CASE("placeholder music: the menus over a fight over the world") {
    MusicMoment m = worldAt(1);
    CHECK(pickPlaceholderMusic(m) == MusicChoice{MusicPick::World, 1});
    m.fight = true;
    CHECK(pickPlaceholderMusic(m).pick == MusicPick::Fight);
    m.menu = true;
    CHECK(pickPlaceholderMusic(m).pick == MusicPick::Menu);
    CHECK(pickPlaceholderMusic(MusicMoment{}).pick == MusicPick::None);
    CHECK(pickPlaceholderMusic(worldAt(kPlaceholderMusicWorlds)).pick == MusicPick::None);

    CHECK(std::string(placeholderMusicId(MusicChoice{MusicPick::Menu, -1})) == "MUS-PH-MENU");
    CHECK(std::string(placeholderMusicId(MusicChoice{MusicPick::Fight, -1})) == "MUS-PH-FIGHT");
    CHECK(std::string(placeholderMusicId(MusicChoice{MusicPick::World, 0})) == "MUS-PH-W1");
    CHECK(std::string(placeholderMusicId(MusicChoice{MusicPick::World, 2})) == "MUS-PH-W3");
    CHECK(std::string(placeholderMusicId(MusicChoice{})).empty());
    CHECK(isPlaceholderMusic("MUS-PH-W2"));
    CHECK(isPlaceholderMusic("MUS-PH-MENU"));
    CHECK_FALSE(isPlaceholderMusic("MUS-001"));
    CHECK_FALSE(isPlaceholderMusic("MUS-P"));
    CHECK_FALSE(isPlaceholderMusic(""));
}

TEST_CASE("placeholder music: it starts on each new moment and not again while the moment stays") {
    PlaceholderMusic pm;
    CHECK_FALSE(pm.update(MusicMoment{})); // nowhere to score
    CHECK(pm.current().pick == MusicPick::None);
    CHECK(pm.update(worldAt(0)));
    CHECK(pm.current() == MusicChoice{MusicPick::World, 0});
    CHECK_FALSE(pm.update(worldAt(0))); // the same moment: nothing to start
    MusicMoment fight = worldAt(0);
    fight.fight = true;
    CHECK(pm.update(fight));
    CHECK(pm.current().pick == MusicPick::Fight);
    CHECK(pm.update(worldAt(0))); // the fight over: the world's again
    CHECK(pm.current().pick == MusicPick::World);
    CHECK_FALSE(pm.update(MusicMoment{})); // a moment with no world (a cut-in): keep what plays
    CHECK(pm.current().pick == MusicPick::World);
    CHECK(pm.update(worldAt(2)));
    CHECK(std::string(placeholderMusicId(pm.current())) == "MUS-PH-W3");
    MusicMoment menu;
    menu.menu = true;
    CHECK(pm.update(menu));
    CHECK(pm.current().pick == MusicPick::Menu);
}

TEST_CASE("placeholder music: the story's music holds the moment, and its silence too, until the moment changes") {
    PlaceholderMusic pm;
    REQUIRE(pm.update(worldAt(0)));
    MusicMoment story = worldAt(0);
    story.storyMusic = true;
    CHECK_FALSE(pm.update(story)); // the story's cue plays: no placeholder
    CHECK(pm.current().pick == MusicPick::None);
    CHECK_FALSE(pm.update(worldAt(0))); // the story stopped its music: the moment stays the story's
    CHECK(pm.current().pick == MusicPick::None);
    MusicMoment fight = worldAt(0);
    fight.fight = true;
    CHECK(pm.update(fight)); // a new moment: the placeholder is back
    CHECK(pm.current().pick == MusicPick::Fight);

    // The story's silence (a -NONE cue) holds the same way, though it is only seen on the frame it comes.
    MusicMoment hush = fight;
    hush.storySilenced = true;
    CHECK_FALSE(pm.update(hush));
    CHECK_FALSE(pm.update(fight));
    CHECK(pm.current().pick == MusicPick::None);
    CHECK(pm.update(worldAt(1)));
    CHECK(pm.current() == MusicChoice{MusicPick::World, 1});

    // A new moment that comes with the story's music on: the story keeps it.
    MusicMoment storyMenu;
    storyMenu.menu = true;
    storyMenu.storyMusic = true;
    CHECK_FALSE(pm.update(storyMenu));
    CHECK(pm.current().pick == MusicPick::None);

    pm.reset();
    CHECK(pm.current().pick == MusicPick::None);
    CHECK(pm.update(worldAt(1)));
}

TEST_CASE("music duck: down under dialogue by the attack, back after it by the release") {
    MusicDuck d;
    CHECK(d.up());
    CHECK(d.gain() == doctest::Approx(1.f));
    // Half the attack: half way down (linear in dB).
    d.update(true, MusicDuck::kDuckAttack * 0.5f);
    CHECK(d.db() == doctest::Approx(MusicDuck::kDuckDb * 0.5f));
    CHECK_FALSE(d.down());
    d.update(true, MusicDuck::kDuckAttack);
    CHECK(d.down());
    CHECK(d.db() == doctest::Approx(MusicDuck::kDuckDb));
    CHECK(d.gain() == doctest::Approx(0.3548f).epsilon(0.001));
    d.update(true, 5.f); // holds there
    CHECK(d.db() == doctest::Approx(MusicDuck::kDuckDb));
    // Released: back over the release time, not at once.
    d.update(false, MusicDuck::kDuckRelease * 0.5f);
    CHECK(d.db() == doctest::Approx(MusicDuck::kDuckDb * 0.5f));
    CHECK_FALSE(d.up());
    d.update(false, MusicDuck::kDuckRelease);
    CHECK(d.up());
    CHECK(d.gain() == doctest::Approx(1.f));
    d.update(false, -1.f); // a bad step changes nothing
    CHECK(d.up());
}

TEST_CASE("placeholder music and the duck allocate nothing") {
    const bool counting = ftcore_test::allocHookInstalled();
    const auto before = ftcore_test::allocStats().count;
    PlaceholderMusic pm;
    MusicDuck d;
    int starts = 0;
    float gain = 1.f;
    for (int i = 0; i < 200; ++i) {
        MusicMoment m = worldAt(i % 3);
        m.fight = (i / 50) % 2 == 1;
        starts += pm.update(m) ? 1 : 0;
        gain = d.update(i % 7 < 3, 1.f / 60.f);
        (void)placeholderMusicId(pm.current());
    }
    if (counting) CHECK(ftcore_test::allocStats().count == before);
    CHECK(starts > 0);
    CHECK(gain > 0.f);
}
