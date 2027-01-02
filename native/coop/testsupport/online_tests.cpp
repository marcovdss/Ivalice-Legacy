// Host tests only: Online without a game.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "online/area_start.h"
#include "online/chests.h"
#include "online/doors.h"
#include "online/bag.h"
#include "online/foes.h"
#include "online/film.h"
#include "online/friends.h"
#include "online/gear.h"
#include "online/hits.h"
#include "online/lines.h"
#include "online/leave.h"
#include "online/member.h"
#include "online/looks.h"
#include "online/music.h"
#include "online/rules.h"
#include "online/sheets.h"
#include "online/mirror.h"
#include "online/marks.h"
#include "online/mod_check.h"
#include "online/own.h"
#include "online/roster.h"
#include "online/puppets.h"
#include "online/online.h"
#include "online/password_file.h"
#include "online/scene.h"
#include "online/show.h"
#include "online/pace.h"
#include "online/still.h"
#include "online/stream.h"
#include "online/text.h"
#include "online/traps.h"
#include "online/visit.h"
#include "online/vote.h"
#include "online/join_prompt.h"
#include "online/save_lock.h"
#include "online/watch.h"
#include "online/world_hold.h"
#include "online/world_image.h"
#include "online/world_runs.h"
#include "online/page_world.h"
#include "online/talk_world.h"
#include "online/world_start.h"
#include "overlay/states.h"
#include "patch/patch_engine.h"
#include "targets/targets_facts.h"
#include "session/reader.h"
#include "session/session.h"

using namespace ilc;

extern "C" {

// `held`: 1 yes, 2 no. Out: shown, owns the D-pad, percent of yes, percent of no. Returns the answer; peer 0 and now 0 start over.
int32_t ILCT_JoinPrompt(uint32_t peer, uint32_t open, uint32_t held, uint64_t now, int32_t out[4])
{
    static online::prompt_state s;
    if (now == 0) {
        s = {};
    }
    const online::prompt_in in = {peer, static_cast<uint8_t>(open), static_cast<uint8_t>(held & 1), static_cast<uint8_t>(held >> 1), 0};
    const online::prompt_out o = online::prompt_step(s, in, now);
    out[0] = o.shown;
    out[1] = s.owns;
    out[2] = static_cast<int32_t>(o.yes * 100.0f);
    out[3] = static_cast<int32_t>(o.no * 100.0f);
    return o.answer;
}

void ILCT_OnlineForceReady(int32_t forced) { online::test_force_ready(forced); }
void ILCT_OnlineForceWorld(int32_t forced) { online::test_force_world(forced); }

// HOST or CONNECT with a given password and address instead of the file's.
int32_t ILCT_OnlineOpen(uint32_t action, uint32_t route, const char* code, const char* address)
{
    ilc_online_command c = {};
    c.action = static_cast<uint8_t>(action);
    c.route = static_cast<uint8_t>(route);
    return online::test_open(c, code, address);
}

void ILCT_OnlinePasswordFolder(const wchar_t* x64_dir) { online::attach_password_file(x64_dir); }
void ILCT_OnlineModFolder(const wchar_t* x64_dir)
{
    online::attach_mod_list(x64_dir);
    online::attach_mod_check(x64_dir);
}
const char* ILCT_OnlineModSettings(void) { return online::mods_settings(); }
void ILCT_OnlineReadMods(void) { online::read_mods(); }
// Bytes, 0 = not read.
uint32_t ILCT_OnlinePackMods(uint8_t* out)
{
    const online::mod_list* const own = online::own_mods();
    return own != nullptr ? online::pack_mods(*own, out) : 0;
}
int32_t ILCT_OnlineDescribeMods(const uint8_t* mine, uint32_t mine_len, const uint8_t* theirs, uint32_t theirs_len, const char* name, char* out, uint32_t room)
{
    static online::mod_list a;
    static online::mod_list b;
    return online::unpack_mods(mine, mine_len, &a) && online::unpack_mods(theirs, theirs_len, &b)
               ? static_cast<int32_t>(online::describe_mods(a, b, name, out, room)) : -1;
}
void ILCT_OnlineNameMod(const char* folder, uint8_t* out)
{
    online::mod_label l;
    online::name_mod(folder, &l);
    memcpy(out, &l, sizeof(l));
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

uint32_t ILCT_OnlineStill(void) { return online::test_scene().still; }
void ILCT_OnlineShare(uint32_t sharing) { online::test_share(sharing); }
int32_t ILCT_OnlineMayLeave(uint32_t here, uint32_t of, uint64_t now) { return online::may_leave(here, of, now) ? 1 : 0; }
uint32_t ILCT_OnlineLeaving(void)
{
    const online::leave_record l = online::leaving();
    return static_cast<uint32_t>(l.here) << 16 | static_cast<uint32_t>(l.of) << 8 | l.seconds;
}
void ILCT_OnlineLeaveClear(void) { online::leave_clear(); }
int32_t ILCT_OnlineShared(void) { return online::shared_world() ? 1 : 0; }
uint32_t ILCT_OnlineWhyStill(uint64_t image, uint32_t phase)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    return online::why_still(r, static_cast<uint8_t>(phase));
}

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

// The hits a friend's game was told, 64 places. Returns how many came.
uint32_t ILCT_OnlineHits(online::hit_record* out)
{
    memcpy(out, online::test_scene().hits, sizeof(online::scene::hits));
    return online::test_scene().hit_count;
}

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
void ILCT_OnlineExitsFree(int32_t on) { online::exits_free(on != 0); }
int32_t ILCT_OnlineExitsAreFree(void) { return online::exits_are_free() ? 1 : 0; }
int32_t ILCT_OnlineFoesHeld(void) { return online::foes_held() ? 1 : 0; }
int32_t ILCT_OnlineRowOpen(uint32_t row) { return patch::row_open(row) ? 1 : 0; }

uint32_t ILCT_OnlineGather(uint64_t image, uint8_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    return online::gather_world(r, out);
}

static uint32_t packed(uint32_t result, const online::packed_world& p, uint8_t* out, uint32_t* len)
{
    *len = result == online::WORLD_OK ? p.len : 0;
    memcpy(out, p.bytes, *len);
    return result;
}

uint32_t ILCT_OnlinePackWorld(uint64_t image, uint32_t location, uint32_t world, uint8_t* out, uint32_t* len)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    const uint32_t result = online::read_world(r, location, world);
    return packed(result, online::pack_whole(), out, len);
}

