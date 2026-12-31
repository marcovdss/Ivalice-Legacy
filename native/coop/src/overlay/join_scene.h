// The host's question "<name> wants to join" at the top centre: the hold that lets them in, the hold that does not.
#pragma once

#include "online/join_prompt.h"
#include "overlay/batch.h"

namespace ilc::overlay {

void join_question(batch& b, const online::prompt_view& v, bool boss_gauge);

}
