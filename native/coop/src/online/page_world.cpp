// See page_world.h.
#include "online/page_world.h"

#include <string.h>

#include "online/roster.h"
#include "online/talk_world.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "runtime/game_thread.h"
#include "session/world.h"
#include "wait/wait_facts.h"

namespace ilc::online {
namespace {

using patch::ctx;
namespace sf = session::facts;
namespace wf = wait::facts;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr uint32_t find_row(const char* id)
{
    uint32_t r = 0;
    while (r < patch::SITE_COUNT && !same_id(patch::SITES[r].id, id)) {
        ++r;
    }
    return r;
}

constexpr uint32_t TICK_ROW = find_row("PW-02");
constexpr uint32_t STICK_ROW = find_row("PW-03");
constexpr uint32_t CLOSE_ROW = find_row("PW-04");
constexpr uint32_t ACTION_ROW = find_row("PW-05");
constexpr uint32_t COMMAND_ROW = find_row("PW-06");
constexpr uint32_t PAGE_ROWS[] = {STICK_ROW, CLOSE_ROW, ACTION_ROW, COMMAND_ROW};

constexpr bool optional_core(uint32_t row, bool call)
{
    return row < patch::SITE_COUNT && patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE &&
           (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0 && patch::island::is_call_row(row) == call;
}
static_assert(optional_core(TICK_ROW, true) && optional_core(STICK_ROW, true) && optional_core(CLOSE_ROW, true), "optional CORE call rows");
static_assert(optional_core(ACTION_ROW, false) && optional_core(COMMAND_ROW, false), "optional CORE MinHook rows");

constexpr uintptr_t AFTER_TICK = 0x22BA28;       // VA
constexpr uintptr_t AFTER_STICK = 0x358D4C;      // VA
constexpr uintptr_t RETURN = 0x305CB4;           // VA: a `ret`

constexpr uint8_t MODE_PAGE = 3;
constexpr uint8_t MODE_FIELD = 2;
constexpr uint32_t MAIN_MENU = 2;
constexpr uint32_t SHOP = 10;
constexpr uint32_t BATTLE_MENUS = 1u << 1 | 1u << 3 | 1u << 4;   // by id: the command menu in both modes, the choice of a leader
constexpr int32_t BATTLE_MENU_REASONS[] = {0, 2};
constexpr int32_t REASON_PAGE = 0xD;             // taken for every full screen page
constexpr uintptr_t LOGIC_EVERY_FRAME = 0x1DFE0C0;  // VA: u32, 1 while a page is open: everything moves at double speed at 60 frames
constexpr uintptr_t STICK_TILT = 0x22C8008;    // VA: float, how far the stick is pushed
constexpr uintptr_t AT_60 = 0x1F82E38;           // VA: u32
constexpr uintptr_t FRAME_TICKS = 0x1F3DA18;     // VA: u32, screen refreshes a frame
constexpr uintptr_t REBUILD = 0x2ADD930;         // VA: two u8 of the task that builds the party's bodies
constexpr uintptr_t MODELS_RELOAD = 0x2EBF3E0;   // VA: u32
constexpr uintptr_t SAVE_WRITES = 0x2CA99B0;     // VA: u32, 1 = a file is being written
constexpr uintptr_t NEXT_AREA = 0x1EED064;       // VA: s32, -1 = none
constexpr uintptr_t PRESENTATION = 0x22C2160;    // VA: u32, 0 = no action with a scene of its own
constexpr uintptr_t LEADER_REQUESTS = 0x22C83E8; // VA: u32
constexpr uint32_t GAME_OVER = 0x100;
constexpr uint32_t LINES_PART = 0x5380;          // of the UI manager
constexpr uint32_t BAGS_PART = 0x57E0;

// Where the party stood when the page opened: 0x326D60 puts everybody back there.
constexpr uintptr_t PLACES_HELD = 0x22C25A0;     // VA: bit 0
constexpr uintptr_t PLACES = 0x22C25B0;          // VA: four of them
constexpr uint32_t PLACE_BYTES = 0x30;
constexpr uint32_t PLACE_AT = 0x10;
constexpr uint32_t PLACE_FACING = 0x20;
constexpr uint8_t NOBODY = 0xFF;
constexpr uint32_t ACTOR_OBJECT = 0x10;
constexpr uint8_t ACTOR_HAS_OBJECT = 8;
constexpr uint32_t OBJECT_KIND = 3;              // u8, the kind in its top three bits; 1 and 3 have a body

// The script machine.
constexpr uint32_t STACK_BYTES = 0x280;
constexpr uint32_t STATE_WAITS = 0x15;           // u8 of a command's state
constexpr uint32_t OBJECT_SET = 0x15;            // u8 of a script object: 0 to 2 the world, 3 and 4 the page's own
constexpr uint32_t WORLD_SETS = 3;
constexpr uint32_t COMMANDS = 0x600;
constexpr uint32_t HELD_MAX = 64;

constexpr uint16_t WAITING_COMMANDS[] = {
    0x00E, 0x09B, 0x589,                                       // control taken away
    0x00F, 0x010, 0x082, 0x145, 0x14A, 0x1FE, 0x1FF,           // messages and questions
    0x178, 0x179,                                              // signs
    0x08D, 0x0B6, 0x0D0, 0x158, 0x16F, 0x08A, 0x3B5,           // area change, fades, masks
    0x0E7, 0x0E8, 0x0EB, 0x0EC, 0x198, 0x297, 0x368, 0x36A,    // scenes and films
    0x205, 0x207, 0x209, 0x147, 0x498,                         // the party hidden or changed for a summon
    0x353, 0x354, 0x355, 0x358, 0x35B, 0x35C, 0x3CD, 0x3E0, 0x3EB, 0x57D,
    0x069, 0x587, 0x4D8,                                       // battle stopped, game over
    0x2A8, 0x37C, 0x48D,                                       // windows and pages
    0x052, 0x055, 0x07D, 0x07E,                                // cameras
};

struct command_set {
    uint64_t bits[COMMANDS / 64];
};

constexpr command_set waiting_set()
{
    command_set s = {};
    for (const uint16_t id : WAITING_COMMANDS) {
        s.bits[id / 64] |= uint64_t{1} << (id % 64);
    }
    return s;
}
constexpr command_set WAITING = waiting_set();

// A command that waits before its start: its values are still on the one stack every script uses.
struct held_command {
    uint64_t state;          // 0 = free
    uint32_t word;
    uint32_t location;
    uint8_t stack[STACK_BYTES];
};

uintptr_t g_base = sf::IMAGE_VA;
bool g_wanted = false;
bool g_refused = false;      // a row is missing: pages stop the world as in the original
bool g_page = false;         // steps began under the page that is open
bool g_watch = false;        // a talk goes on
uint32_t g_menu = 0;         // the battle menu that is open
uint32_t g_menu_let = 0;     // its pause reasons that were let go
uint32_t g_due = 0;
uint32_t g_held_count = 0;
held_command g_held[HELD_MAX];
volatile uint32_t g_in_step = 0;
volatile uint64_t g_step_at = 0;
volatile int32_t g_forced = -1;
const page_calls* g_test_calls = nullptr;

uintptr_t at(uintptr_t va) { return g_base + (va - sf::IMAGE_VA); }

template <class T>
volatile T& global(uintptr_t va)
{
    return *reinterpret_cast<volatile T*>(at(va));
}

template <class F>
void game_fn(uintptr_t address, F* out)
{
    *out = reinterpret_cast<F>(address);
}

page_calls calls_now() { return g_test_calls != nullptr ? *g_test_calls : page_calls_at(g_base); }

bool reads(session::game_reader& r, uintptr_t va, uint32_t want)
{
    uint32_t v = 0;
    return r.u32(r.global(va), &v) && v == want;
}

bool page_runs_on(uint32_t id) { return id == MAIN_MENU || (id == SHOP && talk_goes_on()); }

bool page_up(session::game_reader& r)
{
    uint8_t mode = 0;
    uint32_t id = 0;
    return r.u8(r.global(wf::GAME_MODE), &mode) && mode == MODE_PAGE && reads(r, wf::FRONTEND_FLAG, 1) &&
           r.u32(r.global(wf::FRONTEND_ID), &id) && page_runs_on(id & wf::FRONTEND_ID_MASK);
}

bool party_builds(session::game_reader& r)
{
    uint16_t task = 0;
    return !r.u16(r.global(REBUILD), &task) || task != 0 || party_loads(r) || !reads(r, MODELS_RELOAD, 0);
}

bool rides(session::game_reader& r)
{
    uintptr_t battle = 0;
    uint32_t mode = 0;
    return !r.ptr(r.global(sf::BATTLE_STATE_PTR), &battle) || battle == 0 || !r.u32(battle + sf::MODE_BITS, &mode) || (mode & sf::MODE_CHOCOBO) != 0;
}

// No scene, area change, rebuilt body, save or game over on its way.
bool world_is_free(session::game_reader& r)
{
    uint8_t control = 0;
    uint32_t save = 0;
    uint32_t asked = 0;
    return session::control_here(r, &control) && (control != 0 || talk_goes_on()) && reads(r, NEXT_AREA, 0xFFFFFFFF) && reads(r, PRESENTATION, 0) &&   // NOTADDR
           r.u32(r.global(SAVE_WRITES), &save) && save != 1 && r.u32(r.global(LEADER_REQUESTS), &asked) && (asked & GAME_OVER) == 0 &&
           !party_builds(r) && !rides(r);
}

bool map_is_ready(const page_calls& calls)
{
    return calls.map_waits() == 0 && (calls.bodies_wait() == 0 || calls.screen_waits() == 0);
}

void arm_page(bool on)
{
    for (const uint32_t row : PAGE_ROWS) {
        patch::set_site_armed(row, on || (row == COMMAND_ROW && g_held_count != 0) || (g_watch && (row == COMMAND_ROW || row == ACTION_ROW)));
    }
}

bool open_page()
{
    arm_page(true);
    for (const uint32_t row : PAGE_ROWS) {
        if (!patch::row_open(row)) {
            g_refused = true;
            arm_page(false);
            return false;
        }
    }
    g_page = true;
    g_due = 0;
    return true;
}

void close_page()
{
    g_page = false;
    arm_page(false);
}

void free_members(session::game_reader& r, const page_calls& calls)
{
    uintptr_t battle = 0;
    uint16_t member[sf::LAYOUT_ENTRIES] = {};
    if (!r.ptr(r.global(sf::BATTLE_STATE_PTR), &battle) || battle == 0 ||
        !r.read(battle + sf::LAYOUT_TABLE + sf::LAYOUT_CURRENT * sf::LAYOUT_STRIDE, member, sizeof(member))) {
        return;
    }
    for (const uint16_t m : member) {
        if (const uintptr_t actor = m < NOBODY ? calls.body_of(static_cast<uint8_t>(m)) : 0) {
            calls.may_swap(actor);
        }
    }
}

// What the field's own loop does in a frame, without its camera, its windows and what the menu's loop does as well.
int32_t world_step(session::game_reader& r, const page_calls& calls, uint32_t ticks)
{
    volatile uint8_t& mode = global<uint8_t>(wf::GAME_MODE);
    const uint32_t every_frame = global<uint32_t>(LOGIC_EVERY_FRAME);
    const uint32_t frame_ticks = global<uint32_t>(FRAME_TICKS);
    __atomic_store_n(&g_in_step, 1u, __ATOMIC_RELEASE);
    global<uint32_t>(LOGIC_EVERY_FRAME) = ticks == 1 ? 0 : every_frame;
    global<uint32_t>(FRAME_TICKS) = ticks;
    mode = MODE_FIELD;
    if ((global<uint32_t>(wf::REASONS_HELD) & 1u << REASON_PAGE) != 0) {
        calls.let_go(REASON_PAGE, -1);
        calls.menu_keys();
    }
    calls.apply_pauses();
    const int32_t result = calls.tick(0, 1);
    uintptr_t manager = 0;
    if (mode == MODE_FIELD && !party_builds(r) && reads(r, NEXT_AREA, 0xFFFFFFFF)) {   // NOTADDR
        calls.doors();
        calls.motions();
        calls.effects();
        if (r.ptr(r.global(sf::UI_MANAGER_PTR), &manager) && manager != 0) {
            calls.lines(manager + LINES_PART);
            calls.bags(manager + BAGS_PART);   // the 14th bag finds no free mark without it, and the game reads through null
        }
        calls.numbers();
        free_members(r, calls);
    }
    if (patch::current_mode() == patch::MODE_LIVE) {
        gtq::drain();
    }
    global<uint32_t>(LOGIC_EVERY_FRAME) = every_frame;
    global<uint32_t>(FRAME_TICKS) = frame_ticks;
    if (mode == MODE_FIELD) {
        mode = MODE_PAGE;
    }
    __atomic_store_n(&g_in_step, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_step_at, patch::now_ms(), __ATOMIC_RELEASE);
    return result;
}

// The page's own objects move in the original call too, so a frame without a step keeps it.
int32_t page_tick(ctx* c, uint32_t)
{
    session::game_reader r(g_base);
    if (!g_wanted || g_refused || !page_up(r) || !world_is_free(r)) {
        return patch::RUN_ORIGINAL;
    }
    const page_calls calls = calls_now();
    if (!map_is_ready(calls) || (!g_page && !open_page())) {
        return patch::RUN_ORIGINAL;
    }
    const uint32_t need = global<uint32_t>(AT_60) != 0 ? 1 : 2;
    g_due += global<uint32_t>(FRAME_TICKS);
    if (g_due < need) {
        return patch::RUN_ORIGINAL;
    }
    g_due = g_due - need < need ? g_due - need : 0;
    c->rax = static_cast<uint32_t>(world_step(r, calls, need));
    c->resume = at(AFTER_TICK);
    return patch::RESUME;
}

// rcx = four floats. At rest, as the game writes it for a stick nobody touches.
int32_t page_stick(ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_in_step, __ATOMIC_ACQUIRE) == 0 || c->rcx == 0) {
        return patch::RUN_ORIGINAL;
    }
    float* const stick = reinterpret_cast<float*>(c->rcx);
    stick[0] = stick[1] = stick[2] = 0.0f;
    stick[3] = 1.0f;
    global<float>(STICK_TILT) = 0.0f;
    c->resume = at(AFTER_STICK);
    return patch::RESUME;
}

int32_t page_closes(ctx*, uint32_t)
{
    session::game_reader r(g_base);
    uint8_t held = 0;
    if (!g_page || party_builds(r) || !r.u8(r.global(PLACES_HELD), &held) || (held & 1) == 0) {
        return patch::RUN_ORIGINAL;
    }
    const page_calls calls = calls_now();
    for (uint32_t k = 0; k < 4; ++k) {
        const uintptr_t place = r.global(PLACES + k * PLACE_BYTES);
        uint8_t member = NOBODY;
        uint8_t flags = 0;
        uint8_t kind = 0;
        uintptr_t object = 0;
        const uintptr_t actor = r.u8(place, &member) && member != NOBODY ? calls.body_of(member) : 0;
        if (actor == 0 || !r.u8(actor, &flags) || (flags & ACTOR_HAS_OBJECT) == 0 || !r.ptr(actor + ACTOR_OBJECT, &object) || object == 0 ||
            !r.u8(object + OBJECT_KIND, &kind) || (kind >> 5 != 1 && kind >> 5 != 3)) {
            continue;
        }
        float* const there = reinterpret_cast<float*>(place + PLACE_AT);
        calls.place_of(object, there, there + 1, there + 2);
        *reinterpret_cast<float*>(place + PLACE_FACING) = calls.facing_of(object);
    }
    return patch::RUN_ORIGINAL;
}

// 0 = not yet: the action asks again.
int32_t page_action(ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_in_step, __ATOMIC_ACQUIRE) == 0 && !talk_goes_on()) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 0;
    c->resume = at(RETURN);
    return patch::RESUME;
}

