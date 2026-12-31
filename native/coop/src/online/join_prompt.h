// The host's quick answer to a friend who asks to join: Right on the D-pad or Y held lets them in, Left or N sends them away.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::online {

constexpr uint64_t ANSWER_HOLD_MS = 1000;
constexpr uint64_t ANSWER_WAIT_MS = 3000;    // an answer that changed nothing by then: the question comes back

struct prompt_in {
    uint32_t peer;       // 0 = nobody asks
    uint8_t open;        // in the field, no menu, our HUD on screen
    uint8_t yes;         // held now
    uint8_t no;
    uint8_t reserved;
};

struct prompt_state {
    uint32_t peer;
    uint8_t armed;       // neither was held once since the question came up
    uint8_t side;        // 0 none, 1 yes, 2 no
    uint8_t owns;        // Left and Right are the question's, until both are let go
    uint8_t reserved;
    uint64_t since;      // the hold began
    uint64_t answered;   // 0 = not yet
};

struct prompt_out {
    float yes;           // 0..1 of the way there
    float no;
    uint8_t shown;
    uint8_t answer;      // 0 none, 1 yes, 2 no
    uint8_t reserved[2];
};

prompt_out prompt_step(prompt_state& s, const prompt_in& in, uint64_t now);

struct prompt_view {
    uint64_t at;         // module clock, 0 = nothing to show
    float yes;
    float no;
    uint8_t keys;        // keycaps instead of the D-pad
    uint8_t name[ILC_ONLINE_NAME_MAX];
};
constexpr uint64_t PROMPT_STALE_MS = 250;

// Co-op thread, after the firewall's step.
void ask_on_screen(uint64_t now);
// Any thread. False = nothing to draw.
bool prompt_shown(prompt_view* out, uint64_t now);
// Co-op thread: player 1's Left and Right are the question's.
bool prompt_owns_dpad();

}
