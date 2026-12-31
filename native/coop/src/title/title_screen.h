// Legacy's own title screen: drawn over the game's title art, its list in place of the game's (title_menu.h).
// The game's title stays untouched unless the pictures are loaded and this screen's frames really reach the back buffer.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "overlay/batch.h"
#include "title/title_art.h"

namespace ilc::title::screen {

constexpr uint32_t ROWS = 6;
constexpr uint32_t STATUS_MAX = ILC_ONLINE_TEXT_MAX;

struct look {
    float shown;        // the whole picture over the black, 0 to 1
    float list;         // the list on top of that
    uint32_t cursor;
    uint32_t gone;      // bit per row that cannot be chosen
    float prompt;       // the line in the list's place while no menu comes
    char status[STATUS_MAX];   // the sentence under the list, empty: none
};

void attach(uintptr_t image_base, const wchar_t* x64_dir);

void step(uint64_t now);        // game thread, every UI tick
void log_step();                // co-op thread

// Game thread.
bool up();                      // the title's pictures or menus are on the screen
bool waits_for_world();         // our list is open and Join Game was chosen

// Render thread. True: the frame is the title's; call drawn() with whether it reached the back buffer.
bool begin(uint64_t now, look* out, bool* empty);
void drawn(bool ok, uint64_t now);

void compose(overlay::batch& b, const look& l, const art::sheet& s, const overlay::margins& edge);

// The next row in a direction, skipping what is gone; the same row when a repeat reaches the end.
uint32_t next_row(uint32_t cursor, uint32_t gone, bool down, bool repeat);

void test_base(uintptr_t image_base);   // attach() without reading the pictures

}
