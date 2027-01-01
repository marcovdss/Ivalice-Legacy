// Main menu party stage (see diorama_stage.h).
#include "overlay/diorama_stage.h"

#include <math.h>
#include <string.h>
#include <x86intrin.h>

#include "control/control.h"
#include "online/page_world.h"
#include "overlay/backdrop.h"
#include "overlay/diorama.h"
#include "overlay/gpu.h"
#include "overlay/menu_aa.h"
#include "overlay/never_draw.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "runtime/diag.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "session/reader.h"
#include "session/session.h"

namespace ilc::overlay::diorama_stage {
namespace {

namespace sf = facts;
namespace df = diorama::facts;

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

constexpr bool stage_row(int32_t row, uint64_t va, uint64_t callee)
{
    if (row < 0) {
        return false;
    }
    const patch::site& s = patch::SITES[row];
    return s.kind == ILC_SITE_KIND_CALL && s.policy == ILC_SITE_POLICY_PATCH && s.subsystem == ILC_SITE_SUBSYS_RENDER &&
           (s.flags & ILC_SITE_FLAG_OPTIONAL) != 0 && s.rva == va - sf::PINNED_BASE &&
           patch::island::is_call_row(static_cast<uint32_t>(row)) &&
           patch::island::callee_rva(static_cast<uint32_t>(row)) == callee - sf::PINNED_BASE;
}

constexpr int32_t ROW_QUERY = find_row("LM-12");
constexpr int32_t ROW_DRAW = find_row("RI-01");
constexpr int32_t ROW_TICK = find_row("RI-02");
constexpr int32_t ROW_CLOSE = find_row("RI-03");
static_assert(stage_row(ROW_QUERY, sf::GALLERY_QUERY_SITE, sf::GALLERY_QUERY) &&
                  stage_row(ROW_DRAW, sf::DRAW_SITE, sf::COPY_FRONT) &&
                  stage_row(ROW_TICK, sf::TICK_SITE, sf::MENU_CHR_TICK) &&
                  stage_row(ROW_CLOSE, sf::CLOSE_SITE, sf::CLOSE_TEST),
              "LM-12 and RI-01..RI-03: optional RENDER call rows");
static_assert(sf::BANDS <= never_draw::SLOTS_PER_OWNER, "a never-draw slot per band");
static_assert(sf::STAGE_HANDLER == never_draw::facts::STAGE_HANDLER &&
                  sf::STAGE_OWNER_PTR == never_draw::facts::STAGE_OWNER_PTR &&
                  sf::STAGE_SLOT == never_draw::facts::STAGE_SLOT,
              "the stage window as the never-draw switch knows it");

// KO hold pins (KH-14..26): a mismatch turns the hold off and a KO copy plays its motion from frame 0.
constexpr const char* KO_PIN_IDS[] = {"KH-01", "KH-02", "KH-03", "KH-05", "KH-06", "KH-07", "KH-09",
                                      "KH-10", "KH-12", "KH-13", "KH-14", "KH-15", "KH-16", "KH-17",
                                      "KH-18", "KH-19", "KH-20", "KH-21", "KH-22", "KH-23", "KH-24",
                                      "KH-25", "KH-26"};
constexpr uint32_t KO_PINS = sizeof(KO_PIN_IDS) / sizeof(KO_PIN_IDS[0]);
constexpr uint64_t KO_PIN_VA[KO_PINS] = {sf::MOTION_RANGE, sf::MOTION_ONCE, sf::MOTION_FLAG, 0x41D820, 0x424C40,
                                         0x424010, 0x41C410, 0x51F240, 0x20E600, 0x3AB7F0,
                                         0x41924B, 0x41A3AF, 0x4187CB, 0x42A93F, 0x423A10,
                                         0x4282F5, 0x42836D, 0x42736D, 0x41DC34, 0x426CBF,
                                         0x427547, 0x41C4AA, 0x2EE406};
constexpr uint32_t KO_PIN_BYTES_MAX = 160;
constexpr uint64_t KO_PIN_RECHECK_MS = 5000;
constexpr bool ko_pins_listed()
{
    for (uint32_t k = 0; k < KO_PINS; ++k) {
        const int32_t row = find_row(KO_PIN_IDS[k]);
        if (row < 0 || patch::SITES[row].kind != ILC_SITE_KIND_VERIFY || patch::SITES[row].policy != ILC_SITE_POLICY_INFO ||
            patch::SITES[row].rva != KO_PIN_VA[k] - sf::PINNED_BASE || patch::SITES[row].length > KO_PIN_BYTES_MAX) {
            return false;
        }
    }
    return true;
}
static_assert(ko_pins_listed(), "KH rows: INFO verify rows at the KO hold's functions");

// Camera clamp pins: a mismatch turns the clamp off.
constexpr const char* CAM_PIN_IDS[] = {"SC-01", "SC-02", "SC-03", "SC-04", "SC-05", "SC-06", "SC-07"};
constexpr uint32_t CAM_PINS = sizeof(CAM_PIN_IDS) / sizeof(CAM_PIN_IDS[0]);
constexpr uint64_t CAM_PIN_VA[CAM_PINS] = {0x382A5C, 0x382B01, 0x38222D, 0x3CBD60, 0x3CC0CA, 0x32B03E, 0x382100};
constexpr bool cam_pins_listed()
{
    for (uint32_t k = 0; k < CAM_PINS; ++k) {
        const int32_t row = find_row(CAM_PIN_IDS[k]);
        if (row < 0 || patch::SITES[row].kind != ILC_SITE_KIND_VERIFY || patch::SITES[row].policy != ILC_SITE_POLICY_INFO ||
            patch::SITES[row].rva != CAM_PIN_VA[k] - sf::PINNED_BASE || patch::SITES[row].length > KO_PIN_BYTES_MAX) {
            return false;
        }
    }
    return true;
}
static_assert(cam_pins_listed(), "SC rows: INFO verify rows at the camera slots, the resolve and the look-at setter");

constexpr float AWAY = -10000.0f;   // where a copy waits for its free after a close

struct copy {
    uint8_t state;
    uint8_t guest;
    uint8_t frames;        // RELEASING: ticks left
    uint8_t resident;
    uint8_t tried;
    uint8_t tries;
    uint8_t motion_wait;
    uint8_t weapon_tries;
    uint8_t move_due;
    uint64_t tried_ms;
    uint64_t weapon_ms;
    uint8_t flag[1 + WEAPONS];   // +0x6E0 on the body and each weapon
    uint32_t gen;
    uintptr_t pool;
    uint16_t member;
    int16_t idx;
    uint32_t id;
    uint32_t computed;
    uint32_t field;
    int8_t var;
    int8_t clut;
    int16_t weapon_idx[WEAPONS];
    uint32_t weapon_id[WEAPONS];
    float pos[3];
    float yaw;
    uint8_t pose;
    uint16_t pose_motion;
    uint16_t refused;
    uint8_t refusals;
    uint8_t refused_logged;
    uint8_t ko_probe_due;
    uint8_t ko_frame_read;
    float ko_frame;
    float ko_frame_first;
    uint16_t missed;       // KO motion the chr pass did not start (+0x3FA)
    // Left out of the draw until the chr pass starts the KO motion (+0x3FA).
    uint8_t ko_wait;
    uint8_t ko_wait_due;
    uint8_t ko_wait_hold;
    uint8_t ko_wait_tries;
    uint8_t ko_wait_ticks;
    uint8_t ko_wait_last;
    uint8_t ko_gave_up;
    uint16_t ko_wait_motion;
    uint16_t ko_field_motion;   // 0xFFFF unread
    uint8_t ko_started;    // +0x3FA showed the KO motion
    uint8_t ko_seek_due;
    uint8_t ko_seeks;
    uint8_t ko_tail;
    uint8_t ko_real;
    uint8_t ko_ended;
    uint8_t ko_fin_seek;   // M +0x2C8 bit 12 already set after the start: not the end
    uint8_t ko_settle;
    uint8_t ko_end_steps;
    uint8_t ko_instant;
    uint8_t ko_live_due;
    uint8_t ko_yaw_set;
    uint16_t ko_steps;
    float ko_left_start;
    float ko_yaw_end;      // +0x124 at the end
    uint64_t ko_step_ticks;
    uint8_t shown;
};

enum ko_give_up : uint8_t { KG_NONE = 0, KG_NO_INSTANCE = 1, KG_NOT_STARTED = 2 };
enum ko_settle : uint8_t { KS_NONE = 0, KS_END = 1, KS_SHORT = 2, KS_UNREAD = 3 };
enum ko_tail_kind : uint8_t { KT_NONE = 0, KT_REAL = 1, KT_BLIND = 2 };

struct wanted {
    bool valid;
    bool guest;
    uint16_t member;
    uint32_t id;
    uint32_t computed;
    uint32_t field;
    int8_t var;
    int8_t clut;
    int32_t bank;
    uint32_t weapon_id[WEAPONS];
    bool ko;                 // HP 0 with a known max
    uint16_t ko_motion;
    uint16_t field_motion;   // 0xFFFF unread
    uint64_t field_obj;      // 0 unread
};

enum motion_why : uint8_t { MW_NONE = 0, MW_INFO = 1, MW_BASE = 2, MW_RAW = 3 };

enum note_kind : uint8_t { NOTE_MADE = 1, NOTE_DEFERRED = 2, NOTE_WEAPON_LATE = 4 };
struct note {
    volatile uint32_t seq;
    uint8_t kind;
    uint8_t slot;
    uint8_t wait;
    uint8_t banks;         // bit 0 base bank set, bit 1 weapon-type bank set
    uint8_t skipped;
    uint8_t failed;
    uint8_t tries;
    uint8_t reserved;
    uint16_t member;
    int16_t idx;
    uint32_t base_raw;
    int32_t bank;
    uint32_t bank_raw;
    uint32_t weapon_id[WEAPONS];
    int16_t weapon_idx[WEAPONS];
};
constexpr uint32_t NOTES = 16;

// Read back after the chr pass that applied a KO hold (seqlock per slot).
struct ko_track {
    int16_t type;
    uint16_t state;
    float frame;
    uint16_t count;
    uint16_t loop;
};
struct ko_probe {
    volatile uint32_t seq;    // odd while written
    uint8_t m_read;
    uint8_t frame_read;
    uint8_t repeat;           // M +0x0C bit 3
    uint8_t finished;         // M +0x2C8 bit 12
    uint8_t tracks;
    uint8_t not_taken;        // +0x3FA is not the KO motion
    uint8_t seeks;
    uint8_t real;
    uint16_t motion;          // copy +0xCC
    uint16_t started;         // copy +0x3FA
    uint16_t play;            // M +0x24
    uint8_t settle;
    uint8_t instant;
    float frame_used;
    float frame_first;
    float left;               // -1 unread
    uint64_t owner;           // copy +0x108
    uint64_t pass_ticks;      // TSC ticks
    uint64_t step_ticks;
    uint16_t steps;
    uint8_t bank;
    uint8_t stance;           // chr +0x40B bits 0..1
    uint8_t yaw_set;
    uint8_t yaw_read;
    uint8_t q_read;
    uint8_t reserved;
    float left_start;
    float yaw_end;            // +0x124 at the end
    float yaw_now;            // +0x124
    float yaw_slot;
    float q[4];               // chr +0x200
    ko_track t[sf::TRACKS_MAX];
    char name[sf::TRACKS_MAX][sf::TRACK_NAME_MAX + 1];
};
enum ko_bank : uint8_t { KB_UNREAD = 0, KB_WEAPON = 1, KB_BASE = 2, KB_OTHER = 3 };

// Freed on a later tick once every check holds; forgotten when gone, reused or the generation moves.
struct orphan {
    uint8_t used;
    uint8_t body;
    uint8_t flag;
    uint8_t reserved;
    int16_t idx;
    int16_t parent;        // weapon: body index; body: -1
    uint32_t id;
    uint32_t gen;
};

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile int32_t g_force_armed = -1;
volatile int32_t g_force_page = -1;
volatile int32_t g_force_coop = -1;
volatile int32_t g_force_ko_pins = -1;
volatile uint32_t g_ko_pins = 0;          // 0 unknown, 1 stock, 2 off
uintptr_t g_pin_base = 0;
uint64_t g_ko_pins_ms = 0;
uint32_t g_logged_ko_pins = 0;
volatile int32_t g_force_cam_pins = -1;
volatile uint32_t g_cam_pins = 0;         // 0 unknown, 1 stock, 2 off
uint64_t g_cam_pins_ms = 0;
uint32_t g_logged_cam_pins = 0;
volatile uint32_t g_cam_clamped = 0;
uint32_t g_cam_watch_beats = 0;
uint32_t g_cam_watch_logged = 0;
uint8_t g_cam_kind = 0xFF;
volatile uint32_t g_cam_note_seq = 0;
volatile uint32_t g_cam_note_kind = 0;
volatile uint32_t g_cam_note_mode = 0;
volatile int32_t g_cam_note_pitch = 0;    // mrad, positive looking down
volatile uint32_t g_cam_restore_seq = 0;
volatile uint32_t g_cam_restore_why = 0;
volatile uint32_t g_cam_outlived_seq = 0;
uint32_t g_cam_note_logged = 0;
uint32_t g_cam_restore_logged = 0;
uint32_t g_cam_outlived_logged = 0;
ko_probe g_ko_probes[PARTY_MAX] = {};
uint32_t g_ko_probe_logged[PARTY_MAX] = {};
const game_api* volatile g_test_api = nullptr;
game_api g_game_api = {};
volatile uint32_t g_game_api_built = 0;

// Main-loop thread (the co-op thread reads the copies for its lines and status).
copy g_copies[PARTY_MAX] = {};
volatile uint32_t g_copies_gen = 0;
volatile uint32_t g_live = 0;
volatile uint32_t g_why = WHY_MENU;
volatile uint64_t g_decided_ms = 0;
uint64_t g_wanted_ms = 0;
uint64_t g_settle_sig = 0;
uint64_t g_party_ms = 0;
bool g_test_settled = false;
uint32_t g_was_live = 0;
uint32_t g_drawing = 0;
uint32_t g_gate = 0;                  // copies never drawn are held back for a KO copy still settling
uint32_t g_gate_ticks = 0;
uint32_t g_closing = 0;               // RI-03 answered 0: nothing made or cleared until the main menu is left
uint32_t g_tick = 0;
uint32_t g_scan_tick = 0;
uint8_t g_scan_answer = 0;
volatile uint32_t g_stale_why = 0;    // bits of the last skipped free: 1 dead, 2 id, 4 flag, 8 pool, 16 a party body
orphan g_orphans[ORPHANS] = {};
volatile uint32_t g_orphan_count = 0;
uint32_t g_stage_gen = 1;
uintptr_t g_pool_seen = 0;
uint32_t g_location_seen = 0;
volatile uint32_t g_taken_seq = 0;
volatile uint32_t g_taken_slot = 0;
volatile int32_t g_taken_idx = -1;
volatile uint32_t g_taken_reset = 0;
uint32_t g_logged_taken = 0;
note g_notes[NOTES] = {};
volatile uint32_t g_note_head = 0;
uint32_t g_note_logged = 0;
uint64_t g_logged_unread = 0;
uint64_t g_unread_ms = 0;

// Co-op thread.
never_draw::entry g_bands[sf::BANDS] = {};
volatile uint32_t g_bands_n = 0;
constexpr uint32_t KEY_LIVE = 0x80000000u;   // NOTADDR
uint32_t g_logged_armed = 2;
uint32_t g_logged_key = WHY_MENU;
uint32_t g_settle_key = WHY_MENU;
uint64_t g_settle_ms = 0;
uint32_t g_logged_gen = 0;
uint64_t g_logged_stale = 0;
uint8_t g_pose_logged[PARTY_MAX] = {0xFF, 0xFF, 0xFF, 0xFF};
uint32_t g_pose_logged_id[PARTY_MAX] = {};
// Main-loop thread.
volatile int32_t g_cam_milli[16] = {};
volatile int32_t g_eye_mm[3] = {};
volatile int32_t g_pitch_mrad = 0;        // positive looking down
volatile uint32_t g_place_seq = 0;
uint32_t g_logged_place_seq = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - sf::PINNED_BASE); }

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

game_api build_api()
{
    game_api g = {};
    g.chr_pass = game_fn<void (*)()>(sf::CHR_PASS);
    g.camera_submit = game_fn<void (*)(uint32_t)>(sf::CAMERA_SUBMIT);
    g.camera_resolve = game_fn<void (*)()>(sf::CAMERA_RESOLVE);
    g.fast_clear = game_fn<void (*)(uint64_t, float, float, float, float, uint8_t, uint8_t)>(sf::FAST_CLEAR);
    g.render_context = game_fn<uint64_t (*)()>(sf::RENDER_CONTEXT);
    g.batch_begin = game_fn<void (*)()>(sf::BATCH_BEGIN);
    g.gallery_pass = game_fn<void (*)(uint64_t)>(sf::GALLERY_PASS);
    g.menu_chr_draw = game_fn<void (*)()>(sf::MENU_CHR_DRAW);
    g.batch_end = game_fn<void (*)()>(sf::BATCH_END);
    g.root_to_body_model = game_fn<uint32_t (*)(uint64_t)>(sf::ROOT_TO_BODY_MODEL);
    g.model_remap = game_fn<uint32_t (*)(uint32_t)>(sf::MODEL_REMAP);
    g.equip_item = game_fn<uint16_t (*)(uint64_t, int32_t)>(sf::EQUIP_ITEM);
    g.item_to_model = game_fn<int32_t (*)(uint16_t)>(sf::ITEM_TO_MODEL);
    g.record_to_bank = game_fn<int32_t (*)(uint64_t, int32_t*)>(sf::RECORD_TO_BANK);
    g.res_find = game_fn<uint64_t (*)(uint32_t)>(sf::RES_FIND);
    g.chr_create = game_fn<int16_t (*)(uint32_t, int32_t, int32_t)>(sf::CHR_CREATE);
    g.attach_create = game_fn<int16_t (*)(uint16_t, uint64_t, uint16_t)>(sf::ATTACH_CREATE);
    g.attach_refresh = game_fn<void (*)(int16_t)>(sf::ATTACH_REFRESH);
    g.motion_info = game_fn<uint64_t (*)(uint64_t)>(sf::MOTION_INFO);
    g.bank_loaded = game_fn<int32_t (*)(uint64_t, int32_t)>(sf::BANK_LOADED);
    g.set_bank_weapon = game_fn<void (*)(int16_t, uint32_t)>(sf::SET_BANK_WEAPON);
    g.set_bank_base = game_fn<void (*)(int16_t, uint32_t)>(sf::SET_BANK_BASE);
    g.set_stance = game_fn<void (*)(uint64_t, int32_t)>(sf::SET_STANCE);
    g.motion_loop = game_fn<void (*)(uint64_t)>(sf::MOTION_LOOP);
    g.motion_flag = game_fn<void (*)(uint64_t, int16_t)>(sf::MOTION_FLAG);
    g.chr_set_pos = game_fn<void (*)(int16_t, float, float, float, int32_t)>(sf::CHR_SET_POS);
    g.chr_set_rot = game_fn<void (*)(int16_t, float, float, float, uint32_t)>(sf::CHR_SET_ROT);
    g.detach = game_fn<void (*)(int16_t)>(sf::DETACH);
    g.chr_free_body = game_fn<void (*)(int32_t)>(sf::CHR_FREE_BODY);
    g.res_release = game_fn<void (*)(uint64_t)>(sf::RES_RELEASE);
    g.play_motion = game_fn<void (*)(uint64_t, uint32_t)>(sf::PLAY_MOTION);
    g.motion_range = game_fn<void (*)(uint64_t, float, float, float)>(sf::MOTION_RANGE);
    g.motion_once = game_fn<void (*)(uint64_t)>(sf::MOTION_ONCE);
    g.motion_update = game_fn<void (*)(uint64_t)>(sf::MOTION_UPDATE);
    return g;
}