// After ILCT_OnlinePackWorld. 0 bytes: that was another world.
uint32_t ILCT_OnlinePackChange(uint8_t* out)
{
    uint32_t len = 0;
    packed(online::WORLD_OK, online::pack_change(), out, &len);
    return len;
}

uint32_t ILCT_OnlinePackEarly(uint64_t image, uint32_t location, uint32_t world, uint8_t* out, uint32_t* len)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    const uint32_t result = online::read_early(r, location, world);
    return packed(result, online::pack_early(), out, len);
}

static uint32_t g_exit_seen;
void ILCT_OnlineWatchExits(int32_t on)
{
    online::watch_exits(on != 0 ? +[](uint32_t location) { g_exit_seen = location; } : nullptr);
}
uint32_t* ILCT_OnlineExitSeen(void) { return &g_exit_seen; }
void ILCT_OnlineHostExit(uint32_t location) { online::test_exit(location); }
int32_t ILCT_OnlineStartHold(void) { return online::hold_start() ? 1 : 0; }
int32_t ILCT_OnlineStartKeep(void) { return online::keep_start_held() ? 1 : 0; }
void ILCT_OnlineStartGo(void) { online::let_start_go(); }
uint32_t ILCT_OnlineStartHeld(void) { return online::start_held(); }
uint32_t ILCT_OnlineFilesLeft(uint32_t left) { return online::test_files_left(left); }
int32_t ILCT_OnlineLeaveWait(int32_t waits, int32_t down, uint64_t now) { return online::test_leave_from_wait(waits != 0, down != 0, now) ? 1 : 0; }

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

void ILCT_OnlineWalkAttach(uint64_t image_base) { online::puppets_attach(static_cast<uintptr_t>(image_base)); }
void ILCT_OnlineStand(uint64_t actor) { online::puppets_stand(static_cast<uintptr_t>(actor)); }
void ILCT_OnlineWalkOn(int32_t on) { online::puppets_walk(on != 0); }

void ILCT_Walk(online::walk_state* state, const online::move_entry* host, const float* here, online::walk_order* out, float ahead, uint32_t rate)
{
    *out = online::walk(*state, *host, here, ahead, rate);
}

float ILCT_GoneSince(const online::move_entry* host, int32_t age_ms, uint32_t rate) { return online::gone_since(*host, age_ms, rate); }

// Out: mode and on-word of Speed Mode after one step of a friend's game.
uint32_t ILCT_PaceFollow(uint64_t image, uint32_t mode, int32_t held)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::pace_follow(r, static_cast<uint8_t>(mode), held != 0);
    return online::pace_here(r);
}

void ILCT_VotePress(online::vote_state* v, uint32_t who, uint32_t press, uint32_t setting, uint32_t players, uint64_t now)
{
    online::vote_press(*v, who, static_cast<uint8_t>(press), static_cast<uint8_t>(setting), players, now);
}
void ILCT_VoteStep(online::vote_state* v, const uint32_t* who, uint32_t players, uint64_t now) { online::vote_step(*v, who, players, now); }
// Out: pace, yes, needed: a byte each.
uint32_t ILCT_VoteTold(const online::vote_state* v, uint32_t players)
{
    const online::vote_record r = online::vote_told(*v, players);
    return static_cast<uint32_t>(r.pace) | static_cast<uint32_t>(r.yes) << 8 | static_cast<uint32_t>(r.needed) << 16;
}
void ILCT_TalkAttach(uint64_t image_base) { online::talk_world_attach(static_cast<uintptr_t>(image_base)); }
// The twin is never armed, so only a pinned row counts as open.
void ILCT_TalkPin(void)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        const char* id = patch::SITES[row].id;
        if (id[0] == 'P' && id[1] == 'W' && (id[4] == '1' || id[4] == '7' || id[4] == '8')) {
            patch::set_pinned(row, true);
        }
    }
}
void ILCT_BattleMenusFrame(int32_t shared) { online::battle_menus_frame(shared != 0); }
void ILCT_TalkFrame(int32_t wanted) { online::talk_world_frame(wanted != 0); }
int32_t ILCT_TalkGoesOn(void) { return online::talk_goes_on() ? 1 : 0; }
void ILCT_TalkStops(void (*hold)(), void (*idle)()) { online::test_talk_stops(hold, idle); }
int32_t ILCT_TalkSuspends(void) { return online::test_talk_suspends(); }
int32_t ILCT_TalkReady(uint32_t* answer) { return online::test_talk_ready(answer); }
// As the game's timers ask now: where they go on, 0 = with the game's own answer.
uint64_t ILCT_ClockGoesOn(void) { return online::test_clock_asked(); }
uint64_t ILCT_ClockAsked(int32_t waits)
{
    online::clock_waits(waits != 0);
    const uint64_t on = online::test_clock_asked();
    online::clock_waits(false);
    return on;
}
int32_t ILCT_ClockWaits(void) { return online::clock_waiting() ? 1 : 0; }
void ILCT_WorldRunsAttach(uint64_t image_base) { online::world_runs_attach(static_cast<uintptr_t>(image_base)); }
void ILCT_PageAttach(uint64_t image_base) { online::page_world_attach(static_cast<uintptr_t>(image_base)); }
// The game's functions of one step in the order of page_calls; null = the game's own.
void ILCT_PageCalls(const online::page_calls* calls) { online::test_page_calls(calls); }
void ILCT_PageRuns(int32_t forced) { online::test_page_runs(forced); }
void ILCT_PageFrame(int32_t wanted) { online::page_world_frame(wanted != 0); }
int32_t ILCT_PageTick(void) { return online::test_page_tick(); }
int32_t ILCT_PageCloses(void) { return online::test_page_closes(); }
uint32_t ILCT_ModeShown(uint32_t mode) { return online::mode_shown(static_cast<uint8_t>(mode)); }
int32_t ILCT_ScriptCommand(uint64_t object, uint64_t stack, uint32_t word, uint64_t state, int32_t in_step)
{
    return online::test_script_command(static_cast<uintptr_t>(object), static_cast<uintptr_t>(stack), word, static_cast<uintptr_t>(state), in_step != 0);
}
void ILCT_VoteAttach(uint64_t image_base) { online::vote_attach(static_cast<uintptr_t>(image_base)); }
void ILCT_VoteListen(uint32_t on) { online::vote_listen(on != 0); }
void ILCT_FieldMapOff(void) { online::field_map_off(); }
uint64_t ILCT_VotePressAt(void) { return reinterpret_cast<uint64_t>(online::test_vote_press()); }
void ILCT_VotePressed(uint32_t press) { *online::test_vote_press() = static_cast<uint8_t>(press); }
// As ILCT_VoteTold, and whether this player has voted.
uint32_t ILCT_VoteShown(void)
{
    online::vote_view v;
    online::vote_shown(&v);
    return static_cast<uint32_t>(v.pace) | static_cast<uint32_t>(v.yes) << 8 | static_cast<uint32_t>(v.needed) << 16 | static_cast<uint32_t>(v.voted) << 24;
}
uint32_t ILCT_VotePace(online::vote_state* v, uint32_t here) { return online::vote_pace(*v, static_cast<uint8_t>(here)); }

