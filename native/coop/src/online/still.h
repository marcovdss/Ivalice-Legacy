// The host's world stands still in menus, shops, talk, scenes and while an area loads. A friend waits with it only in the last two.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t STILL_TOLD_MS = 500;   // a shorter stop needs no explanation

// `phase` is the session's. The host's own battle menu stops nothing unless the game took a pause for it.
still_why why_still(session::game_reader& r, uint8_t phase);
// A friend cannot go on meanwhile.
bool still_holds(uint8_t why);
constexpr uint8_t STILL_AHEAD = 0x40;     // the host is in the next area, which opens with a scene; never sent
// Goes after the host's name. nullptr when there is nothing to say.
const char* about_still(uint8_t why);

}
