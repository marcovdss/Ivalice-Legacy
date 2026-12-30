// FFXII_TZA.exe 1.0.4.0: VAs at image base 0x120000.
#pragma once

#include <stdint.h>

namespace ilc::title::facts {

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA: the fixed image base
constexpr uintptr_t OPEN_MENU = 0x394530;      // VA: TM-01, (u8 first row), called by the title's script
constexpr uintptr_t RETURN = 0x305CB4;         // VA: a `ret`

constexpr uintptr_t LOGO = 0x2AEE4C0;          // VA: pointer; the game opens no menu while it is null
constexpr uintptr_t MENU = 0x2AEE4C8;          // VA: pointer to the open menu; the script goes on when it is null
constexpr uintptr_t RESULT = 0x1EFAC12;        // VA: u8, what was chosen
constexpr uintptr_t SAVES = 0x1EFAC10;         // VA: u8, the script's look at the save files: 1 there are some
constexpr uint8_t RESULT_OPEN = 2;
constexpr uint8_t RESULT_CLOSED = 6;           // the script closed it: nobody pressed a button for 30 seconds
constexpr uint32_t MENU_BYTES = 0x1D0;
constexpr uint32_t MENU_STATE = 0xC4;          // u32
constexpr uint32_t STATE_READY = 3;
constexpr uint32_t STATE_CLOSE = 4;            // set by the script (0x394350)

// Leaving the game, as the game's own Exit does it (0x393CEE).
constexpr uintptr_t FADE_OUT = 0x2EFA70;       // VA: (3, frames, 0, 0)
constexpr uintptr_t TRACK = 0x215EF44;         // VA: u32, the music that plays
constexpr uintptr_t MUSIC_OUT = 0x2DEE50;      // VA: (track, frames, 0)
constexpr uintptr_t QUIT_AFTER = 0x227E20;     // VA: (frames)
constexpr uintptr_t INPUT_OFF = 0x1E0FB0;      // VA: (0)
constexpr uintptr_t FAST_FRAMES = 0x1F82E38;   // VA: u32, not 0 when the frame rate is not the console's
constexpr uintptr_t FRAME_SCALE = 0x1DFE0B4;   // VA: s32, frames for one of the console's
constexpr int32_t FADE_FRAMES = 10;

}
