// Main menu backdrop (see backdrop.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/backdrop.h"

#include "online/page_world.h"
#include "overlay/backdrop_pack.h"
#include "overlay/backdrop_scene.h"
#include "overlay/batch.h"
#include "overlay/map_build.h"
#include "overlay/gpu.h"
#include "overlay/overlay.h"
#include "patch/patch_engine.h"
#include "patch/site_table.h"
#include "runtime/diag.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "runtime/tick.h"

namespace ilc::overlay::backdrop {
namespace {

namespace bf = facts;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (same_id(patch::SITES[row].id, id)) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr const char* PIN_IDS[] = {"BD-01", "BD-02", "BD-03", "BD-04", "BD-06", "BD-08",
                                   "BD-09", "BD-V1", "BD-V2", "BD-V4", "BD-V5", "BD-V7"};
constexpr uint32_t PINS = sizeof(PIN_IDS) / sizeof(PIN_IDS[0]);
constexpr uint64_t PIN_VA[PINS] = {bf::COPY_BUFFER, bf::RT_ACQUIRE, bf::RT_RELEASE, bf::SCENE_COLOUR, bf::RENDERER,
                                   bf::RENDER_W, bf::RENDER_H, 0x1F2A20, 0x1EE8E0, 0x622010, 0x1EE040,
                                   bf::RT_CREATE};
constexpr bool pins_listed()
{
    for (uint32_t k = 0; k < PINS; ++k) {
        const int32_t row = find_row(PIN_IDS[k]);
        if (row < 0 || patch::SITES[row].kind != ILC_SITE_KIND_VERIFY || patch::SITES[row].policy != ILC_SITE_POLICY_INFO ||
            patch::SITES[row].rva != PIN_VA[k] - bf::PINNED_BASE) {
            return false;
        }
    }
    return true;
}
static_assert(pins_listed(), "BD-01..BD-09 and BD-V1..BD-V7: INFO rows at the backdrop's call targets and pins");
constexpr uint32_t PIN_BYTES_MAX = 48;
constexpr uint64_t PIN_RECHECK_MS = 5000;

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile uint32_t g_choice = ILC_MENU_BACKDROP_BLACK;
volatile uint32_t g_focus = ILC_MENU_FOCUS_SHARP;
volatile int32_t g_force_pins = -1;
volatile uint32_t g_pins = 0;          // 0 unknown, 1 stock, 2 off
uint64_t g_pins_ms = 0;
volatile int32_t g_pin_row = -1;
const game_api* volatile g_test_api = nullptr;
game_api g_game_api = {};
volatile uint32_t g_api_built = 0;
volatile int32_t g_test_result = -1;
volatile int64_t g_force_location = -1;

// The slot: written by the game thread under g_seq (odd while written), read by the render thread.
volatile uint32_t g_seq = 0;
volatile uint32_t g_state = SLOT_NONE;
volatile uint64_t g_handle = 0;
volatile uint32_t g_gen = 0;
// Render thread.
volatile uint32_t g_frames = 0;        // OV-01 calls
volatile uint32_t g_busy = 0;          // render() uses the handle
volatile uint32_t g_ready_gen = 0;     // the generation whose texture holds the card
volatile uint64_t g_ready_tex = 0;     // that texture ([handle] when the card was drawn)
volatile uint32_t g_failed_gen = 0;    // a generation that failed: stays black, never tried again
volatile uint32_t g_why = RW_NONE;
volatile uint32_t g_dead = 0;          // a fault inside render(): never again this run
volatile uint32_t g_faults = 0;
volatile uint32_t g_ready_kind = 0;    // 1 the card, 2 the scene
volatile int32_t g_last_scene = -1;
uint32_t g_wait_gen = 0;
uint32_t g_wait_frames = 0;
uint32_t g_create_gen = 0;             // the generation whose texture went through 0x61E200
volatile uint32_t g_last_w = 0;
volatile uint32_t g_last_h = 0;
volatile uint32_t g_last_format = 0;
volatile int32_t g_last_gpu = -1;
volatile uint32_t g_create_code = 0;
volatile uint32_t g_pool[6] = {};      // w, h, buffers, flags, +0xBC, resource present
uint64_t g_d3d_lo = 0;
uint64_t g_d3d_hi = 0;
batch g_card;
// Game thread.
uint32_t g_release_mark = 0;           // g_frames when the release began
uint32_t g_release_ticks = 0;
uint32_t g_retry_ticks = 0;            // an acquire failed: ticks until the next try
volatile uint32_t g_handle_choice = 0; // the choice the live handle was taken for
volatile uint32_t g_handle_focus = 0;  // and its focus (the scene only)
// Co-op thread.
uint32_t g_logged_choice = 0xFF;
uint32_t g_logged_pins = 0;
uint64_t g_logged_rendered = 0;
uint64_t g_logged_failed = 0;
uint64_t g_logged_acquire_failed = 0;
uint32_t g_logged_bakes = 0;
uint64_t g_logged_opens = 0;

constexpr uint32_t NO_ZONE = scene::NO_ZONE;
constexpr uint32_t FORMAT_RGBA8 = 28;   // DXGI_FORMAT_R8G8B8A8_UNORM
// Game thread -> render thread.
volatile uint32_t g_handle_zone = NO_ZONE;   // the zone the live handle was taken in
volatile uint32_t g_handle_first = 0;        // 1: the first handle of this menu visit
volatile uint64_t g_open_qpc = 0;            // when it was taken
volatile uint32_t g_open_location = 0;
volatile uint32_t g_zone_now = NO_ZONE;      // the current location's zone
volatile uint32_t g_size_w = 0;              // the render size (0 not read yet)
volatile uint32_t g_size_h = 0;
volatile uint64_t g_failed_key = 0;          // an image whose pack or draw was refused: not prebuilt again in this zone
volatile uint32_t g_given_up_gen = 0;        // a want whose scene failed at an open: kept (no new want) until the close
volatile int32_t g_force_field = -1;
// Game thread.
uint32_t g_visit_handles = 0;
uint32_t g_settle_location = 0;
uint32_t g_settle_ticks = 0;
uint32_t g_settle_zone = NO_ZONE;
uint64_t g_want_key = 0;                     // the image the last want made here was for
uint32_t g_want_gen = 0;
uint32_t g_want_field = 0;                   // 1: that want was a field prebuild
uint32_t g_failed_zone = NO_ZONE;            // a zone whose field prebuild was refused (not tried again there)
volatile uint64_t g_zone_qpc = 0;            // when the current zone was first seen (game thread)
// Zone-load timing (game thread), from a location change to the first HUD frame; published for the co-op thread.
uint32_t g_load_loc = 0;
uint64_t g_load_t0 = 0;
uint32_t g_load_from = 0;
uint64_t g_load_tick0 = 0;                   // tick::spent_ticks at the change
uint64_t g_load_hook0 = 0;                   // overlay cost_us_total at the change
uint64_t g_load_built0 = 0;                  // pack loads at the change
volatile uint32_t g_load_seq = 0;            // odd while written
volatile uint32_t g_load_rec[6] = {};        // from, to, shown ms, tick us, frame-hook us, packs built during it
uint32_t g_logged_load = 0;
constexpr uint32_t NOT_TIMED = 0xFFFFFFFFu;  // the time-stamp counter was not calibrated yet
volatile uint32_t g_hud_zone = NO_ZONE;      // the zone the HUD showed in since the last location change (GPU gate)
uint32_t g_seen_loc = 0;                     // the location at the last tick (game thread)
uint64_t g_loc_ms = 0;                       // module clock at its change
volatile uint64_t g_test_beat = 0;
volatile uint32_t g_prebuilt_ms = 0;         // render thread: the field image was made this long after that (0 none)
// Render thread.
volatile uint32_t g_format_hint = FORMAT_RGBA8;
uint32_t g_fade_gen = 0;
uint64_t g_fade_t0 = 0;
volatile uint32_t g_fade_ms = FADE_MS;
volatile int64_t g_fade_elapsed = -1;
volatile uint32_t g_open_ready = 0;          // the last first handle: 1 the image was there, 0 it waited
volatile uint32_t g_open_ms = 0;             // from the handle to its image
volatile uint32_t g_open_zone = NO_ZONE;
volatile uint32_t g_open_where = 0;          // its location
// The ovals: written by the game thread under g_oval_seq (odd while written), read by the render thread.
constexpr uint32_t OVAL_WORDS = scene::OVALS_MAX * 3;
volatile uint32_t g_oval_seq = 0;
volatile uint32_t g_oval_gen = 0;            // 0 nothing published yet
volatile uint32_t g_oval_n = 0;
volatile uint32_t g_oval_bits[OVAL_WORDS] = {};
scene::oval g_oval_last[scene::OVALS_MAX] = {};   // game thread: the set last published
uint32_t g_oval_last_n = 0;
uint32_t g_drawn_oval_gen = 0;               // render thread: the generation in the ready texture (0 after a torn read)
volatile uint32_t g_drawn_oval_seen = 0;     // its copy for status()
constexpr float OVAL_SAME = 0.0005f;         // fractions of the target: below half a pixel at 1080 lines
constexpr uint32_t OVAL_TRIES_MAX = 3;       // failed recomposes of one generation before it is left as it is
constexpr uint32_t FADE_FAILS_MAX = 3;       // failed fade steps in a row before the handle ends black
uint32_t g_oval_try_gen = 0;                 // render thread
uint32_t g_oval_tries = 0;
uint32_t g_fade_fails = 0;
uint32_t g_logged_composes = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - bf::PINNED_BASE); }