void ILCT_OnlineStartAttach(uint64_t image_base) { online::world_start_attach(static_cast<uintptr_t>(image_base)); }
void ILCT_OnlineAreaAttach(uint64_t image_base) { online::area_start_attach(static_cast<uintptr_t>(image_base)); }
void ILCT_OnlineAreaWeather(int32_t slot) { online::start_with_weather(static_cast<int8_t>(slot)); }
void ILCT_OnlineStartWatch(int32_t on) { online::world_start_watch(on != 0); }
// The game's start of a world as the test's own functions; null = the game's.
static online::visit_calls g_visit_calls;
void ILCT_VisitCalls(void (*scripts)(), void (*settle)(), void (*start)(), void (*end)(int32_t), void (*put)(uintptr_t, const float*, int32_t, int32_t),
                     void (*store)())
{
    g_visit_calls = {scripts, settle, start, end, put, {}, {}, {}, {}, {}, {}, {}, store};
    online::test_visit_calls(start != nullptr ? &g_visit_calls : nullptr);
}

void ILCT_VisitTitleCalls(void (*party)(), void (*menus)(), void (*close)(), void (*ready)(), void (*area)(), void (*settings)(), void (*title)())
{
    online::visit_calls& c = g_visit_calls;
    c = {c.scripts_from_image, c.settle_image, c.start_world, c.end_scripts, c.put_there, party, menus, close, ready, area, settings, title, c.store_explored};
}
static uint32_t g_visit_early;   // bit 0: the host is still on the way, bit 1: the host went on
void ILCT_VisitEarly(uint32_t bits) { g_visit_early = bits; }
static uint32_t g_visit_title;   // bit 0: the title waits for the world, bit 1: it is up
void ILCT_VisitTitle(uint32_t bits) { g_visit_title = bits; }

uint32_t ILCT_VisitStep(uint64_t image_base, const uint8_t* world, uint32_t location, uint32_t number, uint32_t stay, uint32_t field, uint32_t down, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image_base));
    online::visit_wish w = {};
    w.stay = stay != 0;
    w.image = world;
    w.location = location;
    w.number = number;
    w.early = (g_visit_early & 1) != 0;
    w.passed_by = (g_visit_early & 2) != 0;
    w.in_field = field != 0;
    w.party_down = down != 0;
    w.now = now;
    w.from_title = (g_visit_title & 1) != 0;
    w.at_title = (g_visit_title & 2) != 0;
    return online::visit_step(r, w, g_visit_calls);
}
uint32_t ILCT_VisitWhere(void) { return online::visit_where(); }
uint32_t ILCT_VisitWaits(void) { return online::visit_waits(); }
int32_t ILCT_VisitBusy(void) { return online::visit_busy() ? 1 : 0; }
int32_t ILCT_VisitStands(uint32_t number) { return online::visit_stands(number) ? 1 : 0; }
void ILCT_VisitClear(void) { online::test_visit_clear(); }
void ILCT_VisitAway(int32_t away) { online::test_visit_away(away != 0); }
uint32_t ILCT_VisitWord(uint32_t i) { return i < online::WORLD_WORDS ? online::visit_words()[i] : 0; }

uint32_t ILCT_OnlineWorldStarts(void) { return online::world_starts(); }
void ILCT_OnlineStartWorld(void) { online::test_world_started(); }

static online::scene g_mirror_scene;
static uint32_t g_status_calls[8];
static uint64_t g_mirror_ms = 1000;