const game_api& api()
{
    const game_api* t = __atomic_load_n(&g_test_api, __ATOMIC_ACQUIRE);
    if (t != nullptr) {
        return *t;
    }
    if (__atomic_load_n(&g_game_api_built, __ATOMIC_ACQUIRE) == 0) {
        g_game_api = build_api();
        __atomic_store_n(&g_game_api_built, 1u, __ATOMIC_RELEASE);
    }
    return g_game_api;
}

bool fresh(uint64_t stamp, uint64_t now, uint64_t limit)
{
    return stamp != 0 && (now >= stamp ? now - stamp <= limit : stamp - now <= limit);
}

uint64_t stamp(uint64_t now) { return now != 0 ? now : uint64_t{1}; }

bool row_hooked(int32_t row) { return patch::trampoline(static_cast<uint32_t>(row)) != nullptr; }
bool row_open(int32_t row) { return row_hooked(row) && patch::gate(static_cast<uint32_t>(row)) != 0; }

bool forced_armed(bool* out)
{
    const int32_t forced = __atomic_load_n(&g_force_armed, __ATOMIC_ACQUIRE);
    *out = forced > 0;
    return forced >= 0;
}

bool rows_hooked()
{
    bool forced = false;
    if (forced_armed(&forced)) {
        return forced;
    }
    return row_hooked(ROW_QUERY) && row_hooked(ROW_DRAW) && row_hooked(ROW_TICK) && row_hooked(ROW_CLOSE);
}

bool rows_open()
{
    bool forced = false;
    if (forced_armed(&forced)) {
        return forced;
    }
    return row_open(ROW_QUERY) && row_open(ROW_DRAW) && row_open(ROW_TICK) && row_open(ROW_CLOSE);
}

bool coop_now()
{
    const int32_t forced = __atomic_load_n(&g_force_coop, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return control::current_state() == control::STATE_ON && patch::subsystem_live(ILC_SUBSYS_RENDER);
}

bool page_now(uint64_t now)
{
    const int32_t forced = __atomic_load_n(&g_force_page, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return diorama::drawing_now(now, FRESH_MS);
}

uint64_t chr_obj(uintptr_t pool, int32_t idx)
{
    return pool != 0 && idx >= 0 && static_cast<uint32_t>(idx) < sf::CHR_SLOTS
               ? pool + static_cast<uint64_t>(idx) * sf::CHR_STRIDE
               : 0;
}

uintptr_t pool_now()
{
    uint64_t pool = 0;
    return load_at(game(sf::CHR_POOL_PTR), &pool) ? static_cast<uintptr_t>(pool) : 0;
}

bool ours(int32_t idx, uint64_t obj)
{
    for (const copy& c : g_copies) {
        if (c.state == SLOT_NONE) {
            continue;
        }
        if (c.idx == idx || c.weapon_idx[0] == idx || c.weapon_idx[1] == idx) {
            return true;
        }
    }
    if (__atomic_load_n(&g_orphan_count, __ATOMIC_ACQUIRE) == 0) {
        return false;
    }
    uint32_t made = 0;
    for (const orphan& o : g_orphans) {
        if (o.used != 0 && o.idx == idx && o.gen == g_stage_gen && load_at(obj + sf::CHR_ID, &made) && made == o.id) {
            return true;
        }
    }
    return false;
}

// Any live chr in the pool's active list with +0x6E0 == 1 that is not one of ours; true if unreadable.
bool foreign_gallery_chr()
{
    const uintptr_t pool = pool_now();
    int32_t idx = -1;
    if (pool == 0 || !load_at(pool + sf::CHR_LIST_HEAD, &idx)) {
        return true;
    }
    for (uint32_t k = 0; idx >= 0 && k < sf::CHR_SLOTS; ++k) {
        const uint64_t obj = chr_obj(pool, idx);
        uint32_t alive = 0;
        uint32_t state = 0;
        uint32_t gallery = 0;
        int16_t next = -1;
        if (obj == 0 || !load_at(obj + sf::CHR_ALIVE, &alive) || !load_at(obj + sf::CHR_STATE, &state) ||
            !load_at(obj + sf::CHR_GALLERY, &gallery) || !load_at(obj + sf::CHR_NEXT, &next)) {
            return true;
        }
        const bool going = (alive & sf::CHR_DYING) != 0 || (state & 2u) != 0;
        if (alive != 0 && !going && gallery == 1 && !ours(idx, obj)) {
            return true;
        }
        idx = next;
    }
    return idx >= 0;
}

uint8_t viewer_now()
{
    uint64_t viewer = 0;
    if (!load_at(game(sf::VIEWER_PTR), &viewer)) {
        return 2;
    }
    uint8_t active = 0;
    if (viewer != 0 && !load_at(viewer + sf::VIEWER_ACTIVE, &active)) {
        return 2;
    }
    return active != 0 ? 1 : 0;
}

// The chr scan is LM-12's; RI-01 in the same frame reuses its answer.
uint8_t gallery_now(bool scan)
{
    const uint8_t v = viewer_now();
    if (v != 0) {
        return v;
    }
    if (!scan && g_scan_tick == g_tick) {
        return g_scan_answer;
    }
    g_scan_answer = foreign_gallery_chr() ? 1 : 0;
    g_scan_tick = g_tick;
    return g_scan_answer;
}

bool main_menu_open(uint8_t mode, uint32_t id, uint32_t flag)
{
    return mode == df::MODE_FULLMENU && flag == 1 && (id & df::FRONTEND_ID_MASK) == df::FRONTEND_MAIN_MENU;
}

uint32_t gate_now()
{
    const uint64_t now = patch::now_ms();
    gate_in in = {};
    in.rows_armed = rows_open() ? 1 : 0;
    in.option_on = diorama::enabled() ? 1 : 0;
    in.coop_on = coop_now() ? 1 : 0;
    if (in.rows_armed != 0 && in.option_on != 0 && in.coop_on != 0) {
        uint8_t mode = 0;
        uint32_t id = 0;
        uint32_t flag = 0;
        if (load_at(game(df::GAME_MODE), &mode) && load_at(game(df::FRONTEND_ID), &id) &&
            load_at(game(df::FRONTEND_FLAG), &flag)) {
            in.mode = online::mode_shown(mode);
            in.frontend_id = id;
            in.frontend_open = flag == 1 ? 1 : 0;
        }
        in.page_up = page_now(now) ? 1 : 0;
        in.gallery = gallery_now(true);
        uint32_t latch = 1;
        in.latch = !load_at(game(sf::GALLERY_LATCH), &latch) || latch != 0 ? 1 : 0;
    }
    const uint32_t why = gate(in);
    if ((why & WHY_GALLERY) != 0) {
        bump(g_counters.gallery);
    }
    __atomic_store_n(&g_why, why, __ATOMIC_RELEASE);
    __atomic_store_n(&g_live, why == 0 ? 1u : 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_decided_ms, stamp(now), __ATOMIC_RELEASE);
    return why;
}

bool stage_live(uint64_t now)
{
    return __atomic_load_n(&g_live, __ATOMIC_ACQUIRE) != 0 &&
           fresh(__atomic_load_n(&g_decided_ms, __ATOMIC_ACQUIRE), now, FRESH_MS);
}

// ---- the party ----
wanted wanted_for(const game_api& g, uint32_t k, uintptr_t pool)
{
    wanted w = {};
    for (uint32_t i = 0; i < WEAPONS; ++i) {
        w.weapon_id[i] = 0;
    }
    w.bank = -1;
    uint64_t root = 0;
    uint64_t state = 0;
    uint8_t member = 0xFF;
    if (!load_at(game(sf::SLOT_ROOTS) + uint64_t{k} * 8, &root) || root == 0 ||
        !load_at(game(sf::BATTLE_STATE_PTR), &state) || state == 0 ||
        !load_at(state + sf::SLOT_MEMBERS + uint64_t{k} * 2, &member) || member >= sf::MEMBER_IDS) {
        return w;
    }
    const uint64_t record = state + sf::MEMBER_RECORDS + uint64_t{member} * sf::MEMBER_RECORD_SIZE;
    uint8_t guest = 0;
    uint64_t model = 0;
    if (!load_at(record + sf::RECORD_GUEST, &guest) || !load_at(root + sf::ROOT_MODEL, &model) || model == 0 ||
        !load_at(model + sf::MODEL_VAR, &w.var) || !load_at(model + sf::MODEL_CLUT, &w.clut)) {
        return w;
    }
    int32_t body = -1;
    uint32_t field = 0;
    const uint64_t obj = load_at(model + sf::MODEL_BODY, &body) ? chr_obj(pool, body) : 0;
    if (obj != 0 && !load_at(obj + sf::CHR_ID, &field)) {
        field = 0;
    }
    uint32_t hp = 1;
    uint32_t hp_max = 0;
    w.ko = load_at(record + sf::RECORD_HP, &hp) && load_at(record + sf::RECORD_HP_MAX, &hp_max) && hp == 0 && hp_max != 0;
    w.field_obj = obj;
    w.field_motion = 0xFFFF;
    if (w.ko && (obj == 0 || !load_at(obj + sf::CHR_MOTION, &w.field_motion))) {
        w.field_motion = 0xFFFF;
    }
    w.ko_motion = w.ko ? facts::MOTION_KO : uint16_t{0};
    w.member = member;
    w.guest = guest == 1;
    w.computed = g.model_remap(g.root_to_body_model(root));
    w.field = field;
    w.id = field != 0 ? field : w.computed;
    if (!w.guest) {
        for (uint32_t part = 0; part < WEAPONS; ++part) {
            const uint16_t item = g.equip_item(record + sf::RECORD_EQUIP, static_cast<int32_t>(part));
            const int32_t m = item != 0xFFFF ? g.item_to_model(item) : -1;
            w.weapon_id[part] = m > 0 ? static_cast<uint32_t>(m) : 0;
        }
        int32_t bank = -1;
        if (g.record_to_bank(record, &bank) == 0 && bank >= 0 && bank < 32) {   // -1: no record
            w.bank = bank;
        }
    }
    w.valid = w.id != 0;
    return w;
}

bool same(const copy& c, const wanted& w)
{
    return c.member == w.member && c.id == w.id && c.var == w.var && c.clut == w.clut &&
           c.weapon_id[0] == w.weapon_id[0] && c.weapon_id[1] == w.weapon_id[1];
}

// Moves when the chr pool pointer changes or, outside mode 3, the location id (an area load can reuse the pool).
uint32_t stage_gen_now()
{
    const uintptr_t pool = pool_now();
    bool moved = pool != g_pool_seen;
    g_pool_seen = pool;
    uint8_t mode = 0;
    uint32_t location = 0;
    if (load_at(game(df::GAME_MODE), &mode) && online::mode_shown(mode) != df::MODE_FULLMENU && load_at(game(sf::LOCATION_ID), &location) &&
        location != 0) {
        moved = moved || (g_location_seen != 0 && location != g_location_seen);
        g_location_seen = location;
    }
    if (moved) {
        ++g_stage_gen;
        g_stage_gen = g_stage_gen != 0 ? g_stage_gen : 1;
        bump(g_counters.generations);
    }
    return g_stage_gen;
}

// Party slot whose field body is idx; PARTY_MAX when a slot is unreadable, -1 none.
int32_t party_body(int16_t idx)
{
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        uint64_t root = 0;
        uint64_t model = 0;
        int32_t body = -1;
        if (!load_at(game(sf::SLOT_ROOTS) + uint64_t{k} * 8, &root)) {
            return static_cast<int32_t>(PARTY_MAX);
        }
        if (root == 0) {
            continue;
        }
        if (!load_at(root + sf::ROOT_MODEL, &model) || (model != 0 && !load_at(model + sf::MODEL_BODY, &body))) {
            return static_cast<int32_t>(PARTY_MAX);
        }
        if (model != 0 && body == idx) {
            return static_cast<int32_t>(k);
        }
    }
    return -1;
}

// A weapon still hangs on `parent` (+0x3CE); a body (parent -1) always passes.
bool on_parent(uint64_t obj, int16_t parent)
{
    int16_t on = -1;
    return parent == -1 || (load_at(obj + sf::CHR_PARENT, &on) && on == parent);
}

void note_taken(int16_t idx, int32_t slot)
{
    bump(g_counters.taken);
    __atomic_store_n(&g_taken_reset, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_taken_slot, static_cast<uint32_t>(slot), __ATOMIC_RELAXED);
    __atomic_store_n(&g_taken_idx, static_cast<int32_t>(idx), __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_taken_seq, 1u, __ATOMIC_RELEASE);
}

// 0 the chr is ours (alive, not going away, made from `id`, +0x6E0 as last written); else why_stale bits.
uint32_t not_ours(uint64_t obj, uint32_t id, uint8_t flag)
{
    uint32_t alive = 0;
    uint32_t state = 0;
    uint32_t made = 0;
    uint32_t gallery = 0xFFFFFFFFu;
    if (obj == 0 || !load_at(obj + sf::CHR_ALIVE, &alive) || !load_at(obj + sf::CHR_STATE, &state) || alive == 0 ||
        (alive & sf::CHR_DYING) != 0 || (state & 2u) != 0) {
        return 1;
    }
    uint32_t why = !load_at(obj + sf::CHR_ID, &made) || made != id ? 2u : 0u;
    why |= !load_at(obj + sf::CHR_GALLERY, &gallery) || gallery != flag ? 4u : 0u;
    return why;
}

enum taken_result : uint8_t { TK_OURS = 0, TK_DROPPED = 1, TK_UNREAD = 2 };

// A copy whose body a party slot holds is the game's: its +0x6E0 goes back to 0 once, or the field neither
// draws it nor counts it for the Monster Gallery check.
taken_result drop_if_taken(copy& c)
{
    if (c.state == SLOT_NONE || c.idx == -1) {
        return TK_OURS;
    }
    const int32_t slot = party_body(c.idx);
    if (slot == static_cast<int32_t>(PARTY_MAX)) {
        bump(g_counters.party_unread);
        return TK_UNREAD;
    }
    if (slot < 0) {
        return TK_OURS;
    }
    const uintptr_t pool = pool_now();
    const int16_t idx[] = {c.idx, c.weapon_idx[0], c.weapon_idx[1]};
    const uint32_t id[] = {c.id, c.weapon_id[0], c.weapon_id[1]};
    uint32_t reset = 0;
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        if (idx[j] == -1) {
            continue;
        }
        bump(g_counters.taken);
        bump(g_counters.leaked_refs);
        const uint64_t obj = pool == c.pool && c.gen == g_stage_gen ? chr_obj(pool, idx[j]) : 0;
        if (obj != 0 && c.flag[j] != 0 && not_ours(obj, id[j], c.flag[j]) == 0 &&
            on_parent(obj, j == 0 ? int16_t{-1} : c.idx) && store_at(obj + sf::CHR_GALLERY, uint32_t{0})) {
            ++reset;
        }
    }
    __atomic_store_n(&g_taken_reset, reset, __ATOMIC_RELAXED);
    __atomic_store_n(&g_taken_slot, static_cast<uint32_t>(slot), __ATOMIC_RELAXED);
    __atomic_store_n(&g_taken_idx, static_cast<int32_t>(c.idx), __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_taken_seq, 1u, __ATOMIC_RELEASE);
    c = copy{};
    c.idx = -1;
    c.weapon_idx[0] = c.weapon_idx[1] = -1;
    c.member = 0xFFFF;
    g_wanted_ms = 0;
    __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
    return TK_DROPPED;
}

// +0x6E0 = 0 keeps a copy out of mode 3's draw and motion.
void set_flag(copy& c, uint32_t v)
{
    const uintptr_t pool = pool_now();
    const int16_t idx[] = {c.idx, c.weapon_idx[0], c.weapon_idx[1]};
    const uint32_t id[] = {c.id, c.weapon_id[0], c.weapon_id[1]};
    if (c.idx == -1 || party_body(c.idx) >= 0) {
        return;   // the body is the game's now, and so are its weapons
    }
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        const uint64_t obj = idx[j] != -1 ? chr_obj(pool, idx[j]) : 0;
        if (obj != 0 && not_ours(obj, id[j], c.flag[j]) == 0 && on_parent(obj, j == 0 ? int16_t{-1} : c.idx) &&
            party_body(idx[j]) < 0 && store_at(obj + sf::CHR_GALLERY, v)) {
            c.flag[j] = static_cast<uint8_t>(v);
        }
    }
}

bool mode_now(uint8_t want)
{
    uint8_t mode = 0;
    return load_at(game(df::GAME_MODE), &mode) && online::mode_shown(mode) == want;
}