held_command* held_for(uint64_t state)
{
    for (held_command& h : g_held) {
        if (h.state == state) {
            return &h;
        }
    }
    return nullptr;
}

void drop(held_command* h)
{
    h->state = 0;
    if (--g_held_count == 0 && !g_page && !g_watch) {
        patch::set_site_armed(COMMAND_ROW, false);
    }
}

uint32_t location_now()
{
    session::game_reader r(g_base);
    uintptr_t location = 0;
    uint32_t now = 0;
    return r.ptr(r.global(sf::LOCATION_PTR), &location) && location != 0 && r.u32(location + sf::LOCATION_CURRENT, &now) ? now : 0;
}

bool must_wait(uint32_t word, uintptr_t object)
{
    return __atomic_load_n(&g_in_step, __ATOMIC_ACQUIRE) != 0 && word < COMMANDS && (WAITING.bits[word / 64] >> (word % 64) & 1) != 0 &&
           *reinterpret_cast<const volatile uint8_t*>(object + OBJECT_SET) < WORLD_SETS;
}

// 1 = the command waits and is asked again in the next frame.
int32_t not_yet(ctx* c)
{
    c->rax = 1;
    c->resume = at(RETURN);
    return patch::RESUME;
}

// A command that starts now.
int32_t starts(uintptr_t object, uint32_t word)
{
    if (g_watch && *reinterpret_cast<const volatile uint8_t*>(object + OBJECT_SET) < WORLD_SETS) {
        talk_runs_command(word);
    }
    return patch::RUN_ORIGINAL;
}

