// Host tests only: Online without a game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "online/online.h"
#include "online/party_code.h"
#include "online/scene.h"
#include "online/stream.h"
#include "online/text.h"
#include "online/save_lock.h"
#include "online/watch.h"
#include "online/world_hold.h"
#include "online/world_image.h"
#include "online/world_start.h"
#include "patch/patch_engine.h"
#include "session/reader.h"

using namespace ilc;

extern "C" {

void ILCT_OnlineForceReady(int32_t forced) { online::test_force_ready(forced); }
void ILCT_OnlineForceWorld(int32_t forced) { online::test_force_world(forced); }

// HOST or CONNECT with a given code and address instead of the clipboard's.
int32_t ILCT_OnlineOpen(uint32_t action, uint32_t route, const char* code, const char* address)
{
    ilc_online_command c = {};
    c.action = static_cast<uint8_t>(action);
    c.route = static_cast<uint8_t>(route);
    return online::test_open(c, code, address);
}

int32_t ILCT_OnlineNewCode(char* out)
{
    online::party_code code;
    if (!online::new_code(&code)) {
        return 0;
    }
    memcpy(out, code.text, sizeof(code.text));
    return 1;
}

int32_t ILCT_OnlineReadCode(const wchar_t* text, uint32_t n, char* out)
{
    online::party_code code;
    if (!online::read_code(text, n, &code)) {
        return 0;
    }
    memcpy(out, code.text, sizeof(code.text));
    return 1;
}

int32_t ILCT_OnlineAwake(void) { return online::g_awake != 0 ? 1 : 0; }
uint32_t ILCT_OnlinePolls(void) { return online::test_polls(); }
void ILCT_OnlineForceField(int32_t forced) { online::test_force_field(forced); }
void ILCT_OnlineTellQuestions(uint64_t now) { online::tell_questions(now); }
void ILCT_OnlineCleanName(const char* raw, uint32_t cap, char* out)
{
    uint8_t name[ILC_ONLINE_NAME_MAX];
    online::clean_name(raw, cap, name);
    memcpy(out, name, sizeof(name));
}
uint32_t ILCT_OnlineSteps(void) { return online::test_steps(); }
void ILCT_OnlineStep(uint32_t from) { online::step(static_cast<online::source>(from)); }
void ILCT_OnlineHold(void) { online::test_hold(); }
void ILCT_OnlineShutDown(void) { online::shut_down(); }
void ILCT_OnlineLog(void) { online::log_changes(); }
const char* ILCT_OnlineBuildId(void) { return online::build_id(); }

}  // extern "C"