bool res_ready(uint64_t res)
{
    uint8_t flags = 0;
    return res != 0 && load_at(res + sf::RES_FLAGS, &flags) && (flags & sf::RES_READY) != 0;
}

void ref_down(const game_api& g, uint32_t id)
{
    const uint64_t res = g.res_find(id);
    int16_t refs = 0;
    uint8_t keep = 0;
    if (res == 0 || !load_at(res + sf::RES_REFS, &refs) || !load_at(res + sf::RES_KEEP, &keep)) {
        return;
    }
    --refs;
    store_at(res + sf::RES_REFS, refs);
    if (refs <= 0) {
        if ((keep & 3) != 0) {
            store_at(res + sf::RES_REFS, int16_t{0});
        } else {
            g.res_release(res);
        }
    }
}

int32_t log_milli(float v)
{
    if (!isfinite(v) || !(fabsf(v) < 2.0e6f)) {
        return INT32_MIN;
    }
    const float x = v * 1000.0f;
    return static_cast<int32_t>(x >= 0.0f ? x + 0.5f : x - 0.5f);
}

bool camera_now(float m[16])
{
    return read_game(m, reinterpret_cast<const void*>(game(sf::VIEW_PROJ)), sizeof(float) * 16);
}

// Column 3 is the view's forward axis (w = depth).
void note_camera(const float m[16], const float eye[3])
{
    for (int k = 0; k < 16; ++k) {
        __atomic_store_n(&g_cam_milli[k], log_milli(m[k]), __ATOMIC_RELAXED);
    }
    for (int k = 0; k < 3; ++k) {
        __atomic_store_n(&g_eye_mm[k], log_milli(eye[k]), __ATOMIC_RELAXED);
    }
    const float w = sqrtf(m[3] * m[3] + m[7] * m[7] + m[11] * m[11]);
    const float sp = w > 1e-9f ? -m[7] / w : 0.0f;
    __atomic_store_n(&g_pitch_mrad, log_milli(asinf(sp < -1.0f ? -1.0f : sp > 1.0f ? 1.0f : sp)), __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_place_seq, 1u, __ATOMIC_RELEASE);
}

bool placement(uint32_t k, float pos[3], float* yaw)
{
    float m[16];
    float eye[3];
    if (!camera_now(m) || !read_game(eye, reinterpret_cast<const void*>(game(sf::CAMERA_EYE)), sizeof(eye))) {
        return false;
    }
    note_camera(m, eye);
    const uint64_t size = gpu::frame_size();
    float at[3];
    feet_target(k, margins_of(make_space(static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size))), at);
    if (!place_on_ray(m, eye, at[0], at[1], GS_W, GS_H, at[2], pos)) {
        return false;
    }
    *yaw = face_yaw(eye, pos);
    return true;
}

// The base bank idle 0x1001 plays from at stance 0: an info (0x2E9C30 checks its own +0x5C == res +0x24), bit 0 of
// info +0x24 and its handle at +0x60.
struct motion_read {
    uint64_t info;
    uint32_t banks;
    uint32_t raw;
    bool banks_read;
    bool raw_read;
};

uint8_t motion_wait(const game_api& g, uint64_t res, motion_read* m)
{
    *m = motion_read{};
    m->info = g.motion_info(res);
    m->banks_read = m->info != 0 && load_at(m->info + sf::INFO_BANKS, &m->banks);
    m->raw_read = m->banks_read && (m->banks & 1u) != 0 && load_at(m->info + sf::INFO_RAW, &m->raw);
    if (m->info == 0) {
        return MW_INFO;
    }
    if (!m->banks_read || (m->banks & 1u) == 0) {
        return MW_BASE;
    }
    return m->raw_read && m->raw != 0 ? uint8_t{MW_NONE} : uint8_t{MW_RAW};
}

note* note_begin()
{
    const uint32_t n = __atomic_load_n(&g_note_head, __ATOMIC_RELAXED) + 1;
    note* r = &g_notes[n % NOTES];
    __atomic_store_n(&r->seq, 0u, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    r->kind = 0;
    r->skipped = r->failed = r->banks = r->wait = 0;
    r->base_raw = r->bank_raw = 0;
    r->bank = -1;
    return r;
}

void note_end(note* r, uint32_t k, const copy& c, uint8_t kind)
{
    r->kind = kind;
    r->slot = static_cast<uint8_t>(k);
    r->tries = c.tries;
    r->member = c.member;
    r->idx = c.idx;
    for (uint32_t part = 0; part < WEAPONS; ++part) {
        r->weapon_id[part] = c.weapon_id[part];
        r->weapon_idx[part] = c.weapon_idx[part];
    }
    const uint32_t n = __atomic_load_n(&g_note_head, __ATOMIC_RELAXED) + 1;
    __atomic_store_n(&r->seq, n, __ATOMIC_RELEASE);
    __atomic_store_n(&g_note_head, n, __ATOMIC_RELEASE);
}

void create(const game_api& g, uint32_t k, const wanted& w, uintptr_t pool)
{
    copy& c = g_copies[k];
    const bool series = c.tried != 0 && c.member == w.member && c.id == w.id;
    const uint8_t tries = series ? c.tries : 0;
    const uint8_t waited = series ? c.motion_wait : uint8_t{MW_NONE};
    c = copy{};
    c.idx = -1;
    c.tries = static_cast<uint8_t>(tries + 1);
    c.tried_ms = stamp(patch::now_ms());
    c.weapon_ms = c.tried_ms;
    c.weapon_idx[0] = c.weapon_idx[1] = -1;
    c.member = w.member;
    c.guest = w.guest ? 1 : 0;
    c.id = w.id;
    c.computed = w.computed;
    c.field = w.field;
    c.var = w.var;
    c.clut = w.clut;
    c.weapon_id[0] = w.weapon_id[0];
    c.weapon_id[1] = w.weapon_id[1];
    __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
    const uint64_t res = g.res_find(w.id);
    uint32_t handle = 0;
    int16_t refs = 0;
    c.tried = 1;
    if (!res_ready(res) || !load_at(res + sf::RES_HANDLE, &handle) || !load_at(res + sf::RES_REFS, &refs) ||
        !placement(k, c.pos, &c.yaw)) {
        bump(g_counters.create_failed);
        return;
    }
    c.resident = 1;
    motion_read m = {};
    c.motion_wait = motion_wait(g, res, &m);
    if (c.motion_wait != MW_NONE && c.tries < MOTION_TRIES_MAX) {
        // A copy made now would play its idle against no bank; at the cap it is made anyway.
        bump(g_counters.motion_waits);
        if (c.motion_wait != waited) {
            note* r = note_begin();
            r->wait = c.motion_wait;
            note_end(r, k, c, NOTE_DEFERRED);
        }
        return;
    }
    store_at(res + sf::RES_REFS, static_cast<int16_t>(refs + 1));
    store_at(game(sf::CREATE_ID), w.id);
    const int16_t idx = g.chr_create(handle, w.var, w.clut);
    store_at(game(sf::CREATE_ID), uint32_t{0});
    const uint64_t obj = chr_obj(pool, idx);
    if (idx == -1 || obj == 0) {
        ref_down(g, w.id);
        bump(g_counters.create_failed);
        return;
    }
    c.tried = 0;
    c.idx = idx;
    c.state = SLOT_LIVE;
    c.flag[0] = 1;
    c.gen = g_stage_gen;
    c.pool = pool;
    store_at(obj + sf::CHR_GALLERY, uint32_t{1});
    note* r = note_begin();
    r->wait = c.motion_wait;
    for (uint32_t part = 0; part < WEAPONS; ++part) {
        const uint64_t ares = w.weapon_id[part] != 0 ? g.res_find(w.weapon_id[part]) : 0;
        if (!res_ready(ares)) {
            r->skipped |= w.weapon_id[part] != 0 ? static_cast<uint8_t>(1u << part) : 0;
            continue;
        }
        const int16_t a = g.attach_create(static_cast<uint16_t>(idx), ares, sf::ATTACH_BONE);
        const uint64_t aobj = chr_obj(pool, a);
        if (a == -1 || aobj == 0) {
            ref_down(g, w.weapon_id[part]);   // 0x2EE290 took its reference before the create failed
            r->failed |= static_cast<uint8_t>(1u << part);
            continue;
        }
        c.weapon_idx[part] = a;
        store_at(aobj + sf::CHR_GALLERY, uint32_t{1});
        c.flag[1 + part] = 1;
        g.attach_refresh(idx);
    }
    if (m.raw_read) {
        g.set_bank_base(idx, m.raw);
        r->banks = 1;
        r->base_raw = m.raw;
    }
    if (c.motion_wait != MW_NONE) {
        bump(g_counters.motion_gave_up);
    }
    r->bank = w.bank;
    if (m.banks_read && w.bank >= 0 && g.bank_loaded(res, w.bank) != 0) {
        uint32_t raw = 0;
        if ((m.banks & (1u << w.bank)) == 0 || !load_at(m.info + sf::INFO_RAW + uint64_t(w.bank) * 4, &raw)) {
            raw = 0;
        }
        g.set_bank_weapon(idx, raw);
        r->banks |= 2;
        r->bank_raw = raw;
    }
    g.set_stance(obj, 0);
    g.motion_loop(obj);
    g.motion_flag(obj, 1);
    g.chr_set_pos(idx, c.pos[0], c.pos[1], c.pos[2], 0);
    g.chr_set_rot(idx, 0.0f, c.yaw, 0.0f, 1);
    if (w.ko) {
        c.ko_wait = 1;
        c.ko_wait_motion = w.ko_motion;
        c.ko_field_motion = w.field_motion;
        bump(g_counters.ko_waits);
    }
    note_end(r, k, c, NOTE_MADE);
    bump(g_counters.created);
    __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
}

void retry_weapons(const game_api& g, uint32_t k, uintptr_t pool, uint64_t now)
{
    copy& c = g_copies[k];
    if (c.state != SLOT_LIVE || c.idx == -1 || c.pool != pool || c.gen != g_stage_gen ||
        c.weapon_tries >= WEAPON_TRIES_MAX || fresh(c.weapon_ms, now, RETRY_MS)) {
        return;
    }
    bool missing = false;
    for (uint32_t part = 0; part < WEAPONS; ++part) {
        missing = missing || (c.weapon_id[part] != 0 && c.weapon_idx[part] == -1);
    }
    const uint64_t obj = missing ? chr_obj(pool, c.idx) : 0;
    if (obj == 0 || not_ours(obj, c.id, c.flag[0]) != 0 || party_body(c.idx) != -1) {
        return;
    }
    c.weapon_ms = stamp(now);
    ++c.weapon_tries;
    for (uint32_t part = 0; part < WEAPONS; ++part) {
        if (c.weapon_id[part] == 0 || c.weapon_idx[part] != -1) {
            continue;
        }
        const uint64_t ares = g.res_find(c.weapon_id[part]);
        if (!res_ready(ares)) {
            continue;
        }
        const int16_t a = g.attach_create(static_cast<uint16_t>(c.idx), ares, sf::ATTACH_BONE);
        const uint64_t aobj = chr_obj(pool, a);
        if (a == -1 || aobj == 0) {
            ref_down(g, c.weapon_id[part]);
            continue;
        }
        c.weapon_idx[part] = a;
        store_at(aobj + sf::CHR_GALLERY, uint32_t{1});
        c.flag[1 + part] = 1;
        g.attach_refresh(c.idx);
        bump(g_counters.weapon_late);
        note* r = note_begin();
        r->skipped = static_cast<uint8_t>(1u << part);
        note_end(r, k, c, NOTE_WEAPON_LATE);
        __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
    }
}

// Stop drawing in this frame N; RI-02 frees at frame N + RELEASE_FRAMES or later.
void schedule_release(const game_api& g, copy& c, bool move)
{
    if (c.state != SLOT_LIVE || drop_if_taken(c) != TK_OURS) {
        return;   // TK_UNREAD: still live, the caller schedules it again
    }
    c.state = SLOT_RELEASING;
    c.frames = RELEASE_FRAMES + 1;   // the tick of frame N itself does not count
    if (move && c.idx != -1) {
        g.chr_set_pos(c.idx, 0.0f, AWAY, 0.0f, 0);
        bump(g_counters.moved);
    }
    if (mode_now(df::MODE_FULLMENU)) {
        set_flag(c, 0);
    }
    g_wanted_ms = 0;
}

enum stale_bit : uint32_t {
    ST_DEAD = 0x01, ST_ID = 0x02, ST_FLAG = 0x04, ST_POOL = 0x08, ST_TAKEN = 0x10, ST_PARENT = 0x20,
    ST_UNREAD = 0x40,
};
constexpr uint32_t ST_FORGET = ST_DEAD | ST_ID | ST_POOL | ST_TAKEN | ST_PARENT;   // anything but a lost +0x6E0

uint32_t free_check(uintptr_t made_pool, uint32_t gen, int16_t idx, uint32_t id, uint8_t flag, int16_t parent,
                    int32_t* slot)
{
    *slot = -1;
    const uintptr_t pool = pool_now();
    if (pool == 0 || pool != made_pool || gen != g_stage_gen) {
        return ST_POOL;
    }
    const uint64_t obj = chr_obj(pool, idx);
    uint32_t why = not_ours(obj, id, flag);
    if ((why & (ST_DEAD | ST_ID)) != 0) {
        return why;
    }
    *slot = party_body(idx);
    if (*slot < 0 && parent != -1) {
        *slot = party_body(parent);   // a weapon of a body the game took is the game's too
    }
    if (*slot == static_cast<int32_t>(PARTY_MAX)) {
        *slot = -1;
        return why | ST_UNREAD;
    }
    if (*slot >= 0) {
        return why | ST_TAKEN;
    }
    return why | (on_parent(obj, parent) ? 0u : uint32_t{ST_PARENT});
}

void free_now(const game_api& g, int16_t idx, uint32_t id)
{
    g.detach(idx);
    g.chr_free_body(idx);
    ref_down(g, id);
}

void count_orphans()
{
    uint32_t n = 0;
    for (const orphan& o : g_orphans) {
        n += o.used != 0 ? 1u : 0u;
    }
    __atomic_store_n(&g_orphan_count, n, __ATOMIC_RELEASE);
}

void keep_orphan(int16_t idx, uint32_t id, uint8_t flag, int16_t parent)
{
    orphan* slot = nullptr;
    for (orphan& o : g_orphans) {
        if (o.used == 0) {
            slot = &o;
            break;
        }
    }
    if (slot == nullptr) {
        bump(g_counters.orphan_dropped);
        for (uint32_t k = 0; k + 1 < ORPHANS; ++k) {
            g_orphans[k] = g_orphans[k + 1];
        }
        slot = &g_orphans[ORPHANS - 1];
    }
    *slot = orphan{};
    slot->used = 1;
    slot->body = parent == -1 ? 1 : 0;
    slot->parent = parent;
    slot->flag = flag;
    slot->idx = idx;
    slot->id = id;
    slot->gen = g_stage_gen;
    bump(g_counters.orphaned);
    count_orphans();
}

// A chr the stage made is left to the game: its resource reference stays with it.
void forget(int16_t idx, uint32_t why, int32_t slot)
{
    bump(g_counters.leaked_refs);
    if ((why & ST_TAKEN) != 0) {
        note_taken(idx, slot);
    } else if ((why & ST_PARENT) != 0) {
        bump(g_counters.parent_mismatch);
    }
}

// A skipped free: a chr that only lost our +0x6E0 is kept as an orphan; any other mismatch is forgotten.
void skip_free(int16_t idx, uint32_t id, uint8_t flag, int16_t parent, uint32_t why, int32_t slot)
{
    __atomic_store_n(&g_stale_why, why, __ATOMIC_RELEASE);
    bump(g_counters.stale);
    if ((why & ST_FORGET) == 0) {
        keep_orphan(idx, id, flag, parent);
    } else {
        forget(idx, why, slot);
    }
}

// Every chr is judged before any is freed (a body's free may change its weapons' links); bodies first.
void release(const game_api& g, copy& c)
{
    const uintptr_t now_pool = pool_now();
    const bool current = now_pool != 0 && now_pool == c.pool && c.gen == g_stage_gen;
    if (current && drop_if_taken(c) != TK_OURS) {
        return;
    }
    const int16_t idx[] = {c.idx, c.weapon_idx[0], c.weapon_idx[1]};
    const uint32_t id[] = {c.id, c.weapon_id[0], c.weapon_id[1]};
    uint32_t why[1 + WEAPONS] = {};
    int32_t slot[1 + WEAPONS] = {-1, -1, -1};
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        if (idx[j] != -1) {
            why[j] = free_check(c.pool, c.gen, idx[j], id[j], c.flag[j], j == 0 ? int16_t{-1} : c.idx, &slot[j]);
        }
    }
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        if ((why[j] & ST_UNREAD) != 0) {
            bump(g_counters.party_unread);
            return;
        }
    }
    if (c.idx != -1 && (why[0] & ST_TAKEN) != 0) {
        for (uint32_t j = 1; j < 1 + WEAPONS; ++j) {
            if (idx[j] != -1 && (why[j] & ST_FORGET) == 0) {
                why[j] |= ST_TAKEN;
                slot[j] = slot[0];
            }
        }
    }
    bool body = false;
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        if (idx[j] == -1) {
            continue;
        }
        if (why[j] == 0 && j != 0) {
            why[j] = not_ours(chr_obj(pool_now(), idx[j]), id[j], c.flag[j]) & (ST_DEAD | ST_ID);
        }
        if (why[j] != 0) {
            skip_free(idx[j], id[j], c.flag[j], j == 0 ? int16_t{-1} : c.idx, why[j], slot[j]);
            continue;
        }
        free_now(g, idx[j], id[j]);
        body = body || j == 0;
    }
    c = copy{};
    c.idx = -1;
    c.weapon_idx[0] = c.weapon_idx[1] = -1;
    c.member = 0xFFFF;
    if (body) {
        bump(g_counters.released);
    }
    g_wanted_ms = 0;
    __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
}

