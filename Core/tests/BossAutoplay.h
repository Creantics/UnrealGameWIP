#pragma once

// Drives a story boss's script and rules under autoplay as the arena runner does (StoryBoss.h), for the doctests of
// row 2.2 and row 3.3: the lead at the ring's middle; the autopilot strikes once a second for 20 hp off a 400 hp
// stand-in, never below the floor the run sets (its whole hp while an unhurt boss's clock runs, 1 until the script
// is over), and holds its blows while the run says so (StoryBossOut::hold: this phase's weak point not yet opened).
// Test-only.

#include "ftcore/BossScript.h"
#include "ftcore/StoryBoss.h"

#include <algorithm>
#include <cstdint>

namespace ftcore_test {

struct BossAutoplay {
    bool over = false;
    bool phaseChanged = false;
    bool exposed = false;
    int unlocks = 0;
    int crits = 0;
    int phasesOpened = 0; // phases in which the weak point opened
    double heldSeconds = 0.0; // the autopilot held its blows (StoryBossOut::hold): the hold's cost in run time
    double seconds = 0.0; // until over, or the cap
};

// Whether any move of the script exposes or unlocks its weak point.
inline bool scriptOpensPoint(const ftcore::BossScriptDef& def) {
    for (std::uint8_t i = 0; i < def.moveCount; ++i)
        if (def.moves[i].exposeSeconds > 0.0f || def.moves[i].unlocksOnCounter) return true;
    return false;
}

inline BossAutoplay driveBossAutoplay(const ftcore::BossScriptDef& def, double capSeconds) {
    using namespace ftcore;
    BossAutoplay r;
    StoryBossRun run;
    if (!run.reset(def, 0.0, 400)) return r;
    StoryBossTick in;
    in.autoplay = true;
    in.bossHp = 400;
    int floor = 1;
    bool hold = false;
    bool openedHere = false;
    const int ticks = static_cast<int>(capSeconds * 50.0);
    int i = 0;
    for (; i < ticks && !run.over(); ++i) {
        in.t = i * 0.02;
        in.blows = 0;
        if (i % 50 == 0 && !hold) { // the autopilot's blow on the stand-in, unless it holds
            in.bossHp = std::max(in.bossHp - 20, std::max(floor, 1));
            in.blows = 1;
        }
        const StoryBossOut& o = run.tick(in);
        floor = o.hpFloor;
        hold = o.hold;
        if (hold) r.heldSeconds += 0.02;
        for (const BossEvent& e : o.events) {
            if (e.type == BossEventType::PhaseChanged) {
                r.phaseChanged = true;
                openedHere = false;
            }
            if (e.type == BossEventType::Exposed) r.exposed = true;
            if (e.type == BossEventType::Unlocked) ++r.unlocks;
            if ((e.type == BossEventType::Exposed || e.type == BossEventType::Unlocked) && !openedHere) {
                openedHere = true;
                ++r.phasesOpened;
            }
            if (e.type == BossEventType::Crit) ++r.crits;
        }
    }
    r.over = run.over();
    r.seconds = i * 0.02;
    return r;
}

} // namespace ftcore_test
