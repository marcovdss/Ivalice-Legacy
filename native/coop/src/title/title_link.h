// Host Game: what the player asked for on the title, done by the co-op thread once it can be.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::title::link {

// Co-op thread.
void configure_from_settings(const ilc_settings& s);   // same_network
void step();

// Game thread.
void host_after_load();   // opens the game to friends as soon as the loaded save stands in the field
bool forget_host();       // the load list closed without a game; true when it was open for hosting

uint32_t test_wish();

}