// Orphans are freed once every check holds, else forgotten; never written.
void tend_orphans(const game_api& g)
{
    if (__atomic_load_n(&g_orphan_count, __ATOMIC_ACQUIRE) == 0) {
        return;
    }
    const uintptr_t pool = pool_now();
    for (orphan& o : g_orphans) {
        if (o.used == 0) {
            continue;
        }
        int32_t slot = -1;
        const uint32_t why = free_check(pool, o.gen, o.idx, o.id, o.flag, o.parent, &slot);
        if ((why & ST_FORGET) != 0) {
            forget(o.idx, why, slot);
            o = orphan{};
            bump(g_counters.orphan_dropped);
            continue;
        }
        if (why != 0) {
            continue;
        }
        free_now(g, o.idx, o.id);
        if (o.body != 0) {
            bump(g_counters.released);
        }
        bump(g_counters.orphan_freed);
        o = orphan{};
        __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
    }
    count_orphans();
}

uint32_t live_copies()
{
    uint32_t n = 0;
    for (const copy& c : g_copies) {
        n += c.state == SLOT_LIVE && c.idx != -1 ? 1 : 0;
    }
    return n;
}

uint64_t party_sig(const wanted* w)
{
    uint64_t h = 1469598103934665603ull;
    const auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        mix(w[k].valid ? 1 : 0);
        mix(w[k].member);
        mix(w[k].id);
        mix(w[k].field != 0 ? 1 : 0);
        mix(static_cast<uint8_t>(w[k].var) | static_cast<uint32_t>(static_cast<uint8_t>(w[k].clut)) << 8);
        mix(w[k].weapon_id[0]);
        mix(w[k].weapon_id[1]);
    }
    return h != 0 ? h : 1;
}

bool duplicated(const wanted* w)
{
    for (uint32_t a = 0; a < PARTY_MAX; ++a) {
        for (uint32_t b = a + 1; b < PARTY_MAX; ++b) {
            if (w[a].valid && w[b].valid && w[a].member == w[b].member) {
                return true;
            }
        }
    }
    return false;
}

// A member read in two slots past FIELD_WAIT_MS is a leftover: the later slot is dropped.
void drop_duplicates(wanted* w)
{
    for (uint32_t a = 0; a < PARTY_MAX; ++a) {
        for (uint32_t b = a + 1; b < PARTY_MAX; ++b) {
            if (w[a].valid && w[b].valid && w[a].member == w[b].member) {
                w[b].valid = false;
            }
        }
    }
}

// Whether the copy started `motion`: 0x427320 has several silent refusals, all of which skip the +0x3B4 store. Valid
// only before the next chr pass, which clears the request.
bool started(uint64_t obj, uint16_t motion)
{
    uint16_t played = 0;
    return load_at(obj + sf::CHR_PLAYED, &played) && played == motion;
}

bool ko_pins_ok()
{
    const int32_t forced = __atomic_load_n(&g_force_ko_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_ko_pins, __ATOMIC_ACQUIRE) == 1;
}

bool row_stock(int32_t row)
{
    const patch::site& s = patch::SITES[row];
    uint8_t bytes[KO_PIN_BYTES_MAX];
    const uintptr_t base = g_pin_base != 0 ? g_pin_base : g_base;
    if (s.length > sizeof(bytes) || !read_game(bytes, reinterpret_cast<const void*>(base + s.rva), s.length)) {
        return false;
    }
    for (uint32_t i = 0; i < s.length; ++i) {
        if (bytes[i] != static_cast<uint8_t>(s.expected[i])) {
            return false;
        }
    }
    return true;
}

bool cam_pins_ok()
{
    const int32_t forced = __atomic_load_n(&g_force_cam_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_cam_pins, __ATOMIC_ACQUIRE) == 1;
}

enum cam_kind : uint8_t { CK_CLAMPED = 0, CK_LEVEL = 1, CK_PINS = 2, CK_SLOT = 3, CK_MODE = 4, CK_VALUES = 5, CK_STORE = 6 };
enum cam_restore : uint8_t { CR_PAGE = 1, CR_CLOSE = 2 };

float look_down(const float eye[3], const float focus[3])
{
    const double dx = static_cast<double>(focus[0]) - eye[0];
    const double dy = static_cast<double>(focus[1]) - eye[1];
    const double dz = static_cast<double>(focus[2]) - eye[2];
    return static_cast<float>(atan2(-dy, sqrt(dx * dx + dz * dz)));
}

void note_cam(uint8_t kind, uint32_t mode, int32_t pitch)
{
    if (kind == g_cam_kind) {
        return;
    }
    g_cam_kind = kind;
    __atomic_store_n(&g_cam_note_kind, kind, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cam_note_mode, mode, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cam_note_pitch, pitch, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_cam_note_seq, 1u, __ATOMIC_RELEASE);
}

// LM-12's submit and resolve. While the field camera looks down more steeply than CAMERA_PITCH_MAX, the resolve is fed
// the picked slot with a lower focus (same eye, yaw and distance) and the slot gets its own focus back right after.
void stage_camera(const game_api& g)
{
    g.camera_submit(0);
    if (g_closing != 0) {
        g.camera_resolve();   // RI-03 answered 0 and restored: the closing frames stay stock
        g_cam_clamped = 0;
        return;
    }
    uint64_t slot = 0;
    uint32_t mode = 0;
    float eye[3] = {};
    float focus[3] = {};
    float flat[3] = {};
    int32_t pitch = 0;
    uint8_t kind = CK_LEVEL;
    if (!cam_pins_ok()) {
        kind = CK_PINS;
    } else if ((slot = pick_slot()) == 0) {
        kind = CK_SLOT;
    } else if (!load_at(slot + sf::SLOT_MODE, &mode) || (mode != 1 && mode != 2)) {
        kind = CK_MODE;   // mode 0 keeps the slot's prebuilt matrices: a focus would change nothing
    } else if (!read_game(eye, reinterpret_cast<const void*>(slot + sf::SLOT_EYE), sizeof(eye)) ||
               !read_game(focus, reinterpret_cast<const void*>(slot + sf::SLOT_FOCUS), sizeof(focus))) {
        kind = CK_VALUES;
    } else {
        const int32_t r = flat_focus(eye, focus, CAMERA_PITCH_MAX, flat);
        pitch = r == FF_BAD ? 0 : log_milli(look_down(eye, focus));
        if (r == FF_BAD) {
            kind = CK_VALUES;
        } else if (r == FF_CLAMPED) {
            kind = store_game(reinterpret_cast<void*>(slot + sf::SLOT_FOCUS), flat, sizeof(flat)) ? CK_CLAMPED : CK_STORE;
            if (kind == CK_STORE) {
                store_game(reinterpret_cast<void*>(slot + sf::SLOT_FOCUS), focus, sizeof(focus));
            }
        }
    }
    g.camera_resolve();
    if (kind == CK_CLAMPED) {
        store_game(reinterpret_cast<void*>(slot + sf::SLOT_FOCUS), focus, sizeof(focus));
        bump(g_counters.cam_clamps);
    }
    g_cam_clamped = kind == CK_CLAMPED ? 1u : 0u;
    note_cam(kind, mode, pitch);
}

// One plain submit and resolve after a clamped resolve, so the field's next frame sees the stock camera.
void restore_camera(const game_api& g, uint8_t why)
{
    if (g_cam_clamped == 0) {
        return;
    }
    g.camera_submit(0);
    g.camera_resolve();
    g_cam_clamped = 0;
    g_cam_kind = 0xFF;
    bump(g_counters.cam_restores);
    __atomic_store_n(&g_cam_restore_why, why, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_cam_restore_seq, 1u, __ATOMIC_RELEASE);
}

// A chr's motion object M, found as 0x424C40 finds it through 0x51F240 but with reads only; 0 with none, anything
// unreadable, a list mode other than 0 / 1, an index past the capacity, an entry or object not made for this handle, or
// an entry still to resolve (bit 1, which 0x51F240 would resolve and cache). The context base is added, 0 included.
uint64_t motion_object(uint64_t obj)
{
    int32_t handle = -1;
    uint32_t context = 0;
    uint64_t contexts = 0;
    uint64_t list = 0;
    uint32_t mode = 0;
    uint32_t capacity = 0;
    uint64_t entries = 0;
    if (obj == 0 || !load_at(obj + sf::CHR_MOTION_HANDLE, &handle) || handle == -1 ||
        !load_at(obj + sf::CHR_CONTEXT, &context) || !load_at(game(sf::MOTION_CONTEXTS), &contexts) ||
        !load_at(contexts + context + sf::CONTEXT_MOTIONS, &list) || list == 0 || !load_at(list + sf::LIST_MODE, &mode) ||
        !load_at(list + sf::LIST_CAPACITY, &capacity) || !load_at(list + sf::LIST_ENTRIES, &entries) || entries == 0) {
        return 0;
    }
    if ((mode & 3u) > 1u || ((mode & 3u) == 0 && (entries & 3u) != 0)) {
        return 0;
    }
    const uint32_t index = static_cast<uint32_t>(handle) & 0xFFFFu;
    if (index >= capacity) {
        return 0;
    }
    const uint64_t entry = entries + uint64_t{index} * sf::LIST_ENTRY_SIZE;
    uint8_t flags = 0;
    uint32_t live = 0;
    uint64_t m = 0;
    uint32_t made = 0;
    if (!load_at(entry + sf::ENTRY_FLAGS, &flags) || (flags & 2u) != 0 || !load_at(entry + sf::ENTRY_HANDLE, &live) ||
        live != static_cast<uint32_t>(handle) || !load_at(entry + sf::ENTRY_OBJECT, &m) ||
        !load_at(m + sf::M_HANDLE, &made) || made != static_cast<uint32_t>(handle)) {
        return 0;
    }
    return m;
}

bool sane_frame(float f) { return f >= 0.0f && f <= 1.0e6f; }

// A clip holds its last frame unless its loop start is below its frame count or its +0x96 bit 6 is set (0x41924B,
// 0x4187CB); a looping clip has no end.
bool clip_holds(uint16_t count, uint16_t loop, uint16_t flags)
{
    return count != 0 && loop >= count && (flags & sf::TRACK_FORCE_LOOP) == 0;
}

// Range, once, repeat 0: the chr pass applies them in that order (0x4282F5..0x4283EB); repeat 0 overrides the create's
// pending 1. A range start of -1 is none (0x41D7E0): the motion restarts at frame 0 without a seek (0x41D110).
void seek_ko(const game_api& g, const copy& c, uint64_t obj)
{
    g.motion_range(obj, c.ko_frame, -1.0f, -1.0f);
    g.motion_once(obj);
    g.motion_flag(obj, 0);
}

void hold_ko(const game_api& g, copy& c, uint64_t obj)
{
    c.ko_frame = -1.0f;
    c.ko_frame_first = c.ko_frame;
    c.ko_frame_read = 0;
    c.ko_instant = 0;
    c.ko_steps = 0;
    c.ko_step_ticks = 0;
    c.ko_left_start = -1.0f;
    c.ko_yaw_set = 0;
    c.ko_yaw_end = 0.0f;
    c.ko_end_steps = 0;
    seek_ko(g, c, obj);
}

void give_up_ko(const game_api& g, copy& c, uint64_t obj)
{
    if (c.ko_wait_tries != 0 && obj != 0) {
        g.set_stance(obj, 0);   // a request not taken left its range, once and repeat 0 on the idle
        g.motion_loop(obj);
        g.motion_flag(obj, 1);
    }
    c.ko_wait = 0;
    c.ko_wait_due = 0;
    c.ko_gave_up = c.ko_wait_tries != 0 ? KG_NOT_STARTED : KG_NO_INSTANCE;
    c.missed = c.ko_wait_motion;
    c.refused = c.ko_wait_motion;
    c.refusals = POSE_TRIES_MAX;
    c.refused_logged = 1;
    c.pose = POSE_KO_STANDING;
    c.pose_motion = 0;
    bump(g_counters.ko_wait_gave_up);
}

uint64_t own_chr(const copy& c, uintptr_t pool)
{
    if (c.state != SLOT_LIVE || c.idx == -1 || c.pool != pool || c.gen != g_stage_gen) {
        return 0;
    }
    const uint64_t obj = chr_obj(pool, c.idx);
    return obj != 0 && not_ours(obj, c.id, c.flag[0]) == 0 && party_body(c.idx) == -1 ? obj : 0;
}

// Frames rounded up (0 < f < 65536 here), without a libm call.
float whole_frames(float f)
{
    const float w = static_cast<float>(static_cast<int32_t>(f));
    return w < f ? w + 1.0f : w;
}

void show_ko(copy& c, uint8_t settle)
{
    c.ko_wait = 0;
    c.ko_seek_due = 0;
    c.ko_tail = KT_NONE;
    c.ko_settle = settle;
    c.ko_probe_due = c.ko_wait_hold != 0 || c.ko_seeks != 0 ? 1 : 0;
    c.missed = 0;
    c.refused = 0;
    c.refusals = 0;
    c.pose_motion = c.ko_wait_motion;
    c.pose = POSE_KO;
    if (settle == KS_SHORT) {
        bump(g_counters.ko_unsettled);
    }
    if (settle == KS_END) {
        bump(g_counters.ko_tails);
        if (c.ko_instant != 0) {
            bump(g_counters.ko_instant);
        }
    }
}

// Before the chr pass: a KO request every KO_WAIT_SPACING ticks until started. With the hold, the drawn
// stance makes 0x427320 take 0x2008 from the weapon-type bank (else the base bank, 0x42759C).
void pend_ko(const game_api& g, uintptr_t pool)
{
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        copy& c = g_copies[k];
        if (c.ko_wait == 0 || c.state != SLOT_LIVE || c.idx == -1 || c.pool != pool || c.gen != g_stage_gen ||
            drop_if_taken(c) != TK_OURS) {
            continue;
        }
        const uint64_t obj = own_chr(c, pool);
        if (c.ko_started != 0) {
            if (c.ko_wait_ticks >= KO_WAIT_TICKS_MAX) {
                show_ko(c, KS_SHORT);
                continue;
            }
            ++c.ko_wait_ticks;
            if (c.ko_seek_due != 0 && obj != 0) {
                c.ko_seek_due = 0;
                seek_ko(g, c, obj);
                c.ko_wait_hold = 1;
                ++c.ko_seeks;
                c.ko_wait_due = 1;
                bump(g_counters.ko_reseeks);
            }
            continue;
        }
        if (c.ko_wait_ticks >= KO_WAIT_TICKS_MAX) {
            give_up_ko(g, c, obj);
            continue;
        }
        ++c.ko_wait_ticks;
        uint16_t bound = 0xFFFF;
        if (obj == 0 || !load_at(obj + sf::CHR_MOTION, &bound) || bound == 0xFFFF) {
            continue;
        }
        const uint32_t since = static_cast<uint32_t>(c.ko_wait_ticks - c.ko_wait_last);
        c.ko_wait_due = c.ko_wait_tries != 0 ? 1 : 0;
        if (c.ko_wait_tries != 0 && since < KO_WAIT_SPACING) {
            continue;
        }
        if (c.ko_wait_tries >= KO_WAIT_TRIES_MAX) {
            give_up_ko(g, c, obj);
            continue;
        }
        ++c.ko_wait_tries;
        c.ko_wait_last = c.ko_wait_ticks;
        c.ko_wait_due = 1;
        c.ko_wait_hold = 0;
        const bool hold = ko_pins_ok();
        if (hold) {
            g.set_stance(obj, 1);
        }
        g.play_motion(obj, c.ko_wait_motion);
        if (started(obj, c.ko_wait_motion) && hold) {
            hold_ko(g, c, obj);
            c.ko_wait_hold = 1;
        }
    }
}

bool ko_finished(uint64_t m)
{
    uint64_t done = 0;
    return m != 0 && load_at(m + sf::M_DONE, &done) && (done & (uint64_t{1} << 12)) != 0;
}

bool ko_paused(uint64_t m)
{
    uint32_t flags = 0;
    return !load_at(m + sf::M_FLAGS, &flags) || (flags & sf::M_PAUSED) != 0;
}

// The end: M +0x2C8 bit 12 set by the motion end (KH-22) and not already set at the start, or every held clip at its
// last frame for KO_END_STEPS checks in a row (a clip chained after another starts one or two updates after it ends).
bool ko_at_end(copy& c, uint64_t m)
{
    if (c.ko_fin_seek == 0 && ko_finished(m)) {
        return true;
    }
    if (ko_frames_left(m) != 0.0f) {
        c.ko_end_steps = 0;
        return false;
    }
    if (c.ko_end_steps < 0xFF) {
        ++c.ko_end_steps;
    }
    return c.ko_end_steps >= KO_END_STEPS;
}

float wrap_angle(float a)
{
    constexpr float PI = 3.14159265f;
    if (!(a > -1000.0f && a < 1000.0f)) {
        return a;
    }
    while (a > PI) {
        a -= 2.0f * PI;
    }
    while (a < -PI) {
        a += 2.0f * PI;
    }
    return a;
}

// A KO clip may turn the chr: the copy is set back to its slot's yaw before the chr pass that precedes its first draw.
void face_stage(const game_api& g, copy& c, uint64_t obj)
{
    float yaw = 0.0f;
    if (!load_at(obj + sf::CHR_YAW, &yaw) || !isfinite(yaw)) {
        return;
    }
    c.ko_yaw_end = yaw;
    if (fabsf(wrap_angle(yaw - c.yaw)) > KO_YAW_EPS) {
        g.chr_set_rot(c.idx, 0.0f, c.yaw, 0.0f, 1);
        c.ko_yaw_set = 1;
        bump(g_counters.ko_yaw_sets);
    }
}

// Real playback: 0x41C410 on the copy's own M (the gallery's frame step 0x2EE3E0 makes the same call outside
// the chr pass). True when the end was reached within KO_STEPS_MAX updates.
bool run_ko(const game_api& g, copy& c, uint64_t obj, uint64_t m)
{
    c.ko_left_start = ko_frames_left(m);
    const uint64_t t0 = __rdtsc();
    uint32_t steps = 0;
    bool end = false;
    for (;;) {
        if (ko_at_end(c, m)) {
            end = true;
            break;
        }
        if (steps >= KO_STEPS_MAX || ko_paused(m) || ko_frames_left(m) < 0.0f) {
            break;
        }
        g.motion_update(m);
        ++steps;
    }
    c.ko_steps = static_cast<uint16_t>(steps);
    c.ko_step_ticks = __rdtsc() - t0;
    if (end) {
        c.ko_instant = 1;
        face_stage(g, c, obj);
    }
    return end;
}