uint64_t qpc_now()
{
    LARGE_INTEGER v;
    return QueryPerformanceCounter(&v) ? static_cast<uint64_t>(v.QuadPart) : 0;
}

uint32_t qpc_ms_since(uint64_t from)
{
    LARGE_INTEGER hz;
    if (from == 0 || !QueryPerformanceFrequency(&hz) || hz.QuadPart <= 0) {
        return 0;
    }
    const uint64_t d = (qpc_now() - from) * 1000ull / static_cast<uint64_t>(hz.QuadPart);
    return d > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(d);
}

// A want whose scene failed at an open: nothing more is done for it until the menu closes.
bool given_up(uint32_t want)
{
    return pack::on(want) && pack::gen_of(want) == __atomic_load_n(&g_given_up_gen, __ATOMIC_ACQUIRE);
}

uint32_t zone_index(uint32_t location)
{
    const int32_t z = map_build::zone_of_location(location);
    return z >= 0 ? static_cast<uint32_t>(z) : NO_ZONE;
}

template <typename T>
bool load_at(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

template <typename T>
bool store_at(uint64_t address, T value)
{
    return address != 0 && store_game(reinterpret_cast<void*>(address), &value, sizeof(T));
}

template <typename F>
F game_fn(uint64_t va)
{
    return reinterpret_cast<F>(game(va));
}

const game_api& api()
{
    const game_api* t = __atomic_load_n(&g_test_api, __ATOMIC_ACQUIRE);
    if (t != nullptr) {
        return *t;
    }
    if (__atomic_load_n(&g_api_built, __ATOMIC_ACQUIRE) == 0) {
        g_game_api.acquire = game_fn<uint64_t (*)(float, float)>(bf::RT_ACQUIRE);
        g_game_api.release = game_fn<void (*)(uint64_t)>(bf::RT_RELEASE);
        g_game_api.copy = game_fn<void (*)(uint64_t, uint64_t, uint64_t, uint32_t, uint8_t)>(bf::COPY_BUFFER);
        g_game_api.scene_colour = game_fn<uint64_t (*)(uint64_t, uint8_t)>(bf::SCENE_COLOUR);
        g_game_api.renderer = game_fn<uint64_t (*)()>(bf::RENDERER);
        g_game_api.render_w = game_fn<uint32_t (*)()>(bf::RENDER_W);
        g_game_api.render_h = game_fn<uint32_t (*)()>(bf::RENDER_H);
        g_game_api.create = game_fn<uint32_t (*)(uint64_t)>(bf::RT_CREATE);
        __atomic_store_n(&g_api_built, 1u, __ATOMIC_RELEASE);
    }
    return g_game_api;
}

bool pins_ok()
{
    const int32_t forced = __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_pins, __ATOMIC_ACQUIRE) == 1;
}

bool row_stock(int32_t row)
{
    const patch::site& s = patch::SITES[row];
    uint8_t bytes[PIN_BYTES_MAX];
    if (s.length > sizeof(bytes) || !read_game(bytes, reinterpret_cast<const void*>(g_base + s.rva), s.length)) {
        return false;
    }
    for (uint32_t i = 0; i < s.length; ++i) {
        if (bytes[i] != static_cast<uint8_t>(s.expected[i])) {
            return false;
        }
    }
    return true;
}

void publish(uint32_t state, uint64_t handle, uint32_t gen)
{
    __atomic_add_fetch(&g_seq, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&g_state, state, __ATOMIC_RELEASE);
    __atomic_store_n(&g_handle, handle, __ATOMIC_RELEASE);
    __atomic_store_n(&g_gen, gen, __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_seq, 1u, __ATOMIC_ACQ_REL);
}

bool read_slot(uint32_t* state, uint64_t* handle, uint32_t* gen)
{
    const uint32_t s1 = __atomic_load_n(&g_seq, __ATOMIC_ACQUIRE);
    *state = __atomic_load_n(&g_state, __ATOMIC_ACQUIRE);
    *handle = __atomic_load_n(&g_handle, __ATOMIC_ACQUIRE);
    *gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return (s1 & 1u) == 0 && __atomic_load_n(&g_seq, __ATOMIC_ACQUIRE) == s1;
}

bool wanted()
{
    return __atomic_load_n(&g_choice, __ATOMIC_ACQUIRE) != ILC_MENU_BACKDROP_BLACK && pins_ok();
}

uint32_t location_now()
{
    const int64_t forced = __atomic_load_n(&g_force_location, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return static_cast<uint32_t>(forced);
    }
    uint32_t loc = 0;
    return load_at(game(bf::LOCATION_ID), &loc) ? loc : 0;
}

bool dead_now() { return __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0; }

uint64_t image_key(uint32_t zone)
{
    return scene::key_of(zone, __atomic_load_n(&g_size_w, __ATOMIC_ACQUIRE), __atomic_load_n(&g_size_h, __ATOMIC_ACQUIRE));
}

// Game thread: the pack of this location's zone, remembered with the image it is for.
void want_image(uint32_t location, uint32_t zone, uint32_t field)
{
    const bool was_on = pack::on(pack::wanted());
    pack::want(location);
    if (!was_on) {
        g_want_gen = pack::gen_of(pack::wanted());
        g_want_key = image_key(zone);
        g_want_field = field;
    }
}

bool same_oval(const scene::oval& a, const scene::oval& b)
{
    const auto close = [](float x, float y) { return x - y <= OVAL_SAME && y - x <= OVAL_SAME; };
    return close(a.x, b.x) && close(a.y, b.y) && close(a.h, b.h);
}

uint32_t float_bits(float f)
{
    uint32_t u = 0;
    __builtin_memcpy(&u, &f, sizeof(u));
    return u;
}

float bits_float(uint32_t u)
{
    float f = 0.0f;
    __builtin_memcpy(&f, &u, sizeof(f));
    return f;
}

// Render thread: the published ovals into `in`, with their generation; false when no consistent read was had.
bool read_ovals(scene::compose_in* in, uint32_t* gen)
{
    for (uint32_t tries = 0; tries < 4; ++tries) {
        const uint32_t s1 = __atomic_load_n(&g_oval_seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) != 0) {
            continue;
        }
        const uint32_t n = __atomic_load_n(&g_oval_n, __ATOMIC_RELAXED);
        const uint32_t g = __atomic_load_n(&g_oval_gen, __ATOMIC_RELAXED);
        uint32_t w[OVAL_WORDS];
        for (uint32_t k = 0; k < OVAL_WORDS; ++k) {
            w[k] = __atomic_load_n(&g_oval_bits[k], __ATOMIC_RELAXED);
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&g_oval_seq, __ATOMIC_RELAXED) != s1) {
            continue;
        }
        in->count = n < scene::OVALS_MAX ? n : scene::OVALS_MAX;
        for (uint32_t k = 0; k < in->count; ++k) {
            in->ovals[k] = {bits_float(w[k * 3]), bits_float(w[k * 3 + 1]), bits_float(w[k * 3 + 2])};
        }
        *gen = g;
        return true;
    }
    in->count = 0;
    *gen = 0;
    return false;
}

// Game thread, outside the menu: a refused want is dropped so the next open reads again, and its image is not
// prebuilt again in this zone.
void drop_refused()
{
    const uint32_t w = pack::wanted();
    if (!pack::on(w) || (pack::failed_gen() != pack::gen_of(w) &&
                         __atomic_load_n(&g_given_up_gen, __ATOMIC_ACQUIRE) != pack::gen_of(w))) {
        return;
    }
    if (pack::gen_of(w) == g_want_gen) {
        __atomic_store_n(&g_failed_key, g_want_key, __ATOMIC_RELEASE);
        if (g_want_field != 0) {
            bump(g_counters.prebuild_refused);
            g_failed_zone = g_settle_zone;
        }
    }
    pack::drop();
}

