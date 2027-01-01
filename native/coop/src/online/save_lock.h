// Keeps this player's own save files as they are while another host's world is in memory. The game goes through its save and
// believes it, but writes, side files, deletes and autosaves do not happen. Unlocked, the game's own code runs untouched.
#pragma once

#include <stdint.h>

namespace ilc::online {

void save_lock_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// False while the game saves, loads or deletes a file, or when another mod owns one of the points: then nothing is locked and the
// host's world must not be loaded.
bool save_lock();
// Only when this player's own save, or a new game, has replaced the host's world. False, and still locked, while a file task runs.
bool save_unlock();
bool save_locked();

// Host: called where the game would save for a change of area, with the number of the next one. The save goes on as ever.
using exit_fn = void (*)(uint32_t location);
void watch_exits(exit_fn seen);   // game thread; nullptr stops it
void test_exit(uint32_t location);

}
