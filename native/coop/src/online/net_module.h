// The network module, found once the loader has mapped it. Never loaded from here: the import list stays network-free.
#pragma once

#include <stdint.h>

#include "../../../net/include/iln.h"

namespace ilc::online {

struct net_calls {
    uint32_t (*abi)();
    int32_t (*host)(uint32_t route, const char* password, const char* name, const char* build_id);
    int32_t (*connect)(uint32_t route, const char* password, const char* name, const char* build_id, const char* address);
    void (*close)();
    int32_t (*poll)(iln_event* events, uint32_t max);
    int32_t (*answer)(uint32_t peer, uint32_t accept, uint32_t rights);
    int32_t (*rights)(uint32_t peer, uint32_t rights);
    int32_t (*kick)(uint32_t peer);
    int32_t (*send)(uint32_t peer, uint32_t stream, const void* bytes, uint32_t len, uint32_t reliable);
    int32_t (*status)(iln_status_info* info);
    int32_t (*own_name)(char* out, uint32_t size);
};

// nullptr when the DLL is absent, lacks a function or has another ABI; looked up again on the next call.
const net_calls* find_net();

}