// The field loop runs (mode 2), area loads included.
bool field_running()
{
    const int32_t forced = __atomic_load_n(&g_force_field, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    uint8_t mode = 0;
    return load_at(game(bf::GAME_MODE), &mode) && online::mode_shown(mode) == bf::MODE_FIELD;
}

// The field is shown and played: not the menu, and the HUD drew within FIELD_BEAT_MS (it is hidden in area loads,
// fades, cutscenes and frontends).
bool field_settled()
{
    const int32_t forced = __atomic_load_n(&g_force_field, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced == 1;
    }
    uint8_t mode = 0;
    if (!load_at(game(bf::GAME_MODE), &mode) || online::mode_shown(mode) == bf::MODE_FULLMENU) {
        return false;
    }
    const uint64_t beat = __atomic_load_n(&ilc::overlay::stats()->hud_ms, __ATOMIC_ACQUIRE);
    const uint64_t now = patch::now_ms();
    return beat != 0 && now >= beat && now - beat <= FIELD_BEAT_MS;
}

// The HUD drew after the last location change: a beat from the area being left does not count.
bool hud_since_location()
{
    if (!field_settled()) {
        return false;
    }
    uint64_t beat = 0;
    if (__atomic_load_n(&g_force_field, __ATOMIC_ACQUIRE) >= 0) {
        const uint64_t t = __atomic_load_n(&g_test_beat, __ATOMIC_ACQUIRE);
        beat = t != 0 ? t : ~0ull;
    } else {
        beat = __atomic_load_n(&ilc::overlay::stats()->hud_ms, __ATOMIC_ACQUIRE);
    }
    return beat > g_loc_ms;
}

// Game thread: every location change, a sibling location of the same zone included, ends what the HUD proved.
void note_location(uint32_t here)
{
    if (here == g_seen_loc) {
        return;
    }
    g_seen_loc = here;
    g_loc_ms = patch::now_ms();
    __atomic_store_n(&g_hud_zone, NO_ZONE, __ATOMIC_RELEASE);
}

// Game thread: the zone the image is compared with, and the render size when `size` (read only where the menu or
// the settled field already renders).
void note_zone(uint32_t zone, bool size)
{
    __atomic_store_n(&g_zone_now, zone, __ATOMIC_RELEASE);
    if (size && pins_ok()) {
        __atomic_store_n(&g_size_w, api().render_w(), __ATOMIC_RELEASE);
        __atomic_store_n(&g_size_h, api().render_h(), __ATOMIC_RELEASE);
    }
}

// Game thread: once the HUD has shown in this location and the location held SETTLE_TICKS field-loop ticks, the
// zone's pack is wanted. The HUD beat is intermittent, so it is not required on every tick.
void prebuild(uint32_t here, uint32_t zone)
{
    if (zone != g_settle_zone) {
        g_settle_zone = zone;
        g_failed_zone = NO_ZONE;
        __atomic_store_n(&g_failed_key, 0ull, __ATOMIC_RELEASE);
        __atomic_store_n(&g_zone_qpc, qpc_now(), __ATOMIC_RELEASE);
        __atomic_store_n(&g_prebuilt_ms, 0u, __ATOMIC_RELAXED);
    }
    const bool settled = field_settled();
    note_zone(zone, settled && choice() == ILC_MENU_BACKDROP_SCENE);
    if (zone != NO_ZONE && hud_since_location()) {
        __atomic_store_n(&g_hud_zone, zone, __ATOMIC_RELEASE);
    }
    if (choice() != ILC_MENU_BACKDROP_SCENE || !pins_ok() || dead_now() || zone == NO_ZONE || !field_running() ||
        __atomic_load_n(&g_hud_zone, __ATOMIC_ACQUIRE) != zone) {
        g_settle_location = here;
        g_settle_ticks = 0;
        return;
    }
    if (here != g_settle_location) {
        g_settle_location = here;
        g_settle_ticks = 0;
        return;
    }
    if (g_settle_ticks < SETTLE_TICKS) {
        ++g_settle_ticks;
        return;
    }
    const uint64_t key = image_key(zone);
    if (key == 0 || pack::on(pack::wanted()) || zone == g_failed_zone || scene::cache_key() == key ||
        key == __atomic_load_n(&g_failed_key, __ATOMIC_ACQUIRE)) {
        return;
    }
    want_image(here, zone, 1);
    bump(g_counters.prebuilds);
}

const char* choice_name(uint32_t c)
{
    return c == ILC_MENU_BACKDROP_PATTERN ? "test card" : c == ILC_MENU_BACKDROP_SCENE ? "scene" : "black";
}

void begin_release()
{
    if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) != SLOT_LIVE) {
        return;
    }
    publish(SLOT_RELEASING, __atomic_load_n(&g_handle, __ATOMIC_ACQUIRE), __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE));
    g_release_mark = __atomic_load_n(&g_frames, __ATOMIC_ACQUIRE);
    g_release_ticks = 0;
}

bool usable(uint64_t h)
{
    uint8_t invalid = 1;
    uint64_t tex = 0;
    return h != 0 && load_at(h + bf::HANDLE_INVALID, &invalid) && invalid == 0 && load_at(h + bf::HANDLE_TEXTURE, &tex) &&
           tex != 0;
}

// ---- render thread ----
bool in_d3d11(uint64_t p)
{
    if (g_d3d_hi == 0) {
        const HMODULE m = GetModuleHandleW(L"d3d11.dll");
        const uint64_t lo = reinterpret_cast<uint64_t>(m);
        int32_t nt = 0;
        uint32_t size = 0;
        if (m == nullptr || !load_at(lo + 0x3C, &nt) || nt <= 0 || !load_at(lo + static_cast<uint32_t>(nt) + 0x50, &size) ||
            size == 0) {
            return false;
        }
        g_d3d_lo = lo;
        g_d3d_hi = lo + size;
    }
    return p >= g_d3d_lo && p < g_d3d_hi;
}

// A vertical gradient, a 64-unit grid and a centre cross, edge to edge in the 1920x1080 authoring space.
void build_card(batch& b)
{
    b.clear();
    b.alpha = 1.0f;
    gradient_v(b, 0.0f, 0.0f, AUTHOR_W, AUTHOR_H, rgba(0x18, 0x22, 0x48, 0xFF), rgba(0x10, 0x58, 0x50, 0xFF));
    const uint32_t line = rgba(0xC8, 0xD0, 0xE0, 0x60);
    for (float x = 0.0f; x <= AUTHOR_W; x += 64.0f) {
        solid(b, x - 1.0f, 0.0f, 2.0f, AUTHOR_H, line);
    }
    for (float y = 0.0f; y <= AUTHOR_H; y += 64.0f) {
        solid(b, 0.0f, y - 1.0f, AUTHOR_W, 2.0f, line);
    }
    const uint32_t cross = rgba(0xFF, 0xD8, 0x40, 0xFF);
    solid(b, AUTHOR_W * 0.5f - 3.0f, AUTHOR_H * 0.5f - 120.0f, 6.0f, 240.0f, cross);
    solid(b, AUTHOR_W * 0.5f - 120.0f, AUTHOR_H * 0.5f - 3.0f, 240.0f, 6.0f, cross);
    const uint32_t edge = rgba(0xFF, 0x40, 0x40, 0xFF);
    solid(b, 0.0f, 0.0f, AUTHOR_W, 6.0f, edge);
    solid(b, 0.0f, AUTHOR_H - 6.0f, AUTHOR_W, 6.0f, edge);
    solid(b, 0.0f, 0.0f, 6.0f, AUTHOR_H, edge);
    solid(b, AUTHOR_W - 6.0f, 0.0f, 6.0f, AUTHOR_H, edge);
}

void note_pool(uint64_t tex, uint32_t w, uint32_t h, uint32_t buffers, uint64_t resource)
{
    uint32_t flags = 0;
    uint32_t created = 0;
    load_at(tex + bf::TEX_FLAGS, &flags);
    load_at(tex + bf::TEX_CREATED, &created);
    const uint32_t v[6] = {w, h, buffers & 0x7FFFFFFFu, flags, created, resource != 0 ? 1u : 0u};
    for (uint32_t k = 0; k < 6; ++k) {
        __atomic_store_n(&g_pool[k], v[k], __ATOMIC_RELAXED);
    }
}

void fail(uint32_t gen, uint32_t why)
{
    __atomic_store_n(&g_why, why, __ATOMIC_RELEASE);
    __atomic_store_n(&g_failed_gen, gen, __ATOMIC_RELEASE);
    bump(g_counters.render_failed);
}

}  // namespace

void attach(uintptr_t image_base)
{
    g_base = image_base;
    api();
}

void attach_files(const wchar_t* x64_dir)
{
    pack::attach(x64_dir);
}

void configure_from_settings(const ilc_settings& s)
{
    const uint32_t c = s.menu_backdrop <= ILC_MENU_BACKDROP_SCENE ? uint32_t{s.menu_backdrop} : 0u;
    __atomic_store_n(&g_choice, c, __ATOMIC_RELEASE);
    __atomic_store_n(&g_focus, s.menu_backdrop_focus == ILC_MENU_FOCUS_SOFT ? 1u : 0u, __ATOMIC_RELEASE);
    if (c != ILC_MENU_BACKDROP_SCENE) {
        pack::drop();
    }
}

bool is_d3d11_object(uint64_t p)
{
    uint64_t vtable = 0;
    return p != 0 && load_at(p, &vtable) && in_d3d11(vtable);
}

uint8_t choice()
{
    return static_cast<uint8_t>(__atomic_load_n(&g_choice, __ATOMIC_ACQUIRE));
}

uint8_t focus()
{
    return static_cast<uint8_t>(__atomic_load_n(&g_focus, __ATOMIC_ACQUIRE));
}

