#pragma once
// MusicPlaceholder: music for every moment until the score is delivered (row 2.11). A placeholder music cue is chosen
// for where the player is (the menus over a fight over a world's map) and played wherever the story's own music doesn't
// play; the music ducks under dialogue.
//
// The placeholder cues are ordinary music loops in Data/Audio/cues.json (MUS-PH-MENU, MUS-PH-FIGHT, MUS-PH-W1 ..
// MUS-PH-W8 by the world's place in worlds.json); until their sounds are imported they play silent, as any cue does,
// and only their changes are logged.
//
// Who wins:
//   - a story music cue playing (or the story's own silence, a -NONE cue) wins over every placeholder;
//   - else the menus (the title, its screens) over a fight (an arena) over the world of the map shown;
//   - a moment with none of these (no world map, no menu, no fight) keeps whatever plays.
// The story's music or silence holds until the moment changes (another place, a fight starting or ending, the menus);
// then the placeholder comes back unless the story has music on again.
//
//   ftcore::PlaceholderMusic pm;
//   if (pm.update(moment)) audio.play(ftcore::placeholderMusicId(pm.current()));   // no allocation
//   ftcore::MusicDuck duck;  gain = duck.update(dialogueShown, dt);                 // no allocation
//
// Pure, header-only.

#include <cmath>
#include <cstdint>

namespace ftcore {

inline constexpr int kPlaceholderMusicWorlds = 8;

enum class MusicPick : std::uint8_t { None, Menu, Fight, World };

struct MusicChoice {
    MusicPick pick = MusicPick::None;
    int world = -1; // MusicPick::World: the world's index in worlds.json

    bool operator==(const MusicChoice&) const = default;
};

// Where the player is, as the audio sees it.
struct MusicMoment {
    bool menu = false;  // the title or its menus
    bool fight = false; // an arena fight
    int world = -1;     // the world whose map is shown, or -1
    bool storyMusic = false;    // a story music cue (not a placeholder) is playing now
    bool storySilenced = false; // the story silenced the music (a -NONE cue) this frame
};

// The placeholder for a moment, by precedence: the menus, a fight, a world. None for a world out of range or none.
inline MusicChoice pickPlaceholderMusic(const MusicMoment& m) {
    if (m.menu) return MusicChoice{MusicPick::Menu, -1};
    if (m.fight) return MusicChoice{MusicPick::Fight, -1};
    if (m.world >= 0 && m.world < kPlaceholderMusicWorlds) return MusicChoice{MusicPick::World, m.world};
    return MusicChoice{};
}

// The placeholder's cue id, or "" for None. Static strings; no allocation.
inline const char* placeholderMusicId(const MusicChoice& c) {
    static const char* const kWorlds[kPlaceholderMusicWorlds] = {"MUS-PH-W1", "MUS-PH-W2", "MUS-PH-W3", "MUS-PH-W4",
                                                                 "MUS-PH-W5", "MUS-PH-W6", "MUS-PH-W7", "MUS-PH-W8"};
    switch (c.pick) {
    case MusicPick::Menu: return "MUS-PH-MENU";
    case MusicPick::Fight: return "MUS-PH-FIGHT";
    case MusicPick::World: return c.world >= 0 && c.world < kPlaceholderMusicWorlds ? kWorlds[c.world] : "";
    case MusicPick::None: break;
    }
    return "";
}

// Whether a cue id is one of the placeholders ("MUS-PH-..."). No allocation.
inline bool isPlaceholderMusic(const char* id) {
    const char* p = "MUS-PH-";
    for (; *p; ++p, ++id)
        if (*id != *p) return false;
    return true;
}

// Which placeholder plays, frame by frame. update() says when it changes: the caller plays current() (a None current
// means leave the music alone: the story's or nothing).
class PlaceholderMusic {
public:
    // True when a placeholder is to start: a new moment's pick, unless the story has had music on or silenced it in this
    // moment (that holds until the moment changes).
    bool update(const MusicMoment& m) {
        const MusicChoice pick = pickPlaceholderMusic(m);
        if (pick.pick == MusicPick::None) return false; // no place to score: keep what plays
        if (!(pick == moment_)) {
            moment_ = pick;
            storyHeld_ = false; // a new moment: the story's earlier music or silence no longer holds it
        }
        if (m.storyMusic || m.storySilenced) storyHeld_ = true;
        const MusicChoice want = storyHeld_ ? MusicChoice{} : pick;
        if (want == current_) return false;
        current_ = want;
        return want.pick != MusicPick::None;
    }
    // The placeholder playing (None: the story's music or silence has the moment).
    MusicChoice current() const { return current_; }
    // Forget everything (a new game, a load).
    void reset() { *this = PlaceholderMusic{}; }

private:
    MusicChoice moment_;
    MusicChoice current_;
    bool storyHeld_ = false;
};

// The music's duck under dialogue: down to kDuckDb over kDuckAttack seconds while a line is shown, back over
// kDuckRelease once it is gone, linear in dB.
class MusicDuck {
public:
    static constexpr float kDuckDb = -9.f;
    static constexpr float kDuckAttack = 0.15f; // s
    static constexpr float kDuckRelease = 0.6f; // s

    // The gain to put on the music this frame (1 = none taken off). No allocation.
    float update(bool dialogue, float dt) {
        if (dt < 0.f) dt = 0.f;
        if (dialogue) {
            db_ -= dt * (-kDuckDb / kDuckAttack);
            if (db_ < kDuckDb) db_ = kDuckDb;
        } else {
            db_ += dt * (-kDuckDb / kDuckRelease);
            if (db_ > 0.f) db_ = 0.f;
        }
        return gain();
    }
    float db() const { return db_; }
    float gain() const { return std::pow(10.f, db_ / 20.f); }
    // Fully down, or fully back: what a log line reports as the duck's state.
    bool down() const { return db_ <= kDuckDb; }
    bool up() const { return db_ >= 0.f; }

private:
    float db_ = 0.f;
};

} // namespace ftcore
