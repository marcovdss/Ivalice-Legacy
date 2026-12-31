// Broken, Sunder, chains, finishers and Proficiency words: the host's scripts know them, a friend's screen shows them. Game thread only.
#pragma once

#include <stdint.h>

#include "online/scene.h"

namespace ilc::online {

// The host's, each push of the scripts once. False: nothing to tell.
bool marks_tell(uint64_t now, marks_record* out);
void marks_again();
// Friend, after mirror_step. Each record once.
void marks_show(const scene& s, uint64_t now);
void marks_skip(const scene& s);

}