// A readable motion object plays to its end now; an unreadable one is sought to KO_BLIND_FRAME and plays
// KO_TAIL_BLIND passes.
void settle_ko(const game_api& g, copy& c, uint64_t obj, uint64_t m)
{
    c.ko_real = 0;
    c.ko_ended = 0;
    c.ko_end_steps = 0;
    c.ko_fin_seek = ko_finished(m) ? 1 : 0;
    if (ko_frames_left(m) < 0.0f) {
        if (c.ko_seeks < KO_SEEKS_MAX) {
            c.ko_frame = KO_BLIND_FRAME;
            c.ko_frame_first = c.ko_frame;
            c.ko_seek_due = 1;
            return;
        }
        c.ko_tail = KT_BLIND;
        return;
    }
    c.ko_frame_read = 1;
    c.ko_tail = KT_REAL;
    if (run_ko(g, c, obj, m)) {
        c.ko_ended = 1;
    }
}

void tail_ko(const game_api& g, copy& c, uint64_t obj)
{
    if (c.ko_real < 0xFF) {
        ++c.ko_real;
    }
    if (c.ko_tail == KT_BLIND) {
        if (c.ko_real >= KO_TAIL_BLIND) {
            show_ko(c, KS_UNREAD);
        }
        return;
    }
    if (c.ko_ended != 0) {
        show_ko(c, KS_END);
        return;
    }
    const uint64_t m = motion_object(obj);
    if (ko_frames_left(m) < 0.0f) {
        c.ko_tail = KT_BLIND;
    } else if (ko_at_end(c, m)) {
        c.ko_ended = 1;
        face_stage(g, c, obj);
    }
}

// A drawn copy whose member went KO (not reachable while the world is paused): played to its end in this LM-12.
void settle_live_ko(const game_api& g, copy& c, uintptr_t pool)
{
    c.ko_live_due = 0;
    const uint64_t obj = own_chr(c, pool);
    uint16_t now = 0;
    if (obj == 0 || c.pose != POSE_KO || !load_at(obj + sf::CHR_STARTED, &now) || now != c.pose_motion) {
        return;
    }
    const uint64_t m = motion_object(obj);
    c.ko_end_steps = 0;
    c.ko_fin_seek = ko_finished(m) ? 1 : 0;
    if (ko_frames_left(m) >= 0.0f) {
        c.ko_frame_read = 1;
        run_ko(g, c, obj, m);
    }
}

// After the chr pass: once +0x3FA shows the KO motion, the copy's own motion object decides the play and the tail.
// With the hold pins off it is shown at once (it plays from frame 0).
void confirm_ko(const game_api& g, uintptr_t pool)
{
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        copy& c = g_copies[k];
        if (c.ko_live_due != 0) {
            settle_live_ko(g, c, pool);
            continue;
        }
        if (c.ko_wait_due == 0 && c.ko_tail == KT_NONE) {
            continue;
        }
        c.ko_wait_due = 0;
        const uint64_t obj = c.ko_wait != 0 ? own_chr(c, pool) : 0;
        if (obj == 0) {
            continue;
        }
        if (c.ko_tail != KT_NONE) {
            tail_ko(g, c, obj);
            continue;
        }
        uint16_t now = 0;
        if (!load_at(obj + sf::CHR_STARTED, &now) || now != c.ko_wait_motion) {
            continue;
        }
        c.ko_started = 1;
        if (!ko_pins_ok()) {
            show_ko(c, KS_NONE);
            continue;
        }
        settle_ko(g, c, obj, motion_object(obj));
    }
}

// While a KO copy of this pool and generation is still out of the draw, copies never drawn wait with it, at most
// KO_GATE_TICKS_MAX ticks, so the party appears in one frame.
void gate_party(uintptr_t pool)
{
    bool pending = false;
    for (const copy& c : g_copies) {
        pending = pending || (c.ko_wait != 0 && c.state == SLOT_LIVE && c.idx != -1 && c.pool == pool &&
                              c.gen == g_stage_gen);
    }
    if (!pending) {
        g_gate = 0;
        g_gate_ticks = 0;
        return;
    }
    g_gate = g_gate_ticks < KO_GATE_TICKS_MAX ? 1u : 0u;
    if (g_gate != 0) {
        ++g_gate_ticks;
        bump(g_counters.ko_gate_ticks);
    }
}

bool held_back(const copy& c) { return c.ko_wait != 0 || (g_gate != 0 && c.shown == 0); }

// Mode 3 submits only +0x6E0 == 1 (0x477FD0): cleared for one draw on held-back copies; the chr pass still sees 1.
uint32_t hide_for_draw(copy& c, uintptr_t pool)
{
    if (c.state != SLOT_LIVE || c.idx == -1 || c.pool != pool || c.gen != g_stage_gen) {
        return 0;
    }
    if (!held_back(c)) {
        c.shown = 1;
        return 0;
    }
    const int16_t idx[] = {c.idx, c.weapon_idx[0], c.weapon_idx[1]};
    const uint32_t id[] = {c.id, c.weapon_id[0], c.weapon_id[1]};
    uint32_t hidden = 0;
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        const uint64_t obj = idx[j] != -1 ? chr_obj(pool, idx[j]) : 0;
        if (obj != 0 && c.flag[j] == 1 && not_ours(obj, id[j], 1) == 0 && on_parent(obj, j == 0 ? int16_t{-1} : c.idx) &&
            store_at(obj + sf::CHR_GALLERY, uint32_t{0})) {
            hidden |= 1u << j;
        }
    }
    return hidden;
}

void show_after_draw(const copy& c, uintptr_t pool, uint32_t hidden)
{
    const int16_t idx[] = {c.idx, c.weapon_idx[0], c.weapon_idx[1]};
    for (uint32_t j = 0; j < 1 + WEAPONS; ++j) {
        const uint64_t obj = (hidden & (1u << j)) != 0 ? chr_obj(pool, idx[j]) : 0;
        if (obj != 0) {
            store_at(obj + sf::CHR_GALLERY, uint32_t{1});
        }
    }
}

void apply_pose(const game_api& g, uint32_t k, const wanted& w, uintptr_t pool)
{
    copy& c = g_copies[k];
    if (c.state != SLOT_LIVE || c.idx == -1 || c.pool != pool || c.gen != g_stage_gen) {
        return;
    }
    const uint8_t want = !w.ko ? POSE_IDLE : POSE_KO;
    if (c.ko_wait != 0) {
        if (want == POSE_KO) {
            c.ko_wait_motion = w.ko_motion;
            return;
        }
        // Revived before the copy was shown: back in the draw; a request sent is undone below.
        c.ko_wait = 0;
        c.ko_wait_due = 0;
        c.ko_started = 0;
        c.ko_seek_due = 0;
        c.ko_tail = KT_NONE;
        c.ko_ended = 0;
        c.pose = c.ko_wait_tries != 0 ? POSE_KO : POSE_IDLE;
        c.pose_motion = c.pose == POSE_KO ? c.ko_wait_motion : 0;
    }
    if (want == c.pose && (want != POSE_KO || c.pose_motion == w.ko_motion)) {
        return;
    }
    c.ko_live_due = 0;
    const bool call = want == POSE_KO || c.pose == POSE_KO;
    if (!call) {
        c.ko_gave_up = KG_NONE;
        c.pose = want;
        return;
    }
    const uint16_t motion = want == POSE_KO ? w.ko_motion : facts::MOTION_IDLE;
    if (c.refused == motion && c.refusals >= POSE_TRIES_MAX) {
        return;
    }
    if (drop_if_taken(c) != TK_OURS) {
        return;
    }
    const uint64_t obj = chr_obj(pool, c.idx);
    if (obj == 0 || not_ours(obj, c.id, c.flag[0]) != 0 || party_body(c.idx) != -1) {
        return;
    }
    const bool hold = want == POSE_KO && ko_pins_ok();
    if (want == POSE_KO) {
        if (hold) {
            g.set_stance(obj, 1);
        }
        g.play_motion(obj, motion);
    } else {
        g.set_stance(obj, 0);
        g.motion_loop(obj);
        g.motion_flag(obj, 1);
    }
    if (!started(obj, motion)) {
        c.refusals = c.refused == motion ? static_cast<uint8_t>(c.refusals + 1) : 1;
        c.refused = motion;
        c.refused_logged = 0;
        return;
    }
    if (want == POSE_KO) {
        c.ko_field_motion = w.field_motion;
        c.ko_seeks = 0;
    }
    if (hold) {
        hold_ko(g, c, obj);
        c.ko_probe_due = 1;
        c.ko_live_due = 1;
    } else {
        c.refused = 0;   // a hold's tries are cleared once probe_ko sees the start
        c.refusals = 0;
    }
    c.missed = 0;
    c.ko_gave_up = KG_NONE;
    c.pose_motion = want == POSE_KO ? motion : 0;
    c.pose = want;
}

void clip_name(uint64_t t, char out[sf::TRACK_NAME_MAX + 1])
{
    char raw[sf::TRACK_NAME_MAX] = {};
    out[0] = 0;
    if (!read_game(raw, reinterpret_cast<const void*>(t + sf::TRACK_NAME), sizeof(raw))) {
        return;
    }
    uint32_t n = 0;
    for (; n < sizeof(raw) && raw[n] != 0; ++n) {
        if (raw[n] < 0x21 || raw[n] > 0x7E) {
            return;
        }
    }
    memcpy(out, raw, n);
    out[n] = 0;
}

void probe_ko(const game_api& g, uintptr_t pool, uint64_t pass_ticks)
{
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        copy& c = g_copies[k];
        if (c.ko_probe_due == 0) {
            continue;
        }
        c.ko_probe_due = 0;
        const uint64_t obj = c.state == SLOT_LIVE && c.pool == pool && c.gen == g_stage_gen ? chr_obj(pool, c.idx) : 0;
        if (obj == 0 || not_ours(obj, c.id, c.flag[0]) != 0 || party_body(c.idx) != -1) {
            continue;
        }
        ko_probe r = {};
        r.frame_read = c.ko_frame_read;
        r.frame_used = c.ko_frame;
        r.frame_first = c.ko_frame_first;
        r.seeks = c.ko_seeks;
        r.real = c.ko_real;
        r.settle = c.ko_settle;
        r.left = -1.0f;
        r.pass_ticks = pass_ticks;
        r.instant = c.ko_instant;
        r.steps = c.ko_steps;
        r.step_ticks = c.ko_step_ticks;
        r.left_start = c.ko_left_start;
        r.yaw_set = c.ko_yaw_set;
        r.yaw_end = c.ko_yaw_end;
        r.yaw_slot = c.yaw;
        r.yaw_read = load_at(obj + sf::CHR_YAW, &r.yaw_now) && isfinite(r.yaw_now) ? 1 : 0;
        r.q_read = read_game(r.q, reinterpret_cast<const void*>(obj + sf::CHR_ROOT_Q), sizeof(r.q)) ? 1 : 0;
        uint8_t stance = 0;
        uint32_t used = 0;
        uint32_t weapon = 0;
        uint32_t base = 0;
        if (load_at(obj + sf::CHR_STANCE, &stance) && load_at(obj + sf::CHR_BANK_USED, &used) &&
            load_at(obj + sf::CHR_BANK_WEAPON, &weapon) && load_at(obj + sf::CHR_BANK_BASE, &base)) {
            r.stance = stance & 3u;
            r.bank = used != 0 && used == weapon ? KB_WEAPON : used != 0 && used == base ? KB_BASE : KB_OTHER;
        }
        load_at(obj + sf::CHR_MOTION, &r.motion);
        const bool started_read = load_at(obj + sf::CHR_STARTED, &r.started);
        load_at(obj + sf::CHR_OWNER, &r.owner);
        if (started_read && c.pose == POSE_KO && r.started != c.pose_motion) {
            // +0x3B4 only proves the request: the range, once and repeat 0 went to the motion still bound.
            r.not_taken = 1;
            g.set_stance(obj, 0);
            g.motion_loop(obj);
            g.motion_flag(obj, 1);
            c.refusals = c.refused == c.pose_motion ? static_cast<uint8_t>(c.refusals + 1) : 1;
            c.refused = c.pose_motion;
            c.refused_logged = 1;
            c.missed = c.pose_motion;
            c.ko_gave_up = KG_NONE;
            c.pose = POSE_KO_STANDING;
            c.pose_motion = 0;
        } else {
            c.refused = 0;
            c.refusals = 0;
            if (started_read && c.pose == POSE_KO) {
                bump(g_counters.ko_holds);
                if (c.ko_frame_read == 0) {
                    bump(g_counters.ko_frame_fallbacks);
                }
            }
        }
        const uint64_t m = motion_object(obj);
        r.left = ko_frames_left(m);
        uint32_t flags = 0;
        uint64_t done = 0;
        int16_t tracks = 0;
        if (m != 0 && load_at(m + sf::M_FLAGS, &flags) && load_at(m + sf::M_PLAY, &r.play) &&
            load_at(m + sf::M_DONE, &done) && load_at(m + sf::M_TRACK_COUNT, &tracks)) {
            r.m_read = 1;
            r.repeat = (flags >> 3) & 1u;
            r.finished = (done >> 12) & 1u;
            const uint32_t n = tracks > 0 ? (static_cast<uint32_t>(tracks) < sf::TRACKS_MAX ? static_cast<uint32_t>(tracks)
                                                                                             : sf::TRACKS_MAX)
                                          : 0;
            for (uint32_t i = 0; i < n; ++i) {
                const uint64_t t = m + sf::M_TRACKS + uint64_t{i} * sf::M_TRACK_STRIDE;
                int32_t clip = -1;
                ko_track v = {};
                if (!load_at(t + sf::TRACK_CLIP, &clip) || clip == -1 || !load_at(t + sf::TRACK_TYPE, &v.type) ||
                    !load_at(t + sf::TRACK_STATE, &v.state) || !load_at(t + sf::TRACK_FRAME, &v.frame) ||
                    !load_at(t + sf::TRACK_COUNT, &v.count) || !load_at(t + sf::TRACK_LOOP, &v.loop)) {
                    continue;
                }
                clip_name(t, r.name[r.tracks]);
                r.t[r.tracks++] = v;
            }
        }
        ko_probe& out = g_ko_probes[k];
        const uint32_t seq = out.seq;
        __atomic_store_n(&out.seq, seq + 1, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        r.seq = seq + 1;
        out = r;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        __atomic_store_n(&out.seq, seq + 2, __ATOMIC_RELEASE);
    }
}

void reposition(const game_api& g, uint32_t k)
{
    copy& c = g_copies[k];
    if (c.state != SLOT_LIVE || c.idx == -1) {
        return;
    }
    const taken_result t = drop_if_taken(c);
    if (t != TK_OURS) {
        c.move_due = t == TK_UNREAD ? 1 : 0;
        return;
    }
    c.move_due = 0;
    if (!placement(k, c.pos, &c.yaw)) {
        schedule_release(g, c, true);
        return;
    }
    g.chr_set_pos(c.idx, c.pos[0], c.pos[1], c.pos[2], 0);
    g.chr_set_rot(c.idx, 0.0f, c.yaw, 0.0f, 1);
    bump(g_counters.moved);
}

// Copies follow the active party once it has held still for PARTY_SETTLE_MS; a new member waits for its field actor.
void keep_copies(const game_api& g, uint64_t now)
{
    if (g_closing != 0 || fresh(g_wanted_ms, now, FRESH_MS)) {
        return;
    }
    g_wanted_ms = stamp(now);
    for (copy& c : g_copies) {
        drop_if_taken(c);
    }
    g_wanted_ms = stamp(now);
    const uintptr_t pool = pool_now();
    if (pool == 0) {
        return;
    }
    wanted w[PARTY_MAX];
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        w[k] = wanted_for(g, k, pool);
    }
    const bool first = live_copies() == 0 && g_settle_sig == 0;
    const uint64_t sig = party_sig(w);
    if (g_test_settled) {
        g_settle_sig = sig;
        g_party_ms = 0;
    } else if (!first && sig != g_settle_sig) {
        g_settle_sig = sig;
        g_party_ms = stamp(now);
        g_wanted_ms = 0;
        return;
    }
    if (first && !g_test_settled) {
        g_settle_sig = sig;
        g_party_ms = stamp(now);
    } else if (!first && !g_test_settled && fresh(g_party_ms, now, PARTY_SETTLE_MS)) {
        g_wanted_ms = 0;
        return;
    }
    if (duplicated(w)) {
        if (g_party_ms != 0 && fresh(g_party_ms, now, FIELD_WAIT_MS)) {
            return;
        }
        drop_duplicates(w);
    }
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        if (!w[k].valid || (g_copies[k].state == SLOT_LIVE && same(g_copies[k], w[k]))) {
            continue;
        }
        for (uint32_t j = 0; j < PARTY_MAX; ++j) {
            const copy& o = g_copies[j];
            if (j != k && o.state == SLOT_LIVE && same(o, w[k]) && !(w[j].valid && same(o, w[j]))) {
                const copy t = g_copies[k];
                g_copies[k] = g_copies[j];
                g_copies[j] = t;
                reposition(g, k);
                reposition(g, j);
                __atomic_add_fetch(&g_copies_gen, 1u, __ATOMIC_RELEASE);
                break;
            }
        }
    }
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        copy& c = g_copies[k];
        if (c.state == SLOT_RELEASING) {
            continue;
        }
        if (c.state == SLOT_LIVE && (!w[k].valid || !same(c, w[k]))) {
            schedule_release(g, c, true);
            continue;
        }
        if (c.state != SLOT_NONE || !w[k].valid) {
            continue;
        }
        if (!first && w[k].field == 0 && fresh(g_party_ms, now, FIELD_WAIT_MS)) {
            g_wanted_ms = 0;
            continue;
        }
        const bool again = c.tried != 0 && c.member == w[k].member && c.id == w[k].id;
        const uint32_t cap = c.motion_wait != MW_NONE ? MOTION_TRIES_MAX : RETRY_MAX;
        if (again && (c.tries >= cap || fresh(c.tried_ms, now, RETRY_MS))) {
            continue;
        }
        create(g, k, w[k], pool);
    }
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        if (g_copies[k].move_due != 0) {
            reposition(g, k);
        }
        retry_weapons(g, k, pool, now);
        if (w[k].valid && g_copies[k].state == SLOT_LIVE && same(g_copies[k], w[k])) {
            apply_pose(g, k, w[k], pool);
        }
    }
}

