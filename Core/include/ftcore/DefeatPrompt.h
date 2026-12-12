#pragma once

// The prompt after a lost story fight: Retry (the step opens again from its start) or Quit to Title (the step's story
// writes roll back and the title opens; Continue loads the last scene start's autosave). Header-only, no allocation.
//
//   if (defeatPromptWanted(...)) prompt.begin();
//   each frame while prompt.open: prompt.tick(dt); prompt.move(-1 / +1); if (confirm pressed) prompt.confirm();
//   prompt.picked says what the player chose once it is closed.
//
// The autopilot is never asked (it retries up to its cap), nor is a fight that cannot be lost or whose loss is a story
// branch (both go on without a retry).

#include <cstdint>

namespace ftcore {

enum class DefeatChoice : std::uint8_t { None, Retry, QuitToTitle };

// Seconds the prompt is up before input counts, so a button still held from the fight never picks.
inline constexpr float kDefeatPromptInputDelay = 0.6f;

// storyStep: a story step carried this fight. lossBranch: the beat's `lose` is "branch" with a `sets` flag.
inline bool defeatPromptWanted(bool storyStep, bool won, bool autoPlay, bool cannotLose, bool lossBranch) {
    return storyStep && !won && !autoPlay && !cannotLose && !lossBranch;
}

inline const char* defeatChoiceName(DefeatChoice c) {
    switch (c) {
        case DefeatChoice::Retry: return "Retry";
        case DefeatChoice::QuitToTitle: return "Quit to Title";
        case DefeatChoice::None: break;
    }
    return "none";
}

struct DefeatPrompt {
    static constexpr std::uint8_t kItems = 2; // 0 Retry (the default), 1 Quit to Title

    bool open = false;
    std::uint8_t cursor = 0;
    float age = 0.f;
    DefeatChoice picked = DefeatChoice::None;

    void begin() {
        open = true;
        cursor = 0;
        age = 0.f;
        picked = DefeatChoice::None;
    }

    // A step that is not a finite positive number of seconds (a stalled or broken clock) is ignored.
    void tick(float dt) {
        if (open && dt > 0.f && dt < 1.0e6f) age += dt;
    }

    bool ready() const { return open && age >= kDefeatPromptInputDelay; }

    // dir < 0 up, dir > 0 down; it wraps. Nothing before the input delay.
    void move(int dir) {
        if (!ready() || dir == 0) return;
        cursor = static_cast<std::uint8_t>((cursor + (dir > 0 ? 1 : kItems - 1)) % kItems);
    }

    // Picks the item under the cursor and closes the prompt. None before the input delay or when closed.
    DefeatChoice confirm() {
        if (!ready()) return DefeatChoice::None;
        picked = cursor == 0 ? DefeatChoice::Retry : DefeatChoice::QuitToTitle;
        open = false;
        return picked;
    }

    // The item drawn at row i (0 or 1).
    static DefeatChoice item(std::uint8_t i) { return i == 0 ? DefeatChoice::Retry : DefeatChoice::QuitToTitle; }
};

} // namespace ftcore