// What 0x30E360 does to the record, without the game around it.
static void fake_status(void* record, void*, uint8_t id, int32_t ticks, int32_t, uint32_t flags, int32_t op)
{
    uint8_t* const rec = static_cast<uint8_t*>(record);
    uint32_t* const bits = reinterpret_cast<uint32_t*>(rec + (op == 0 || op == 3 ? 0x64 : 0x3C));
    ++g_status_calls[op];
    g_status_calls[5] += (flags & 3) == 3 ? 0 : 1;
    g_status_calls[6] += (flags & 0x10) != 0 ? 1 : 0;
    g_status_calls[7] += id == 0 && op == 3 && *reinterpret_cast<uint32_t*>(rec + 0x48) != 0 ? 1 : 0;
    if (op < 2) {
        *bits &= ~(1u << id);
        return;
    }
    *bits |= 1u << id;
    if (op == 3) {
        reinterpret_cast<int32_t*>(rec + 0xBC)[id] = ticks;
    }
}

static uint32_t g_falls;
static void fake_motion(uintptr_t, uint32_t motion, uint32_t) { g_falls += motion == 0x2008 ? 1 : 0; }   // NOTADDR
// Since the last call.
uint32_t ILCT_MirrorFalls(void)
{
    const uint32_t n = g_falls;
    g_falls = 0;
    return n;
}

// What 0x311CF0 and 0x30F760 do to the actor.
static uint32_t g_orders[2];

static int32_t fake_order(uintptr_t actor, uint32_t target, uint32_t, uint32_t action, uint32_t)
{
    const uint8_t* const rec = *reinterpret_cast<const uint8_t* const*>(actor + 0x698);
    const uint32_t bits = *reinterpret_cast<const uint32_t*>(rec + 0x64) | *reinterpret_cast<const uint32_t*>(rec + 0x3C);
    ++g_orders[0];
    if ((bits & 0x80000003) != 0) {
        return -2;
    }
    if ((bits & 0x8800203B) == 0) {
        *reinterpret_cast<uint16_t*>(actor + 0xBA0) = static_cast<uint16_t>(action);
        *reinterpret_cast<uint16_t*>(actor + 0xBA4) |= 0x8000;
        *reinterpret_cast<uint32_t*>(actor + 0xBB8) = target;
        *reinterpret_cast<uint64_t*>(actor) |= 0x4000;
    }
    return 0;
}

static int32_t fake_start(uintptr_t actor, uintptr_t command, uint32_t action, uint32_t target, uint32_t)
{
    ++g_orders[1];
    *reinterpret_cast<uint64_t*>(actor + 0x708) = command;
    *reinterpret_cast<uint32_t*>(actor + 0x710) = target;
    *reinterpret_cast<uint16_t*>(actor + 0x714) = static_cast<uint16_t>(action);
    *reinterpret_cast<uint8_t*>(actor + 0x6B4) = 0;
    return 1;
}

static uint32_t g_fake_puts = 0;
static void fake_put(uintptr_t actor, const float* at, int32_t, int32_t)
{
    ++g_fake_puts;
    memcpy(reinterpret_cast<void*>(actor + targets::facts::ACTOR_POSITION), at, 3 * sizeof(float));
}
static online::mirror_calls FAKE_CALLS = {fake_status, fake_motion, {fake_order, fake_start, 0x1234}, 0, fake_put};   // NOTADDR
// The next mirror steps: the host's world stands, and this one is held. Returns how often a unit was put somewhere before.
uint32_t ILCT_MirrorStands(int32_t stands, int32_t held)
{
    FAKE_CALLS.stands = stands != 0;
    FAKE_CALLS.held = held != 0;
    const uint32_t n = g_fake_puts;
    g_fake_puts = 0;
    return n;
}

// Out: orders and starts since the last call.
void ILCT_MirrorOrders(uint32_t out[2])
{
    memcpy(out, g_orders, sizeof(g_orders));
    memset(g_orders, 0, sizeof(g_orders));
}

// What the friend's game was asked to show, one line of text each.
static char g_shown[65536];
static uint32_t g_shown_bytes = 0;

void ILCT_MirrorClear(void)
{
    online::mirror_clear();
    online::foes_clear();
    online::own_clear();
    online::hits_listen(false);
    g_shown_bytes = 0;
    online::scene_clear(g_mirror_scene);
    online::roster_clear();
    online::show_skip(g_mirror_scene);
    online::lines_listen(false);
    online::lines_skip(g_mirror_scene);
    online::watch_restart();
    memset(g_status_calls, 0, sizeof(g_status_calls));
}

static void shown(const char* form, ...)
{
    va_list args;
    va_start(args, form);
    const int n = vsnprintf(g_shown + g_shown_bytes, sizeof(g_shown) - g_shown_bytes, form, args);
    va_end(args);
    g_shown_bytes += n > 0 && g_shown_bytes + static_cast<uint32_t>(n) < sizeof(g_shown) ? static_cast<uint32_t>(n) : 0;
}

static unsigned handle_of(uintptr_t actor) { return *reinterpret_cast<const uint32_t*>(actor + 8); }

static int32_t g_effect_of = 5;

static constexpr online::show_calls FAKE_SHOW = {
    [](uintptr_t) { return g_effect_of; },
    [](uint32_t caster, uint32_t n, const uint32_t* targets, uint32_t effect) { shown("effect %x %x %x\n", caster, n == 1 ? targets[0] : 0, effect); return 1; },
    [](uintptr_t unit, uint32_t word) { shown("word %x %u\n", handle_of(unit), word); },
    [](uintptr_t unit, int32_t amount, uint32_t heals, uint32_t mp) { shown("number %x %d %u %u\n", handle_of(unit), amount, heals, mp); },
    [](uintptr_t caster, uintptr_t target, uint16_t action) { shown("flinch %x %x %x\n", handle_of(caster), handle_of(target), action); },
    [](uintptr_t unit, uint32_t what, uint32_t bits) { shown("gear %x %u %x\n", handle_of(unit), what, bits); },
    [](uint32_t caster, uint32_t count) { shown("strokes %x %u\n", caster, count); },
    [](uint32_t handle, int32_t exp, int32_t lp) { shown("fall %x %d %d\n", handle, exp, lp); },
};

