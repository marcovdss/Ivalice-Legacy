// What the host's game shows over its units: each hit with its outcome and numbers, as the battle log's hooks see them.
#pragma once

#include "online/stream.h"

namespace ilc::online {

using hit_fn = void (*)(void* self, const hit_record& h);

// Any thread. Off forgets what was noted.
void hits_listen(bool on);
// Game thread: every hit that is over, once, in order.
void hits_take(hit_fn each, void* self);

}
