#pragma once
// MenuPad: what a pad d-pad press does in a menu (row 2.10). Up and Down step the selection. Left and Right also step
// it on a list screen (the title, the pause list, the story's choices: the pad has no other way to move there), but on
// a screen that adjusts values (the settings overlay) they step the selected value down or up, as the keyboard's Left
// and Right do. The controller asks this for each press; the screen says whether it adjusts. Header-only, no
// allocation.

#include <cstdint>

namespace ftcore {

enum class MenuPadDir : std::uint8_t { Up, Down, Left, Right };

// One press: a selection step (-1 up, +1 down) or a value adjust (-1 down, +1 up); exactly one is nonzero.
struct MenuPadMove {
    int step = 0;
    int adjust = 0;
};

inline MenuPadMove menuPadMove(MenuPadDir dir, bool screenAdjusts) {
    MenuPadMove m;
    switch (dir) {
        case MenuPadDir::Up: m.step = -1; break;
        case MenuPadDir::Down: m.step = 1; break;
        case MenuPadDir::Left: (screenAdjusts ? m.adjust : m.step) = -1; break;
        case MenuPadDir::Right: (screenAdjusts ? m.adjust : m.step) = 1; break;
    }
    return m;
}

} // namespace ftcore