void ILCT_ShowBlow(uint64_t caster, uint64_t target, uint64_t now) { online::show_blow(static_cast<uintptr_t>(caster), static_cast<uintptr_t>(target), now); }
void ILCT_ShowEffectOf(int32_t effect) { g_effect_of = effect; }
void ILCT_ShowSkip(void) { online::show_skip(g_mirror_scene); }
void ILCT_HitsListen(int32_t on)
{
    online::hits_listen(on != 0);
    online::lines_listen(on != 0);
}

// After ILCT_MirrorStep. Returns the lines, good until the next call.
const char* ILCT_ShowStep(uint64_t image, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::show_step(r, g_mirror_scene, FAKE_SHOW, now);
    g_shown[g_shown_bytes] = '\0';
    g_shown_bytes = 0;
    return g_shown;
}

// The host's world as a friend's table. False when a record was refused.
int32_t ILCT_MirrorHear(uint64_t image, uint64_t now)
{
    static bool ok;
    ok = true;
    session::game_reader r(static_cast<uintptr_t>(image));
    online::watch_step(r, now, [](void* s, const online::record& rec) { ok = online::scene_apply(*static_cast<online::scene*>(s), rec) && ok; },
                       &g_mirror_scene);
    return ok ? 1 : 0;
}

// Out: matched, missing, extra, then the calls of each status op, calls with wrong flags, without a name, and falls with HP left.
int32_t ILCT_MirrorStep(uint64_t image, uint32_t out[11])
{
    online::mirror_counts n = {};
    session::game_reader r(static_cast<uintptr_t>(image));
    const bool ok = online::mirror_step(r, g_mirror_scene, FAKE_CALLS, g_mirror_ms += 16, true, &n);
    out[0] = n.matched;
    out[1] = n.missing;
    out[2] = n.extra;
    memcpy(out + 3, g_status_calls, sizeof(g_status_calls));
    memset(g_status_calls, 0, sizeof(g_status_calls));
    return ok ? 1 : 0;
}

// After ILCT_MirrorHear. `calls`: a foe_calls.
void ILCT_FoesStep(uint64_t image, const online::foe_calls* calls, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::foes_step(r, g_mirror_scene, *calls, now);
}
void ILCT_FoesUpdated(uint64_t thread) { online::foe_updated(static_cast<uintptr_t>(thread)); }
void ILCT_FoesFree(uint32_t scene) { online::foes_free(scene != 0); }
// Where the last script the world hold asked about is noted.
uint64_t ILCT_FoesWatched(void)
{
    static uint64_t seen;
    seen = 0;
    online::world_hold_foes([](uintptr_t thread) { seen = thread; });
    return reinterpret_cast<uint64_t>(&seen);
}

// Out: 1 = a friend's area sets up this chest, after ILCT_MirrorHear.
int32_t ILCT_ChestComes(uint32_t visit, uint8_t number, uint64_t thread)
{
    return online::chest_comes(g_mirror_scene, visit, reinterpret_cast<uintptr_t>(&number), static_cast<uintptr_t>(thread)) ? 1 : 0;
}
// Out: how many were taken away, with the last of them.
uint32_t ILCT_ChestsStep(uint32_t visit, uint64_t* last)
{
    static uint32_t gone;
    static uint64_t who;
    gone = 0;
    online::chests_step(g_mirror_scene, visit, {[](uintptr_t thread, uint8_t on) { gone += on == 0 ? 1 : 100; who = thread; }, [](uintptr_t, int32_t) {}});
    *last = who;
    return gone;
}
// Reads the doors of `host` and brings them over as bytes. Out: how many records, 0x100 on top when one was damaged on the way.
uint32_t ILCT_DoorsHear(uint64_t host, int32_t fresh)
{
    static online::door_states here, told;
    static uint32_t count;
    count = 0;
    if (fresh != 0) {
        static online::record area;
        area.kind = online::REC_AREA;
        online::scene_apply(g_mirror_scene, area);
    }
    session::game_reader r(static_cast<uintptr_t>(host));
    if (online::doors_here(r, &here)) {
        online::doors_tell(here, &told, fresh != 0, [](void*, const online::record& rec) {
            static uint8_t bytes[online::RECORD_MAX];
            static online::record back;
            const uint32_t n = online::write_record(rec, bytes, sizeof(bytes));
            count += n != 0 && online::read_record(bytes, n, &back) == n && online::scene_apply(g_mirror_scene, back) ? 1 : 0x100;
        }, nullptr);
    }
    return count;
}
void ILCT_DoorsStep(uint64_t image, uint32_t world, const online::door_calls* calls, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::doors_step(r, g_mirror_scene, world, *calls, now);
}
// After ILCT_MirrorHear. `calls`: a trap_calls.
void ILCT_TrapsStep(uint64_t image, const online::trap_calls* calls)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::traps_step(r, g_mirror_scene, *calls);
}
// Out: 1 = friends hear of it, and the friend's table has it.
int32_t ILCT_FilmHear(uint64_t image, int32_t at_title)
{
    static online::record out;
    out.kind = online::REC_FILM;
    session::game_reader r(static_cast<uintptr_t>(image));
    return online::film_here(r, at_title != 0, &out.film) && online::scene_apply(g_mirror_scene, out) ? 1 : 0;
}
// Out: 1 = it still runs. `calls`: a film_calls.
int32_t ILCT_FilmStep(int32_t shown, int32_t loads, const online::film_calls* calls, uint64_t now)
{
    online::film_step(g_mirror_scene, shown != 0, loads != 0, *calls, now);
    return online::film_busy() ? 1 : 0;
}
// What the hook of a chest hears while the world is held.
void ILCT_OnlineChests(int32_t answer)
{
    static online::chest_answer told;
    told = static_cast<online::chest_answer>(answer);
    online::world_hold_chests([](uintptr_t row, uintptr_t thread) { return row != thread ? told : online::CHEST_OWN_ROLL; });
}

