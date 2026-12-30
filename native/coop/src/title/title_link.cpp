// See title_link.h.
#include "title/title_link.h"

#include "online/online.h"
#include "runtime/log.h"
#include "session/session.h"

namespace ilc::title::link {
namespace {

enum wish : uint32_t { NOTHING = 0, HOST = 1 };
volatile uint32_t g_wish = NOTHING;
volatile uint32_t g_same_network = 0;

bool change(uint32_t from, uint32_t to)
{
    return __atomic_compare_exchange_n(&g_wish, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

int32_t ask(uint32_t action)
{
    ilc_online_command c = {};
    c.action = static_cast<uint8_t>(action);
    const uint32_t route = __atomic_load_n(&g_same_network, __ATOMIC_ACQUIRE) != 0 ? ILC_ONLINE_ROUTE_LAN : ILC_ONLINE_ROUTE_STEAM;
    c.route = static_cast<uint8_t>(action == ILC_ONLINE_CLOSE ? static_cast<uint32_t>(ILC_ONLINE_ROUTE_NONE) : route);
    return ilc::online::request(c, false);
}

}

void configure_from_settings(const ilc_settings& s)
{
    __atomic_store_n(&g_same_network, static_cast<uint32_t>(s.same_network), __ATOMIC_RELEASE);
}

void step()
{
    session::session_record s;
    if (__atomic_load_n(&g_wish, __ATOMIC_ACQUIRE) == HOST && session::read(&s) && s.phase == session::PHASE_FIELD) {
        const int32_t result = ask(ILC_ONLINE_HOST);
        if (result != ILC_E_BUSY && change(HOST, NOTHING)) {
            log::post(result == 0 ? log::INFO : log::WARNING, result == 0 ? "title: the save is loaded, opening the game to friends"
                                                                         : "title: co-op is off, the game stays closed to friends");
        }
    }
}

void host_after_load()
{
    __atomic_store_n(&g_wish, static_cast<uint32_t>(HOST), __ATOMIC_RELEASE);
}

bool forget_host()
{
    return change(HOST, NOTHING);
}

uint32_t test_wish()
{
    return __atomic_load_n(&g_wish, __ATOMIC_ACQUIRE);
}

}
