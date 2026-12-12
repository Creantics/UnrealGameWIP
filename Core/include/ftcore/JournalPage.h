#pragma once

// What the pause menu's journal page lists: the scene being played and the scenes played before it, newest first.
// The story plays its scenes in database order (StoryDatabase: scenes are in play order), so the scenes before the
// current one are the ones played. Titles and worlds come from the story database at draw time; this only picks
// which scenes. Header-only, no allocation.

#include <array>
#include <cstdint>

namespace ftcore {

inline constexpr std::uint32_t kJournalRecent = 5;      // scenes listed under the current one
inline constexpr std::uint32_t kJournalNone = 0xFFFFFFFFu;

struct JournalPage {
    std::uint32_t current = kJournalNone; // the scene index being played; kJournalNone before the story starts
    std::array<std::uint32_t, kJournalRecent> recent{}; // the scenes before it, newest first
    std::uint32_t recentCount = 0;
};

// sceneCount: the story's scenes. current: the runner's scene index (kJournalNone or out of range: no story yet, an
// empty page).
inline JournalPage journalPage(std::uint32_t sceneCount, std::uint32_t current) {
    JournalPage page;
    if (current == kJournalNone || current >= sceneCount) return page;
    page.current = current;
    for (std::uint32_t i = current; i > 0 && page.recentCount < kJournalRecent; --i) page.recent[page.recentCount++] = i - 1;
    return page;
}

} // namespace ftcore
