// The gambits a member uses. The host's game decides, and a friend's own choice in the Gambits page is a wish.
#pragma once

#include <stdint.h>

#include "online/scene.h"
#include "session/reader.h"

namespace ilc::online {

constexpr uint64_t SHEETS_LOOK_MS = 100;

using set_sheet_fn = uint64_t (*)(uint8_t member, const sheet* rows);   // the page in use, and the rules made from it
set_sheet_fn set_sheet_at(uintptr_t image);

bool sheet_here(session::game_reader& r, uint16_t member, sheet_record* out);
bool same_sheet(const sheet_record& a, const sheet_record& b);

// Host. A later wish for the same member takes the place of one that still waits.
void sheet_wished(uint8_t seat, const sheet_record& wish);
void sheets_grant(session::game_reader& r, set_sheet_fn set);

// Friend, only while the host's world is shown.
using tell_sheet_fn = void (*)(void* self, const record& r);
void sheets_follow(session::game_reader& r, const scene& s, set_sheet_fn set, uint64_t now, tell_sheet_fn tell, void* self);
void sheets_skip();

void sheets_clear();

}
