// See talk_world.h.
#include "online/talk_world.h"

#include "online/page_world.h"
#include "online/world_runs.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "session/reader.h"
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

constexpr uint32_t READY_ROW = find_row("PW-07");
constexpr uint32_t SUSPEND_ROW = find_row("PW-08");
static_assert(READY_ROW < patch::SITE_COUNT && patch::SITES[READY_ROW].subsystem == ILC_SITE_SUBSYS_CORE && patch::island::is_call_row(READY_ROW), "PW-07 is an optional CORE call row");
static_assert(SUSPEND_ROW < patch::SITE_COUNT && patch::SITES[SUSPEND_ROW].subsystem == ILC_SITE_SUBSYS_CORE && !patch::island::is_call_row(SUSPEND_ROW), "PW-08 is an optional CORE MinHook row");

constexpr uintptr_t AFTER_READY = 0x310F17;      // VA
constexpr uintptr_t RETURN = 0x305CB4;           // VA: a `ret`
constexpr uintptr_t HOLD_BATTLE = 0x35AB20;      // VA: the two halves of the command suspendbattle
constexpr uintptr_t STOP_UNITS = 0x35A680;       // VA

constexpr uintptr_t TALKS = 0x2099DB4;           // VA: s32, talks begun with the interact button
constexpr uintptr_t CONTROLLED = 0x22C7FE0;      // VA: u32 handle, the entry in the low word and its list above it
constexpr uint32_t HANDLE_PLACE = 0xFFFFF;
constexpr uintptr_t SLOT_ENTRIES = 0x209A1F0;    // VA: four pointers, the party's entries
constexpr uint32_t PARTY_SLOTS = 4;

// What may run while a pause reason is held: two u64 of 24 bytes a reason.
constexpr uintptr_t RUNS_A = 0x1FD4160;          // VA
constexpr uintptr_t RUNS_B = 0x1FD4400;          // VA
constexpr uint32_t RUNS_STRIDE = 24;
constexpr uint32_t TALK_REASONS = 1u << 4 | 1u << 5 | 1u << 6 | 1u << 7 | 1u << 0x11;
// Bits 1 to 4 of each byte: the party without its leader and the three groups of everybody else. 25 to 28: effects and bodies.
constexpr uint32_t OTHERS_A = 0x1E1E1E1E;        // NOTADDR
constexpr uint32_t OTHERS_B = 0x0E1E7F1E;        // NOTADDR

// A list of entries.
constexpr uint32_t ENTRY_LISTS = 3;
constexpr uint32_t LIST_TABLE = 8;               // pointer: u32 count, then the pointers from +8
constexpr uint32_t LIST_COUNT = 0x1D6;           // u16
constexpr uint32_t LIST_FIRST = 0x1DE;           // u16

// Each pause word of an entry waits in two: reasons to take, and the ones to give back behind it.
constexpr uint32_t ENTRY_PAUSED = 9;             // u8, bit 7: a talk stopped this party member
constexpr uint8_t PAUSED_BY_TALK = 0x80;
constexpr uint32_t ENTRY_TALKS = 0xB;            // u8, bit 3: the one talked to
constexpr uint8_t TALKED_TO = 8;
constexpr uint32_t ENTRY_BODY = 0xC0;
constexpr uint32_t ACTOR_PAUSES = 0xED0;         // behind the pointer at sf::ENTRY_ACTOR
constexpr uint32_t ENTRY_TAKES = 0x110;
constexpr uint32_t BODY_TAKES[] = {0x15C, 0x168, 0x174};
constexpr uint32_t ACTOR_TAKES[] = {0x4C, 0x50, 0x54};
constexpr uint32_t GIVES = 4;
constexpr uint32_t ACTOR_GIVES = 0xC;

enum talk_state : uint32_t { NO_TALK, TALK, SCENE };

// What no plain talk uses and every scene that begins with one does.
constexpr uint16_t SCENE_COMMANDS[] = {
    0x052, 0x07D, 0x07E,                       // cameras
    0x0E7, 0x0E8, 0x0EB, 0x0EC, 0x11B, 0x4B3,  // scenes
    0x368, 0x36A,                              // films
    0x147, 0x498, 0x3B1, 0x40D, 0x50F, 0x3EB,  // the party hidden, placed or loaded
    0x213, 0x542, 0x3EC, 0x479,                // lifts and doors that move everybody, chocobos, foes hidden
};