int32_t command(ctx* c, uintptr_t object, uintptr_t stack, uint32_t word, uintptr_t state)
{
    volatile uint8_t& waits = *reinterpret_cast<volatile uint8_t*>(state + STATE_WAITS);
    held_command* h = g_held_count != 0 ? held_for(state) : nullptr;
    if (h != nullptr && (waits == 0 || h->word != word)) {
        drop(h);   // another script has the place now
        h = nullptr;
    }
    const bool hold = must_wait(word, object);
    if (h == nullptr) {
        h = hold && waits == 0 ? held_for(0) : nullptr;
        if (h == nullptr) {
            return waits == 0 ? starts(object, word) : patch::RUN_ORIGINAL;
        }
        h->state = state;
        h->word = word;
        h->location = location_now();
        memcpy(h->stack, reinterpret_cast<const void*>(stack), STACK_BYTES);
        ++g_held_count;
        waits = 1;
        return not_yet(c);
    }
    if (hold) {
        return not_yet(c);
    }
    memcpy(reinterpret_cast<void*>(stack), h->stack, STACK_BYTES);
    waits = 0;
    drop(h);
    return starts(object, word);
}

// Each reason once an opening: a pause that is taken again is the player's own.
void battle_menus_go_on()
{
    session::game_reader r(g_base);
    uint32_t up = 0;
    uint32_t id = 0;
    uint32_t held = 0;
    if (!r.u32(r.global(wf::FRONTEND_FLAG), &up) || !r.u32(r.global(wf::FRONTEND_ID), &id) || !r.u32(r.global(wf::REASONS_HELD), &held)) {
        return;
    }
    id &= wf::FRONTEND_ID_MASK;
    if (up != 1 || id > 4 || (BATTLE_MENUS >> id & 1) == 0) {
        g_menu = 0;
        return;
    }
    if (g_menu != id) {
        g_menu = id;
        g_menu_let = 0;
    }
    for (const int32_t reason : BATTLE_MENU_REASONS) {
        if ((held & ~g_menu_let & 1u << reason) != 0) {
            g_menu_let |= 1u << reason;
            calls_now().let_go(reason, -1);
        }
    }
}