// A foe of the host's with a chain, a word of member 5 beside it; foe 0 = nothing at all.
void ILCT_MarksGiven(uint32_t foe, uint32_t chain, uint32_t push)
{
    overlay::states::record r = {};
    r.head.generation = push;
    r.foe_count = r.word_count = foe != 0 ? 1 : 0;
    r.foes[0].handle = foe;
    r.foes[0].chain = static_cast<uint8_t>(chain);
    r.words[0] = {5, 1, 2};
    overlay::states::test_publish(r);
}
// Out: foes, the first one's handle and chain, the member of the first word.
void ILCT_MarksShown(uint64_t now, uint32_t out[4])
{
    overlay::states::record r = {};
    online::marks_show(g_mirror_scene, now);
    overlay::states::test_told(&r);
    out[0] = r.foe_count;
    out[1] = r.foes[0].handle;
    out[2] = r.foes[0].chain;
    out[3] = r.words[0].member;
}

void ILCT_MirrorSeat(uint32_t seat, uint32_t member, uint32_t gambits)
{
    online::record r = {};
    r.kind = online::REC_SEAT;
    r.seat = {static_cast<uint8_t>(seat), static_cast<uint16_t>(member), static_cast<uint8_t>(gambits)};
    online::scene_apply(g_mirror_scene, r);
}

void ILCT_MirrorRefuse(void)
{
    online::record r = {};
    r.kind = online::REC_REFUSED;
    online::scene_apply(g_mirror_scene, r);
}

static session::game_reader* g_own_reader;
static uint32_t g_own_sounds;

static void fake_gambits(uint8_t member, int32_t on)
{
    uintptr_t battle = 0;
    if (g_own_reader->ptr(g_own_reader->global(session::facts::BATTLE_STATE_PTR), &battle)) {
        uint8_t& bits = *reinterpret_cast<uint8_t*>(battle + session::facts::MEMBER_RECORDS + member * session::facts::MEMBER_RECORD_SIZE);
        bits = static_cast<uint8_t>(on != 0 ? bits | 4 : bits & ~4);
    }
}

uint32_t ILCT_MirrorSounds(void) { return g_own_sounds; }

uint32_t ILCT_MirrorOrder(uint64_t image, uint32_t source, uint32_t target, uint32_t reserve, uint32_t action, uint8_t* out)
{
    online::record r;
    session::game_reader reader(static_cast<uintptr_t>(image));
    const bool ok = online::own_order(reader, g_mirror_scene, source, target, static_cast<uint8_t>(reserve), static_cast<uint16_t>(action), &r);
    return ok ? online::write_record(r, out, online::RECORD_MAX) : 0;
}

static uint32_t g_taken[6];

// The menus' orders while the world is held. `answer`: 0 refused, 1 taken, 2 nobody asks for them.
// Returns where they are noted: how many, then source, target, reserve and action of the last one.
static uint64_t g_contact[3];

uint64_t ILCT_OnlineContacts(int32_t wanted)
{
    memset(g_contact, 0, sizeof(g_contact));
    online::world_hold_contacts(wanted == 0 ? nullptr : +[](uintptr_t caster, uintptr_t target) {
        ++g_contact[0];
        g_contact[1] = caster;
        g_contact[2] = target;
    });
    return reinterpret_cast<uint64_t>(g_contact);
}

static uint64_t g_presses;

uint64_t ILCT_OnlinePresses(void)
{
    g_presses = 0;
    online::world_hold_presses([] { ++g_presses; });
    return reinterpret_cast<uint64_t>(&g_presses);
}

uint32_t ILCT_TestFriends(uint32_t seats, uint32_t talking, uint32_t uses) { return online::test_friends(seats, talking, uses); }
uint32_t ILCT_TakeUses(void) { return online::take_uses(); }
uint32_t ILCT_TalkingSeats(void) { return online::talking_seats(); }

// The bytes of what the host is told, 0 when nothing.
uint32_t ILCT_MirrorUse(uint64_t image, uint8_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    static online::record rec;
    return online::own_use(r, g_mirror_scene, &rec) ? online::write_record(rec, out, online::RECORD_MAX) : 0;
}

uint64_t ILCT_OnlineOrders(uint32_t answer)
{
    memset(g_taken, 0, sizeof(g_taken));
    g_taken[5] = answer;
    online::world_hold_orders(answer > 1 ? nullptr : +[](uint32_t source, uint32_t target, uint8_t reserve, uint16_t action) {
        ++g_taken[0];
        g_taken[1] = source;
        g_taken[2] = target;
        g_taken[3] = reserve;
        g_taken[4] = action;
        return g_taken[5] != 0;
    });
    return reinterpret_cast<uint64_t>(g_taken);
}

// One step of the friend's own character. The bytes of what the host is told, 0 when nothing.
uint32_t ILCT_MirrorOwn(uint64_t image, uint64_t now, uint8_t* out)
{
    struct told {
        uint8_t* out;
        uint32_t len;
    } t = {out, 0};
    session::game_reader r(static_cast<uintptr_t>(image));
    g_own_reader = &r;
    const online::own_calls calls = {fake_gambits, [](uint32_t id) { g_own_sounds += id == online::SOUND_NO ? 1 : 100; return 0; }};
    online::own_step(r, g_mirror_scene, calls, now, [](void* self, const online::record& rec) {
        told& to = *static_cast<told*>(self);
        to.len += online::write_record(rec, to.out + to.len, online::RECORD_MAX - to.len);
    }, &t);
    return t.len;
}

int32_t ILCT_Watches(void) { return online::only_watches() ? 1 : 0; }
void ILCT_TestWatches(int32_t on) { online::test_watches(on != 0); }
void ILCT_TestBodies(uint64_t bodies) { online::test_bodies(bodies); }
uint64_t ILCT_MirrorBodies(void) { return online::roster_bodies(g_mirror_scene); }
void ILCT_MirrorStill(uint32_t why) { g_mirror_scene.still = static_cast<uint8_t>(why); }

