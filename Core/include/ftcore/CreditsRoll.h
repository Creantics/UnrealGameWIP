#pragma once

// The credits after the end card: a column of lines that rolls up from below the screen at a fixed speed until the
// last line has left the top, then the title opens. A press skips once the roll has run kCreditsSkipAfter seconds
// (so the press that closed the end card never skips it too). Units are reference pixels on a 1080-high screen; the
// HUD scales them. Header-only, no allocation.

#include <cstdint>

namespace ftcore {

inline constexpr float kCreditsSpeed = 70.f;     // reference px per second
inline constexpr float kCreditsSkipAfter = 1.0f; // seconds before a press skips

struct CreditsRoll {
    bool running = false;
    bool skipped = false;
    float age = 0.f;

    void begin() {
        running = true;
        skipped = false;
        age = 0.f;
    }

    // A step that is not a finite positive number of seconds is ignored.
    void tick(float dt) {
        if (running && dt > 0.f && dt < 1.0e6f) age += dt;
    }

    // How far the column has risen: its top starts at the bottom of the view (rise 0) and moves up.
    float rise() const { return age * kCreditsSpeed; }

    // The top of the column, in reference px from the top of a view `viewH` high.
    float columnTop(float viewH) const { return viewH - rise(); }

    // True once the column (contentH high) has left the top of the view, or a press skipped it.
    bool finished(float contentH, float viewH) const {
        return skipped || (running && rise() >= contentH + viewH);
    }

    // A press: skips when the roll has run long enough. True when it skipped.
    bool press() {
        if (!running || age < kCreditsSkipAfter) return false;
        skipped = true;
        return true;
    }
};

} // namespace ftcore
