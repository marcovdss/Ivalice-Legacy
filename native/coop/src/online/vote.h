// Online, the speed button asks everybody: more than half of the players have to press it too. Back to normal needs no vote.
// Also turns the field map over the screen off, online or not.
#pragma once

#include <stdint.h>

#include "online/stream.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t VOTE_MS = 15000;
constexpr uint64_t LATE_YES_MS = 2000;   // a yes that comes after the vote has passed does not end the speed
constexpr uint32_t VOTERS = 4;

// What a press asks for: a mode of pace.h, or this.
constexpr uint8_t PACE_TOGGLE = 3;
constexpr uint8_t NO_PRESS = 0xFF;

struct vote_state {
    uint8_t pace;            // asked for, 0 = no vote runs
    uint8_t agreed;          // everybody plays in this mode
    uint8_t set;             // the game was given this one
    uint32_t yes[VOTERS];    // who, 0 = free place
    uint64_t until;
    uint64_t agreed_at;
};

// `who` is not 0. `setting`: the mode a toggle means, `players`: everybody here, this one too.
void vote_press(vote_state& v, uint32_t who, uint8_t press, uint8_t setting, uint32_t players, uint64_t now);
// `who`: the players here. Somebody who left has no voice any more.
void vote_step(vote_state& v, const uint32_t* who, uint32_t players, uint64_t now);
// The mode for a game that runs in `here` now. A scene or a load may have ended the speed.
uint8_t vote_pace(vote_state& v, uint8_t here);
vote_record vote_told(const vote_state& v, uint32_t players);

struct vote_view {
    uint8_t pace;            // 0 = nothing to show
    uint8_t yes;
    uint8_t needed;
    uint8_t voted;           // this player has
    uint8_t keys;            // no controller
};

void vote_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// At boot: L3 opens no map over the field from now on.
void field_map_off();
// Game thread. `on`: the button asks instead of changing the speed.
void vote_listen(bool on);
// Game thread: the press since the last call, or NO_PRESS.
uint8_t vote_button();
// The mode the setting of this game stands for.
uint8_t pace_setting(session::game_reader& r);
// The game's own picture for a mode above 0.
void pace_notice(uint8_t mode);
// Whether a press in a game that runs in `pace` is a yes, and not the way back to normal.
constexpr bool is_a_yes(uint8_t press, uint8_t pace) { return press != 0 && press <= PACE_TOGGLE && (pace == 0 || press != PACE_TOGGLE); }
// Game thread: what the screen shows. `pressed`: this player just said yes.
void vote_show(const vote_record& v, bool pressed, uint64_t now);
// Co-op thread.
void vote_looks_for_pad();
// Any thread. False = nothing to draw.
bool vote_shown(vote_view* out);

uint8_t* test_vote_press();

}
