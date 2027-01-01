// See area_start.h.
#include "online/area_start.h"

#include "input/input_service.h"
#include "input/keyboard.h"
#include "online/online.h"
#include "online/save_facts.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"

namespace ilc::online {
namespace {

namespace sf = save_facts;

constexpr uint32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        const char* a = patch::SITES[r].id;
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == *b) {
            return r;
        }
    }
    return patch::SITE_COUNT;
}

constexpr bool fits(uint32_t row, uintptr_t va)
{
    return row < patch::SITE_COUNT && patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
           patch::SITES[row].rva == va - sf::IMAGE_VA && patch::island::is_call_row(row);
}

constexpr uint32_t WEATHER = find_row("MT-01");
constexpr uint32_t PARTS = find_row("MT-02");
static_assert(fits(WEATHER, sf::WEATHER_ROLL) && fits(PARTS, sf::PARTS_LEFT), "MT-01 and MT-02 are optional CORE call rows");

constexpr uint8_t KEY_LEAVE = 0x1B;     // Esc
constexpr uint32_t ASKED_MOST = 2000;   // up to 16 a frame: whoever holds the area is gone

uintptr_t g_base = sf::IMAGE_VA;
int8_t g_weather = ANY_WEATHER;
volatile uint32_t g_hold = START_FREE;
uint32_t g_asked = 0;      // since the last step

// Co-op thread. 0 = not.
uint64_t g_dark_at = 0;
uint64_t g_down_at = 0;

bool leaves_wait(bool waits, bool down, uint64_t now)
{
    g_dark_at = !waits ? 0 : g_dark_at != 0 ? g_dark_at : now;
    g_down_at = !waits || !down || now - g_dark_at < DARK_MS ? 0 : g_down_at != 0 ? g_down_at : now;
    return g_down_at != 0 && now - g_down_at >= LEAVE_HOLD_MS;
}

int32_t on_weather(patch::ctx*, uint32_t)
{
    if (g_weather != ANY_WEATHER) {
        uint8_t* const image = reinterpret_cast<uint8_t*>(sf::WORKING - sf::IMAGE_VA + g_base);
        image[sf::AT_WEATHER] = static_cast<uint8_t>(g_weather);
        image[sf::AT_KEEP_WEATHER] = 1;
    }
    return patch::RUN_ORIGINAL;
}

int32_t on_parts(patch::ctx*, uint32_t)
{
    return __atomic_load_n(&g_hold, __ATOMIC_ACQUIRE) != START_FREE ? patch::CALL_AROUND : patch::RUN_ORIGINAL;
}

void after_parts(patch::ctx* c, uint32_t)
{
    if (static_cast<uint32_t>(c->rax) != 0 || __atomic_load_n(&g_hold, __ATOMIC_ACQUIRE) == START_FREE) {
        return;
    }
    if (++g_asked > ASKED_MOST) {
        __atomic_store_n(&g_hold, static_cast<uint32_t>(START_FREE), __ATOMIC_RELEASE);
        return;
    }
    c->rax = 1;
    uint32_t loads = START_LOADS;
    __atomic_compare_exchange_n(&g_hold, &loads, START_WAITS, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

}

void area_start_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_weather = ANY_WEATHER;
    patch::set_site_armed(WEATHER, false);
    patch::set_pinned(WEATHER, true);
    patch::set_handler(WEATHER, on_weather);
    let_start_go();
    patch::set_pinned(PARTS, true);
    patch::set_handler(PARTS, on_parts);
    patch::set_after(PARTS, after_parts);
}

void start_with_weather(int8_t slot)
{
    g_weather = slot >= 0 && slot < sf::WEATHERS ? slot : ANY_WEATHER;
    patch::set_site_armed(WEATHER, g_weather != ANY_WEATHER);
}

bool hold_start()
{
    __atomic_store_n(&g_hold, static_cast<uint32_t>(START_LOADS), __ATOMIC_RELEASE);
    patch::set_site_armed(PARTS, true);
    return keep_start_held();
}

bool keep_start_held()
{
    g_asked = 0;
    if (start_held() == START_FREE || !patch::row_open(PARTS)) {
        let_start_go();
        return false;
    }
    return true;
}

void let_start_go()
{
    __atomic_store_n(&g_hold, static_cast<uint32_t>(START_FREE), __ATOMIC_RELEASE);
    patch::set_site_armed(PARTS, false);
}

start_hold start_held() { return static_cast<start_hold>(__atomic_load_n(&g_hold, __ATOMIC_ACQUIRE)); }

void leave_from_wait(uint64_t now)
{
    const bool waits = start_held() == START_WAITS;
    bool down = false;
    if (waits) {
        ilc_seat_input_frame f;
        input::keyboard_api* const keys = input::live_keyboard();
        down = (input::local_frames().latest(1, &f) && (f.flags & ILC_FRAMEF_CONNECTED) != 0 && (f.held & ilc_pad_bit(ILC_PAD_B)) != 0) ||
               (keys != nullptr && keys->focused() && keys->down(KEY_LEAVE));
    }
    if (leaves_wait(waits, down, now)) {
        g_down_at = 0;
        ilc_online_command c = {};
        c.action = ILC_ONLINE_CLOSE;
        request(c, false);
    }
}

bool test_leave_from_wait(bool waits, bool down, uint64_t now) { return leaves_wait(waits, down, now); }

uint32_t test_files_left(uint32_t left)
{
    patch::ctx c = {};
    c.rax = left;
    if (on_parts(&c, 0) == patch::CALL_AROUND) {
        after_parts(&c, 0);
    }
    return static_cast<uint32_t>(c.rax);
}

}