void publish_ovals()
{
    backdrop::scene::oval v[PARTY_MAX];
    uint32_t n = 0;
    float m[16];
    bool camera = false;
    for (const copy& c : g_copies) {
        if (c.state != SLOT_LIVE || c.idx == -1 || held_back(c)) {
            continue;
        }
        if (!camera && !camera_now(m)) {
            break;
        }
        camera = true;
        float o[3];
        if (feet_oval(m, c.pos, o)) {
            v[n++] = {o[0], o[1], o[2]};
        }
    }
    backdrop::set_ovals(v, n);
}

void clear_black(const game_api& g)
{
    const uint64_t ctx = g.render_context();
    if (ctx != 0) {
        g.fast_clear(ctx, 0.0f, 0.0f, 0.0f, 1.0f, 1, 1);
        bump(g_counters.cleared);
    }
}

// LM-12: registers at 0x181DD0's entry. rax 0 is what the query returns with the gallery off. The scene is closed here
// (0x1FBE50 at 0x22BA06), so a page-exit clear can be queued.
int32_t lm12(patch::ctx* c, uint32_t)
{
    const game_api& g = api();
    const uint64_t now = patch::now_ms();
    const uint32_t why = gate_now();
    if (why == WHY_PAGE) {
        backdrop::stage_page();
    } else if (why != 0) {
        backdrop::stage_off();
    }
    if (why != 0) {
        if ((why & WHY_GALLERY) == 0) {
            restore_camera(g, CR_PAGE);   // the gallery resolves its own camera this frame
        }
        bool any = false;
        for (copy& k : g_copies) {
            any = any || k.state == SLOT_LIVE;
            schedule_release(g, k, true);
        }
        if (g_was_live != 0 && any && why == WHY_PAGE) {
            clear_black(g);   // a sub-page shows black, not the copies' last frame
        }
        g_was_live = 0;
        g_gate = 0;
        g_gate_ticks = 0;
        publish_ovals();
        return patch::RUN_ORIGINAL;
    }
    if (g_was_live == 0) {
        for (copy& k : g_copies) {
            k.tried = 0;
            k.tries = 0;
            k.weapon_tries = 0;
        }
        g_settle_sig = 0;
        g_cam_kind = 0xFF;
    }
    g_was_live = 1;
    stage_gen_now();
    stage_camera(g);   // before placement: the copies are placed with the camera they are drawn with
    keep_copies(g, now);
    if (g_closing == 0) {
        pend_ko(g, pool_now());
    }
    bool probe = false;
    for (const copy& k : g_copies) {
        probe = probe || k.ko_probe_due != 0 || k.ko_wait_due != 0 || k.ko_tail != KT_NONE || k.ko_live_due != 0;
    }
    const uint64_t t0 = probe ? __rdtsc() : 0;
    g.chr_pass();
    const uintptr_t pool = pool_now();
    if (probe) {
        const uint64_t pass = __rdtsc() - t0;
        confirm_ko(g, pool);
        probe_ko(g, pool, pass);
    }
    gate_party(pool);
    publish_ovals();
    backdrop::stage_live();   // after the ovals: the first compose of a handle carries them
    bump(g_counters.chr_passes);
    c->rax = 0;
    c->resume = game(sf::GALLERY_OFF_EXIT);
    return patch::RESUME;
}

// RI-01: registers at 0x17F2F0's entry inside 0x22BEB0, no scene open. The gallery is checked here again: its
// callback runs this same code with the viewer up. 0x332510 draws every +0x6E0 == 1 chr; a releasing copy has 0.
int32_t ri01(patch::ctx* c, uint32_t)
{
    (void)c;
    g_drawing = 0;
    if (g_closing != 0 || !stage_live(patch::now_ms()) || gallery_now(false) != 0) {
        return patch::RUN_ORIGINAL;
    }
    const game_api& g = api();
    clear_black(g);
    backdrop::composite(g.render_context());   // over the black, under the copies; nothing until the card is drawn
    g_drawing = live_copies() != 0 ? 1u : 0u;
    return patch::CALL_AROUND;
}

void ri01_after(patch::ctx* c, uint32_t)
{
    (void)c;
    if (g_drawing == 0) {
        return;
    }
    g_drawing = 0;
    const game_api& g = api();
    const uint64_t ctx = g.render_context();
    if (ctx == 0) {
        return;
    }
    const uintptr_t pool = pool_now();
    uint32_t hidden[PARTY_MAX];
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        hidden[k] = hide_for_draw(g_copies[k], pool);
    }
    g.batch_begin();
    g.gallery_pass(ctx);
    g.menu_chr_draw();
    g.batch_end();
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        show_after_draw(g_copies[k], pool, hidden[k]);
    }
    menu_aa::after_copies();   // after the copies, before the stock tail and the UI: the field's AA order
    bump(g_counters.drawn);
}

bool on_main_menu()
{
    uint8_t mode = 0;
    uint32_t id = 0;
    uint32_t flag = 0;
    return load_at(game(df::GAME_MODE), &mode) && load_at(game(df::FRONTEND_ID), &id) &&
           load_at(game(df::FRONTEND_FLAG), &flag) && main_menu_open(online::mode_shown(mode), id, flag);
}

// RI-02: registers at 0x2EEEB0's entry, once per frame in every mode. Copies left live off the main menu (another
// screen, a stale decision) are moved away here, before another mode-3 pass can draw them.
int32_t ri02(patch::ctx* c, uint32_t)
{
    (void)c;
    ++g_tick;
    stage_gen_now();
    const bool menu = on_main_menu();
    if (!menu) {
        g_closing = 0;
        backdrop::stage_off();
    }
    backdrop::tick();
    for (copy& k : g_copies) {
        drop_if_taken(k);
    }
    const bool fullmenu = mode_now(df::MODE_FULLMENU);
    if (!fullmenu && g_cam_clamped != 0) {
        g_cam_clamped = 0;
        g_cam_kind = 0xFF;
        bump(g_counters.cam_outlived);
        __atomic_add_fetch(&g_cam_outlived_seq, 1u, __ATOMIC_RELEASE);
    }
    if (!fullmenu) {
        backdrop::menu_closed();   // the scene pack lives for the whole FULLMENU visit (sub-pages, the gallery)
        menu_aa::menu_closed();
        for (copy& k : g_copies) {
            const bool zero = (k.idx != -1 && k.flag[0] == 0) || (k.weapon_idx[0] != -1 && k.flag[1] == 0) ||
                              (k.weapon_idx[1] != -1 && k.flag[2] == 0);
            if (k.state == SLOT_RELEASING && zero) {
                set_flag(k, 1);   // outside mode 3 a +0x6E0 == 0 chr would join the field passes
            }
        }
    }
    if (live_copies() != 0 && (!menu || !stage_live(patch::now_ms()))) {
        const game_api& g = api();
        for (copy& k : g_copies) {
            schedule_release(g, k, true);
        }
    }
    bool due = false;
    for (copy& k : g_copies) {
        if (k.state == SLOT_RELEASING) {
            k.frames = k.frames > 0 ? static_cast<uint8_t>(k.frames - 1) : 0;
            due = due || k.frames == 0;
        }
    }
    if (due) {
        const game_api& g = api();
        for (copy& k : g_copies) {
            if (k.state == SLOT_RELEASING && k.frames == 0) {
                release(g, k);
            }
        }
    }
    tend_orphans(api());
    return patch::RUN_ORIGINAL;
}

int32_t ri03(patch::ctx* c, uint32_t)
{
    (void)c;
    return live_copies() != 0 || stage_live(patch::now_ms()) || g_cam_clamped != 0 ? patch::CALL_AROUND
                                                                                   : patch::RUN_ORIGINAL;
}

void ri03_after(patch::ctx* c, uint32_t)
{
    if (static_cast<uint32_t>(c->rax) != 0) {
        return;
    }
    g_closing = 1;
    backdrop::stage_off();
    const game_api& g = api();
    restore_camera(g, CR_CLOSE);
    for (copy& k : g_copies) {
        schedule_release(g, k, true);
    }
}

// ---- bands ----
uint32_t find_bands(session::game_reader& r, never_draw::entry* out)
{
    uintptr_t owner = 0;
    uintptr_t stage = 0;
    uintptr_t handler = 0;
    uintptr_t parent = 0;
    uintptr_t w = 0;
    if (!r.ptr(r.global(sf::STAGE_OWNER_PTR), &owner) || owner == 0 || !r.ptr(owner + sf::STAGE_SLOT, &stage) ||
        stage == 0 || !r.ptr(stage, &handler) || handler != game(sf::STAGE_HANDLER) ||
        !r.ptr(stage + df::WINDOW_PARENT, &parent) || parent == 0 || !r.ptr(parent + df::WINDOW_CHILD, &w)) {
        return 0;
    }
    uint32_t n = 0;
    for (uint32_t k = 0; w != 0 && k < sf::SIBLINGS_MAX && n < sf::BANDS; ++k) {
        uint32_t flags = 0;
        if (!r.ptr(w, &handler) || !r.u32(w + df::WINDOW_FLAGS, &flags)) {
            return 0;
        }
        if ((flags & df::FLAG_DYING) == 0 &&
            (handler == game(sf::BAND_TOP_HANDLER) || handler == game(sf::BAND_BOTTOM_HANDLER))) {
            out[n++] = never_draw::entry{w, handler, never_draw::MODE_OWN, 0};
        }
        if (!r.ptr(w + df::WINDOW_NEXT, &w)) {
            return 0;
        }
    }
    return n;
}

void publish_bands(const never_draw::entry* next, uint32_t n)
{
    bool same_set = n == __atomic_load_n(&g_bands_n, __ATOMIC_ACQUIRE);
    for (uint32_t k = 0; same_set && k < n; ++k) {
        same_set = next[k].window == g_bands[k].window && next[k].handler == g_bands[k].handler;
    }
    if (same_set) {
        return;
    }
    const bool ok = never_draw::set(never_draw::OWNER_STAGE, next, n);
    for (uint32_t k = 0; k < sf::BANDS; ++k) {
        g_bands[k] = ok && k < n ? next[k] : never_draw::entry{};
    }
    __atomic_store_n(&g_bands_n, ok ? n : 0u, __ATOMIC_RELEASE);
    bump(g_counters.band_publishes);
}

// Bands only while the diorama draws the main menu (the bands are shared).
void step_bands(uint64_t now)
{
    session::game_reader r(g_base);
    never_draw::entry next[sf::BANDS] = {};
    uint32_t n = 0;
    uint8_t mode = 0;
    uint32_t id = 0;
    uint32_t flag = 0;
    if (diorama::enabled() && coop_now() && never_draw::ready() && page_now(now) &&
        r.u8(r.global(df::GAME_MODE), &mode) && r.u32(r.global(df::FRONTEND_ID), &id) &&
        r.u32(r.global(df::FRONTEND_FLAG), &flag) && main_menu_open(online::mode_shown(mode), id, flag)) {
        n = find_bands(r, next);
    }
    publish_bands(next, n);
}

const char* why_text(uint32_t why)
{
    constexpr struct {
        uint32_t bit;
        const char* text;
    } WHY[] = {
        {WHY_ROWS, "LM-12 or one of RI-01..RI-03 is not armed or open"},
        {WHY_OPTION, "the main menu option is Vanilla"},
        {WHY_COOP, "co-op or RENDER is off"},
        {WHY_MENU, "not the main menu"},
        {WHY_PAGE, "the diorama is not on its top or Party page"},
        {WHY_GALLERY, "the Monster Gallery or one of its chrs is up"},
        {WHY_LATCH, "the gallery's camera latch is pending"},
    };
    for (const auto& w : WHY) {
        if ((why & w.bit) != 0) {
            return w.text;
        }
    }
    return "unknown";
}

int64_t milli(float v) { return static_cast<int64_t>(v * 1000.0f); }

void log_stale()
{
    const uint64_t n = __atomic_load_n(&g_counters.stale, __ATOMIC_RELAXED);
    if (n == g_logged_stale) {
        return;
    }
    g_logged_stale = n;
    const uint32_t why = __atomic_load_n(&g_stale_why, __ATOMIC_ACQUIRE);
    const uint32_t cause = session::epoch_cause();
    log::line l;
    l.s("main menu stage: a free was skipped (").u(n).s(" so far): ").s((why & 1) != 0 ? "dead " : "")
        .s((why & 2) != 0 ? "id " : "").s((why & 4) != 0 ? "+0x6E0 " : "").s((why & 8) != 0 ? "pool " : "")
        .s((why & 16) != 0 ? "party body " : "").s((why & 32) != 0 ? "weapon parent " : "").s("mismatch; orphans ")
        .u(__atomic_load_n(&g_orphan_count, __ATOMIC_ACQUIRE)).s(", stage generation ").u(g_stage_gen)
        .s("; session epoch ").u(session::epoch()).s(" after ")
        .u(__atomic_load_n(&session::stats()->epoch_bumps, __ATOMIC_RELAXED)).s(" bumps, last cause ").x(cause)
        .s((cause & session::EPOCH_NOW_VALID) != 0 ? " (world valid" : " (world gone")
        .s((cause & session::EPOCH_LOADING) != 0 ? ", loading" : "")
        .s((cause & session::EPOCH_CUTSCENE) != 0 ? ", cutscene" : "").s(")");
    log::post(log::WARNING, l);
}

void log_taken()
{
    const uint32_t seq = __atomic_load_n(&g_taken_seq, __ATOMIC_ACQUIRE);
    if (seq == g_logged_taken) {
        return;
    }
    g_logged_taken = seq;
    const uint32_t slot = __atomic_load_n(&g_taken_slot, __ATOMIC_RELAXED);
    log::line l;
    l.s("main menu stage: chr ").i(__atomic_load_n(&g_taken_idx, __ATOMIC_RELAXED)).s(" taken by party slot ");
    if (slot < PARTY_MAX) {
        l.u(slot);
    } else {
        l.s("? (a slot was unreadable)");
    }
    l.s(": forgotten, never moved or freed; +0x6E0 set back to 0 on ").u(__atomic_load_n(&g_taken_reset, __ATOMIC_RELAXED))
        .s(" chrs that still held the stage's value (").u(__atomic_load_n(&g_counters.taken, __ATOMIC_RELAXED))
        .s(" taken so far, ").u(__atomic_load_n(&g_counters.leaked_refs, __ATOMIC_RELAXED)).s(" references left)");
    log::post(log::WARNING, l);
}

const char* motion_text(uint8_t wait)
{
    return wait == MW_INFO ? "no motion info" : wait == MW_BASE ? "base bank not loaded"
                                              : wait == MW_RAW ? "base bank handle 0" : "ready";
}

void log_poses()
{
    uint8_t before_of[PARTY_MAX];
    uint8_t pose_of[PARTY_MAX];
    uint32_t id_of[PARTY_MAX];
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        const copy& c = g_copies[k];
        pose_of[k] = c.state == SLOT_LIVE ? c.pose : 0xFF;
        id_of[k] = c.id;
        before_of[k] = 0xFF;
        for (uint32_t j = 0; j < PARTY_MAX && pose_of[k] != 0xFF; ++j) {
            if (g_pose_logged[j] != 0xFF && g_pose_logged_id[j] == id_of[k]) {
                before_of[k] = g_pose_logged[j];
                break;
            }
        }
    }
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        g_pose_logged[k] = pose_of[k];
        g_pose_logged_id[k] = id_of[k];
    }
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        copy& c = g_copies[k];
        if (c.state == SLOT_LIVE && c.refusals != 0 && c.refused_logged == 0) {
            c.refused_logged = 1;
            log::line r;
            r.s("stage slot ").u(k).s(": the copy did not start motion ").x(c.refused).s(" (try ").u(c.refusals).s(" of ")
                .u(POSE_TRIES_MAX).s("), its pose is unchanged");
            log::post(log::INFO, r);
        }
        const uint8_t pose = pose_of[k];
        const uint8_t before = before_of[k];
        if (pose == before) {
            continue;
        }
        if (pose == 0xFF || (pose == POSE_IDLE && before != POSE_KO && before != POSE_KO_STANDING)) {
            continue;
        }
        log::line l;
        l.s("stage slot ").u(k).s(": ");
        if (pose == POSE_KO && c.ko_field_motion == c.pose_motion) {
            l.s("KO, the field body's KO motion ").x(c.pose_motion);
        } else if (pose == POSE_KO && c.ko_field_motion == 0xFFFF) {
            l.s("KO, motion ").x(c.pose_motion).s(" (the field body's motion unread)");
        } else if (pose == POSE_KO) {
            l.s("KO, motion ").x(c.pose_motion).s(" (the field body plays ").x(c.ko_field_motion).s(")");
        } else if (pose == POSE_KO_STANDING && c.ko_gave_up == KG_NO_INSTANCE) {
            l.s("KO, the copy had no motion instance after ").u(c.ko_wait_ticks).s(" ticks out of the draw: shown standing, "
                                                                                 "idling, the card is marked");
        } else if (pose == POSE_KO_STANDING && c.ko_gave_up == KG_NOT_STARTED) {
            l.s("KO, the chr pass did not start motion ").x(c.missed).s(" in ").u(c.ko_wait_tries)
                .s(" tries out of the draw: shown standing, idling, the card is marked");
        } else if (pose == POSE_KO_STANDING && c.missed != 0) {
            l.s("KO, the chr pass did not start motion ").x(c.missed).s(" on the copy: it stays standing, idling, the card is "
                                                                   "marked");
        } else if (pose == POSE_KO_STANDING) {
            l.s("KO, shown standing, the card is marked");
        } else {
            l.s("revived, idle again");
        }
        log::post(log::INFO, l);
    }
}

void check_cam_pins(uint64_t now)
{
    if (__atomic_load_n(&g_cam_pins, __ATOMIC_ACQUIRE) != 0 && now - g_cam_pins_ms < KO_PIN_RECHECK_MS) {
        return;
    }
    g_cam_pins_ms = now;
    int32_t bad = -1;
    for (uint32_t k = 0; k < CAM_PINS && bad < 0; ++k) {
        if (!row_stock(find_row(CAM_PIN_IDS[k]))) {
            bad = static_cast<int32_t>(k);
        }
    }
    const uint32_t pins = bad < 0 ? 1u : 2u;
    __atomic_store_n(&g_cam_pins, pins, __ATOMIC_RELEASE);
    if (pins == g_logged_cam_pins) {
        return;
    }
    g_logged_cam_pins = pins;
    log::line l;
    if (bad < 0) {
        l.s("main menu stage: camera clamp on (SC rows stock)");
    } else {
        l.s("main menu stage: camera clamp off, ").s(CAM_PIN_IDS[bad]).s(" is not stock: the copies use the field camera");
    }
    log::post(log::INFO, l);
}

