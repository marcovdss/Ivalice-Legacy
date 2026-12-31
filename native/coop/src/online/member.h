// What a member has grown into: level, base values, EXP, LP, licences and jobs. The host's game decides.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

struct member_calls {
    void (*level_up)(uintptr_t record, int32_t level, uint64_t quiet);   // with the line, the mark and the sound
    uint64_t (*count_again)(uintptr_t record, uint32_t what);
};
member_calls member_calls_at(uintptr_t image);

// 0: this member has no record of the party's kind.
uintptr_t member_record_at(session::game_reader& r, uint16_t member);
bool member_here(session::game_reader& r, uint16_t member, member_record* out);

// Friend, only while the host's world is shown. Before the values of UNIT, which have the last word on HP and MP.
void member_follow(session::game_reader& r, const scene& s, const member_calls& c);
void member_skip();

}
