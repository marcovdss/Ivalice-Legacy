// Host Game and Join Game: what the player asked for on the title, done by the co-op thread once it can be.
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
void join();
void stop_joining();
bool joining();           // from join() until the session ends or is stopped
bool join_said();         // joining, or its last sentence still stands
void clear_join();        // the last sentence goes; a session stays

// Render thread. Empty when there is nothing to say.
void sentence(char (&out)[ILC_ONLINE_TEXT_MAX]);

uint32_t test_wish();

}
