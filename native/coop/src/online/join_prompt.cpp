#include "online/join_prompt.h"

#include <string.h>
#include <windows.h>

#include "firewall/firewall.h"
#include "input/input_service.h"
#include "input/keyboard.h"
#include "online/online.h"

namespace ilc::online {

namespace {

constexpr uint8_t KEY_YES = 'Y';
constexpr uint8_t KEY_NO = 'N';

SRWLOCK g_lock = SRWLOCK_INIT;    // guards g_view
prompt_view g_view;
prompt_state g_state;             // co-op thread

void show(const prompt_view& v)
{
    AcquireSRWLockExclusive(&g_lock);
    g_view = v;
    ReleaseSRWLockExclusive(&g_lock);
}

float part(uint64_t since, uint64_t now)
{
    const uint64_t held = now > since ? now - since : 0;
    return held >= ANSWER_HOLD_MS ? 1.0f : static_cast<float>(held) / static_cast<float>(ANSWER_HOLD_MS);
}

prompt_out step(prompt_state& s, const prompt_in& in, uint64_t now)
{
    prompt_out out = {};
    if (in.peer != s.peer) {
        const uint8_t owns = s.owns;
        s = {};
        s.peer = in.peer;
        s.owns = owns;
    }
    if (in.peer == 0 || in.open == 0) {
        s.armed = 0;
        s.side = 0;
        return out;
    }
    if (s.answered != 0) {
        if (now - s.answered < ANSWER_WAIT_MS) {
            return out;
        }
        s.answered = 0;
        s.armed = 0;
    }
    out.shown = 1;
    if (in.yes == 0 && in.no == 0) {
        s.armed = 1;
    }
    const uint8_t side = s.armed == 0 || in.yes == in.no ? 0 : (in.yes != 0 ? 1 : 2);
    if (side != s.side) {
        s.side = side;
        s.since = now;
    }
    if (side == 0) {
        return out;
    }
    const float held = part(s.since, now);
    (side == 1 ? out.yes : out.no) = held;
    if (held >= 1.0f) {
        s.answered = now != 0 ? now : 1;
        s.armed = 0;
        s.side = 0;
        out.answer = side;
        out.shown = 0;
    }
    return out;
}

}

prompt_out prompt_step(prompt_state& s, const prompt_in& in, uint64_t now)
{
    const prompt_out out = step(s, in, now);
    s.owns = out.shown != 0 || (s.owns != 0 && (in.yes != 0 || in.no != 0)) ? 1 : 0;
    return out;
}

void ask_on_screen(uint64_t now)
{
    prompt_in in = {};
    prompt_view v = {};
    in.peer = first_asker(v.name);
    bool pad = false;
    if (in.peer != 0 || g_state.owns != 0) {
        in.open = firewall::p1_dpad_free() ? 1 : 0;
        ilc_seat_input_frame f;
        uint32_t held = 0;
        if (input::local_frames().latest(1, &f) && (f.flags & ILC_FRAMEF_CONNECTED) != 0) {
            pad = true;
            held = f.held & ~f.absorbed;
        }
        input::keyboard_api* const keys = input::live_keyboard();
        const bool typing = keys != nullptr && keys->focused();
        in.yes = (held & ilc_pad_bit(ILC_PAD_DPAD_RIGHT)) != 0 || (typing && keys->down(KEY_YES)) ? 1 : 0;
        in.no = (held & ilc_pad_bit(ILC_PAD_DPAD_LEFT)) != 0 || (typing && keys->down(KEY_NO)) ? 1 : 0;
    }
    const prompt_out out = prompt_step(g_state, in, now);
    if (out.answer != 0) {
        ilc_online_command c = {};
        c.action = ILC_ONLINE_ANSWER;
        c.peer = in.peer;
        c.accept = out.answer == 1 ? 1 : 0;
        c.rights = ILC_ONLINE_RIGHT_PLAY;
        request(c, false);
    }
    if (out.shown == 0) {
        v = {};
    } else {
        v.at = now != 0 ? now : 1;
        v.yes = out.yes;
        v.no = out.no;
        v.keys = pad ? 0 : 1;
    }
    show(v);
}

bool prompt_shown(prompt_view* out, uint64_t now)
{
    AcquireSRWLockShared(&g_lock);
    *out = g_view;
    ReleaseSRWLockShared(&g_lock);
    return out->at != 0 && (now >= out->at ? now - out->at : out->at - now) <= PROMPT_STALE_MS;
}

bool prompt_owns_dpad()
{
    return g_state.owns != 0;
}

}
