// The Windows clipboard, for party codes only. Another program can hold it, or answer late with its text, so each
// errand runs on a thread of its own; the game thread asks how it went.
#pragma once

#include <stdint.h>

#include "online/party_code.h"

namespace ilc::online::clipboard {

enum outcome : uint32_t { IDLE = 0, RUNNING = 1, DONE = 2, HELD = 3, NOT_A_CODE = 4 };

constexpr uint32_t TRIES = 20;
constexpr uint32_t TRY_EVERY_MS = 50;

// One errand at a time, one caller. False: one still runs, or Windows gave no thread.
bool copy(const party_code& code);
bool paste();

// The end of an errand is told once; DONE after paste() fills `out`.
outcome finish(party_code* out);
// A running errand touches the clipboard no more, unless Windows is already waiting for the other program.
void give_up();
bool busy();

}
