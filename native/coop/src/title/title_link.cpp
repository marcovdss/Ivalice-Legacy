// See title_link.h.
#include "title/title_link.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "online/online.h"
#include "online/text.h"
#include "runtime/log.h"
#include "session/session.h"

namespace ilc::title::link {
namespace {

enum wish : uint32_t {
    NOTHING = 0,
    HOST = 1,      // a save loads first
    JOIN = 2,      // not asked for yet
    JOINING = 3,
    STOP = 4,
    SAID = 5,      // the session is over, its last sentence stands
};
volatile uint32_t g_wish = NOTHING;
volatile uint32_t g_same_network = 0;

SRWLOCK g_lock = SRWLOCK_INIT;
char g_text[ILC_ONLINE_TEXT_MAX];   // under g_lock

// Co-op thread.
uint32_t g_notice = 0;     // the last one before this session
bool g_opened = false;

uint32_t now_wished()
{
    return __atomic_load_n(&g_wish, __ATOMIC_ACQUIRE);
}

void wish_for(uint32_t what)
{
    __atomic_store_n(&g_wish, what, __ATOMIC_RELEASE);
}

bool change(uint32_t from, uint32_t to)
{
    return __atomic_compare_exchange_n(&g_wish, &from, to, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

void show(const char* text)
{
    AcquireSRWLockExclusive(&g_lock);
    memset(g_text, 0, sizeof(g_text));
    memcpy(g_text, text, strnlen(text, sizeof(g_text) - 1));
    ReleaseSRWLockExclusive(&g_lock);
}

int32_t ask(uint32_t action)
{
    ilc_online_command c = {};
    c.action = static_cast<uint8_t>(action);
    const uint32_t route = __atomic_load_n(&g_same_network, __ATOMIC_ACQUIRE) != 0 ? ILC_ONLINE_ROUTE_LAN : ILC_ONLINE_ROUTE_STEAM;
    c.route = static_cast<uint8_t>(action == ILC_ONLINE_CLOSE ? static_cast<uint32_t>(ILC_ONLINE_ROUTE_NONE) : route);
    return ilc::online::request(c, false);
}

void host_in_the_field()
{
    session::session_record s;
    if (!session::read(&s) || s.phase != session::PHASE_FIELD) {
        return;
    }
    const int32_t result = ask(ILC_ONLINE_HOST);
    if (result != ILC_E_BUSY && change(HOST, NOTHING)) {
        log::post(result == 0 ? log::INFO : log::WARNING, result == 0 ? "title: the save is loaded, opening the game to friends"
                                                                     : "title: co-op is off, the game stays closed to friends");
    }
}

void start_joining()
{
    static ilc_online v;
    ilc::online::get(&v);
    if (v.state != ILC_ONLINE_STATE_OFF) {
        ask(ILC_ONLINE_CLOSE);   // hosting goes on when a player quits to the title
        return;
    }
    g_notice = v.notice;
    g_opened = false;
    show(ilc::online::state_sentence(ILC_ONLINE_STATE_FINDING));
    const int32_t result = ask(ILC_ONLINE_CONNECT);
    if (result == 0) {
        change(JOIN, JOINING);
    } else if (result != ILC_E_BUSY) {
        show(ilc::online::sentence(ILC_ONLINE_REASON_COOP_OFF));
        change(JOIN, SAID);
    }
}

void follow_session()
{
    static ilc_online v;
    ilc::online::get(&v);
    const char* const text = reinterpret_cast<const char*>(v.text);
    const bool off = v.state == ILC_ONLINE_STATE_OFF;
    g_opened = g_opened || !off;
    if (off && (g_opened || v.notice != g_notice)) {
        show(text);
        change(JOINING, SAID);
    } else if (!off) {
        show(text[0] != '\0' ? text : ilc::online::state_sentence(v.state));
    }
}

}

void configure_from_settings(const ilc_settings& s)
{
    __atomic_store_n(&g_same_network, static_cast<uint32_t>(s.same_network), __ATOMIC_RELEASE);
}

void step()
{
    switch (now_wished()) {
    case HOST: return host_in_the_field();
    case JOIN: return start_joining();
    case JOINING: return follow_session();
    case STOP:
        if (ask(ILC_ONLINE_CLOSE) != ILC_E_BUSY) {
            change(STOP, NOTHING);
        }
        return;
    default: return;
    }
}

void host_after_load()
{
    wish_for(HOST);
}

bool forget_host()
{
    return change(HOST, NOTHING);
}

void join()
{
    change(NOTHING, JOIN);
}

void stop_joining()
{
    if (joining()) {
        wish_for(STOP);
    }
}

bool joining()
{
    const uint32_t w = now_wished();
    return w == JOIN || w == JOINING;
}

bool join_said()
{
    return joining() || now_wished() == SAID;
}

void clear_join()
{
    change(SAID, NOTHING);
}

void sentence(char (&out)[ILC_ONLINE_TEXT_MAX])
{
    memset(out, 0, sizeof(out));
    if (join_said()) {
        AcquireSRWLockExclusive(&g_lock);
        memcpy(out, g_text, sizeof(out));
        ReleaseSRWLockExclusive(&g_lock);
    }
}

uint32_t test_wish()
{
    return now_wished();
}

}