// ---- game thread ----
void stage_live()
{
    const uint32_t state = __atomic_load_n(&g_state, __ATOMIC_ACQUIRE);
    const uint32_t c = choice();
    const uint32_t f = c == ILC_MENU_BACKDROP_SCENE ? focus() : 0u;
    if (!wanted() || __atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0) {
        begin_release();
        return;
    }
    uint32_t zone = NO_ZONE;
    const uint32_t here = location_now();
    if (c == ILC_MENU_BACKDROP_SCENE) {
        zone = zone_index(here);
        note_zone(zone, true);
        const uint64_t key = image_key(zone);
        if (key == 0 || scene::cache_key() != key) {
            want_image(here, zone, 0);   // no image of this zone yet: the scene is made now and faded in
        }
    }
    if (state == SLOT_LIVE && (__atomic_load_n(&g_handle_choice, __ATOMIC_ACQUIRE) != c ||
                               __atomic_load_n(&g_handle_focus, __ATOMIC_ACQUIRE) != f)) {
        begin_release();   // the option changed under an open menu: a new handle, composed for the new focus
        return;
    }
    if (state != SLOT_NONE || g_retry_ticks != 0) {
        return;
    }
    const uint64_t h = api().acquire(1.0f, 1.0f);
    if (!usable(h)) {
        if (h != 0) {
            api().release(h);
        }
        bump(g_counters.acquire_failed);
        g_retry_ticks = RELEASE_TICKS_MAX;
        return;
    }
    uint32_t gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE) + 1;
    gen = gen != 0 ? gen : 1;
    __atomic_store_n(&g_handle_choice, c, __ATOMIC_RELEASE);
    __atomic_store_n(&g_handle_focus, f, __ATOMIC_RELEASE);
    __atomic_store_n(&g_handle_zone, zone, __ATOMIC_RELEASE);
    __atomic_store_n(&g_handle_first, g_visit_handles++ == 0 ? 1u : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_open_location, here, __ATOMIC_RELEASE);
    __atomic_store_n(&g_open_qpc, qpc_now(), __ATOMIC_RELEASE);
    publish(SLOT_LIVE, h, gen);
    bump(g_counters.acquired);
}

void stage_page()
{
    begin_release();
}

void stage_off()
{
    begin_release();
}

void menu_closed()
{
    begin_release();
    g_visit_handles = 0;
    drop_refused();   // a pack still being made goes on: its image is made in the field
}

bool composite(uint64_t ctx)
{
    if (ctx == 0 || __atomic_load_n(&g_state, __ATOMIC_ACQUIRE) != SLOT_LIVE || !wanted()) {
        return false;
    }
    const uint32_t gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    const uint64_t h = __atomic_load_n(&g_handle, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_ready_gen, __ATOMIC_ACQUIRE) != gen) {
        return false;
    }
    uint64_t src = 0;
    uint32_t w = 0;
    uint32_t hgt = 0;
    const game_api& g = api();
    if (!load_at(h + bf::HANDLE_TEXTURE, &src) || src == 0 || src != __atomic_load_n(&g_ready_tex, __ATOMIC_ACQUIRE)) {
        // The pool rebuilt the handle: it is not ours to give back. Dropped, the next live frame takes a new one.
        bump(g_counters.stale);
        bump(g_counters.leaked);
        publish(SLOT_NONE, 0, gen);
        return false;
    }
    if (!load_at(src + bf::TEX_WIDTH, &w) || !load_at(src + bf::TEX_HEIGHT, &hgt) || w != g.render_w() ||
        hgt != g.render_h()) {
        bump(g_counters.stale);
        begin_release();   // the same texture at another render size: released, a new handle and card next
        return false;
    }
    const uint64_t renderer = g.renderer();
    const uint64_t dst = renderer != 0 ? g.scene_colour(renderer, 0) : 0;
    if (dst == 0) {
        return false;
    }
    g.copy(ctx, src, dst, bf::COPY_MODE, 0);
    bump(g_counters.composited);
    return true;
}

void set_ovals(const scene::oval* v, uint32_t n)
{
    n = n < scene::OVALS_MAX ? n : scene::OVALS_MAX;
    bool same = n == g_oval_last_n;
    for (uint32_t k = 0; k < n && same; ++k) {
        same = same_oval(v[k], g_oval_last[k]);
    }
    if (same) {
        return;
    }
    uint32_t gen = __atomic_load_n(&g_oval_gen, __ATOMIC_RELAXED) + 1;
    gen = gen != 0 ? gen : 1;
    const uint32_t s = __atomic_load_n(&g_oval_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_oval_seq, s + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for (uint32_t k = 0; k < n; ++k) {
        g_oval_last[k] = v[k];
        __atomic_store_n(&g_oval_bits[k * 3], float_bits(v[k].x), __ATOMIC_RELAXED);
        __atomic_store_n(&g_oval_bits[k * 3 + 1], float_bits(v[k].y), __ATOMIC_RELAXED);
        __atomic_store_n(&g_oval_bits[k * 3 + 2], float_bits(v[k].h), __ATOMIC_RELAXED);
    }
    g_oval_last_n = n;
    __atomic_store_n(&g_oval_n, n, __ATOMIC_RELAXED);
    __atomic_store_n(&g_oval_gen, gen, __ATOMIC_RELAXED);
    __atomic_store_n(&g_oval_seq, s + 2, __ATOMIC_RELEASE);
}

// A location change starts a zone load; the first tick with the HUD shown ends it.
void time_zone_load(uint32_t here)
{
    const uint64_t now = qpc_now();
    if (here != 0 && here != g_load_loc) {
        if (g_load_loc != 0) {
            g_load_t0 = now != 0 ? now : 1;
            g_load_from = g_load_loc;
            g_load_tick0 = __atomic_load_n(&tick::stats()->spent_ticks, __ATOMIC_RELAXED);
            g_load_hook0 = __atomic_load_n(&ilc::overlay::stats()->cost_us_total, __ATOMIC_RELAXED);
            g_load_built0 = __atomic_load_n(&pack::stats()->loaded, __ATOMIC_RELAXED);
        }
        g_load_loc = here;
        return;
    }
    if (g_load_t0 == 0) {
        return;
    }
    const uint32_t ms = qpc_ms_since(g_load_t0);
    if (ms > LOAD_TIMEOUT_MS) {
        g_load_t0 = 0;
        return;
    }
    if (!hud_since_location()) {
        return;
    }
    const uint64_t ticks = __atomic_load_n(&tick::stats()->spent_ticks, __ATOMIC_RELAXED) - g_load_tick0;
    const uint64_t hook = __atomic_load_n(&ilc::overlay::stats()->cost_us_total, __ATOMIC_RELAXED) - g_load_hook0;
    const uint64_t built = __atomic_load_n(&pack::stats()->loaded, __ATOMIC_RELAXED) - g_load_built0;
    const uint32_t tick_us = diag::tsc_to_us(ticks);
    const uint32_t v[6] = {g_load_from, here, ms, tick_us != 0 || ticks == 0 ? tick_us : NOT_TIMED,
                           hook > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(hook), static_cast<uint32_t>(built)};
    const uint32_t s = __atomic_load_n(&g_load_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&g_load_seq, s + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    for (uint32_t k = 0; k < 6; ++k) {
        __atomic_store_n(&g_load_rec[k], v[k], __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_load_seq, s + 2, __ATOMIC_RELEASE);
    bump(g_counters.zone_loads);
    g_load_t0 = 0;
}

void tick()
{
    if (g_retry_ticks != 0) {
        --g_retry_ticks;
    }
    const uint32_t here = location_now();
    const uint32_t zone = zone_index(here);
    note_location(here);
    time_zone_load(here);
    if (pack::on(pack::wanted()) && here != pack::wanted_location() && zone != zone_index(pack::wanted_location())) {
        pack::drop();
        bump(g_counters.area_drops);
    }
    prebuild(here, zone);
    if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) != SLOT_RELEASING) {
        return;
    }
    ++g_release_ticks;
    const uint32_t frames = __atomic_load_n(&g_frames, __ATOMIC_ACQUIRE) - g_release_mark;
    const bool idle = __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) == 0;
    const bool done = frames >= RELEASE_FRAMES && g_release_ticks >= RELEASE_FRAMES;
    const bool forced = !done && g_release_ticks >= RELEASE_TICKS_MAX && idle;
    if (!done && !forced) {
        return;
    }
    const uint64_t h = __atomic_load_n(&g_handle, __ATOMIC_ACQUIRE);
    publish(SLOT_NONE, 0, __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE));
    api().release(h);
    bump(g_counters.released);
    if (forced) {
        bump(g_counters.forced);
    }
}

// ---- render thread ----
bool render_due()
{
    __atomic_add_fetch(&g_frames, 1u, __ATOMIC_ACQ_REL);
    const uint32_t want = pack::wanted();
    if (__atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0) {
        return scene::due(want & ~1u) || scene::cache_held();   // only to free what the scene still holds
    }
    if ((!given_up(want) && scene::due(want)) ||
        scene::cache_due(choice() == ILC_MENU_BACKDROP_SCENE, __atomic_load_n(&g_zone_now, __ATOMIC_ACQUIRE))) {
        return true;
    }
    if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) != SLOT_LIVE) {
        return false;
    }
    const uint32_t gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_ready_gen, __ATOMIC_ACQUIRE) == gen) {
        return g_fade_gen == gen || (__atomic_load_n(&g_ready_kind, __ATOMIC_ACQUIRE) == 2 &&
                                     __atomic_load_n(&g_oval_gen, __ATOMIC_ACQUIRE) != g_drawn_oval_gen);
    }
    return __atomic_load_n(&g_failed_gen, __ATOMIC_ACQUIRE) != gen;
}