bool page_steps()
{
    const uint64_t last = __atomic_load_n(&g_step_at, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&g_in_step, __ATOMIC_ACQUIRE) != 0 || (last != 0 && patch::now_ms() - last < PAGE_FRESH_MS);
}

int32_t script_command(ctx* c, uint32_t)
{
    return command(c, static_cast<uintptr_t>(c->rdx), static_cast<uintptr_t>(c->r8), static_cast<uint32_t>(c->r9),
                   *reinterpret_cast<const uintptr_t*>(c->rsp + 0x28));
}

}

page_calls page_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - sf::IMAGE_VA;
    page_calls c = {};
    game_fn(0x314020 + slide, &c.tick);           // VA
    game_fn(0x1800E0 + slide, &c.map_waits);      // VA
    game_fn(0x1800C0 + slide, &c.bodies_wait);    // VA
    game_fn(0x1EC560 + slide, &c.screen_waits);   // VA
    game_fn(wf::FN_RELEASE + slide, &c.let_go);
    game_fn(wf::FN_AGGREGATE + slide, &c.apply_pauses);
    game_fn(0x182CD0 + slide, &c.menu_keys);      // VA
    game_fn(0x36F400 + slide, &c.doors);          // VA
    game_fn(0x3323D0 + slide, &c.motions);        // VA
    game_fn(0x258D70 + slide, &c.effects);        // VA
    game_fn(0x289970 + slide, &c.lines);          // VA
    game_fn(0x3FA790 + slide, &c.bags);           // VA
    game_fn(0x3BBA60 + slide, &c.numbers);        // VA
    game_fn(0x2FEAD0 + slide, &c.may_swap);       // VA
    game_fn(0x31B770 + slide, &c.body_of);        // VA
    game_fn(0x265020 + slide, &c.place_of);       // VA
    game_fn(0x265200 + slide, &c.facing_of);      // VA
    return c;
}