uintptr_t g_base = sf::IMAGE_VA;
volatile uint32_t g_state = NO_TALK;
bool g_suspend_armed = false;
bool g_hold_owed = false;    // the script asked to stop the battle; a scene still gets it
void (*g_test_hold)() = nullptr;
void (*g_test_idle)() = nullptr;

uintptr_t at(uintptr_t va) { return g_base + (va - sf::IMAGE_VA); }

volatile uint32_t& word(uintptr_t address) { return *reinterpret_cast<volatile uint32_t*>(address); }

uint32_t state() { return __atomic_load_n(&g_state, __ATOMIC_ACQUIRE); }

bool somebody_talks()
{
    session::game_reader r(g_base);
    uint32_t talks = 0;
    return r.u32(r.global(TALKS), &talks) && static_cast<int32_t>(talks) > 0;
}

void give_back(uintptr_t takes, uint32_t behind, uint32_t bit)
{
    word(takes) &= ~bit;
    word(takes + behind) |= bit;
}

void go_on(session::game_reader& r, uintptr_t entry, uint32_t bit)
{
    uintptr_t body = 0;
    uintptr_t actor = 0;
    give_back(entry + ENTRY_TAKES, GIVES, bit);
    if (r.ptr(entry + ENTRY_BODY, &body) && body != 0) {
        for (const uint32_t takes : BODY_TAKES) {
            give_back(body + takes, GIVES, bit);
        }
    }
    if (r.ptr(entry + sf::ENTRY_ACTOR, &actor) && actor != 0) {
        for (const uint32_t takes : ACTOR_TAKES) {
            give_back(actor + ACTOR_PAUSES + takes, ACTOR_GIVES, bit);
        }
    }
}

template <class F>
void each_other_entry(session::game_reader& r, uint32_t leader, F&& visit)
{
    for (uint32_t n = 0; n < ENTRY_LISTS; ++n) {
        const uintptr_t list = r.global(sf::SCRIPT_SETS + n * sf::SCRIPT_SET_SIZE);
        uint8_t flags = 0;
        uint16_t first = 0;
        uint16_t count = 0;
        uintptr_t table = 0;
        uint32_t room = 0;
        if (!r.u8(list + sf::SET_FLAGS, &flags) || (flags & 1) == 0 || !r.u16(list + LIST_FIRST, &first) || !r.u16(list + LIST_COUNT, &count) ||
            !r.ptr(list + LIST_TABLE, &table) || table == 0 || !r.u32(table, &room)) {
            continue;
        }
        for (uint32_t k = first; k < uint32_t{first} + count && k < room; ++k) {
            uintptr_t entry = 0;
            uint8_t talks = 0;
            if ((n << 16 | k) != leader && r.ptr(table + 8 + k * 8, &entry) && entry != 0 && r.u8(entry + ENTRY_TALKS, &talks) && (talks & TALKED_TO) == 0) {
                visit(entry);
            }
        }
    }
}

// The reasons are taken again at any time of a talk, and the party is stopped beside them.
void others_go_on(session::game_reader& r)
{
    uint32_t held = 0;
    uint32_t leader = 0;
    if (!r.u32(r.global(wf::REASONS_HELD), &held) || !r.u32(r.global(CONTROLLED), &leader)) {
        return;
    }
    leader &= HANDLE_PLACE;
    bool changed = false;
    for (uint32_t reason = 0; reason < 32; ++reason) {
        const uint32_t bit = 1u << reason;
        if ((held & TALK_REASONS & bit) == 0) {
            continue;
        }
        volatile uint32_t& a = word(at(RUNS_A) + reason * RUNS_STRIDE);
        volatile uint32_t& b = word(at(RUNS_B) + reason * RUNS_STRIDE);
        if ((a & OTHERS_A) == OTHERS_A && (b & OTHERS_B) == OTHERS_B) {
            continue;
        }
        a |= OTHERS_A;
        b |= OTHERS_B;
        each_other_entry(r, leader, [&](uintptr_t entry) { go_on(r, entry, bit); });
        changed = true;
    }
    uintptr_t table = 0;
    uintptr_t own = 0;
    if (r.ptr(r.global(sf::SCRIPT_SETS + LIST_TABLE), &table) && table != 0) {
        r.ptr(table + 8 + (leader & 0xFFFF) * 8, &own);
    }
    for (uint32_t s = 0; s < PARTY_SLOTS; ++s) {
        uintptr_t entry = 0;
        uint8_t paused = 0;
        if (r.ptr(r.global(SLOT_ENTRIES + s * 8), &entry) && entry != 0 && entry != own && r.u8(entry + ENTRY_PAUSED, &paused) && (paused & PAUSED_BY_TALK) != 0) {
            *reinterpret_cast<volatile uint8_t*>(entry + ENTRY_PAUSED) = static_cast<uint8_t>(paused & ~PAUSED_BY_TALK);
            changed = true;
        }
    }
    if (changed) {
        *reinterpret_cast<volatile uint8_t*>(at(wf::REASONS_DIRTY)) = 1;
        apply_pauses_now();
    }
}

