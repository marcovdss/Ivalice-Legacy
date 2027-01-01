// FFXII_TZA.exe 1.0.4.0: VAs at image base 0x120000.
#pragma once

#include <stdint.h>

namespace ilc::online::save_facts {

constexpr uintptr_t IMAGE_VA = 0x120000;       // VA: the fixed image base

constexpr uintptr_t GIVE_DATA = 0x3BB062;      // VA: SV-01, call 0x862620 in the save task 0x3BAEB0
constexpr uintptr_t WRITE_FILE = 0x866200;     // VA: SV-02, runs when a save file is closed
constexpr uintptr_t DELETE_FILE = 0x3BA64C;    // VA: SV-03, call 0x862130 in the delete task 0x3BA5F0
constexpr uintptr_t AUTOSAVE_TEST = 0x314774;  // VA: SV-04, call 0x20E500 in the map jump 0x3145E0
constexpr uint32_t CALL_BYTES = 5;

// The save image. 0x229B40 and 0x584580 gather it into the staging copy when the game saves, 0x5843E0 puts it back.
constexpr uint32_t IMAGE_BYTES = 0x56690;
constexpr uintptr_t WORKING = 0x2164280;       // VA: the image in use (0x2EF640)
constexpr uint32_t IMAGE_HEAD = 0xE240;        // bytes the game keeps up to date in the image in use
constexpr uint32_t AT_CHECK = 0x68;            // u32[2]: 0x255260 starts a new game for any other pair
constexpr uint32_t CHECK_FIRST = 0x131F3EA;    // NOTADDR
constexpr uint32_t CHECK_SECOND = 0x4818;
constexpr uint32_t AT_TRIAL = 0x57;            // u8, bit 0: the save belongs to the Trial Mode
constexpr uint32_t AT_STORY = 0x200;           // s16
constexpr uint32_t AT_LOCATION = 0x1244;       // u32
constexpr uint32_t AT_ENTRANCE = 0x1248;       // u32
constexpr uint32_t AT_JUMP_BITS = 0x1262;      // u8
constexpr uint8_t JUMP_FROM_LOAD = 0x20;       // this game queued the area from its image (0x314530)
constexpr uint32_t AT_WEATHER = 0x1260;        // s8, one of the map's WEATHERS
constexpr int8_t WEATHERS = 3;
constexpr uintptr_t PARTS_LEFT = 0x25DAFB;     // VA: MT-02, call 0x32F6C0 in the start of an area (0x25D9E0)
constexpr uintptr_t WEATHER_ROLL = 0x262109;   // VA: MT-01, call 0x25ACA0 when an area starts
constexpr uint32_t AT_KEEP_WEATHER = 0x1261;   // u8: the next area start keeps the image's weather instead of rolling one, then clears this
constexpr uint32_t AT_PARTY_COPY = 0x2200;     // the first PARTY_COPY_BYTES of the party block, expanded on load
constexpr uint32_t PARTY_COPY_BYTES = 0x6000;
constexpr uint32_t AT_SETTINGS = 0x8208;       // the config menu's; the game keeps them too when it starts over (0x394234)
constexpr uint32_t SETTINGS_BYTES = 0x28;
constexpr uint32_t AT_FLAGS = 0xE240;
constexpr uint32_t AT_SPAWN = 0xE440;          // u16 kept area, u16 live area, then the two tables of spawn slots (0x233440)
constexpr uint32_t AT_SLOTS_LIVE = AT_SPAWN + 0x10;
constexpr uint32_t AT_SLOTS_KEPT = AT_SPAWN + 0x10010;
constexpr uint32_t AT_TIMERS = 0x4E660;
constexpr uint32_t AT_PARTY = 0x4E68C;
constexpr uint32_t PARTY_BYTES = 0x8000;

constexpr uintptr_t PARTY = 0x2EBF190;         // VA: pointer to the party block
constexpr uint32_t PARTY_MAGIC = 0x05071901;   // NOTADDR: its first u32 (0x233C10)
constexpr uint32_t PARTY_FLAGS = 0x04;         // u32
constexpr uint32_t PARTY_SECOND_SET = 1u << 12;   // the scripts run on their second set of variables (0x236760)
constexpr uintptr_t FLAGS = 0x2099FF0;         // VA
constexpr uint32_t FLAGS_BYTES = 0x200;
constexpr uintptr_t SLOTS_LIVE = 0x208E698;    // VA: pointer, null without a table
constexpr uintptr_t SLOTS_KEPT = 0x208E690;    // VA: pointer, null without a table; swapped in when the party turns back (0x233780)
constexpr uint32_t SLOTS_BYTES = 0x9400;
constexpr uintptr_t AREA_KEPT = 0x2089372;     // VA: u16
constexpr uintptr_t AREA_LIVE = 0x2089370;     // VA: u16
constexpr uintptr_t TIMER_KIND = 0x208D455;    // VA: s8
constexpr uintptr_t TIMER_AREA = 0x21B28E4;    // VA: u32
constexpr uint32_t PARTY_TIMERS = 0x5AD0;      // two blocks of 16 bytes, saved in the other order
constexpr uint32_t PARTY_TIMER_FLAGS = 0x5B04;    // u32

// Gambit sheets: 0x234ED0 copies the sheet in use into the member's record.
constexpr uint32_t MEMBERS = 40;
constexpr uint32_t MEMBER_BYTES = 0x1C8;
constexpr uint32_t MEMBER_SHEET = 0x90;
constexpr uint32_t SHEETS = 0x5B10;
constexpr uint32_t SHEETS_A_MEMBER = 3;
constexpr uint32_t SHEET_BYTES = 0x34;
constexpr uint32_t SHEET_IN_USE = 0x7370;      // s32 a member

// How a world starts from the image in use while another one runs: the game's load (0x582E93), then its script call 0x50D9A0.
constexpr uintptr_t SCRIPTS_FROM_IMAGE = 0x5843E0;   // VA
constexpr uintptr_t SETTLE_IMAGE = 0x584210;   // VA
constexpr uintptr_t START_WORLD = 0x36FCC0;    // VA
constexpr uintptr_t END_SCRIPTS = 0x26B8E0;    // VA
constexpr uintptr_t FROM_A_SAVE = 0x209AC10;   // VA: u32, 1 keeps the script flags (0x268320)
constexpr uintptr_t STORE_EXPLORED = 0x3C8670; // VA: the explored squares in use go to their own area in the image, also while a jump waits
constexpr uintptr_t MAP_IN_USE = 0x2B45A00;    // VA: u32, bit 0: the end of the area stores them too (0x3C5E50)
// The same from the title, in the order of its load list and of its new game (0x582540, 0x280140, 0x394130).
constexpr uintptr_t START_PARTY = 0x233C10;    // VA
constexpr uintptr_t RESET_MENUS = 0x2CFD10;    // VA
constexpr uintptr_t CLOSE_TITLE = 0x394400;    // VA
constexpr uintptr_t READY_FIELD = 0x268320;    // VA
constexpr uintptr_t GO_TO_AREA = 0x314530;     // VA: queues the area of the image in use
constexpr uintptr_t USE_SETTINGS = 0x2DE050;   // VA
constexpr uintptr_t TO_TITLE = 0x3603E0;       // VA: the main loop starts the game over when no area change runs (0x360120)
constexpr uintptr_t TITLE_KIND = 0x2AEE4D8;    // VA: u8, what the title loads
constexpr uint8_t KIND_SAVE = 2;               // 3 = the Trial Mode, which moves parts of the image
constexpr uintptr_t PARTY_LOAD = 0x2089344;    // VA: u32
constexpr uint32_t PARTY_LOAD_SECOND = 1;      // the party starts on the second set of script variables
constexpr uintptr_t NEXT_AREA = 0x1EED064;     // VA: s32, not below 0 until the field tick takes it
constexpr uintptr_t JUMP_LOCK = 0x2099DA7;     // VA: u8, 1 from the start of an area change until the new area starts (0x25DE5B)

constexpr uintptr_t FILE_TASK = 0x2B40E10;     // VA: u32, not 0 while the game saves, loads or deletes (0x3BB430)
constexpr uintptr_t RESULT = 0x2EAF8E0;        // VA: s32, how the last file call ended
constexpr uint32_t HANDLE_MODE = 4;            // u32: 0 = write
constexpr uint32_t MODE_READ = 1;

}
