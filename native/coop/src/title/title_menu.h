// Stands in for the title screen's own menu. The title's script waits for this one as it waits for the game's, and does the fades,
// the new game's settings and the load list itself.
#pragma once

#include <stdint.h>

namespace ilc::title {

// What the script understands.
enum choice : uint8_t { NEW_GAME = 0, LOAD_GAME = 1, STAY = 2, CREDITS = 3, EXIT = 4, TRIAL_MODE = 5 };

void menu_attach(uintptr_t image_base);   // at boot, before the hooks are armed; the game keeps its menu until menu_own(true)

// Game thread only.
void menu_own(bool on);        // off with ours open: the game's own menu opens in its place
void menu_leave();             // the title goes away: ours closes and no other opens
void menu_step();              // every frame, or the script waits for ever when it closes the menu
bool menu_ready();             // the hook is in and may run
bool menu_foreign();           // the game's own menu is open
bool menu_open();
bool menu_has_saves();
uint32_t menu_first_row();     // the game's row the script wants chosen: 0 New Game, 1 Load Game, 2 Trial Mode
bool menu_choose(choice c);    // false when the menu is not open

float black(uint32_t slot);    // how black that fade is, 0 to 1; the script's is slot 0
uint32_t fade_id();            // the script's fade as it is now, 0 none
bool fading_in();              // the script comes back from a page; the game's own one-frame fades do not count
void fade(bool in);            // the script's own fade, over MENU_FADE_FRAMES
void drop_fade();              // no fade at all, as the game has it before a new game
void sound(int32_t id);

}