void become(uint32_t next)
{
    __atomic_store_n(&g_state, next, __ATOMIC_RELEASE);
    clock_runs(next == TALK, TALK_REASONS);
    patch::set_site_armed(READY_ROW, next == TALK);
    watch_commands(next == TALK);
}

// A row that is missing leaves the talk what it was: a stop for all.
void begin()
{
    become(TALK);
    if (!patch::row_open(READY_ROW) || !patch::row_open(SUSPEND_ROW) || !commands_watched() || !clock_row_open()) {
        become(SCENE);
    }
}

int32_t ready(ctx* c, uint32_t)
{
    if (state() != TALK) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 1;
    c->resume = at(AFTER_READY);
    return patch::RESUME;
}

// Before the first frame of a talk is over, so the counter is asked and not the state.
int32_t suspends(ctx* c, uint32_t)
{
    if (!g_suspend_armed || state() == SCENE || !somebody_talks()) {
        return patch::RUN_ORIGINAL;
    }
    g_hold_owed = true;
    c->rax = 0;
    c->resume = at(RETURN);
    return patch::RESUME;
}

}

void talk_world_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_suspend_armed = g_hold_owed = false;
    __atomic_store_n(&g_state, uint32_t{NO_TALK}, __ATOMIC_RELEASE);
    const struct {
        uint32_t row;
        patch::handler_fn fn;
    } hooks[] = {{READY_ROW, ready}, {SUSPEND_ROW, suspends}};
    for (const auto& h : hooks) {
        patch::set_site_armed(h.row, false);
        patch::set_handler(h.row, h.fn);
    }
}

void talk_world_frame(bool wanted)
{
    if (wanted != g_suspend_armed) {
        g_suspend_armed = wanted;
        patch::set_site_armed(SUSPEND_ROW, wanted);
    }
    const bool talks = wanted && somebody_talks();
    if (!talks) {
        if (state() != NO_TALK) {
            become(NO_TALK);
        }
        g_hold_owed = false;
        return;
    }
    if (state() == NO_TALK) {
        begin();
    }
    if (state() == TALK) {
        session::game_reader r(g_base);
        others_go_on(r);
    }
}

bool talk_goes_on() { return state() == TALK; }

void talk_runs_command(uint32_t id)
{
    bool scene = false;
    for (const uint16_t c : SCENE_COMMANDS) {
        scene = scene || c == id;
    }
    if (!scene || state() != TALK) {
        return;
    }
    become(SCENE);
    if (g_hold_owed) {
        g_hold_owed = false;
        (g_test_hold != nullptr ? g_test_hold : reinterpret_cast<void (*)()>(at(HOLD_BATTLE)))();
        (g_test_idle != nullptr ? g_test_idle : reinterpret_cast<void (*)()>(at(STOP_UNITS)))();
    }
}

void test_talk_stops(void (*hold)(), void (*idle)())
{
    g_test_hold = hold;
    g_test_idle = idle;
}

int32_t test_talk_suspends()
{
    ctx c = {};
    return suspends(&c, 0);
}

int32_t test_talk_ready(uint32_t* answer)
{
    ctx c = {};
    const int32_t result = ready(&c, 0);
    *answer = static_cast<uint32_t>(c.rax);
    return result;
}

}
