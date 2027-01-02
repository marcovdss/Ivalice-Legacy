// See visit.h.
#include "online/visit.h"

#include <string.h>

#include "online/area_start.h"
#include "online/save_facts.h"
#include "online/save_lock.h"
#include "online/unit_facts.h"
#include "online/units_here.h"
#include "online/world_hold.h"
#include "online/world_image.h"
#include "online/world_start.h"
#include "session/game_facts.h"

namespace ilc::online {
namespace {

using session::game_reader;
namespace sf = save_facts;

constexpr uint32_t PARTY_SLOTS = 4;
constexpr uint64_t KEEP_AGAIN_MS = 500;   // the own world could not be kept

enum state : uint32_t { AT_HOME, AWAY, GOING_HOME };

struct place {
    uint8_t slot;
    float at[3];
};

alignas(16) uint8_t g_own[sf::IMAGE_BYTES];   // this player's world
uint32_t g_own_location = 0;
place g_places[PARTY_SLOTS];
uint32_t g_place_count = 0;

state g_state = AT_HOME;
bool g_unlock = false;       // the memory is the player's own again, the files not yet
constexpr uint32_t NO_NUMBER = 0xFFFFFFFFu;     // NOTADDR
constexpr uint32_t ANY_LOCATION = 0xFFFFFFFFu;  // NOTADDR

uint32_t g_number = 0;
uint32_t g_location = 0;
uint32_t g_entrance = 0;
bool g_holds = false;        // the area loads from an early image
uint32_t g_tried_early = NO_NUMBER;   // once for a number
uint32_t g_starts = 0;
bool g_there = false;
bool g_from_title = false;
bool g_title_gone = false;   // since the visit began
visit_wait g_waits = VISIT_WAITS_FOR_NOTHING;
uint64_t g_keep_at = 0;
alignas(8) volatile uint32_t g_words[WORLD_WORDS];

void say_away(bool away) { __atomic_store_n(&g_words[0], away ? 1u : 0u, __ATOMIC_RELEASE); }

uint32_t word(game_reader& r, uintptr_t va, uint32_t otherwise)
{
    uint32_t v = otherwise;
    return r.u32(r.global(va), &v) ? v : otherwise;
}

// No area change and no file task waits or runs.
bool quiet(game_reader& r)
{
    uint8_t jumps = 1;
    return static_cast<int32_t>(word(r, sf::NEXT_AREA, 0)) < 0 && word(r, sf::FILE_TASK, 1) == 0 && r.u8(r.global(sf::JUMP_LOCK), &jumps) && jumps == 0;
}

void note_place(void* self, const unit_here& u)
{
    move_entry m = {};
    if (u.slot < PARTY_SLOTS && g_place_count < PARTY_SLOTS && read_place(*static_cast<game_reader*>(self), u.actor, &m)) {
        place& p = g_places[g_place_count++];
        p.slot = u.slot;
        memcpy(p.at, m.at, sizeof(p.at));
    }
}

void to_its_place(void* self, const unit_here& u)
{
    for (uint32_t i = 0; i < g_place_count; ++i) {
        if (g_places[i].slot == u.slot) {
            alignas(16) float at[4] = {g_places[i].at[0], g_places[i].at[1], g_places[i].at[2], 1};
            static_cast<const visit_calls*>(self)->put_there(u.actor, at, 0, 1);
        }
    }
}

bool keep_own(game_reader& r, const visit_calls& calls)
{
    keep_explored(r, calls);
    if (!area_here(r, &g_own_location) || gather_world(r, g_own) != WORLD_OK) {
        return false;
    }
    g_place_count = 0;
    return each_unit(r, note_place, &r);
}

// The player's camera, sound and display settings stay theirs in every world.
void put_image(game_reader& r, const uint8_t* image)
{
    uint8_t* const world = reinterpret_cast<uint8_t*>(r.global(sf::WORKING));
    uint8_t settings[sf::SETTINGS_BYTES];
    memcpy(settings, world + sf::AT_SETTINGS, sizeof(settings));
    memcpy(world, image, sf::IMAGE_BYTES);
    memcpy(world + sf::AT_SETTINGS, settings, sizeof(settings));
    world[sf::AT_KEEP_WEATHER] = 1;
    start_with_weather(static_cast<int8_t>(image[sf::AT_WEATHER]));
    *reinterpret_cast<volatile uint32_t*>(r.global(sf::FROM_A_SAVE)) = 1;
    __atomic_add_fetch(&g_words[1], 1u, __ATOMIC_RELEASE);
}

uint32_t entrance_of(const uint8_t* image)
{
    uint32_t entrance = 0;
    memcpy(&entrance, image + sf::AT_ENTRANCE, sizeof(entrance));
    return entrance;
}

// What the host's area changed while it started there. The scripts read both blocks where they are.
void settle(game_reader& r, const uint8_t* image)
{
    uint8_t* const world = reinterpret_cast<uint8_t*>(r.global(sf::WORKING));
    const uint8_t queued = world[sf::AT_JUMP_BITS] & sf::JUMP_FROM_LOAD;
    constexpr uint32_t REST = sf::AT_SETTINGS + sf::SETTINGS_BYTES;
    memcpy(world, image, sf::AT_SETTINGS);
    memcpy(world + REST, image + REST, sf::IMAGE_HEAD - REST);
    world[sf::AT_JUMP_BITS] = static_cast<uint8_t>((world[sf::AT_JUMP_BITS] & ~sf::JUMP_FROM_LOAD) | queued);
    world[sf::AT_KEEP_WEATHER] = 1;
    memcpy(reinterpret_cast<void*>(r.global(sf::FLAGS)), image + sf::AT_FLAGS, sf::FLAGS_BYTES);
    start_with_weather(static_cast<int8_t>(image[sf::AT_WEATHER]));
}

void stop_holding()
{
    g_holds = false;
    let_start_go();
}

// True while the area waits.
bool holds(game_reader& r, const visit_wish& w, bool free)
{
    uint32_t location = 0;
    const bool same = w.stay && !w.passed_by && (w.image == nullptr || (w.number == g_number && entrance_of(w.image) == g_entrance));
    const bool passed = start_held() != START_WAITS && free && area_here(r, &location) && location == g_location;
    if (keep_start_held() && same && !passed) {
        if (w.image == nullptr || w.early || start_held() != START_WAITS) {
            return true;
        }
        settle(r, w.image);
        stop_holding();
        return true;
    }
    // The area starts as the host found it. The next world is put in place as soon as this player can move.
    stop_holding();
    exits_free(!same);
    g_number = NO_NUMBER;
    g_location = same ? g_location : ANY_LOCATION;
    return false;
}

void started(uint32_t location)
{
    g_starts = world_starts();
    g_location = location;
    g_there = false;
}

void go(game_reader& r, const uint8_t* image, uint32_t location, const visit_calls& calls)
{
    put_image(r, image);
    calls.scripts_from_image();
    calls.settle_image();
    calls.start_world();
    for (int32_t group = 0; group < 4; ++group) {
        calls.end_scripts(group);
    }
    started(location);
}

void go_from_title(game_reader& r, const uint8_t* image, uint32_t location, const visit_calls& calls)
{
    put_image(r, image);
    *reinterpret_cast<volatile uint8_t*>(r.global(sf::TITLE_KIND)) = sf::KIND_SAVE;
    __atomic_and_fetch(reinterpret_cast<uint32_t*>(r.global(sf::PARTY_LOAD)), ~sf::PARTY_LOAD_SECOND, __ATOMIC_RELAXED);
    calls.start_party();
    calls.reset_menus();
    calls.scripts_from_image();
    calls.close_title();
    calls.settle_image();
    calls.ready_field();
    calls.go_to_area();
    calls.use_settings();
    started(location);
}

void arrive_home(bool own_world)
{
    g_state = AT_HOME;
    stop_holding();
    __atomic_store_n(&g_words[WORD_OWN_WORLD], own_world ? 1u : 0u, __ATOMIC_RELEASE);
    say_away(false);
    start_with_weather(ANY_WEATHER);
    release_world();
    g_unlock = true;
}

// The title has read its save files and nothing else is on the way.
bool title_quiet(game_reader& r)
{
    uint64_t party = 0;
    return static_cast<int32_t>(word(r, sf::NEXT_AREA, 0)) < 0 && word(r, sf::FILE_TASK, 1) == 0 && r.u64(r.global(sf::PARTY), &party) && party != 0;
}

visit_event begin(game_reader& r, const visit_wish& w, const visit_calls& calls)
{
    g_waits = VISIT_WAITS_FOR_NOTHING;
    if (!w.stay || w.image == nullptr || w.early || g_unlock) {
        return VISIT_NOTHING;
    }
    if (w.from_title ? !title_quiet(r) : !w.in_field || w.party_down || !quiet(r)) {
        g_waits = VISIT_WAITS_FOR_FIELD;
        return VISIT_NOTHING;
    }
    if (w.from_title) {
        g_place_count = 0;
    } else if (w.now < g_keep_at || !keep_own(r, calls)) {
        g_waits = VISIT_WAITS_FOR_OWN;
        g_keep_at = w.now < g_keep_at ? g_keep_at : w.now + KEEP_AGAIN_MS;
        return VISIT_NOTHING;
    }
    if (!world_starts_seen() || !save_lock()) {
        return VISIT_CANNOT;
    }
    if (!hold_world()) {
        g_unlock = true;
        return VISIT_CANNOT;
    }
    g_state = AWAY;
    say_away(true);
    g_number = w.number;
    g_tried_early = NO_NUMBER;
    g_from_title = w.from_title;
    g_title_gone = false;
    (w.from_title ? go_from_title : go)(r, w.image, w.location, calls);
    return VISIT_BEGAN;
}

}

visit_calls visit_calls_at(uintptr_t image_base)
{
    const uintptr_t slide = image_base - sf::IMAGE_VA;
    visit_calls c = {};
    c.scripts_from_image = reinterpret_cast<decltype(c.scripts_from_image)>(sf::SCRIPTS_FROM_IMAGE + slide);
    c.settle_image = reinterpret_cast<decltype(c.settle_image)>(sf::SETTLE_IMAGE + slide);
    c.start_world = reinterpret_cast<decltype(c.start_world)>(sf::START_WORLD + slide);
    c.end_scripts = reinterpret_cast<decltype(c.end_scripts)>(sf::END_SCRIPTS + slide);
    c.put_there = reinterpret_cast<decltype(c.put_there)>(unit_facts::PUT_THERE + slide);
    c.start_party = reinterpret_cast<decltype(c.start_party)>(sf::START_PARTY + slide);
    c.reset_menus = reinterpret_cast<decltype(c.reset_menus)>(sf::RESET_MENUS + slide);
    c.close_title = reinterpret_cast<decltype(c.close_title)>(sf::CLOSE_TITLE + slide);
    c.ready_field = reinterpret_cast<decltype(c.ready_field)>(sf::READY_FIELD + slide);
    c.go_to_area = reinterpret_cast<decltype(c.go_to_area)>(sf::GO_TO_AREA + slide);
    c.use_settings = reinterpret_cast<decltype(c.use_settings)>(sf::USE_SETTINGS + slide);
    c.to_title = reinterpret_cast<decltype(c.to_title)>(sf::TO_TITLE + slide);
    c.store_explored = reinterpret_cast<decltype(c.store_explored)>(sf::STORE_EXPLORED + slide);
    return c;
}

void keep_explored(game_reader& r, const visit_calls& calls)
{
    if ((word(r, sf::MAP_IN_USE, 0) & 1) != 0) {
        calls.store_explored();
    }
}

visit_event visit_step(game_reader& r, const visit_wish& w, const visit_calls& calls)
{
    if (g_unlock) {
        g_unlock = !save_unlock();
    }
    if (g_state == AT_HOME) {
        return begin(r, w, calls);
    }
    g_waits = VISIT_WAITS_FOR_NOTHING;
    g_title_gone = g_title_gone || !w.at_title;
    if (world_starts() != g_starts || (w.at_title && g_title_gone)) {
        const visit_event end = w.at_title && g_state == GOING_HOME ? VISIT_OVER : VISIT_LEFT;
        arrive_home(false);
        return end;
    }
    if (g_state == GOING_HOME && g_from_title) {
        return VISIT_NOTHING;
    }
    // A menu or a scene can open later; it does not end the visit, but no other world starts under it.
    uint32_t location = 0;
    const bool free = (w.in_field || w.party_down) && quiet(r);
    if (g_holds && holds(r, w, free)) {
        return VISIT_NOTHING;
    }
    g_there = g_there || (free && area_here(r, &location) && (location == g_location || g_location == ANY_LOCATION));
    if (!g_there || !free) {
        const bool next = g_state == AWAY && g_there && w.stay && w.image != nullptr && w.number != g_number;
        g_waits = next ? VISIT_WAITS_FOR_FIELD : VISIT_WAITS_FOR_NOTHING;
        return VISIT_NOTHING;
    }
    if (g_state == GOING_HOME) {
        visit_calls back = calls;
        each_unit(r, to_its_place, &back);
        arrive_home(true);
        return VISIT_OVER;
    }
    if (!w.stay) {
        g_state = GOING_HOME;
        foes_free(true);   // the player's own area makes its own foes
        exits_free(false);
        if (g_from_title) {
            calls.to_title();
        } else {
            go(r, g_own, g_own_location, calls);
        }
    } else if (w.image != nullptr && w.number != g_number) {
        if (w.early) {
            if (w.number == g_tried_early) {
                return VISIT_NOTHING;
            }
            g_tried_early = w.number;
            if (!hold_start()) {
                return VISIT_NOTHING;
            }
            g_holds = true;
            g_entrance = entrance_of(w.image);
        }
        exits_free(false);
        g_number = w.number;
        go(r, w.image, w.location, calls);
    }
    return VISIT_NOTHING;
}

visit_place visit_where()
{
    return g_state == AT_HOME ? VISIT_HOME : g_state == GOING_HOME ? VISIT_GOING_HOME : g_there ? VISIT_THERE : VISIT_ON_THE_WAY;
}

bool visit_busy() { return g_state != AT_HOME || g_unlock; }

visit_wait visit_waits() { return g_waits; }

const volatile uint32_t* visit_words() { return g_words; }

uint32_t visit_worlds() { return __atomic_load_n(&g_words[1], __ATOMIC_ACQUIRE); }

uintptr_t visit_second_gear()
{
    const uint64_t at = __atomic_load_n(reinterpret_cast<const volatile uint64_t*>(&g_words[WORD_SECOND_GEAR]), __ATOMIC_ACQUIRE);
    const bool safe = !visit_away() || __atomic_load_n(&g_words[WORD_GEAR_KEPT], __ATOMIC_ACQUIRE) != 0;
    return safe ? static_cast<uintptr_t>(at) : 0;
}

bool visit_away() { return __atomic_load_n(&g_words[0], __ATOMIC_ACQUIRE) != 0; }

bool visit_stands(uint32_t number) { return g_state == AWAY && g_there && g_number == number; }

void test_visit_away(bool away) { say_away(away); }

void test_visit_clear()
{
    stop_holding();
    start_with_weather(ANY_WEATHER);
    release_world();
    save_unlock();
    g_state = AT_HOME;
    say_away(false);
    g_unlock = false;
    g_keep_at = 0;
}

}
