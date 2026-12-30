#include "online/leave.h"

namespace ilc::online {
namespace {

struct wait_at_exit {
    uint32_t here;
    uint32_t of;
    uint32_t gone_ms;
    uint64_t at;             // 0 = nobody waits
    bool open;               // until the last one steps out
};
wait_at_exit g_wait_here;

}

bool may_leave(uint32_t here, uint32_t of, uint64_t now)
{
    wait_at_exit& w = g_wait_here;
    if (here == 0) {
        w = {};
        return true;
    }
    if (w.open || here >= of) {
        w = {here, of, 0, 0, true};
        return true;
    }
    const uint64_t passed = w.at != 0 && now > w.at ? now - w.at : 0;
    w.gone_ms += static_cast<uint32_t>(passed < LEAVE_TICK_MS ? passed : LEAVE_TICK_MS);
    w.here = here;
    w.of = of;
    w.at = now;
    w.open = w.gone_ms >= LEAVE_MS;
    return w.open;
}

leave_record leaving()
{
    const wait_at_exit& w = g_wait_here;
    if (w.at == 0 || w.open) {
        return {};
    }
    const uint32_t left = LEAVE_MS - w.gone_ms;
    return {static_cast<uint8_t>(w.here), static_cast<uint8_t>(w.of), static_cast<uint8_t>((left + 999) / 1000)};
}

void leave_clear()
{
    g_wait_here = {};
}

}
