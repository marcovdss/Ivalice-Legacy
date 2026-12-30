#include "online/net_module.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace ilc::online {
namespace {

// The module exports no sizes: the ABI number stands for this layout.
static_assert(ILN_ABI == 3u && sizeof(iln_event) == 264 && sizeof(iln_peer_status) == 92 && sizeof(iln_status_info) == 408,
              "iln.h changed: check every use, then this number");

SRWLOCK g_lock = SRWLOCK_INIT;
net_calls g_calls;
bool g_found = false;

template <typename Fn>
bool take(HMODULE module, const char* name, Fn* out)
{
    *out = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(module, name)));
    return *out != nullptr;
}

const net_calls* find()
{
    if (g_found) {
        return &g_calls;
    }
    const HMODULE module = GetModuleHandleW(L"ivalice-legacy-net.dll");
    net_calls c = {};
    if (module == nullptr || !take(module, "iln_abi", &c.abi) || c.abi() != ILN_ABI) {
        return nullptr;
    }
    g_found = take(module, "iln_host", &c.host) && take(module, "iln_connect", &c.connect) && take(module, "iln_close", &c.close) &&
              take(module, "iln_poll", &c.poll) && take(module, "iln_answer", &c.answer) && take(module, "iln_rights", &c.rights) &&
              take(module, "iln_kick", &c.kick) && take(module, "iln_send", &c.send) &&
              take(module, "iln_status", &c.status) && take(module, "iln_own_name", &c.own_name);
    if (!g_found) {
        return nullptr;
    }
    g_calls = c;
    return &g_calls;
}

}

const net_calls* find_net()
{
    AcquireSRWLockExclusive(&g_lock);
    const net_calls* const found = find();
    ReleaseSRWLockExclusive(&g_lock);
    return found;
}

}