namespace {

// The cached image into a live handle's texture with this handle's focus and the ovals published now (*gen: their
// generation, 0 after a torn read).
int32_t compose_into(uint64_t renderer, uint64_t resource, float alpha, scene::target_info* info, uint32_t* gen)
{
    scene::compose_in in = {};
    in.alpha = alpha;
    in.soft = __atomic_load_n(&g_handle_focus, __ATOMIC_ACQUIRE) == ILC_MENU_FOCUS_SOFT ? 1u : 0u;
    read_ovals(&in, gen);
    return scene::compose(renderer, resource, in, info);
}

void record_ovals_drawn(uint32_t gen)
{
    g_drawn_oval_gen = gen;
    g_oval_tries = 0;
    __atomic_store_n(&g_drawn_oval_seen, gen, __ATOMIC_RELAXED);
}

void ready(uint32_t gen, uint64_t tex, uint32_t kind)
{
    __atomic_store_n(&g_why, RW_NONE, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ready_tex, tex, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ready_kind, kind, __ATOMIC_RELEASE);
    __atomic_store_n(&g_ready_gen, gen, __ATOMIC_RELEASE);
    bump(g_counters.rendered);
}

// A wait the overlay or the renderer may end by itself; failed after WAIT_FRAMES_MAX frames.
void wait_or_fail(uint32_t gen)
{
    bump(g_counters.wait_overlay);
    if (g_wait_gen != gen) {
        g_wait_gen = gen;
        g_wait_frames = 0;
    }
    if (++g_wait_frames > WAIT_FRAMES_MAX) {
        fail(gen, RW_WAITED);
    }
}

void note_target(const scene::target_info& info)
{
    __atomic_store_n(&g_last_w, info.w, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_h, info.h, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_format, info.format, __ATOMIC_RELAXED);
}

// The first handle of a menu visit got its image: from the cache before the open, or after a wait.
void note_open(bool before)
{
    if (__atomic_load_n(&g_handle_first, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    __atomic_store_n(&g_open_ready, before ? 1u : 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_open_ms, qpc_ms_since(__atomic_load_n(&g_open_qpc, __ATOMIC_ACQUIRE)), __ATOMIC_RELAXED);
    __atomic_store_n(&g_open_zone, __atomic_load_n(&g_handle_zone, __ATOMIC_ACQUIRE), __ATOMIC_RELAXED);
    __atomic_store_n(&g_open_where, __atomic_load_n(&g_open_location, __ATOMIC_ACQUIRE), __ATOMIC_RELAXED);
    bump(before ? g_counters.opens_ready : g_counters.opens_late);
}

uint32_t fade_elapsed()
{
    const int64_t forced = __atomic_load_n(&g_fade_elapsed, __ATOMIC_ACQUIRE);
    return forced >= 0 ? static_cast<uint32_t>(forced) : qpc_ms_since(g_fade_t0);
}

bool ready_resource(uint64_t h, uint64_t* resource)
{
    uint64_t tex = 0;
    *resource = 0;
    return usable(h) && load_at(h + bf::HANDLE_TEXTURE, &tex) && tex == __atomic_load_n(&g_ready_tex, __ATOMIC_ACQUIRE) &&
           load_at(tex + bf::TEX_RESOURCE, resource) && *resource != 0;
}

// One fade step of the ready handle's texture: the composed image x (elapsed / g_fade_ms), the plain one at the end.
// A failed step is tried again next frame; after FADE_FAILS_MAX in a row the handle ends black.
void fade_step(uint64_t renderer, uint64_t h)
{
    uint64_t resource = 0;
    if (!ready_resource(h, &resource)) {
        g_fade_gen = 0;
        return;
    }
    const uint32_t len = __atomic_load_n(&g_fade_ms, __ATOMIC_ACQUIRE);
    const uint32_t ms = fade_elapsed();
    const bool last = len == 0 || ms >= len;
    const float alpha = last ? 1.0f : static_cast<float>(ms) / static_cast<float>(len);
    scene::target_info info = {};
    uint32_t gen = 0;
    if (compose_into(renderer, resource, alpha, &info, &gen) == scene::SC_DRAWN) {
        record_ovals_drawn(gen);
        g_fade_fails = 0;
        if (last) {
            bump(g_counters.fades);
            g_fade_gen = 0;
        }
        return;
    }
    if (++g_fade_fails < FADE_FAILS_MAX) {
        return;
    }
    const uint32_t handle_gen = g_fade_gen;
    g_fade_fails = 0;
    g_fade_gen = 0;
    __atomic_store_n(&g_ready_gen, 0u, __ATOMIC_RELEASE);
    fail(handle_gen, RW_SCENE);
}

// The ready scene texture composed again for a new oval generation, tried up to OVAL_TRIES_MAX times.
void recompose(uint64_t renderer, uint64_t h)
{
    const uint32_t now = __atomic_load_n(&g_oval_gen, __ATOMIC_ACQUIRE);
    uint64_t resource = 0;
    if (__atomic_load_n(&g_test_result, __ATOMIC_ACQUIRE) >= 0 || !ready_resource(h, &resource)) {
        g_drawn_oval_gen = now;
        return;
    }
    if (now != g_oval_try_gen) {
        g_oval_try_gen = now;
        g_oval_tries = 0;
    }
    scene::target_info info = {};
    uint32_t gen = 0;
    if (compose_into(renderer, resource, 1.0f, &info, &gen) == scene::SC_DRAWN) {
        record_ovals_drawn(gen);
        bump(g_counters.composes);
    } else if (++g_oval_tries >= OVAL_TRIES_MAX) {
        g_drawn_oval_gen = now;
        g_oval_tries = 0;
    }
}

// The scene could not become this handle's image: its objects are freed and its want stays until the menu closes
// (black for this open, no new want each frame); the next open makes it again, the field does not.
void give_up_scene(uint32_t want, uint64_t key)
{
    __atomic_store_n(&g_failed_key, key, __ATOMIC_RELEASE);
    __atomic_store_n(&g_given_up_gen, pack::gen_of(want), __ATOMIC_RELEASE);
    if (scene::status().phase != scene::PH_NONE) {
        scene::release();
    }
}

// The same in the field: nothing waits for it, so its want is dropped at once.
void give_up_field(uint32_t want, uint64_t key)
{
    __atomic_store_n(&g_failed_key, key, __ATOMIC_RELEASE);
    scene::release();
    pack::drop_gen(pack::gen_of(want));
}

// The scene branch of a live handle (a checked pool texture). `pumped` is this frame's scene::pump result.
void draw_scene(uint64_t renderer, uint32_t want, uint32_t gen, uint64_t tex, uint64_t resource, uint32_t w,
                uint32_t hgt, int32_t pumped)
{
    const int32_t forced = __atomic_load_n(&g_test_result, __ATOMIC_ACQUIRE);
    int32_t r = pumped;
    const uint32_t zone = __atomic_load_n(&g_handle_zone, __ATOMIC_ACQUIRE);
    bool late = false;
    if (forced >= 0) {
        r = forced == 1 ? scene::SC_DRAWN : forced == 2 ? scene::SC_PENDING : scene::SC_VIEWS;
    } else {
        uint64_t vtable = 0;
        if (!load_at(resource, &vtable) || !in_d3d11(vtable)) {
            fail(gen, RW_VTABLE);
            return;
        }
        scene::target_info info = {};
        const uint64_t key = scene::cache_key();
        uint32_t oval_gen = 0;
        if (key != 0 && key == scene::key_of(zone, w, hgt)) {
            r = compose_into(renderer, resource, 1.0f, &info, &oval_gen);
            note_target(info);
            if (r == scene::SC_TARGET_DESC || r == scene::SC_DEVICE) {
                // Another format or device than the image: made again for this texture (the game thread wants it).
                if (info.format != 0) {
                    __atomic_store_n(&g_format_hint, info.format, __ATOMIC_RELAXED);
                }
                scene::cache_drop();
                r = scene::SC_PENDING;
            }
        } else if (r == scene::SC_DRAWN) {
            if (scene::scene_zone() != zone) {
                r = scene::SC_PENDING;   // a scene of another zone: the area change drops it
            } else {
                r = scene::describe(renderer, resource, w, hgt, &info);
                if (r == scene::SC_DRAWN) {
                    __atomic_store_n(&g_format_hint, info.format, __ATOMIC_RELAXED);
                    r = scene::bake(renderer, w, hgt, info.format, scene::BW_OPEN);
                }
                if (r == scene::SC_DRAWN) {
                    pack::drop_gen(pack::gen_of(want));
                    const bool fade = __atomic_load_n(&g_fade_ms, __ATOMIC_ACQUIRE) != 0;
                    r = compose_into(renderer, resource, fade ? 0.0f : 1.0f, &info, &oval_gen);
                    late = true;
                }
                note_target(info);
            }
        }
        if (r == scene::SC_DRAWN) {
            record_ovals_drawn(oval_gen);
        }
        if (r != scene::SC_DRAWN && r != scene::SC_PENDING && r != scene::SC_NO_RENDERER && r != scene::SC_REFUSED) {
            give_up_scene(want, scene::key_of(zone, w, hgt));
        }
    }
    __atomic_store_n(&g_last_scene, r, __ATOMIC_RELAXED);
    switch (r) {
    case scene::SC_DRAWN:
        bump(g_counters.scenes);
        ready(gen, tex, 2);
        if (forced < 0) {
            note_open(!late);
        }
        if (late && __atomic_load_n(&g_fade_ms, __ATOMIC_ACQUIRE) != 0) {
            g_fade_gen = gen;
            g_fade_t0 = qpc_now();
            g_fade_fails = 0;
        }
        return;
    case scene::SC_PENDING:
        bump(g_counters.scene_waits);   // no image yet, the pack is still made or uploaded: black meanwhile
        return;
    case scene::SC_NO_RENDERER:
        wait_or_fail(gen);
        return;
    case scene::SC_REFUSED: fail(gen, RW_PACK); return;
    case scene::SC_UPLOAD: fail(gen, RW_UPLOAD); return;
    case scene::SC_TARGET_QUERY: fail(gen, RW_QUERY); return;
    case scene::SC_TARGET_DESC: fail(gen, RW_DESC); return;
    case scene::SC_DEVICE:
    case scene::SC_DEVICE_REMOVED: fail(gen, RW_DEVICE); return;
    default: fail(gen, RW_SCENE); return;
    }
}

// The live handle's texture this frame. True when the handle owned the scene this frame (no field image then).
bool render_handle(uint64_t renderer, uint32_t want, int32_t pumped)
{
    uint32_t state = SLOT_NONE;
    uint64_t h = 0;
    uint32_t gen = 0;
    if (!read_slot(&state, &h, &gen) || state != SLOT_LIVE) {
        return false;
    }
    if (gen == __atomic_load_n(&g_ready_gen, __ATOMIC_ACQUIRE)) {
        if (g_fade_gen == gen) {
            fade_step(renderer, h);
        } else if (__atomic_load_n(&g_ready_kind, __ATOMIC_ACQUIRE) == 2 &&
                   __atomic_load_n(&g_oval_gen, __ATOMIC_ACQUIRE) != g_drawn_oval_gen) {
            recompose(renderer, h);
        }
        return false;
    }
    if (gen == __atomic_load_n(&g_failed_gen, __ATOMIC_ACQUIRE)) {
        return false;
    }
    uint64_t tex = 0;
    uint32_t buffers = 0;
    uint32_t w = 0;
    uint32_t hgt = 0;
    uint64_t resource = 0;
    if (!usable(h) || !load_at(h + bf::HANDLE_TEXTURE, &tex) || !load_at(tex + bf::TEX_BUFFERS, &buffers) ||
        !load_at(tex + bf::TEX_WIDTH, &w) || !load_at(tex + bf::TEX_HEIGHT, &hgt) ||
        !load_at(tex + bf::TEX_RESOURCE, &resource)) {
        fail(gen, RW_HANDLE);
        return true;
    }
    if ((buffers & 0x7FFFFFFFu) != 1) {
        note_pool(tex, w, hgt, buffers, resource);
        fail(gen, RW_BUFFERS);
        return true;
    }
    uint32_t code = 0;
    if (resource == 0) {
        bump(g_counters.wait_resource);
        if (g_create_gen != gen) {
            // One buffer: 0x61E200 tests record +0 inline at +0x38 (a count of 0 would make it read address 0).
            g_create_gen = gen;
            bump(g_counters.creates);
            code = api().create(tex);
            __atomic_store_n(&g_create_code, code, __ATOMIC_RELAXED);
            if (code != 0) {
                bump(g_counters.create_failed);
            }
            if (!load_at(tex + bf::TEX_RESOURCE, &resource)) {
                resource = 0;
            }
            // 0x61E200 sets +0xBC even when it fails, and the engine's own 0x620F60 then never creates it.
            uint64_t now_tex = 0;
            uint32_t s2 = SLOT_NONE;
            uint64_t h2 = 0;
            uint32_t g2 = 0;
            if (code != 0 && resource == 0 && read_slot(&s2, &h2, &g2) && s2 == SLOT_LIVE && h2 == h && g2 == gen &&
                load_at(h + bf::HANDLE_TEXTURE, &now_tex) && now_tex == tex) {
                store_at(tex + bf::TEX_CREATED, uint32_t{0});
            }
        }
    }
    note_pool(tex, w, hgt, buffers, resource);
    if (code != 0 || resource == 0) {
        fail(gen, code != 0 ? RW_CREATE : RW_NO_RESOURCE);
        return true;
    }
    if (__atomic_load_n(&g_handle_choice, __ATOMIC_ACQUIRE) == ILC_MENU_BACKDROP_SCENE) {
        draw_scene(renderer, want, gen, tex, resource, w, hgt, pumped);
        return true;
    }
    const int32_t forced = __atomic_load_n(&g_test_result, __ATOMIC_ACQUIRE);
    int32_t r = gpu::RTV_FAILED;
    uint64_t vtable = 0;
    if (forced >= 0) {
        r = forced == 1 ? gpu::DRAWN : forced == 2 ? gpu::NO_RENDERER : gpu::RTV_FAILED;
    } else if (!load_at(resource, &vtable) || !in_d3d11(vtable)) {
        fail(gen, RW_VTABLE);
        return true;
    } else {
        build_card(g_card);
        gpu::target_info info = {};
        r = gpu::draw_into(renderer, resource, w, hgt, rgba(0x18, 0x22, 0x48, 0xFF), g_card, &info);
        __atomic_store_n(&g_last_w, info.w, __ATOMIC_RELAXED);
        __atomic_store_n(&g_last_h, info.h, __ATOMIC_RELAXED);
        __atomic_store_n(&g_last_format, info.format, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_last_gpu, r, __ATOMIC_RELAXED);
    if (r == gpu::DRAWN) {
        ready(gen, tex, 1);
    } else if (r == gpu::NO_RENDERER || r == gpu::CREATE_FAILED) {
        wait_or_fail(gen);   // the overlay's objects are made by its own first frame
    } else {
        fail(gen, r == gpu::TARGET_QUERY ? RW_QUERY : r == gpu::TARGET_DESC ? RW_DESC
                  : r == gpu::TARGET_DEVICE ? RW_DEVICE : RW_DRAW);
    }
    return true;
}

// No live handle wants the resident scene: it becomes the zone's image at the render size, then it is freed.
void bake_in_field(uint64_t renderer, uint32_t want)
{
    const uint32_t w = __atomic_load_n(&g_size_w, __ATOMIC_ACQUIRE);
    const uint32_t hgt = __atomic_load_n(&g_size_h, __ATOMIC_ACQUIRE);
    if (w == 0 || hgt == 0 || choice() != ILC_MENU_BACKDROP_SCENE) {
        return;
    }
    const uint32_t zone = scene::scene_zone();
    const int32_t r = scene::bake(renderer, w, hgt, __atomic_load_n(&g_format_hint, __ATOMIC_RELAXED), scene::BW_FIELD);
    __atomic_store_n(&g_last_scene, r, __ATOMIC_RELAXED);
    if (r == scene::SC_PENDING || r == scene::SC_NO_RENDERER) {
        return;
    }
    if (r != scene::SC_DRAWN) {
        give_up_field(want, scene::key_of(zone, w, hgt));
        return;
    }
    pack::drop_gen(pack::gen_of(want));
    const uint32_t ms = qpc_ms_since(__atomic_load_n(&g_zone_qpc, __ATOMIC_ACQUIRE));
    __atomic_store_n(&g_prebuilt_ms, ms != 0 ? ms : 1u, __ATOMIC_RELAXED);
}

}  // namespace

void render(uint64_t renderer)
{
    __atomic_store_n(&g_busy, 1u, __ATOMIC_SEQ_CST);
    const uint32_t want = pack::wanted();
    if (__atomic_load_n(&g_dead, __ATOMIC_ACQUIRE) != 0) {
        scene::release();
        scene::cache_drop();
        __atomic_store_n(&g_busy, 0u, __ATOMIC_SEQ_CST);
        return;
    }
    scene::cache_upkeep(renderer, choice() == ILC_MENU_BACKDROP_SCENE, __atomic_load_n(&g_zone_now, __ATOMIC_ACQUIRE));
    int32_t pumped = scene::SC_PENDING;
    uint32_t slot_state = SLOT_NONE;
    uint64_t slot_h = 0;
    uint32_t slot_gen = 0;
    // Outside the menu the image's GPU work waits until the HUD has shown in this zone.
    const bool gpu_ok = (read_slot(&slot_state, &slot_h, &slot_gen) && slot_state == SLOT_LIVE) ||
                        __atomic_load_n(&g_hud_zone, __ATOMIC_ACQUIRE) == __atomic_load_n(&g_zone_now, __ATOMIC_ACQUIRE);
    if (gpu_ok && !given_up(want) && (pack::on(want) || scene::due(want))) {
        pumped = scene::pump(renderer, want);
        __atomic_store_n(&g_last_scene, pumped, __ATOMIC_RELAXED);
    }
    const bool owned = render_handle(renderer, want, pumped);
    if (!owned && pack::on(want)) {
        if (pumped == scene::SC_DRAWN) {
            bake_in_field(renderer, want);
        } else if (pumped == scene::SC_UPLOAD || pumped == scene::SC_DEVICE) {
            give_up_field(want, scene::key_of(scene::scene_zone(), __atomic_load_n(&g_size_w, __ATOMIC_ACQUIRE),
                                              __atomic_load_n(&g_size_h, __ATOMIC_ACQUIRE)));
        }
    }
    __atomic_store_n(&g_busy, 0u, __ATOMIC_SEQ_CST);
}

void note_fault()
{
    __atomic_store_n(&g_dead, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_busy, 0u, __ATOMIC_SEQ_CST);
    if (__atomic_add_fetch(&g_faults, 1u, __ATOMIC_ACQ_REL) >= 2) {
        scene::abandon();   // a fault while freeing the scene: its objects are never touched again
    }
}

void restore_after_fault()
{
    scene::restore_after_fault();
}

// ---- co-op thread ----
void step(uint64_t now_ms)
{
    if (choice() != ILC_MENU_BACKDROP_SCENE) {
        pack::drop();
    }
    pack::step(now_ms);
    if (__atomic_load_n(&g_pins, __ATOMIC_ACQUIRE) == 0 || now_ms - g_pins_ms >= PIN_RECHECK_MS) {
        g_pins_ms = now_ms;
        int32_t bad = -1;
        for (uint32_t k = 0; k < PINS && bad < 0; ++k) {
            const int32_t row = find_row(PIN_IDS[k]);
            if (!row_stock(row)) {
                bad = row;
            }
        }
        if (bad >= 0) {
            bump(g_counters.pin_off);
        }
        __atomic_store_n(&g_pin_row, bad, __ATOMIC_RELAXED);
        __atomic_store_n(&g_pins, bad < 0 ? 1u : 2u, __ATOMIC_RELEASE);
    }
    const uint32_t c = choice();
    const uint32_t pins = __atomic_load_n(&g_pins, __ATOMIC_ACQUIRE);
    if (c != g_logged_choice || pins != g_logged_pins) {
        g_logged_choice = c;
        g_logged_pins = pins;
        log::line l;
        l.s("menu backdrop: ").s(choice_name(c));
        if (pins == 2) {
            const int32_t row = __atomic_load_n(&g_pin_row, __ATOMIC_RELAXED);
            l.s(" (off: ").s(row >= 0 ? patch::SITES[row].id : "?").s(" is not stock, the backdrop stays black)");
        }
        log::post(pins == 2 && c != ILC_MENU_BACKDROP_BLACK ? log::WARNING : log::INFO, l);
    }
    const uint64_t rendered = __atomic_load_n(&g_counters.rendered, __ATOMIC_RELAXED);
    if (rendered != g_logged_rendered) {
        g_logged_rendered = rendered;
        if (__atomic_load_n(&g_ready_kind, __ATOMIC_ACQUIRE) == 1) {   // the scene has its own lines below
            log::line l;
            l.s("menu backdrop: test card drawn into the RT pool texture (")
                .u(__atomic_load_n(&g_last_w, __ATOMIC_RELAXED)).s(" x ").u(__atomic_load_n(&g_last_h, __ATOMIC_RELAXED))
                .s(", format ").u(__atomic_load_n(&g_last_format, __ATOMIC_RELAXED)).s("), ").u(rendered).s(" so far");
            log::post(log::INFO, l);
        }
    }
    const scene::status_view sv = scene::status();
    if (sv.bakes != g_logged_bakes && sv.timer != 1) {
        // One line per image once its GPU time is read (log::LINE_MAX is 200 bytes).
        g_logged_bakes = sv.bakes;
        log::line l;
        l.s("menu backdrop: area image ").s(map_build::zone_key(sv.cache_zone))
            .s(sv.bake_where == scene::BW_FIELD ? " made in the field (" : " made at the open (").u(sv.cache_w)
            .s(" x ").u(sv.cache_h).s(", oval flat 0.").u(sv.cache_flat_x1000 / 100).u(sv.cache_flat_x1000 / 10 % 10)
            .s("; pack ");
        if (sv.bake_pack_reused != 0) {
            l.s("kept");
        } else {
            l.s(sv.bake_pack_source == 2 ? "file " : "built ").u(sv.bake_pack_ms).s(" ms");
        }
        l.s(", upload ").u(sv.bake_upload_frames).s(" frames ").u(sv.bake_upload_ms).s(" ms, draw ").u(sv.bake_us / 1000)
            .s(".").u(sv.bake_us / 100 % 10).s(" ms");
        if (sv.timer == 2) {
            l.s(", gpu ").u(sv.bake_gpu_us / 1000).s(".").u(sv.bake_gpu_us / 100 % 10).s(" ms");
        }
        l.s(")");
        log::post(log::INFO, l);
        const uint32_t ready = __atomic_load_n(&g_prebuilt_ms, __ATOMIC_RELAXED);
        if (sv.bake_where == scene::BW_FIELD && ready != 0) {
            log::line p;
            p.s("menu backdrop: prebuild ready ").u(ready).s(" ms after the zone was first seen");
            log::post(log::INFO, p);
        }
    }
    const uint64_t opens = __atomic_load_n(&g_counters.opens_ready, __ATOMIC_RELAXED) +
                           __atomic_load_n(&g_counters.opens_late, __ATOMIC_RELAXED);
    if (opens != g_logged_opens) {
        g_logged_opens = opens;
        log::line l;
        l.s("menu backdrop: open in zone ").s(map_build::zone_key(__atomic_load_n(&g_open_zone, __ATOMIC_RELAXED)))
            .s(", location ").u(__atomic_load_n(&g_open_where, __ATOMIC_RELAXED)).s(": area image ready before open: ");
        if (__atomic_load_n(&g_open_ready, __ATOMIC_RELAXED) != 0) {
            l.s("yes");
        } else {
            l.s("no (shown after ").u(__atomic_load_n(&g_open_ms, __ATOMIC_RELAXED)).s(" ms");
            const uint32_t fade = __atomic_load_n(&g_fade_ms, __ATOMIC_RELAXED);
            if (fade != 0) {
                l.s(", faded in over ").u(fade).s(" ms");
            }
            l.s(")");
        }
        l.s("; ").s(sv.sigma_x100 == 0 ? "no blur" : sv.soft != 0 ? "soft blur" : "normal blur")
            .s(sv.graded != 0 ? ", graded" : ", not graded").s(", ovals ")
            .u(sv.ovals);
        log::post(log::INFO, l);
    }
    const uint32_t composes = static_cast<uint32_t>(__atomic_load_n(&g_counters.composes, __ATOMIC_RELAXED));
    if (composes != g_logged_composes) {
        g_logged_composes = composes;
        log::line l;
        l.s("menu backdrop: ovals now ").u(sv.ovals).s(" (generation ").u(__atomic_load_n(&g_drawn_oval_seen, __ATOMIC_RELAXED))
            .s(", composed again ").u(composes).s(" so far)");
        log::post(log::INFO, l);
    }
    const uint32_t ls1 = __atomic_load_n(&g_load_seq, __ATOMIC_ACQUIRE);
    if ((ls1 & 1u) == 0 && ls1 != g_logged_load) {
        uint32_t r[6];
        for (uint32_t k = 0; k < 6; ++k) {
            r[k] = __atomic_load_n(&g_load_rec[k], __ATOMIC_RELAXED);
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&g_load_seq, __ATOMIC_RELAXED) == ls1) {
            g_logged_load = ls1;
            log::line l;
            l.s("zone load: location ").u(r[0]).s(" -> ").u(r[1]).s(", HUD shown after ").u(r[2])
                .s(" ms; ours meanwhile: UI tick ");
            if (r[3] == NOT_TIMED) {
                l.s("n/a");
            } else {
                l.u(r[3] / 1000).s(".").u(r[3] / 100 % 10).s(" ms");
            }
            l.s(", frame hook ").u(r[4] / 1000).s(".").u(r[4] / 100 % 10).s(" ms, scene packs built ").u(r[5]);
            log::post(log::INFO, l);
        }
    }
    const uint64_t failed = __atomic_load_n(&g_counters.render_failed, __ATOMIC_RELAXED);
    if (failed != g_logged_failed) {
        g_logged_failed = failed;
        log::line l;
        const status_view v = status();
        l.s("menu backdrop: the texture was refused (why ").u(v.why).s(" ").s(why_text(v.why)).s(", pool ")
            .u(v.pool_w).s(" x ").u(v.pool_h).s(" buffers ").u(v.pool_buffers).s(" flags ").x(v.pool_flags)
            .s(" bound ").u(v.pool_created).s(" resource ").u(v.pool_resource).s(" code ").u(v.create_code)
            .s("; drawn ").u(v.width).s(" x ").u(v.height).s(" format ").u(v.format).s(", gpu ").i(v.gpu)
            .s(", scene ").i(v.scene);
        if (v.why == RW_PACK) {
            const pack::status_view pv = pack::status();
            l.s(", pack why ").u(pv.why).s(" ").s(pack::why_text(pv.why)).s(" (").s(bdpk::error_text(pv.detail)).s(")");
        } else if (v.why == RW_UPLOAD) {
            const scene::status_view sv = scene::status();
            l.s(", object ").u(sv.failed_object).s(" texture ").u(sv.failed_texture).s(" hr ").x(
                static_cast<uint32_t>(sv.failed_hr));
        }
        l.s("): black for this open");
        log::post(log::WARNING, l);
    }
    const uint64_t acq = __atomic_load_n(&g_counters.acquire_failed, __ATOMIC_RELAXED);
    if (acq != g_logged_acquire_failed) {
        g_logged_acquire_failed = acq;
        log::line l;
        l.s("menu backdrop: the RT pool gave no usable handle (").u(acq).s(" so far)");
        log::post(log::WARNING, l);
    }
}

const counters* stats()
{
    return &g_counters;
}

status_view status()
{
    status_view v = {};
    v.choice = choice();
    v.pins = static_cast<uint8_t>(__atomic_load_n(&g_pins, __ATOMIC_ACQUIRE));
    v.state = static_cast<uint8_t>(__atomic_load_n(&g_state, __ATOMIC_ACQUIRE));
    v.ready = v.state == SLOT_LIVE &&
                      __atomic_load_n(&g_ready_gen, __ATOMIC_ACQUIRE) == __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE)
                  ? 1
                  : 0;
    v.why = __atomic_load_n(&g_why, __ATOMIC_ACQUIRE);
    v.width = __atomic_load_n(&g_last_w, __ATOMIC_RELAXED);
    v.height = __atomic_load_n(&g_last_h, __ATOMIC_RELAXED);
    v.format = __atomic_load_n(&g_last_format, __ATOMIC_RELAXED);
    v.gpu = __atomic_load_n(&g_last_gpu, __ATOMIC_RELAXED);
    v.pool_w = __atomic_load_n(&g_pool[0], __ATOMIC_RELAXED);
    v.pool_h = __atomic_load_n(&g_pool[1], __ATOMIC_RELAXED);
    v.pool_buffers = __atomic_load_n(&g_pool[2], __ATOMIC_RELAXED);
    v.pool_flags = __atomic_load_n(&g_pool[3], __ATOMIC_RELAXED);
    v.pool_created = __atomic_load_n(&g_pool[4], __ATOMIC_RELAXED);
    v.pool_resource = __atomic_load_n(&g_pool[5], __ATOMIC_RELAXED);
    v.create_code = __atomic_load_n(&g_create_code, __ATOMIC_RELAXED);
    v.pin_row = __atomic_load_n(&g_pin_row, __ATOMIC_RELAXED);
    v.kind = v.ready != 0 ? __atomic_load_n(&g_ready_kind, __ATOMIC_ACQUIRE) : 0;
    v.scene = __atomic_load_n(&g_last_scene, __ATOMIC_RELAXED);
    v.oval_gen = __atomic_load_n(&g_oval_gen, __ATOMIC_ACQUIRE);
    v.oval_drawn = __atomic_load_n(&g_drawn_oval_seen, __ATOMIC_RELAXED);
    v.ovals = __atomic_load_n(&g_oval_n, __ATOMIC_RELAXED);
    return v;
}

const char* why_text(uint32_t why)
{
    switch (why) {
    case RW_NONE: return "none";
    case RW_HANDLE: return "handle or texture unreadable";
    case RW_BUFFERS: return "not one buffer";
    case RW_VTABLE: return "resource outside d3d11";
    case RW_QUERY: return "not a 2D texture";
    case RW_DESC: return "texture desc does not fit";
    case RW_DEVICE: return "another device";
    case RW_DRAW: return "draw failed";
    case RW_WAITED: return "overlay objects missing";
    case RW_NO_RESOURCE: return "no D3D11 resource after the engine create";
    case RW_CREATE: return "engine create failed";
    case RW_PACK: return "scene pack refused";
    case RW_UPLOAD: return "scene upload failed";
    case RW_SCENE: return "scene draw failed";
    default: return "?";
    }
}

// ---- host tests ----
void test_reset()
{
    pack::test_reset();
    scene::test_reset();
    volatile uint64_t* field = &g_counters.acquired;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_choice = ILC_MENU_BACKDROP_BLACK;
    g_focus = ILC_MENU_FOCUS_SHARP;
    g_force_pins = -1;
    g_pins = 0;
    g_pins_ms = 0;
    g_pin_row = -1;
    g_test_api = nullptr;
    g_test_result = -1;
    g_force_location = -1;
    g_seq = 0;
    g_state = SLOT_NONE;
    g_handle = 0;
    g_gen = 0;
    g_frames = 0;
    g_busy = 0;
    g_ready_gen = 0;
    g_ready_tex = 0;
    g_failed_gen = 0;
    g_why = RW_NONE;
    g_dead = 0;
    g_faults = 0;
    g_ready_kind = 0;
    g_last_scene = -1;
    g_handle_choice = 0;
    g_handle_focus = 0;
    g_wait_gen = 0;
    g_wait_frames = 0;
    g_create_gen = 0;
    g_last_w = 0;
    g_last_h = 0;
    g_last_format = 0;
    g_last_gpu = -1;
    g_create_code = 0;
    for (uint32_t k = 0; k < 6; ++k) {
        g_pool[k] = 0;
    }
    g_release_mark = 0;
    g_release_ticks = 0;
    g_retry_ticks = 0;
    g_logged_choice = 0xFF;
    g_logged_pins = 0;
    g_logged_rendered = 0;
    g_logged_failed = 0;
    g_logged_acquire_failed = 0;
    g_logged_bakes = 0;
    g_logged_opens = 0;
    g_handle_zone = NO_ZONE;
    g_handle_first = 0;
    g_open_qpc = 0;
    g_open_location = 0;
    g_zone_now = NO_ZONE;
    g_size_w = 0;
    g_size_h = 0;
    g_failed_key = 0;
    g_given_up_gen = 0;
    g_force_field = -1;
    g_visit_handles = 0;
    g_settle_location = 0;
    g_settle_ticks = 0;
    g_settle_zone = NO_ZONE;
    g_want_key = 0;
    g_want_gen = 0;
    g_want_field = 0;
    g_failed_zone = NO_ZONE;
    g_zone_qpc = 0;
    g_prebuilt_ms = 0;
    g_hud_zone = NO_ZONE;
    g_seen_loc = 0;
    g_loc_ms = 0;
    g_test_beat = 0;
    g_load_loc = 0;
    g_load_t0 = 0;
    g_load_from = 0;
    g_load_seq = 0;
    g_logged_load = 0;
    g_format_hint = FORMAT_RGBA8;
    g_fade_gen = 0;
    g_fade_t0 = 0;
    g_fade_ms = FADE_MS;
    g_fade_elapsed = -1;
    g_open_ready = 0;
    g_open_ms = 0;
    g_open_zone = NO_ZONE;
    g_open_where = 0;
    test_reset_ovals();
    g_fade_fails = 0;
    g_logged_composes = 0;
}

void test_set_base(uintptr_t image_base) { g_base = image_base; }
void test_set_api(const game_api* a) { __atomic_store_n(&g_test_api, a, __ATOMIC_RELEASE); }
void test_force_pins(int32_t ok) { __atomic_store_n(&g_force_pins, ok, __ATOMIC_RELEASE); }
void test_set_choice(uint8_t c)
{
    __atomic_store_n(&g_choice, c <= ILC_MENU_BACKDROP_SCENE ? uint32_t{c} : 0u, __ATOMIC_RELEASE);
}
void test_set_focus(uint8_t f)
{
    __atomic_store_n(&g_focus, f == ILC_MENU_FOCUS_SOFT ? 1u : 0u, __ATOMIC_RELEASE);
}
void test_force_location(int64_t location) { __atomic_store_n(&g_force_location, location, __ATOMIC_RELEASE); }
void test_render_result(int32_t drawn) { __atomic_store_n(&g_test_result, drawn, __ATOMIC_RELEASE); }
uint32_t test_frames() { return __atomic_load_n(&g_frames, __ATOMIC_ACQUIRE); }
void test_force_field(int32_t settled) { __atomic_store_n(&g_force_field, settled, __ATOMIC_RELEASE); }
void test_set_beat(uint64_t ms) { __atomic_store_n(&g_test_beat, ms, __ATOMIC_RELEASE); }
void test_age_load(uint32_t ms)
{
    LARGE_INTEGER hz;
    if (g_load_t0 != 0 && QueryPerformanceFrequency(&hz) && hz.QuadPart > 0) {
        g_load_t0 -= static_cast<uint64_t>(ms) * static_cast<uint64_t>(hz.QuadPart) / 1000ull;
    }
}
void test_set_fade(uint32_t ms, int64_t elapsed_ms)
{
    __atomic_store_n(&g_fade_ms, ms, __ATOMIC_RELEASE);
    __atomic_store_n(&g_fade_elapsed, elapsed_ms, __ATOMIC_RELEASE);
}
void test_reset_ovals()
{
    g_oval_seq = 0;
    g_oval_gen = 0;
    g_oval_n = 0;
    for (uint32_t k = 0; k < OVAL_WORDS; ++k) {
        g_oval_bits[k] = 0;
    }
    g_oval_last_n = 0;
    g_drawn_oval_gen = 0;
    g_drawn_oval_seen = 0;
    g_oval_try_gen = 0;
    g_oval_tries = 0;
}
void test_hold_ovals(uint32_t on)
{
    const uint32_t s = __atomic_load_n(&g_oval_seq, __ATOMIC_ACQUIRE);
    if ((on != 0) != ((s & 1u) != 0)) {
        __atomic_store_n(&g_oval_seq, s + 1, __ATOMIC_RELEASE);
    }
}
uint32_t test_read_ovals(scene::oval* out, uint32_t cap, uint32_t* gen)
{
    scene::compose_in in = {};
    read_ovals(&in, gen);
    for (uint32_t k = 0; k < in.count && k < cap; ++k) {
        out[k] = in.ovals[k];
    }
    return in.count;
}

}  // namespace ilc::overlay::backdrop
