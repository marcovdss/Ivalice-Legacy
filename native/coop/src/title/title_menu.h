// Stands in for the title screen's own menu. The title's script waits for this one as it waits for the game's, and does the fades,
// the new game's settings and the load list itself.
#pragma once

#include <stdint.h>

namespace ilc::title {

// What the script understands.
enum choice : uint8_t { NEW_GAME = 0, LOAD_GAME = 1, CREDITS = 3, EXIT = 4, TRIAL_MODE = 5 };

void menu_attach(uintptr_t image_base);   // at boot, before the hooks are armed; the game keeps its menu until menu_own(true)

// Game thread only.
void menu_own(bool on);        // off closes an open one: the game's own menu comes back after the start picture
void menu_step();              // every frame, or the script waits for ever when it closes the menu
bool menu_open();
bool menu_has_saves();
uint32_t menu_first_row();     // the game's row the script wants chosen: 0 New Game, 1 Load Game, 2 Trial Mode
bool menu_choose(choice c);    // false when the menu is not open

}