static int32_t g_party_set[10];
static uint32_t g_party_sets;
static online::wish_record g_party_wish;
static uint32_t g_party_wishes;
static void fake_set_party(const int32_t* members, uint32_t flags)
{
    memcpy(g_party_set, members, 9 * sizeof(*members));
    g_party_set[9] = static_cast<int32_t>(flags);
    ++g_party_sets;
}

// The nine members of the last wish and how many there were since the last call.
uint32_t ILCT_PartyWish(uint16_t* out)
{
    online::unpack_party(g_party_wish, out);
    const uint32_t n = g_party_wishes;
    g_party_wishes = 0;
    return n;
}

// The wish reaches the host `take` != 0, then one step there. Returns how often the party was set.
uint32_t ILCT_HostParty(uint64_t image, uint64_t now, int32_t take, int32_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    g_party_sets = 0;
    if (take != 0) {
        online::party_wished(r, g_party_wish, now);
    }
    online::party_wish_step(r, fake_set_party, now);
    memcpy(out, g_party_set, sizeof(g_party_set));
    return g_party_sets;
}

// One step after the host's party. Returns how often the game's function was called, `out` has the nine members and the flags of the last call.
uint32_t ILCT_MirrorRoster(uint64_t image, uint64_t now, int32_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    g_party_sets = 0;
    online::wish_record w = {};
    if (online::roster_step(r, g_mirror_scene, fake_set_party, now, &w)) {
        g_party_wish = w;
        ++g_party_wishes;
    }
    memcpy(out, g_party_set, sizeof(g_party_set));
    return g_party_sets;
}

// As the co-op script writes them.
void ILCT_SecondGear(uint64_t at, uint32_t kept)
{
    volatile uint32_t* const words = const_cast<volatile uint32_t*>(online::visit_words());
    *reinterpret_cast<volatile uint64_t*>(&words[online::WORD_SECOND_GEAR]) = at;
    words[online::WORD_GEAR_KEPT] = kept;
}

void ILCT_MemberSkip(void) { online::member_skip(); }
// Returns the bytes of the last wish it told.
uint32_t ILCT_MemberFollow(uint64_t image, const online::member_calls* calls, uint8_t* out)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    static uint32_t len;
    static uint8_t* bytes;
    len = 0;
    bytes = out;
    online::member_follow(r, g_mirror_scene, *calls, [](void*, const online::record& rec) { len = online::write_record(rec, bytes, online::RECORD_MAX); }, nullptr);
    return len;
}
void ILCT_LinesShow(uint64_t image, online::post_fn post)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::lines_show(r, g_mirror_scene, post);
}
void ILCT_BagSkip(void) { online::bag_skip(); }
void ILCT_BagFollow(uint64_t image, online::bag_add_fn add, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::bag_follow(r, g_mirror_scene, add, now);
}
void ILCT_GearClear(void) { online::gear_clear(); }
void ILCT_GearSkip(void) { online::gear_skip(); }

// One step of a friend's game. Returns the bytes of the last wish it told.
uint32_t ILCT_GearFollow(uint64_t image, const online::gear_calls* calls, uint64_t now, uint8_t* out)
{
    static uint32_t len;
    static uint8_t* bytes;
    len = 0;
    bytes = out;
    session::game_reader r(static_cast<uintptr_t>(image));
    online::gear_follow(r, g_mirror_scene, *calls, now, [](void*, const online::record& rec) { len = online::write_record(rec, bytes, online::RECORD_MAX); }, nullptr);
    return len;
}

// By the rules for that friend, or with peer 0 as a wish of that seat that already passed them.
int32_t ILCT_GearWish(uint32_t peer, uint32_t seat, const uint8_t* bytes, uint32_t len)
{
    online::record r;
    if (online::read_record(bytes, len, &r) != len || r.kind != online::REC_GEAR) {
        return 0;
    }
    if (peer != 0) {
        online::friend_dresses(peer, r.gear);
    } else {
        online::gear_wished(static_cast<uint8_t>(seat), r.gear);
    }
    return 1;
}

void ILCT_GearGrant(uint64_t image, const online::gear_calls* calls)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::gear_grant(r, *calls);
}

// A friend's bytes by the rights of that friend, or with peer 0 as a wish of seat 1 that passed them.
int32_t ILCT_ChoiceWish(uint32_t peer, const uint8_t* bytes, uint32_t len)
{
    online::record r;
    if (online::read_record(bytes, len, &r) != len) {
        return 0;
    }
    if (r.kind == online::REC_SHEET) {
        peer != 0 ? online::friend_sets_gambits(peer, r.sheet) : online::sheet_wished(1, r.sheet);
    } else if (r.kind == online::REC_LICENCES) {
        peer != 0 ? online::friend_buys(peer, r.licences) : online::licences_wished(1, r.licences);
    } else {
        return 0;
    }
    return 1;
}

void ILCT_ChoiceGrant(uint64_t image, online::set_sheet_fn set, const online::licence_calls* calls)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::sheets_grant(r, set);
    online::licences_grant(r, *calls);
}

void ILCT_ChoiceClear(void)
{
    online::sheets_clear();
    online::licences_clear();
    online::music_skip();
}

uint32_t ILCT_SheetsFollow(uint64_t image, online::set_sheet_fn set, uint64_t now, uint8_t* out)
{
    static uint32_t len;
    static uint8_t* bytes;
    len = 0;
    bytes = out;
    session::game_reader r(static_cast<uintptr_t>(image));
    online::sheets_follow(r, g_mirror_scene, set, now, [](void*, const online::record& rec) { len = online::write_record(rec, bytes, online::RECORD_MAX); }, nullptr);
    return len;
}

