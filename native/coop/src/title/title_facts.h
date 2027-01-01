// FFXII_TZA.exe 1.0.4.0: VAs at image base 0x120000.
#pragma once

#include <stdint.h>

namespace ilc::title::facts {

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA: the fixed image base
constexpr uintptr_t OPEN_MENU = 0x394530;      // VA: TM-01, (u8 first row), called by the title's script
constexpr uintptr_t RETURN = 0x305CB4;         // VA: a `ret`

constexpr uintptr_t LOGO = 0x2AEE4C0;          // VA: pointer; the game opens no menu while it is null
constexpr uintptr_t LOCATION_ID = 0x21654C4;   // VA: u32 current location id
constexpr uint32_t TITLE = 12;                 // NOTADDR
constexpr uint32_t TITLE_AGAIN = 0;            // the way back to the title wipes the save image after the jump
constexpr uintptr_t MENU = 0x2AEE4C8;          // VA: pointer to the open menu; the script goes on when it is null
constexpr uintptr_t RESULT = 0x1EFAC12;        // VA: u8, what was chosen
constexpr uintptr_t SAVES = 0x1EFAC10;         // VA: u8, the script's look at the save files: 1 there are some
constexpr uint8_t RESULT_OPEN = 2;
constexpr uint8_t RESULT_CLOSED = 6;           // the script closed it; it opens no other menu by itself after this
constexpr uint32_t MENU_BYTES = 0x1D0;
constexpr uint32_t MENU_STATE = 0xC4;          // u32
constexpr uint32_t STATE_READY = 3;
constexpr uint32_t STATE_CLOSE = 4;            // set by the script (0x394350)
constexpr uintptr_t PICTURE_PAINTING = 0x22D94B4;   // VA: u16, the script's effect 0
constexpr uintptr_t PICTURE_LOGO = 0x22D94CC;       // VA: u16, its effect 1
constexpr uint16_t PICTURE_PLAYS = 3;

// The script's fade, slot 0 of seven (stride 0x30); it is drawn below the game's windows.
constexpr uintptr_t FADE_SLOT = 0x22BDD60;     // VA: u32, the effect's id, 0 none
constexpr uint32_t FADE_SLOT_BYTES = 0x30;
constexpr uint32_t FADE_STATE = 0x04;          // u8: 1 running, 2 black and held
constexpr uint32_t FADE_IN = 0x05;             // u8: 1 towards the picture
constexpr uint32_t FADE_LENGTH = 0x2C;         // s32, two for each frame asked for
constexpr uintptr_t FADE_LAYER = 0x22BDEB4;    // VA: u32, taken by the next fade
constexpr uint32_t SCRIPT_LAYER = 5;           // NOTADDR
constexpr uintptr_t FADE_DROP = 0x2EF840;      // VA: (slot)
constexpr uintptr_t EFFECTS = 0x2EBF9E0;       // VA: 32 effects of 0x70 bytes, packed from the front
constexpr uint32_t EFFECT_BYTES = 0x70;
constexpr uint32_t EFFECT_COUNT = 32;
constexpr uint32_t EFFECT_LENGTH = 0x24;       // s32, two for each of the console's frames
constexpr uint32_t EFFECT_ID = 0x68;           // u32, 0 ends the list
constexpr uint32_t EFFECT_AGE = 0x6C;          // s32, in the same unit
constexpr uintptr_t UI_SOUND = 0x249C60;       // VA: int (id)

// Leaving the game, as the game's own Exit does it (0x393CEE).
constexpr uintptr_t FADE = 0x2EFA70;           // VA: (slot, frames, 1 towards the picture, 0)
constexpr uintptr_t TRACK = 0x215EF44;         // VA: u32, the music that plays
constexpr uintptr_t MUSIC_OUT = 0x2DEE50;      // VA: (track, frames, 0)
constexpr uintptr_t QUIT_AFTER = 0x227E20;     // VA: (frames)
constexpr uintptr_t INPUT_OFF = 0x1E0FB0;      // VA: (0)
constexpr uintptr_t FAST_FRAMES = 0x1F82E38;   // VA: u32, not 0 when the frame rate is not the console's
constexpr uintptr_t FRAME_SCALE = 0x1DFE0B4;   // VA: s32, frames for one of the console's
constexpr uint32_t EXIT_FADE_SLOT = 3;
constexpr int32_t FADE_FRAMES = 10;
constexpr int32_t MENU_FADE_FRAMES = 15;       // as the script fades for the load list

}
