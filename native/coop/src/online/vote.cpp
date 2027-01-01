// See vote.h.
#include "online/vote.h"

#include <string.h>

#include "input/input_service.h"
#include "online/pace.h"
#include "patch/patch_engine.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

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

constexpr uint32_t MAP = find_row("MP-01");
constexpr uint32_t BUTTON = find_row("SP-01");
constexpr uint32_t KEY = find_row("SP-02");
constexpr bool optional_core(uint32_t row)
{
    return row < patch::SITE_COUNT && patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0;
}
static_assert(optional_core(MAP) && optional_core(BUTTON) && optional_core(KEY), "optional CORE rows");

constexpr uint64_t MAP_RETURNS = 0x2501DA;      // VA: a bare ret
constexpr uint64_t BUTTON_RETURNS = 0x23B256;   // VA: a bare ret
constexpr uint64_t PAD_RELEASED = 0x2AD9E10;    // VA: u32
constexpr uint32_t SPEED_BUTTON = 1u << 10;
constexpr uint64_t SETTINGS = 0x215E6E0;        // VA: pointer
constexpr uint32_t SETTING_SHIFT = 23;          // of the u32 at +4: 0 = x2, 1 = x4
constexpr uint64_t NOTICE = 0x182FB0;           // VA: (u32 mode)
constexpr uint64_t PRESS_BEFORE_MS = 2000;      // the vote a press began comes back from the host within this

uintptr_t g_base = 0;
bool g_listens = false;
bool g_map_off = false;
uint8_t g_press = NO_PRESS;
uint8_t g_shown_pace = 0;
bool g_voted = false;
uint64_t g_pressed_at = 0;
volatile uint32_t g_view = 0;    // pace, yes, needed, voted: a byte each
volatile uint32_t g_keys = 0;

uintptr_t at(uint64_t va)
{
    return g_base + static_cast<uintptr_t>(va - session::facts::IMAGE_VA);
}

int32_t on_map(patch::ctx* c, uint32_t)
{
    if (!g_map_off) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 0;
    c->resume = at(MAP_RETURNS);
    return patch::RESUME;
}

// Called every frame the button is down or has just been let go. A press counts when it ends, as in the game.
int32_t on_button(patch::ctx* c, uint32_t)
{
    if (!g_listens) {
        return patch::RUN_ORIGINAL;
    }
    if ((*reinterpret_cast<const volatile uint32_t*>(at(PAD_RELEASED)) & SPEED_BUTTON) != 0) {
        g_press = PACE_TOGGLE;
    }
    c->resume = at(BUTTON_RETURNS);
    return patch::RESUME;
}

// ecx = 1, 2 or 4.
int32_t on_key(patch::ctx* c, uint32_t)
{
    if (!g_listens) {
        return patch::RUN_ORIGINAL;
    }
    const uint32_t times = static_cast<uint32_t>(c->rcx);
    g_press = times == 4 ? 2 : times == 2 ? 1 : 0;
    c->resume = at(BUTTON_RETURNS);
    return patch::RESUME;
}

uint32_t voices(const vote_state& v)
{
    uint32_t n = 0;
    for (const uint32_t who : v.yes) {
        n += who != 0 ? 1 : 0;
    }
    return n;
}

void close(vote_state& v)
{
    v.pace = 0;
    v.until = 0;
    memset(v.yes, 0, sizeof(v.yes));
}

void count(vote_state& v, uint32_t players, uint64_t now)
{
    if (v.pace != 0 && voices(v) > players / 2) {
        v.agreed = v.pace;
        v.agreed_at = now;
        close(v);
    }
}

}

void vote_press(vote_state& v, uint32_t who, uint8_t press, uint8_t setting, uint32_t players, uint64_t now)
{
    if (press > PACE_TOGGLE) {
        return;
    }
    if (v.agreed != 0 && press != 0 && now - v.agreed_at < LATE_YES_MS) {
        return;
    }
    if (v.agreed != 0 && (press == 0 || press == PACE_TOGGLE)) {
        v.agreed = 0;
        close(v);
        return;
    }
    if (press == 0) {
        return;
    }
    if (v.pace == 0) {
        const uint8_t wanted = press == PACE_TOGGLE ? setting : press;
        if (wanted == 0 || wanted >= PACE_MODES || wanted == v.agreed) {
            return;
        }
        v.pace = wanted;
        v.until = now + VOTE_MS;
    }
    uint32_t* place = nullptr;
    for (uint32_t& y : v.yes) {
        if (y == who) {
            return;
        }
        place = place == nullptr && y == 0 ? &y : place;
    }
    if (place != nullptr) {
        *place = who;
    }
    count(v, players, now);
}