void ILCT_MusicFollow(uint64_t image, const online::music_calls* calls, uint64_t now)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    online::music_follow(r, g_mirror_scene, *calls, now);
}

// Out: LOOKS entries as a friend's scripts find them. Returns how many.
uint32_t ILCT_LooksShow(void* out)
{
    online::looks_show(g_mirror_scene);
    const volatile uint32_t* const words = online::visit_words();
    memcpy(out, const_cast<const uint32_t*>(&words[online::WORD_LOOKS + online::LOOK_WORDS / 2]), online::LOOKS * sizeof(online::look_record));
    return words[online::WORD_LOOKS_TOLD];
}
uint32_t ILCT_RuleOn(uint32_t slot, int32_t own) { return online::rule_on(slot, own != 0) ? 1 : 0; }
void ILCT_RulesShow(void) { online::rules_show(g_mirror_scene); }
uint64_t ILCT_LookWords(void) { return reinterpret_cast<uint64_t>(online::visit_words()); }

// 0 nothing, 1 it walks, 2 it is put there, 3 the player walks it and it is put there.
uint32_t ILCT_MirrorWay(uint64_t actor)
{
    const online::walk_order* const w = online::mirror_walk(static_cast<uintptr_t>(actor));
    return w == nullptr ? 0 : !w->jump ? 1 : w->own ? 3 : 2;
}

uint32_t ILCT_FreeSeat(uint32_t taken, uint32_t with_pad, uint32_t in_use) { return online::free_seat(taken, with_pad, in_use); }
void ILCT_Follow(online::walk_state* w, const online::move_entry* theirs, const float* here, online::walk_order* out)
{
    *out = online::follow(*w, *theirs, here, 0, 1);
}
int32_t ILCT_Astray(online::trail* t, const online::move_entry* host, const float* here, uint64_t now)
{
    return online::astray(*t, *host, here, now) ? 1 : 0;
}
uint32_t ILCT_TrailSize(void) { return sizeof(online::trail); }
int32_t ILCT_FriendWay(uint32_t seat, const float* here, uint64_t now, online::walk_order* out)
{
    return online::friend_way(seat, here, now, out) ? 1 : 0;
}
static uint32_t g_friend_late = 0;
void ILCT_FriendLate(uint32_t ms) { g_friend_late = ms; }
// Returns how often a unit was put somewhere.
uint32_t ILCT_FriendsCatchUp(uint64_t image, uint64_t now, int32_t at_once)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    g_fake_puts = 0;
    online::friends_catch_up(r, fake_put, now, at_once != 0);
    return g_fake_puts;
}
// The friend's own order starts in their game.
int32_t ILCT_MirrorBegin(uint64_t image, uint32_t source, uint32_t target, uint32_t action)
{
    session::game_reader r(static_cast<uintptr_t>(image));
    return online::mirror_begin(r, source, target, static_cast<uint16_t>(action), FAKE_CALLS.act) ? 1 : 0;
}
void ILCT_FriendsClear(void) { online::friends_clear(); }
void ILCT_FriendIn(uint32_t peer) { online::friend_in(peer); }
void ILCT_FriendAway(uint32_t peer) { online::friend_away(peer); }
void ILCT_FriendMay(uint32_t peer, uint32_t talk) { online::friend_may(peer, talk != 0); }
uint32_t ILCT_WhoDecides(uint32_t peer, uint32_t member) { return online::who_decides(peer, static_cast<uint16_t>(member)); }
int32_t ILCT_FriendWish(uint32_t peer, const uint8_t* bytes, uint32_t len, uint32_t visit, uint64_t now)
{
    online::record r;
    if (online::read_record(bytes, len, &r) != len || r.kind != online::REC_WISH) {
        return 0;
    }
    online::friend_wishes(peer, r.wish, static_cast<uint8_t>(visit), g_friend_late, now);
    return 1;
}
// One step on the host. Out: who is told what, each as the peer's number and the record. Returns the bytes.
uint32_t ILCT_FriendsStep(uint64_t image, uint64_t now, uint8_t* out)
{
    struct told {
        uint8_t* out;
        uint32_t len;
    } t = {out, 0};
    session::game_reader r(static_cast<uintptr_t>(image));
    online::friends_step(r, now, [](void* self, uint32_t peer, const online::record& rec) {
        told& to = *static_cast<told*>(self);
        to.out[to.len] = static_cast<uint8_t>(peer);
        to.len += 1 + online::write_record(rec, to.out + to.len + 1, online::RECORD_MAX);
        return true;
    }, &t);
    return t.len;
}

void ILCT_SetOnlineSeats(uint32_t remote, int32_t alone) { session::set_online_seats(remote, alone != 0); }
uint64_t ILCT_NowMs(void) { return patch::now_ms(); }

uint32_t ILCT_MirrorOf(uint64_t actor)
{
    const online::scene_unit* const u = online::mirror_of(g_mirror_scene, static_cast<uintptr_t>(actor));
    return u != nullptr ? u->who.number : 0;
}

// Out: mean and worst nanoseconds of a step.
void ILCT_MirrorCost(uint64_t image, uint32_t steps, uint64_t out[2])
{
    LARGE_INTEGER rate, before, after;
    QueryPerformanceFrequency(&rate);
    out[0] = out[1] = 0;
    for (uint32_t i = 0; i < steps; ++i) {
        online::mirror_counts n;
        QueryPerformanceCounter(&before);
        session::game_reader r(static_cast<uintptr_t>(image));
        online::mirror_step(r, g_mirror_scene, FAKE_CALLS, g_mirror_ms += 16, true, &n);
        QueryPerformanceCounter(&after);
        const uint64_t ns = static_cast<uint64_t>(after.QuadPart - before.QuadPart) * 1000000000u / static_cast<uint64_t>(rate.QuadPart);
        out[0] += ns;
        out[1] = ns > out[1] ? ns : out[1];
    }
    out[0] /= steps;
}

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