void page_world_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_wanted = g_refused = g_page = g_watch = false;
    g_held_count = g_menu = g_menu_let = 0;
    memset(g_held, 0, sizeof(g_held));
    const struct {
        uint32_t row;
        patch::handler_fn fn;
    } hooks[] = {{TICK_ROW, page_tick}, {STICK_ROW, page_stick}, {CLOSE_ROW, page_closes}, {ACTION_ROW, page_action}, {COMMAND_ROW, script_command}};
    for (const auto& h : hooks) {
        patch::set_site_armed(h.row, false);
        patch::set_pinned(h.row, true);   // what a step began is finished, with co-op or without
        patch::set_handler(h.row, h.fn);
    }
}

void page_world_frame(bool wanted)
{
    if (wanted != g_wanted) {
        g_wanted = wanted;
        g_refused = false;
        patch::set_site_armed(TICK_ROW, wanted);
    }
    if (wanted) {
        battle_menus_go_on();
    }
    if (!g_page && g_held_count == 0) {
        return;
    }
    if (g_page && global<uint8_t>(wf::GAME_MODE) != MODE_PAGE) {
        close_page();
    }
    const uint32_t here = g_held_count != 0 ? location_now() : 0;
    for (held_command& h : g_held) {
        if (g_held_count != 0 && h.state != 0 && h.location != here) {
            drop(&h);   // its script went with the area
        }
    }
}

