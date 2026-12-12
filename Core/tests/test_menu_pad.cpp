// The pad's d-pad in menus (row 2.10): Up and Down step; Left and Right step on a list screen and adjust the selected
// value on a screen that adjusts values.
#include "ftcore/MenuPad.h"

#include <doctest/doctest.h>

using namespace ftcore;

TEST_CASE("menu pad: up and down always step") {
    const bool screens[] = {false, true};
    for (const bool adjusts : screens) {
        CAPTURE(adjusts);
        MenuPadMove m = menuPadMove(MenuPadDir::Up, adjusts);
        CHECK(m.step == -1);
        CHECK(m.adjust == 0);
        m = menuPadMove(MenuPadDir::Down, adjusts);
        CHECK(m.step == 1);
        CHECK(m.adjust == 0);
    }
}

TEST_CASE("menu pad: left and right step a list, adjust a value screen") {
    MenuPadMove m = menuPadMove(MenuPadDir::Left, false);
    CHECK(m.step == -1); // as Up: the list's old pad mapping
    CHECK(m.adjust == 0);
    m = menuPadMove(MenuPadDir::Right, false);
    CHECK(m.step == 1); // as Down
    CHECK(m.adjust == 0);

    m = menuPadMove(MenuPadDir::Left, true);
    CHECK(m.step == 0);
    CHECK(m.adjust == -1); // the value down, as the keyboard's Left
    m = menuPadMove(MenuPadDir::Right, true);
    CHECK(m.step == 0);
    CHECK(m.adjust == 1);
}