void vote_step(vote_state& v, const uint32_t* who, uint32_t players, uint64_t now)
{
    if (v.pace == 0) {
        return;
    }
    for (uint32_t& y : v.yes) {
        bool here = false;
        for (uint32_t i = 0; i < players; ++i) {
            here = here || who[i] == y;
        }
        y = here ? y : 0;
    }
    if (now >= v.until || voices(v) == 0) {
        close(v);
        return;
    }
    count(v, players, now);
}

uint8_t vote_pace(vote_state& v, uint8_t here)
{
    if (here < v.set && v.agreed == v.set) {
        v.agreed = here;
    }
    v.set = v.agreed;
    return v.set;
}

vote_record vote_told(const vote_state& v, uint32_t players)
{
    if (v.pace == 0) {
        return {};
    }
    return {v.pace, static_cast<uint8_t>(voices(v)), static_cast<uint8_t>(players / 2 + 1)};
}

void vote_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_map_off = false;
    const struct {
        uint32_t row;
        patch::handler_fn fn;
    } hooks[] = {{MAP, on_map}, {BUTTON, on_button}, {KEY, on_key}};
    for (const auto& h : hooks) {
        patch::set_site_armed(h.row, false);
        patch::set_pinned(h.row, true);
        patch::set_handler(h.row, h.fn);
    }
}

void field_map_off()
{
    g_map_off = true;
    patch::set_site_armed(MAP, true);
}

void vote_listen(bool on)
{
    if (on == g_listens) {
        return;
    }
    g_press = NO_PRESS;
    g_listens = on;
    patch::set_site_armed(BUTTON, on);
    patch::set_site_armed(KEY, on);
}

uint8_t vote_button()
{
    const uint8_t press = g_press;
    g_press = NO_PRESS;
    return press;
}

uint8_t pace_setting(session::game_reader& r)
{
    uintptr_t settings = 0;
    uint32_t word = 0;
    if (!r.ptr(r.global(SETTINGS), &settings) || settings == 0 || !r.u32(settings + 4, &word)) {
        return 1;
    }
    return (word >> SETTING_SHIFT & 0xF) == 1 ? 2 : 1;
}

void pace_notice(uint8_t mode)
{
    if (g_base != 0 && mode != 0 && mode < PACE_MODES) {
        reinterpret_cast<void (*)(uint32_t)>(at(NOTICE))(mode);
    }
}

void vote_show(const vote_record& v, bool pressed, uint64_t now)
{
    g_pressed_at = pressed ? now : g_pressed_at;
    if (v.pace == 0) {
        g_voted = false;
    } else if (g_shown_pace == 0) {
        g_voted = g_pressed_at != 0 && now - g_pressed_at < PRESS_BEFORE_MS;
    }
    g_voted = g_voted || (pressed && v.pace != 0);
    g_shown_pace = v.pace;
    const uint32_t word = v.pace == 0 ? 0 : uint32_t{v.pace} | uint32_t{v.yes} << 8 | uint32_t{v.needed} << 16 | (g_voted ? 1u << 24 : 0u);
    __atomic_store_n(&g_view, word, __ATOMIC_RELEASE);
}

void vote_looks_for_pad()
{
    if (__atomic_load_n(&g_view, __ATOMIC_ACQUIRE) != 0) {
        ilc_seat_input_frame f;
        const bool pad = input::local_frames().latest(1, &f) && (f.flags & ILC_FRAMEF_CONNECTED) != 0;
        __atomic_store_n(&g_keys, pad ? 0u : 1u, __ATOMIC_RELEASE);
    }
}

uint8_t* test_vote_press() { return &g_press; }

bool vote_shown(vote_view* out)
{
    const uint32_t word = __atomic_load_n(&g_view, __ATOMIC_ACQUIRE);
    *out = {static_cast<uint8_t>(word), static_cast<uint8_t>(word >> 8), static_cast<uint8_t>(word >> 16), static_cast<uint8_t>(word >> 24 & 1),
            static_cast<uint8_t>(__atomic_load_n(&g_keys, __ATOMIC_ACQUIRE))};
    return word != 0;
}

}