extern "C" {

void ILCT_OnlineSetImage(uint64_t base) { online::test_set_image_base(static_cast<uintptr_t>(base)); }

// Bytes used, 0 = damaged. `again`: what the record turns into when it is written once more.
uint32_t ILCT_OnlineReadRecord(const uint8_t* bytes, uint32_t len, uint8_t* again, uint32_t cap, uint32_t* again_len)
{
    static online::record r;
    const uint32_t n = online::read_record(bytes, len, &r);
    *again_len = n != 0 ? online::write_record(r, again, cap) : 0;
    return n;
}

struct ilct_scene_unit {
    uint32_t number;
    uint16_t member, foe, copy;
    uint8_t type, level;
    uint32_t hp, hp_max;
    int16_t mp, mp_max, mist;
    uint16_t moved;
    uint32_t timed, lasting;
    uint32_t left_ms[32];
    float at[3], heading, facing, speed;
};

struct ilct_scene {
    uint32_t entered, location, visit, world, count, checks_ok, checks_bad;
    uint16_t layout[9], leader;
    ilct_scene_unit units[online::UNITS_MAX];
};

void ILCT_OnlineScene(ilct_scene* out)
{
    const online::scene& s = online::test_scene();
    memset(static_cast<void*>(out), 0, sizeof(*out));
    out->entered = s.entered ? 1 : 0;
    out->location = s.area.location;
    out->visit = s.area.visit;
    out->world = s.area.world;
    out->count = s.count;
    out->checks_ok = s.checks_ok;
    out->checks_bad = s.checks_bad;
    memcpy(out->layout, s.party.layout, sizeof(out->layout));
    out->leader = s.party.leader;
    uint32_t n = 0;
    for (const online::scene_unit& from : s.units) {
        if (!from.taken) {
            continue;
        }
        ilct_scene_unit& u = out->units[n++];
        u.number = from.who.number;
        u.member = from.who.member;
        u.foe = from.who.foe;
        u.copy = from.who.copy;
        u.type = from.who.type;
        u.level = from.values.level;
        u.hp = from.values.hp;
        u.hp_max = from.values.hp_max;
        u.mp = from.values.mp;
        u.mp_max = from.values.mp_max;
        u.mist = from.values.mist;
        u.timed = from.values.timed;
        u.lasting = from.values.lasting;
        memcpy(u.left_ms, from.values.left_ms, sizeof(u.left_ms));
        u.moved = from.moved ? 1 : 0;
        memcpy(u.at, from.move.at, sizeof(u.at));
        u.heading = from.move.heading;
        u.facing = from.move.facing;
        u.speed = from.move.speed;
    }
}

void ILCT_OnlineSaveAttach(uint64_t image_base) { online::save_lock_attach(static_cast<uintptr_t>(image_base)); }
int32_t ILCT_OnlineSaveLock(void) { return online::save_lock() ? 1 : 0; }
int32_t ILCT_OnlineSaveUnlock(void) { return online::save_unlock() ? 1 : 0; }
int32_t ILCT_OnlineSaveLocked(void) { return online::save_locked() ? 1 : 0; }

void ILCT_OnlineHoldAttach(uint64_t image_base) { online::world_hold_attach(static_cast<uintptr_t>(image_base)); }
int32_t ILCT_OnlineHoldWorld(void) { return online::hold_world() ? 1 : 0; }
int32_t ILCT_OnlineReleaseWorld(void)
{
    online::release_world();
    return 0;
}
int32_t ILCT_OnlineWorldHeld(void) { return online::world_held() ? 1 : 0; }
int32_t ILCT_OnlineRowOpen(uint32_t row) { return patch::row_open(row) ? 1 : 0; }

uint32_t ILCT_OnlineGather(uint64_t image, uint8_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    return online::gather_world(r, out);
}

uint32_t ILCT_OnlinePackWorld(uint64_t image, uint32_t location, uint32_t world, uint8_t* out, uint32_t* len)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    const uint8_t* bytes = nullptr;
    const uint32_t result = online::pack_world(r, location, world, &bytes, len);
    if (result == online::WORLD_OK) {
        memcpy(out, bytes, *len);
    }
    return result;
}

int32_t ILCT_OnlineTakeWorld(const uint8_t* bytes, uint32_t len) { return online::take_world(bytes, len) ? 1 : 0; }

// Out: location, world, packed bytes. Returns the image or null.
const uint8_t* ILCT_OnlineWorld(uint32_t out[3])
{
    const online::world_here w = online::world_taken();
    out[0] = w.location;
    out[1] = w.world;
    out[2] = w.packed;
    return w.image;
}

uint32_t ILCT_OnlinePackZeros(const uint8_t* from, uint32_t n, uint8_t* out, uint32_t room) { return online::pack_zeros(from, n, out, room); }
int32_t ILCT_OnlineUnpackZeros(const uint8_t* from, uint32_t len, uint8_t* out, uint32_t n) { return online::unpack_zeros(from, len, out, n) ? 1 : 0; }

void ILCT_OnlineStartAttach(void) { online::world_start_attach(); }
void ILCT_OnlineStartWatch(int32_t on) { online::world_start_watch(on != 0); }
uint32_t ILCT_OnlineWorldStarts(void) { return online::world_starts(); }
void ILCT_OnlineStartWorld(void) { online::test_world_started(); }

uint32_t ILCT_OnlineLeftOut(void) { return online::watch_left_out(); }

// Every step is a full scan. Out: mean and worst nanoseconds of a step, and records told.
void ILCT_OnlineWatchCost(uint64_t image, uint32_t steps, uint64_t out[3])
{
    LARGE_INTEGER rate, before, after;
    QueryPerformanceFrequency(&rate);
    out[0] = out[1] = out[2] = 0;
    online::watch_restart();
    for (uint32_t i = 0; i < steps; ++i) {
        session::game_reader r(static_cast<uintptr_t>(image));
        QueryPerformanceCounter(&before);
        online::watch_step(r, 1000 + i * online::WATCH_SCAN_MS, [](void* self, const online::record&) { ++*static_cast<uint64_t*>(self); }, &out[2]);
        QueryPerformanceCounter(&after);
        const uint64_t ns = static_cast<uint64_t>((after.QuadPart - before.QuadPart) * 1000000000 / rate.QuadPart);
        out[0] += ns;
        out[1] = ns > out[1] ? ns : out[1];
    }
    out[0] /= steps;
}

}  // extern "C"
