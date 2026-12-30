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

constexpr uintptr_t RESULT = 0x2EAF8E0;        // VA: s32, how the last file call ended
constexpr uint32_t HANDLE_MODE = 4;            // u32: 0 = write
constexpr uint32_t MODE_READ = 1;

}