void watch_camera()
{
    if (__atomic_load_n(&g_cam_clamped, __ATOMIC_RELAXED) == 0) {
        g_cam_watch_beats = 0;
        g_cam_watch_logged = 0;
        return;
    }
    const bool closed = !rows_open() || !coop_now();
    g_cam_watch_beats = mode_now(df::MODE_FULLMENU) ? 0 : g_cam_watch_beats + 1;
    if (g_cam_watch_logged == 0 && (closed || g_cam_watch_beats >= 2)) {
        g_cam_watch_logged = 1;
        bump(g_counters.cam_hooks_closed);
        log::post(log::WARNING, "stage camera: clamp outlived (hooks closed): the field's next frame may draw from the "
                                "flat camera once");
    }
}

void log_camera()
{
    const uint32_t note = __atomic_load_n(&g_cam_note_seq, __ATOMIC_ACQUIRE);
    if (note != g_cam_note_logged) {
        g_cam_note_logged = note;
        const uint32_t kind = __atomic_load_n(&g_cam_note_kind, __ATOMIC_RELAXED);
        const int32_t pitch = __atomic_load_n(&g_cam_note_pitch, __ATOMIC_RELAXED);
        const int32_t cap = log_milli(CAMERA_PITCH_MAX);
        log::line l;
        l.s("stage camera: ");
        if (kind == CK_CLAMPED) {
            l.s("field pitch ").i(pitch).s(" mrad, clamped to ").i(cap).s(" mrad");
        } else if (kind == CK_LEVEL) {
            l.s("field pitch ").i(pitch).s(" mrad, at most ").i(cap).s(" mrad: no clamp");
        } else if (kind == CK_PINS) {
            l.s("clamp off (SC rows not stock or not compared yet)");
        } else if (kind == CK_SLOT) {
            l.s("clamp off (no camera slot submitted)");
        } else if (kind == CK_MODE) {
            l.s("clamp off (camera mode ").u(__atomic_load_n(&g_cam_note_mode, __ATOMIC_RELAXED)).s(")");
        } else if (kind == CK_VALUES) {
            l.s("clamp off (eye or focus not usable)");
        } else {
            l.s("clamp off (the focus store failed)");
        }
        log::post(log::INFO, l);
    }
    const uint32_t restore = __atomic_load_n(&g_cam_restore_seq, __ATOMIC_ACQUIRE);
    if (restore != g_cam_restore_logged) {
        g_cam_restore_logged = restore;
        log::post(log::INFO, __atomic_load_n(&g_cam_restore_why, __ATOMIC_RELAXED) == CR_CLOSE
                                 ? "stage camera: clamp undone, plain resolve (menu closed)"
                                 : "stage camera: clamp undone, plain resolve (left the party stage)");
    }
    const uint32_t outlived = __atomic_load_n(&g_cam_outlived_seq, __ATOMIC_ACQUIRE);
    if (outlived != g_cam_outlived_logged) {
        g_cam_outlived_logged = outlived;
        log::post(log::WARNING, "stage camera: the clamp outlived the menu (no restore ran before the field)");
    }
}

void check_ko_pins(uint64_t now)
{
    if (__atomic_load_n(&g_ko_pins, __ATOMIC_ACQUIRE) != 0 && now - g_ko_pins_ms < KO_PIN_RECHECK_MS) {
        return;
    }
    g_ko_pins_ms = now;
    int32_t bad = -1;
    for (uint32_t k = 0; k < KO_PINS && bad < 0; ++k) {
        const int32_t row = find_row(KO_PIN_IDS[k]);
        if (!row_stock(row)) {
            bad = static_cast<int32_t>(k);
        }
    }
    __atomic_store_n(&g_ko_pins, bad < 0 ? 1u : 2u, __ATOMIC_RELEASE);
    const uint32_t pins = bad < 0 ? 1u : 2u;
    if (pins == g_logged_ko_pins) {
        return;
    }
    g_logged_ko_pins = pins;
    log::line l;
    if (bad < 0) {
        l.s("main menu stage: KO hold on (KH rows stock)");
    } else {
        l.s("main menu stage: KO hold off, ").s(KO_PIN_IDS[bad]).s(" is not stock: a KO copy plays its motion from frame 0");
    }
    log::post(log::INFO, l);
}

void frame_text(log::line& l, float f)
{
    if (f >= -1.0e6f && f <= 1.0e6f) {
        l.i(static_cast<int64_t>(f));
    } else {
        l.s("?");
    }
}

void mrad_text(log::line& l, float a)
{
    if (a >= -1000.0f && a <= 1000.0f) {
        l.i(static_cast<int64_t>(a * 1000.0f + (a < 0.0f ? -0.5f : 0.5f)));
    } else {
        l.s("?");
    }
}

void log_ko_probes()
{
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        const ko_probe& src = g_ko_probes[k];
        const uint32_t s1 = __atomic_load_n(&src.seq, __ATOMIC_ACQUIRE);
        if ((s1 & 1u) != 0 || s1 == g_ko_probe_logged[k]) {
            continue;
        }
        ko_probe r;
        memcpy(static_cast<void*>(&r), static_cast<const void*>(&src), sizeof(r));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&src.seq, __ATOMIC_ACQUIRE) != s1) {
            continue;
        }
        g_ko_probe_logged[k] = s1;
        const uint32_t us = diag::tsc_to_us(r.pass_ticks);
        log::line l;
        l.s("stage slot ").u(k).s(" KO hold: ");
        if (r.not_taken != 0) {
            l.s("start not taken; ");
        }
        const uint32_t step_us = diag::tsc_to_us(r.step_ticks);
        if (r.instant != 0) {
            l.s("instant, ").u(r.steps).s(" updates from ");
            frame_text(l, whole_frames(r.left_start));
            l.s(" frames left in ").u(step_us).s(" us, ");
        } else {
            l.s("F ");
            if (r.frame_used < 0.0f) {
                l.s("0");
            } else {
                frame_text(l, r.frame_used);
            }
            l.s(r.frame_read != 0 ? " (own)" : " (fixed)").s(", seeks ").u(r.seeks).s(", ");
            if (r.steps != 0) {
                l.u(r.steps).s(" updates in ").u(step_us).s(" us, ");
            }
        }
        if (r.left == 0.0f) {
            l.s("end pose");
        } else if (r.left > 0.0f) {
            frame_text(l, whole_frames(r.left));
            l.s(" frames short");
        } else {
            l.s("end unread");
        }
        l.s(", real ").u(r.real).s(", bank ");
        l.s(r.bank == KB_WEAPON ? "weapon-type" : r.bank == KB_BASE ? "base" : r.bank == KB_OTHER ? "other" : "unread");
        l.s(" stance ").u(r.stance).s(", yaw ");
        if (r.yaw_read != 0) {
            mrad_text(l, r.yaw_now);
        } else {
            l.s("?");
        }
        l.s(" slot ");
        mrad_text(l, r.yaw_slot);
        l.s(" mrad");
        if (r.yaw_set != 0) {
            l.s(" (turned back from ");
            mrad_text(l, r.yaw_end);
            l.s(")");
        }
        log::post(log::INFO, l);
        l = log::line();
        l.s("stage slot ").u(k).s(" KO copy: pass ");
        if (us != 0 || r.pass_ticks == 0) {
            l.u(us).s(" us");
        } else {
            l.s("n/a");
        }
        l.s("; chr cc ").x(r.motion).s(" 3fa ").x(r.started).s(" 108 ").x(r.owner).s("; ");
        if (r.m_read == 0) {
            l.s("no motion object");
        } else {
            l.s("M play ").u(r.play).s(" rep ").u(r.repeat).s(" fin ").u(r.finished).s("; trk");
            for (uint32_t i = 0; i < r.tracks && i < sf::TRACKS_MAX; ++i) {
                l.s(" ").i(r.t[i].type).s(":").u(r.t[i].state).s(":");
                frame_text(l, r.t[i].frame);
                l.s("/").u(r.t[i].count).s("/").u(r.t[i].loop);
                if (r.name[i][0] != 0) {
                    l.s(" ").s(r.name[i]);
                }
            }
        }
        if (r.q_read != 0) {
            l.s("; q");
            for (uint32_t i = 0; i < 4; ++i) {
                l.s(" ");
                mrad_text(l, r.q[i]);
            }
        }
        log::post(log::INFO, l);
    }
}

void log_notes()
{
    const uint32_t head = __atomic_load_n(&g_note_head, __ATOMIC_ACQUIRE);
    if (head - g_note_logged > NOTES) {
        log::line l;
        l.s("main menu stage: ").u(head - g_note_logged - NOTES).s(" create lines lost");
        log::post(log::INFO, l);
        g_note_logged = head - NOTES;
    }
    for (; g_note_logged != head;) {
        const uint32_t n = g_note_logged + 1;
        const note& src = g_notes[n % NOTES];
        if (__atomic_load_n(&src.seq, __ATOMIC_ACQUIRE) != n) {
            g_note_logged = n;
            continue;
        }
        note r = {};
        r.kind = src.kind;
        r.slot = src.slot;
        r.wait = src.wait;
        r.banks = src.banks;
        r.skipped = src.skipped;
        r.failed = src.failed;
        r.tries = src.tries;
        r.member = src.member;
        r.idx = src.idx;
        r.base_raw = src.base_raw;
        r.bank = src.bank;
        r.bank_raw = src.bank_raw;
        for (uint32_t part = 0; part < WEAPONS; ++part) {
            r.weapon_id[part] = src.weapon_id[part];
            r.weapon_idx[part] = src.weapon_idx[part];
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        g_note_logged = n;
        if (__atomic_load_n(&src.seq, __ATOMIC_ACQUIRE) != n) {
            continue;
        }
        log::line l;
        l.s("stage slot ").u(r.slot).s(": member ").u(r.member);
        if (r.kind == NOTE_DEFERRED) {
            l.s(" not made yet, its motion is not ready (").s(motion_text(r.wait)).s("); tried again every ")
                .u(RETRY_MS).s(" ms, at most ").u(MOTION_TRIES_MAX).s(" times");
        } else if (r.kind == NOTE_WEAPON_LATE) {
            const uint32_t part = (r.skipped & 2u) != 0 ? 1u : 0u;
            l.s(" copy ").i(r.idx).s(": weapon ").x(r.weapon_id[part]).s(" attached late as chr ")
                .i(r.weapon_idx[part]);
        } else {
            l.s(" copy ").i(r.idx);
            if (r.wait != MW_NONE) {
                l.s(" made without its base bank after ").u(r.tries).s(" tries (").s(motion_text(r.wait)).s(")");
                if ((r.banks & 1u) != 0) {
                    l.s(", base bank ").x(r.base_raw);
                }
            } else {
                l.s(" made: base bank ").x(r.base_raw);
            }
            if ((r.banks & 2u) != 0) {
                l.s(", weapon-type bank ").i(r.bank).s(" ").x(r.bank_raw);
            } else {
                l.s(", weapon-type bank ").i(r.bank).s(" not set");
            }
            l.s(" (try ").u(r.tries).s(")");
            for (uint32_t part = 0; part < WEAPONS; ++part) {
                if ((r.skipped & (1u << part)) != 0) {
                    l.s("; weapon ").x(r.weapon_id[part]).s(" not resident, tried again later");
                } else if ((r.failed & (1u << part)) != 0) {
                    l.s("; weapon ").x(r.weapon_id[part]).s(" attach failed, tried again later");
                }
            }
        }
        log::post(log::INFO, l);
    }
}

void log_unread(uint64_t now)
{
    constexpr uint64_t UNREAD_LOG_MS = 30000;
    const uint64_t n = __atomic_load_n(&g_counters.party_unread, __ATOMIC_RELAXED);
    if (n == g_logged_unread || (g_unread_ms != 0 && now - g_unread_ms < UNREAD_LOG_MS)) {
        return;
    }
    g_logged_unread = n;
    g_unread_ms = stamp(now);
    log::line l;
    l.s("main menu stage: a party slot could not be read, so a copy was held back (neither moved, written nor freed) and "
        "tried again (").u(n).s(" times so far)");
    log::post(log::WARNING, l);
}

void log_copies()
{
    const uint32_t gen = __atomic_load_n(&g_copies_gen, __ATOMIC_ACQUIRE);
    if (gen == g_logged_gen) {
        return;
    }
    g_logged_gen = gen;
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        const slot_view s = slot(k);
        if (s.member == 0xFFFF && s.state == SLOT_NONE) {
            continue;
        }
        log::line a;
        a.s("stage slot ").u(k).s(": member ").u(s.member).s(s.guest != 0 ? " (guest)" : "").s(", id ").x(s.id)
            .s(" (computed ").x(s.computed).s(", field ").x(s.field).s("), resident ").u(s.resident).s(", copy ")
            .i(s.idx).s(", weapons ").x(s.weapon_id[0]).s("/").x(s.weapon_id[1]).s(" idx ").i(s.weapon_idx[0])
            .s("/").i(s.weapon_idx[1]);
        log::post(log::INFO, a);
        if (s.state == SLOT_LIVE) {
            log::line b;
            b.s("stage slot ").u(k).s(" at (").i(milli(s.pos[0])).s(", ").i(milli(s.pos[1])).s(", ")
                .i(milli(s.pos[2])).s(") mm, yaw ").i(milli(s.yaw)).s(" mrad (offset ").i(milli(YAW_OFFSET)).s(")");
            log::post(log::INFO, b);
        }
    }
    const uint32_t placed = __atomic_load_n(&g_place_seq, __ATOMIC_ACQUIRE);
    if (placed == g_logged_place_seq) {
        return;
    }
    g_logged_place_seq = placed;
    const auto c = [](int k) { return static_cast<int64_t>(__atomic_load_n(&g_cam_milli[k], __ATOMIC_RELAXED)); };
    log::line cam;
    cam.s("stage camera: eye (").i(__atomic_load_n(&g_eye_mm[0], __ATOMIC_RELAXED)).s(", ")
        .i(__atomic_load_n(&g_eye_mm[1], __ATOMIC_RELAXED)).s(", ").i(__atomic_load_n(&g_eye_mm[2], __ATOMIC_RELAXED))
        .s(") mm, pitch ").i(__atomic_load_n(&g_pitch_mrad, __ATOMIC_RELAXED)).s(" mrad");
    log::post(log::INFO, cam);
    for (int r = 0; r < 4; r += 2) {
        log::line row;
        row.s("stage camera VIEW_PROJ x1000 rows ").i(r).s("-").i(r + 1).s(":");
        for (int k = r * 4; k < r * 4 + 8; ++k) {
            row.s(" ").i(c(k));
        }
        log::post(log::INFO, row);
    }
}

bool invert4(const float m[16], double out[16])
{
    double a[4][8];
    for (int r = 0; r < 4; ++r) {
        for (int k = 0; k < 4; ++k) {
            a[r][k] = m[r * 4 + k];
            a[r][k + 4] = r == k ? 1.0 : 0.0;
        }
    }
    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        for (int r = col + 1; r < 4; ++r) {
            if (fabs(a[r][col]) > fabs(a[pivot][col])) {
                pivot = r;
            }
        }
        if (fabs(a[pivot][col]) < 1e-12) {
            return false;
        }
        for (int k = 0; k < 8; ++k) {
            const double t = a[col][k];
            a[col][k] = a[pivot][k];
            a[pivot][k] = t;
        }
        const double inv = 1.0 / a[col][col];
        for (int k = 0; k < 8; ++k) {
            a[col][k] *= inv;
        }
        for (int r = 0; r < 4; ++r) {
            if (r == col) {
                continue;
            }
            const double f = a[r][col];
            for (int k = 0; k < 8; ++k) {
                a[r][k] -= f * a[col][k];
            }
        }
    }
    for (int r = 0; r < 4; ++r) {
        for (int k = 0; k < 4; ++k) {
            out[r * 4 + k] = a[r][k + 4];
        }
    }
    return true;
}

// t = [x y z 1] * M (row vector, M row-major): GS units, origin 2048 on both axes.
bool project(const float m[16], const double p[3], double* gx, double* gy)
{
    double t[4];
    for (int j = 0; j < 4; ++j) {
        t[j] = p[0] * m[j] + p[1] * m[4 + j] + p[2] * m[8 + j] + m[12 + j];
    }
    if (t[3] <= 1e-9) {
        return false;
    }
    *gx = t[0] / t[3];
    *gy = t[1] / t[3];
    return true;
}

void unproject(const double inv[16], double gx, double gy, double gz, double out[3])
{
    const double t[4] = {gx, gy, gz, 1.0};
    double p[4];
    for (int j = 0; j < 4; ++j) {
        p[j] = t[0] * inv[j] + t[1] * inv[4 + j] + t[2] * inv[8 + j] + t[3] * inv[12 + j];
    }
    const double w = fabs(p[3]) > 1e-12 ? p[3] : 1e-12;
    out[0] = p[0] / w;
    out[1] = p[1] / w;
    out[2] = p[2] / w;
}

}  // namespace

uint32_t gate(const gate_in& in)
{
    if (in.rows_armed == 0) {
        return WHY_ROWS;
    }
    if (in.option_on == 0) {
        return WHY_OPTION;
    }
    if (in.coop_on == 0) {
        return WHY_COOP;
    }
    if (in.mode != df::MODE_FULLMENU || in.frontend_open == 0 ||
        (in.frontend_id & df::FRONTEND_ID_MASK) != df::FRONTEND_MAIN_MENU) {
        return WHY_MENU;
    }
    if (in.page_up == 0) {
        return WHY_PAGE;
    }
    if (in.gallery != 0) {
        return WHY_GALLERY;
    }
    return in.latch != 0 ? WHY_LATCH : 0u;
}