void watch_commands(bool on)
{
    g_watch = on;
    arm_page(g_page);
}

bool commands_watched() { return g_watch && patch::row_open(COMMAND_ROW) && patch::row_open(ACTION_ROW); }

void apply_pauses_now() { calls_now().apply_pauses(); }

bool page_world_runs()
{
    const int32_t forced = __atomic_load_n(&g_forced, __ATOMIC_RELAXED);
    return forced >= 0 ? forced != 0 : page_steps();
}

uint8_t mode_shown(uint8_t mode)
{
    const bool stepped = mode == MODE_FIELD && (__atomic_load_n(&g_in_step, __ATOMIC_ACQUIRE) != 0 || __atomic_load_n(&g_step_at, __ATOMIC_ACQUIRE) != 0);
    return stepped && global<uint32_t>(wf::FRONTEND_FLAG) == 1 && page_runs_on(global<uint32_t>(wf::FRONTEND_ID) & wf::FRONTEND_ID_MASK) && page_steps() ? MODE_PAGE : mode;
}

void test_page_calls(const page_calls* calls) { g_test_calls = calls; }

void test_page_runs(int32_t forced) { __atomic_store_n(&g_forced, forced, __ATOMIC_RELAXED); }

int32_t test_page_tick()
{
    ctx c = {};
    return page_tick(&c, 0);
}

int32_t test_page_closes()
{
    ctx c = {};
    return page_closes(&c, 0);
}

int32_t test_script_command(uintptr_t object, uintptr_t stack, uint32_t word, uintptr_t state, bool in_step)
{
    ctx c = {};
    __atomic_store_n(&g_in_step, in_step ? 1u : 0u, __ATOMIC_RELEASE);
    const int32_t done = command(&c, object, stack, word, state);
    __atomic_store_n(&g_in_step, 0u, __ATOMIC_RELEASE);
    return done;
}

}