bool place_on_ray(const float m[16], const float eye[3], float sx, float sy, float w, float h, float height_px,
                  float out[3])
{
    for (int k = 0; k < 16; ++k) {
        if (!isfinite(m[k])) {
            return false;
        }
    }
    if (!isfinite(eye[0]) || !isfinite(eye[1]) || !isfinite(eye[2]) || !isfinite(sx) || !isfinite(sy) ||
        !(height_px > 0.0f) || !isfinite(height_px)) {
        return false;
    }
    double inv[16];
    if (!invert4(m, inv)) {
        return false;
    }
    const double gx = static_cast<double>(sx) - w * 0.5 + 2048.0;
    const double gy = static_cast<double>(sy) - h * 0.5 + 2048.0;
    // Two depths on the pixel's line give its direction; the eye is on every such line.
    double a[3];
    double b[3];
    unproject(inv, gx, gy, 0.25, a);
    unproject(inv, gx, gy, 0.75, b);
    const double e[3] = {eye[0], eye[1], eye[2]};
    double d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    double len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1e-9) {
        return false;
    }
    for (double& v : d) {
        v /= len;
    }
    // Point it away from the eye: a point a unit along it must project in front.
    double probe[3] = {e[0] + d[0], e[1] + d[1], e[2] + d[2]};
    double px = 0.0;
    double py = 0.0;
    if (!project(m, probe, &px, &py)) {
        for (double& v : d) {
            v = -v;
        }
    }
    constexpr double S0 = 10.0;
    const double p0[3] = {e[0] + d[0] * S0, e[1] + d[1] * S0, e[2] + d[2] * S0};
    const double top0[3] = {p0[0], p0[1] + FIGURE_UNITS, p0[2]};
    double y0 = 0.0;
    double y1 = 0.0;
    double x0 = 0.0;
    double x1 = 0.0;
    if (!project(m, p0, &x0, &y0) || !project(m, top0, &x1, &y1)) {
        return false;
    }
    (void)x0;
    (void)x1;
    const double ty0 = fabs(y1 - y0);                                // vertical GS extent at S0
    const double dw = d[0] * m[3] + d[1] * m[7] + d[2] * m[11];      // depth rate along the ray
    if (!(ty0 > 1e-6) || !(dw > 1e-9)) {
        return false;
    }
    // 1/height is linear in s: the top is FIGURE_UNITS * m[7] nearer in depth than the feet
    double s = S0 * ty0 / height_px + FIGURE_UNITS * (m[7] / dw) * (ty0 / height_px - 1.0);
    if (!(dw * s + FIGURE_UNITS * m[7] > 1e-6)) {
        return false;
    }
    s = s < 1.0 ? 1.0 : (s > 400.0 ? 400.0 : s);
    out[0] = static_cast<float>(e[0] + d[0] * s);
    out[1] = static_cast<float>(e[1] + d[1] * s);
    out[2] = static_cast<float>(e[2] + d[2] * s);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]);
}

void feet_target(uint32_t k, const margins& edge, float out[3])
{
    out[0] = (FEET_X[k] + edge.x) * GS_W / (AUTHOR_W + 2.0f * edge.x);
    out[1] = (FEET_Y + edge.y) * GS_H / (AUTHOR_H + 2.0f * edge.y);
    out[2] = FIGURE_PX * GS_H / (AUTHOR_H + 2.0f * edge.y);
}

bool feet_oval(const float m[16], const float pos[3], float out[3])
{
    for (int k = 0; k < 16; ++k) {
        if (!isfinite(m[k])) {
            return false;
        }
    }
    if (!isfinite(pos[0]) || !isfinite(pos[1]) || !isfinite(pos[2])) {
        return false;
    }
    const double feet[3] = {pos[0], pos[1], pos[2]};
    const double top[3] = {pos[0], pos[1] + FIGURE_UNITS, pos[2]};
    double fx = 0.0;
    double fy = 0.0;
    double tx = 0.0;
    double ty = 0.0;
    if (!project(m, feet, &fx, &fy) || !project(m, top, &tx, &ty)) {
        return false;
    }
    out[0] = static_cast<float>((fx - 2048.0 + GS_W * 0.5) / GS_W);
    out[1] = static_cast<float>((fy - 2048.0 + GS_H * 0.5) / GS_H);
    out[2] = static_cast<float>(fabs(fy - ty) / GS_H);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]) && out[2] > 0.0f;
}

// Per clip that holds and still plays (state 1): count - 1 - frame; the type-1 hold sets frame = count - 1 (0x41A3AF).
float ko_frames_left(uint64_t m)
{
    int16_t tracks = 0;
    if (m == 0 || !load_at(m + sf::M_TRACK_COUNT, &tracks) || tracks <= 0) {
        return -1.0f;
    }
    const uint32_t n = static_cast<uint32_t>(tracks) < sf::TRACKS_MAX ? static_cast<uint32_t>(tracks) : sf::TRACKS_MAX;
    float left = 0.0f;
    for (uint32_t i = 0; i < n; ++i) {
        const uint64_t t = m + sf::M_TRACKS + uint64_t{i} * sf::M_TRACK_STRIDE;
        int32_t clip = -1;
        uint16_t state = 0;
        float frame = -1.0f;
        uint16_t count = 0;
        uint16_t loop = 0;
        uint16_t flags = 0;
        if (!load_at(t + sf::TRACK_CLIP, &clip)) {
            return -1.0f;
        }
        if (clip == -1) {
            continue;
        }
        if (!load_at(t + sf::TRACK_STATE, &state) || !load_at(t + sf::TRACK_FRAME, &frame) || !sane_frame(frame) ||
            !load_at(t + sf::TRACK_COUNT, &count) || !load_at(t + sf::TRACK_LOOP, &loop) ||
            !load_at(t + sf::TRACK_FLAGS, &flags)) {
            return -1.0f;
        }
        if (state != 1 || !clip_holds(count, loop, flags)) {
            continue;
        }
        const float rest = static_cast<float>(count) - 1.0f - frame;
        left = rest > left ? rest : left;
    }
    return left;
}

int32_t flat_focus(const float eye[3], const float focus[3], float max_pitch, float out[3])
{
    for (uint32_t k = 0; k < 3; ++k) {
        out[k] = focus[k];
        if (!isfinite(eye[k]) || !isfinite(focus[k])) {
            return FF_BAD;
        }
    }
    const double d[3] = {static_cast<double>(focus[0]) - eye[0], static_cast<double>(focus[1]) - eye[1],
                         static_cast<double>(focus[2]) - eye[2]};
    const double h = sqrt(d[0] * d[0] + d[2] * d[2]);
    const double l = sqrt(h * h + d[1] * d[1]);
    if (!(h > 1.0e-3) || !(l > 1.0e-3)) {
        return FF_BAD;   // straight down: no yaw to keep
    }
    if (atan2(-d[1], h) <= static_cast<double>(max_pitch)) {
        return FF_LEVEL;
    }
    const double c = cos(static_cast<double>(max_pitch));
    const double s = sin(static_cast<double>(max_pitch));
    out[0] = static_cast<float>(eye[0] + l * c * d[0] / h);
    out[1] = static_cast<float>(eye[1] - l * s);
    out[2] = static_cast<float>(eye[2] + l * c * d[2] / h);
    return isfinite(out[0]) && isfinite(out[1]) && isfinite(out[2]) ? FF_CLAMPED : FF_BAD;
}

uint64_t pick_slot()
{
    int32_t best = -1;
    uint64_t pick = 0;
    for (uint32_t k = 0; k < facts::CAMERA_SLOT_COUNT; ++k) {
        const uint64_t slot = game(facts::CAMERA_SLOTS) + uint64_t{k} * facts::CAMERA_SLOT_STRIDE;
        uint32_t used = 0;
        int32_t prio = 0;
        if (!load_at(slot + facts::SLOT_USED, &used) || !load_at(slot + facts::SLOT_PRIO, &prio)) {
            return 0;
        }
        if (used == 1 && prio > best) {
            best = prio;
            pick = slot;
        }
    }
    return pick;
}

float face_yaw(const float eye[3], const float p[3])
{
    return static_cast<float>(atan2(static_cast<double>(eye[0] - p[0]), static_cast<double>(eye[2] - p[2]))) +
           YAW_OFFSET;
}

void attach(uintptr_t image_base)
{
    g_base = image_base;
    g_game_api = build_api();
    __atomic_store_n(&g_game_api_built, 1u, __ATOMIC_RELEASE);
    for (copy& c : g_copies) {
        c = copy{};
        c.idx = -1;
        c.weapon_idx[0] = c.weapon_idx[1] = -1;
        c.member = 0xFFFF;
    }
    const uint32_t q = static_cast<uint32_t>(ROW_QUERY);
    const uint32_t d = static_cast<uint32_t>(ROW_DRAW);
    const uint32_t t = static_cast<uint32_t>(ROW_TICK);
    const uint32_t k = static_cast<uint32_t>(ROW_CLOSE);
    const bool ok = patch::set_handler(q, lm12) && patch::set_handler(d, ri01) && patch::set_after(d, ri01_after) &&
                    patch::set_handler(t, ri02) && patch::set_handler(k, ri03) && patch::set_after(k, ri03_after) &&
                    patch::set_site_armed(q, true) && patch::set_site_armed(d, true) &&
                    patch::set_site_armed(t, true) && patch::set_site_armed(k, true);
    if (!ok) {
        const uint32_t rows[] = {q, d, t, k};
        for (const uint32_t row : rows) {
            patch::set_site_armed(row, false);
        }
    }
}

bool armed()
{
    return rows_hooked();
}

status_view status()
{
    status_view v = {};
    v.armed = armed() ? 1 : 0;
    v.bands = static_cast<uint8_t>(__atomic_load_n(&g_bands_n, __ATOMIC_ACQUIRE));
    v.copies = static_cast<uint8_t>(live_copies());
    const bool recent = fresh(__atomic_load_n(&g_decided_ms, __ATOMIC_ACQUIRE), patch::now_ms(), FRESH_MS);
    v.live = recent && __atomic_load_n(&g_live, __ATOMIC_ACQUIRE) != 0 ? 1 : 0;
    v.why = recent ? __atomic_load_n(&g_why, __ATOMIC_ACQUIRE) : WHY_MENU;
    return v;
}

slot_view slot(uint32_t k)
{
    slot_view s = {};
    if (k >= PARTY_MAX) {
        s.member = 0xFFFF;
        s.idx = -1;
        s.weapon_idx[0] = s.weapon_idx[1] = -1;
        return s;
    }
    const copy& c = g_copies[k];
    s.state = c.state;
    s.guest = c.guest;
    s.member = c.member;
    s.id = c.id;
    s.computed = c.computed;
    s.field = c.field;
    s.idx = c.idx;
    s.weapon_idx[0] = c.weapon_idx[0];
    s.weapon_idx[1] = c.weapon_idx[1];
    s.resident = c.resident;
    s.pose = c.pose;
    s.weapon_id[0] = c.weapon_id[0];
    s.weapon_id[1] = c.weapon_id[1];
    for (int i = 0; i < 3; ++i) {
        s.pos[i] = c.pos[i];
    }
    s.yaw = c.yaw;
    return s;
}

// A state is logged once it held SETTLE_MS. Leaving the main menu is logged only after a live stage.
void step(uint64_t now)
{
    step_bands(now);
    check_ko_pins(now);
    check_cam_pins(now);
    watch_camera();
    log_camera();
    log_copies();
    log_poses();
    log_ko_probes();
    log_notes();
    log_unread(now);
    log_stale();
    log_taken();
    const uint32_t a = armed() ? 1u : 0u;
    if (a != g_logged_armed) {
        g_logged_armed = a;
        log::post(log::INFO, a != 0 ? "main menu stage (LM-12, RI-01..RI-03): armed"
                                    : "main menu stage (LM-12, RI-01..RI-03): not armed, no party stage");
    }
    constexpr uint64_t SETTLE_MS = 500;
    const status_view v = status();
    const uint32_t key = v.live != 0 ? KEY_LIVE : v.why;
    if (key == g_logged_key) {
        g_settle_ms = 0;
        return;
    }
    if (g_settle_ms == 0 || key != g_settle_key) {
        g_settle_key = key;
        g_settle_ms = stamp(now);
        return;
    }
    if (now - g_settle_ms < SETTLE_MS) {
        return;
    }
    g_settle_ms = 0;
    const uint32_t before = g_logged_key;
    g_logged_key = key;
    log::line l;
    if (key == KEY_LIVE) {
        l.s("main menu stage: party stage drawn, ").u(v.copies).s(" copies");
    } else if (before == KEY_LIVE) {
        l.s("main menu stage: stock (").s(why_text(key)).s(")");
    } else if ((key & (WHY_PAGE | WHY_GALLERY | WHY_LATCH)) != 0) {
        l.s("main menu stage: stock on the main menu (").s(why_text(key)).s(")");
    } else {
        return;
    }
    log::post(log::INFO, l);
}

void stop()
{
    publish_bands(nullptr, 0);
}

void restore_at_exit()
{
    never_draw::clear(never_draw::OWNER_STAGE);
    __atomic_store_n(&g_bands_n, 0u, __ATOMIC_RELEASE);
}

const counters* stats()
{
    return &g_counters;
}

// ---- host tests ----
void test_reset()
{
    volatile uint64_t* field = &g_counters.chr_passes;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_force_armed = -1;
    g_force_page = -1;
    g_force_coop = -1;
    g_force_ko_pins = -1;
    g_ko_pins = 0;
    g_force_cam_pins = -1;
    g_cam_pins = 0;
    g_cam_pins_ms = 0;
    g_logged_cam_pins = 0;
    g_cam_clamped = 0;
    g_cam_watch_beats = 0;
    g_cam_watch_logged = 0;
    g_cam_kind = 0xFF;
    g_cam_note_seq = 0;
    g_cam_restore_seq = 0;
    g_cam_outlived_seq = 0;
    g_cam_note_logged = 0;
    g_cam_restore_logged = 0;
    g_cam_outlived_logged = 0;
    g_pin_base = 0;
    g_ko_pins_ms = 0;
    g_logged_ko_pins = 0;
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        memset(static_cast<void*>(&g_ko_probes[k]), 0, sizeof(g_ko_probes[k]));
        g_ko_probe_logged[k] = 0;
    }
    g_test_api = nullptr;
    for (copy& c : g_copies) {
        c = copy{};
        c.idx = -1;
        c.weapon_idx[0] = c.weapon_idx[1] = -1;
        c.member = 0xFFFF;
    }
    g_copies_gen = 0;
    g_live = 0;
    g_why = WHY_MENU;
    g_decided_ms = 0;
    g_wanted_ms = 0;
    g_settle_sig = 0;
    g_party_ms = 0;
    g_was_live = 0;
    g_drawing = 0;
    g_gate = 0;
    g_gate_ticks = 0;
    g_closing = 0;
    g_tick = 0;
    g_scan_tick = 0;
    g_scan_answer = 0;
    g_stale_why = 0;
    g_logged_stale = 0;
    for (orphan& o : g_orphans) {
        o = orphan{};
    }
    g_orphan_count = 0;
    g_stage_gen = 1;
    for (uint32_t k = 0; k < PARTY_MAX; ++k) {
        g_pose_logged[k] = 0xFF;
        g_pose_logged_id[k] = 0;
    }
    g_place_seq = 0;
    g_logged_place_seq = 0;
    g_pool_seen = 0;
    g_location_seen = 0;
    g_taken_seq = 0;
    g_taken_slot = 0;
    g_taken_idx = -1;
    g_taken_reset = 0;
    g_logged_taken = 0;
    for (note& n : g_notes) {
        n.seq = 0;
    }
    g_note_head = 0;
    g_note_logged = 0;
    g_logged_unread = 0;
    g_unread_ms = 0;
    g_test_settled = false;
    never_draw::clear(never_draw::OWNER_STAGE);
    for (never_draw::entry& e : g_bands) {
        e = never_draw::entry{};
    }
    g_bands_n = 0;
    g_logged_armed = 2;
    g_logged_key = WHY_MENU;
    g_settle_key = WHY_MENU;
    g_settle_ms = 0;
    g_logged_gen = 0;
}

void test_set_base(uintptr_t image_base) { g_base = image_base; }
void test_set_api(const game_api* a) { __atomic_store_n(&g_test_api, a, __ATOMIC_RELEASE); }
void test_force_armed(int32_t state) { __atomic_store_n(&g_force_armed, state, __ATOMIC_RELEASE); }
void test_force_page(int32_t state) { __atomic_store_n(&g_force_page, state, __ATOMIC_RELEASE); }
void test_force_coop(int32_t state) { __atomic_store_n(&g_force_coop, state, __ATOMIC_RELEASE); }
void test_force_ko_pins(int32_t state) { __atomic_store_n(&g_force_ko_pins, state, __ATOMIC_RELEASE); }
void test_set_pin_base(uintptr_t base) { g_pin_base = base; }
uint32_t test_ko_pins() { return __atomic_load_n(&g_ko_pins, __ATOMIC_ACQUIRE); }
void test_force_cam_pins(int32_t state) { __atomic_store_n(&g_force_cam_pins, state, __ATOMIC_RELEASE); }
uint32_t test_cam_pins() { return __atomic_load_n(&g_cam_pins, __ATOMIC_ACQUIRE); }
uint32_t test_cam_clamped() { return g_cam_clamped; }
uint32_t test_orphans() { return __atomic_load_n(&g_orphan_count, __ATOMIC_ACQUIRE); }
void test_age_retries()
{
    for (copy& c : g_copies) {
        c.tried_ms = 0;
        c.weapon_ms = 0;
    }
}
uint32_t test_gate_now() { return gate_now(); }
int32_t test_query(patch::ctx* c)
{
    g_wanted_ms = 0;
    g_test_settled = true;
    const int32_t r = lm12(c, 1);
    g_test_settled = false;
    return r;
}
int32_t test_draw(patch::ctx* c) { return ri01(c, 1); }
void test_draw_after(patch::ctx* c) { ri01_after(c, 1); }
int32_t test_tick(patch::ctx* c) { return ri02(c, 1); }
int32_t test_close(patch::ctx* c) { return ri03(c, 1); }
void test_close_after(patch::ctx* c)
{
    if (ri03(c, 1) == patch::CALL_AROUND) {
        ri03_after(c, 1);
    }
}

}  // namespace ilc::overlay::diorama_stage
