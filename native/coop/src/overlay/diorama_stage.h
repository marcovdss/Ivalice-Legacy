// Main menu party stage: display-only copies of the active party (up to 4) drawn on black, idling.
// Copies are made on the main-loop thread with the menu-chr loader's primitives and no loader state touched: chr
// create 0x42FB80 with [0x1F7F508] = chr id, weapons 0x2EE290 at bone 0x10A, stance + idle 0x426C90 (motion 0x1001;
// never 0x2EF100, which ORs bit 13), +0x6E0 = 1 on every chr. Mode 3's draw and motion filters (0x477F20, 0x41C410)
// take only +0x6E0 == 1.
// LM-12 (0x22BA5D): chr pass, submit(0), resolve, then 0x22BAB7. RI-01 (0x22BEC7): FastClear black, then the gallery
// bracket. RI-02 (0x314350, the menu-chr tick, every mode): due releases. RI-03 (0x22BB62): the close test.
// A copy is freed at least two frames after its last draw and only while still ours; a chr that became a party slot's
// field body is the game's and is never written or freed.
#pragma once

#include <stdint.h>

#include "overlay/batch.h"
#include "patch/detour.h"

namespace ilc::overlay::diorama_stage {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t GALLERY_QUERY_SITE = 0x22BA5D;   // VA: LM-12, `call 0x181DD0`
constexpr uint64_t GALLERY_QUERY = 0x181DD0;        // VA: returns byte [viewer +0x118]
constexpr uint64_t GALLERY_OFF_EXIT = 0x22BAB7;     // VA
constexpr uint64_t GALLERY_LATCH = 0x2064AE8;       // VA: u32
constexpr uint64_t DRAW_SITE = 0x22BEC7;            // VA: RI-01, `call 0x17F2F0` in 0x22BEB0
constexpr uint64_t COPY_FRONT = 0x17F2F0;           // VA
constexpr uint64_t TICK_SITE = 0x314350;            // VA: RI-02, `call 0x2EEEB0` in 0x314020
constexpr uint64_t MENU_CHR_TICK = 0x2EEEB0;        // VA
constexpr uint64_t CLOSE_SITE = 0x22BB62;           // VA: RI-03, `call 0x2E05C0`; 0 = the menu closes
constexpr uint64_t CLOSE_TEST = 0x2E05C0;           // VA
constexpr uint64_t VIEWER_PTR = 0x1F82E18;          // VA: u64, made on demand by 0x1EBA40 (never by us)
constexpr uint32_t VIEWER_ACTIVE = 0x118;           // u8
constexpr uint64_t CHR_PASS = 0x3323D0;             // VA
constexpr uint64_t CAMERA_SUBMIT = 0x314370;        // VA: ecx 0 re-submits the frozen camera
constexpr uint64_t CAMERA_RESOLVE = 0x36F510;       // VA
// Draw.
constexpr uint64_t FAST_CLEAR = 0x18B710;           // VA: (ctx, r, g, b, a, u8 depth, u8 colour)
constexpr uint64_t RENDER_CONTEXT = 0x18CA40;       // VA: returns [0x1F7F5E8]
constexpr uint64_t RENDER_CONTEXT_PTR = 0x1F7F5E8;  // VA: u64
constexpr uint64_t BATCH_BEGIN = 0x182250;          // VA
constexpr uint64_t GALLERY_PASS = 0x18C4F0;         // VA: rcx = render context
constexpr uint64_t MENU_CHR_DRAW = 0x332510;        // VA
constexpr uint64_t BATCH_END = 0x1823B0;            // VA
// The party.
constexpr uint64_t SLOT_ROOTS = 0x209A1F0;          // VA: u64[4], 0x263750(k)
constexpr uint64_t BATTLE_STATE_PTR = 0x2EBF190;    // VA: u64
constexpr uint32_t SLOT_MEMBERS = 0x5A90;           // u8 per party slot at +2k (0x31C0F0); > 0x27 none
constexpr uint32_t MEMBER_RECORDS = 0x08;           // + member * 0x1C8
constexpr uint32_t MEMBER_RECORD_SIZE = 0x1C8;
constexpr uint32_t MEMBER_IDS = 0x28;
constexpr uint32_t RECORD_GUEST = 0x05;             // u8, 1 = guest
constexpr uint32_t RECORD_EQUIP = 0x50;             // u16[5]
constexpr uint32_t RECORD_HP_MAX = 0x24;            // u32
constexpr uint32_t RECORD_HP = 0x48;                // u32: 0 = KO
constexpr uint32_t ROOT_MODEL = 0xC0;               // pointer to the model block
constexpr uint32_t MODEL_BODY = 0x00;               // s32 body chr index
constexpr uint32_t MODEL_VAR = 0x14C;               // s8
constexpr uint32_t MODEL_CLUT = 0x14D;              // s8
constexpr uint64_t ROOT_TO_BODY_MODEL = 0x31C250;   // VA: u32 (root)
constexpr uint64_t MODEL_REMAP = 0x2EB7A0;          // VA: u32 (u32 id)
constexpr uint64_t EQUIP_ITEM = 0x31BDC0;           // VA: u16 (u16* equip, int part)
constexpr uint64_t ITEM_TO_MODEL = 0x31BF60;        // VA: i32 (u16 item), -1 none
constexpr uint64_t RECORD_TO_BANK = 0x3202F0;       // VA: int (record, i32* k)
// The chr pool and resources.
constexpr uint64_t CHR_POOL_PTR = 0x22C6F28;        // VA: u64; 160 slots of 0x740, list head s32 at +0x48800
constexpr uint32_t CHR_SLOTS = 160;
constexpr uint32_t CHR_STRIDE = 0x740;
constexpr uint32_t CHR_LIST_HEAD = 0x48800;         // s32
constexpr uint32_t CHR_NEXT = 0x04;                 // s16
constexpr uint32_t CHR_ALIVE = 0x284;               // u32
constexpr uint32_t CHR_DYING = 0x40000000;          // in +0x284
constexpr uint32_t CHR_STATE = 0x290;               // u32, bit 1: going away
constexpr uint32_t CHR_ID = 0x6B0;                  // u32: the chr id it was made from
constexpr uint32_t CHR_GALLERY = 0x6E0;             // u32: 1 = drawn and animated in mode 3
constexpr uint64_t CREATE_ID = 0x1F7F508;           // VA: u32, the chr id 0x42FB80 copies into +0x6B0
constexpr uint64_t RES_FIND = 0x2E99C0;             // VA: res* (u32 id)
constexpr uint32_t RES_HANDLE = 0x10;               // u32
constexpr uint32_t RES_FLAGS = 0x18;                // u8, bit 1 = ready
constexpr uint8_t RES_READY = 0x02;
constexpr uint32_t RES_KEEP = 0x19;                 // u8, bits 0..1: kept at refcount 0
constexpr uint32_t RES_REFS = 0x1C;                 // s16
constexpr uint64_t RES_RELEASE = 0x2EAEB0;          // VA: (res)
constexpr uint64_t CHR_CREATE = 0x42FB80;           // VA: i16 (u32 res handle, var, clut)
constexpr uint64_t ATTACH_CREATE = 0x2EE290;        // VA: i16 (u16 body, res*, u16 bone)
constexpr uint16_t ATTACH_BONE = 0x10A;
constexpr uint64_t ATTACH_REFRESH = 0x2EDC90;       // VA: (i16 body)
constexpr uint64_t MOTION_INFO = 0x2E9C30;          // VA: info* (res*), 0 unless info +0x5C == res +0x24; +0x24 bank
                                                    // bits (bit 0 the base bank), +0x60 u32[32] bank handles
constexpr uint32_t INFO_BANKS = 0x24;
constexpr uint32_t INFO_RAW = 0x60;
constexpr uint64_t BANK_LOADED = 0x2E4C30;          // VA: int (res*, int k)
constexpr uint64_t SET_BANK_WEAPON = 0x2EDD20;      // VA: (i16, raw) -> +0x42C
constexpr uint64_t SET_BANK_BASE = 0x2EDE20;        // VA: (i16, raw) -> +0x430
constexpr uint64_t SET_STANCE = 0x426C90;           // VA: (obj, 0) sheathed, (obj, 1) drawn; motion 0x1001
constexpr uint32_t CHR_STANCE = 0x40B;              // u8, bits 0..1 non-zero: drawn (0x426CC3)
constexpr uint32_t CHR_BANK_USED = 0x390;           // u32: the bank 0x427320 took the last request from
constexpr uint32_t CHR_BANK_WEAPON = 0x42C;         // u32: motion classes 1 and 2 come from here when drawn (0x427547)
constexpr uint32_t CHR_BANK_BASE = 0x430;           // u32: ... and from here when sheathed (the relaxed clips)
constexpr uint64_t MOTION_LOOP = 0x427860;          // VA: (obj)
constexpr uint64_t MOTION_FLAG = 0x4272A0;          // VA: (obj, i16 1)
constexpr uint64_t PLAY_MOTION = 0x427320;          // VA: (obj, u32 motion id); 0x426C90 plays the idle through it
constexpr uint32_t CHR_MOTION = 0xCC;               // u16: id of the motion instance at +0xC4, -1 without one (0x422C5B)
constexpr uint32_t CHR_PLAYED = 0x3B4;              // u16: request 0x427320 stored (0x4276DD), 0 once the chr pass takes it (0x42ADCB)
constexpr uint32_t CHR_STARTED = 0x3FA;             // u16: the motion id the chr pass last started (0x42AD4E)
constexpr uint16_t MOTION_IDLE = 0x1001;            // NOTADDR
constexpr uint16_t MOTION_KO = 0x2008;              // NOTADDR: the KO motion; 0x427320 lets it past the +0xC0 bit 6 lock
// A seek (0x41D820) sets M +0x0C bit 4, and both event runners (0x41DB10, 0x41E0A0) then skip events whose
// 0x1EFFAF0 entry has +8 != 0: the KO copy is started without a seek and played with real updates.
constexpr uint64_t MOTION_UPDATE = 0x41C410;        // VA: (M) one update; the gallery's frame step 0x2EE3E0 calls it outside the chr pass
constexpr uint32_t M_PAUSED = 0x800000;             // in M +0x0C: 0x41C410 skips the update (0x41C45A)
// KO hold mirrors the field's "play from frame F" (0x2EB0D0): play, range, once, repeat off before the chr pass,
// which seeks to F natively (0x424C40 -> 0x41D790 -> 0x41D820). F counts frames of the whole motion.
constexpr uint64_t MOTION_RANGE = 0x427880;         // VA: (obj, f32 start, f32 loop-back, f32 end), -1 = none
constexpr uint64_t MOTION_ONCE = 0x4272E0;          // VA: (obj): one-shot, request bit 5, clears loop bit 7
constexpr uint64_t MOTION_CONTEXTS = 0x1F83530;     // VA: u64, + u32 chr +0x10 (0x20E600); 0 on PC (BSS, never written)
constexpr uint32_t CHR_CONTEXT = 0x10;              // u32
constexpr uint32_t CONTEXT_MOTIONS = 0xDA8;         // u64: the motion list
// The list as 0x51F240 reads it (read here, never called: it writes a cache field and bounds nothing).
constexpr uint32_t LIST_MODE = 0x04;                // u32, low 2 bits: 1 entries at [+0x08]; 0 the same when its low bits are 0
constexpr uint32_t LIST_ENTRIES = 0x08;             // u64
constexpr uint32_t LIST_CAPACITY = 0x10;            // u32: entries (0x51F416)
constexpr uint32_t LIST_ENTRY_SIZE = 0x30;          // per u16 handle
constexpr uint32_t ENTRY_FLAGS = 0x00;              // u8, bit 1: M still to resolve (0x51F2A3)
constexpr uint32_t ENTRY_HANDLE = 0x04;             // u32: the handle of a live entry, -1 freed (0x51F10A, 0x51F1FA)
constexpr uint32_t ENTRY_OBJECT = 0x18;             // u64: M
constexpr uint32_t M_HANDLE = 0x00;                 // u32: the handle M was made for (0x51BB8B)
constexpr uint32_t CHR_MOTION_HANDLE = 0xC4;        // s32, -1 none
constexpr uint32_t CHR_OWNER = 0x108;               // u64: M +0x2C0, the finish callback's owner
constexpr uint32_t M_FLAGS = 0x0C;                  // u32, bit 3: replay on finish
constexpr uint32_t M_PLAY = 0x24;                   // u16, 1 = advancing
constexpr uint32_t M_TRACK_COUNT = 0x28;            // s16 (4, 0x41D3A6)
constexpr uint32_t M_TRACKS = 0x30;                 // tracks of 0xA0
constexpr uint32_t M_TRACK_STRIDE = 0xA0;
constexpr uint32_t M_DONE = 0x2C8;                  // u64, bit 12: finished
constexpr uint32_t TRACK_CLIP = 0x00;               // s32, -1 none
constexpr uint32_t TRACK_STATE = 0x04;              // u16: 1 playing, 2 ended
constexpr uint32_t TRACK_TYPE = 0x0A;               // s16: 1 skeletal
constexpr uint32_t TRACK_FRAME = 0x0C;              // f32
constexpr uint32_t TRACK_COUNT = 0x16;              // u16: frames
constexpr uint32_t TRACK_LOOP = 0x18;               // u16: loop start, = count holds the last frame
constexpr uint32_t TRACK_FLAGS = 0x96;              // u16, bit 6: loops whatever the loop start
constexpr uint32_t TRACK_NAME = 0x24;               // char[]: the clip name
constexpr uint32_t TRACK_NAME_MAX = 12;             // NOTADDR: bytes read for the log
constexpr uint16_t TRACK_FORCE_LOOP = 0x40;
constexpr uint32_t TRACKS_MAX = 4;                  // NOTADDR
constexpr uint64_t CHR_SET_POS = 0x3EC3D0;          // VA: (i16, x, y, z, flag)
constexpr uint64_t CHR_SET_ROT = 0x3EC260;          // VA: (i16, rx, yaw, rz, u32 snap), snap 1 as 0x3EB923 passes
constexpr uint32_t CHR_YAW = 0x124;                 // f32: the yaw 0x3EC260 stores (0x3EC350)
constexpr uint32_t CHR_ROOT_Q = 0x200;              // f32[4], (0, 0, 0, 1) at the chr init 0x41F94F
constexpr uint64_t DETACH = 0x42F250;               // VA: (i16)
constexpr uint64_t CHR_FREE_BODY = 0x2ED470;        // VA: (i32): +0x108 = 0, 0x3E5E20, 0x42FAE0
// The frozen camera (resolved each FULLMENU frame by LM-12) and the canvas.
constexpr uint64_t VIEW_PROJ = 0x2AEDDB0;           // VA: f32[16], row-major, world -> GS (origin 2048)
constexpr uint64_t CAMERA_EYE = 0x2AED5F0;          // VA: f32[3]
// The slots LM-12's submit fills (0x3829D0) and the resolve picks from and clears (0x3820C0).
constexpr uint64_t CAMERA_SLOTS = 0x2AED630;        // VA: 8 records of 0xE0
constexpr uint32_t CAMERA_SLOT_COUNT = 8;           // NOTADDR
constexpr uint32_t CAMERA_SLOT_STRIDE = 0xE0;
constexpr uint32_t SLOT_EYE = 0x90;                 // f32[3]
constexpr uint32_t SLOT_FOCUS = 0xA0;               // f32[3]
constexpr uint32_t SLOT_MODE = 0xC0;                // u32: 0 prebuilt matrices, 1 look-at with up, 2 look-at with roll
constexpr uint32_t SLOT_USED = 0xD0;                // u32, 1 used
constexpr uint32_t SLOT_PRIO = 0xD4;                // s32
constexpr uint64_t CANVAS_W = 0x1E0C1D8;            // VA: u32
constexpr uint64_t CANVAS_H = 0x1E0C1DC;            // VA: u32
// The stage window and the bands.
constexpr uint64_t STAGE_OWNER_PTR = 0x209AC30;     // VA: u64; the stage window is [owner +0x280]
constexpr uint32_t STAGE_SLOT = 0x280;
constexpr uint64_t STAGE_HANDLER = 0x2CE7E0;        // VA
constexpr uint64_t BAND_TOP_HANDLER = 0x2C9120;     // VA
constexpr uint64_t BAND_BOTTOM_HANDLER = 0x2C9570;  // VA
constexpr uint32_t BANDS = 2;
constexpr uint32_t SIBLINGS_MAX = 128;              // NOTADDR
constexpr uint32_t CHR_PARENT = 0x3CE;              // s16: the chr an attached chr hangs on (0x42F382)
constexpr uint64_t LOCATION_ID = 0x21654C4;         // VA: u32 current location id
}  // namespace facts

constexpr uint64_t FRESH_MS = 250;
constexpr uint64_t PARTY_SETTLE_MS = 300;       // the party must read the same this long first
constexpr uint64_t FIELD_WAIT_MS = 3000;    // a new member waits this long for its field actor, then uses the computed id
constexpr uint64_t RETRY_MS = 500;
constexpr uint32_t RETRY_MAX = 8;
constexpr uint32_t MOTION_TRIES_MAX = 20;   // tries a create waits for the base motion bank; the last makes it anyway
constexpr uint32_t WEAPON_TRIES_MAX = RETRY_MAX;
constexpr uint32_t POSE_TRIES_MAX = 2;              // calls per motion a copy did not start
constexpr uint32_t KO_WAIT_TRIES_MAX = 4;           // KO requests a KO member's new copy gets while out of the draw
constexpr uint32_t KO_WAIT_TICKS_MAX = 60;          // LM-12 ticks it may stay out; then shown standing
constexpr uint32_t KO_WAIT_SPACING = 12;            // LM-12 ticks between two of those requests
constexpr uint32_t KO_STEPS_MAX = 480;              // motion updates one LM-12 runs on a KO copy (0x2008: about 161)
constexpr uint32_t KO_END_STEPS = 6;                // updates at the held end that count as the end without bit 12
constexpr float KO_BLIND_FRAME = 72.0f;             // the seek for a copy whose motion object cannot be read
constexpr uint32_t KO_TAIL_BLIND = 24;              // passes such a copy then plays before it is shown
constexpr uint32_t KO_SEEKS_MAX = 1;                // seeks after the start (the blind one)
constexpr uint32_t KO_GATE_TICKS_MAX = 8;           // LM-12 ticks a copy never drawn waits for a KO copy to settle
constexpr float KO_YAW_EPS = 0.001f;
constexpr float CAMERA_PITCH_MAX = 0.20943951f;     // 12 degrees looking down: the copies' camera at most this steep
constexpr uint32_t PARTY_MAX = 4;
constexpr uint32_t WEAPONS = 2;
constexpr uint32_t RELEASE_FRAMES = 2;      // ticks between the last draw and the free
constexpr uint32_t ORPHANS = PARTY_MAX * (1 + WEAPONS);
// Feet of the four copies on the 1920x1080 authoring canvas, and their height in pixels there.
constexpr float FEET_X[PARTY_MAX] = {600.0f, 920.0f, 1240.0f, 1560.0f};
constexpr float FEET_Y = 810.0f;
constexpr float FIGURE_PX = 480.0f;
constexpr float FIGURE_UNITS = 1.8f;
// VIEW_PROJ maps to a 512 x 448 GS frame stretched over the whole canvas (live: four field actors).
constexpr float GS_W = 512.0f;
constexpr float GS_H = 448.0f;
constexpr float YAW_OFFSET = 0.0f;          // added to the yaw that faces the eye (model forward convention)

struct gate_in {
    uint8_t mode;
    uint8_t frontend_open;   // [0x2092734] == 1
    uint8_t option_on;
    uint8_t coop_on;
    uint32_t frontend_id;
    uint8_t page_up;         // the diorama drew its top or Party page within FRESH_MS
    uint8_t rows_armed;      // LM-12 and RI-01..RI-03 hooked with open gates
    uint8_t gallery;         // 0 none; 1 the viewer is active or another gallery chr is listed; 2 unreadable
    uint8_t latch;
    uint8_t reserved[4];
};
static_assert(sizeof(gate_in) == 16, "gate_in layout (host tests)");

enum why_bit : uint32_t {
    WHY_ROWS = 0x01, WHY_OPTION = 0x02, WHY_COOP = 0x04, WHY_MENU = 0x08, WHY_PAGE = 0x10, WHY_GALLERY = 0x20,
    WHY_LATCH = 0x40,
};

// 0 when the stage may run; else the bit of the first failing condition, in why_bit order.
uint32_t gate(const gate_in& in);

// Slot k's feet (out[0], out[1]) and figure height (out[2]) in GS units: the frame covers the window, not the 16:9 canvas
// centred in it.
void feet_target(uint32_t k, const margins& edge, float out[3]);
// Feet of a copy for a canvas pixel: on the eye's ray through (sx, sy), where FIGURE_UNITS stand height_px tall.
// M is the frozen view-projection (world -> GS units); all inputs in GS units. False when M is singular or the ray
// points behind the eye.
bool place_on_ray(const float m[16], const float eye[3], float sx, float sy, float w, float h, float height_px,
                  float out[3]);
// The yaw that faces the eye from p, plus YAW_OFFSET.
float face_yaw(const float eye[3], const float p[3]);
// A copy's feet through M as fractions of the canvas (x, y) and its FIGURE_UNITS height as a fraction of the canvas
// height; false when M or p is not finite or p is behind the eye.
bool feet_oval(const float m[16], const float pos[3], float out[3]);

void attach(uintptr_t image_base);   // boot: the four rows registered and armed (stock until the gate holds)
bool armed();                        // the four rows hooked
void step(uint64_t now_ms);          // co-op thread: the bands, hook.log lines
void stop();                         // co-op thread: the bands drawn again
void restore_at_exit();              // cleanup thread: the bands drawn again

struct counters {
    volatile uint64_t chr_passes;      // LM-12 frames that ran the chr pass, submit and resolve
    volatile uint64_t cleared;         // RI-01 FastClears queued (and the page-exit ones)
    volatile uint64_t drawn;           // RI-01 brackets run
    volatile uint64_t created;         // copies made (bodies)
    volatile uint64_t create_failed;   // body not resident, not ready, or the pool full
    volatile uint64_t released;        // bodies freed (a skipped free is not counted)
    volatile uint64_t stale;           // frees skipped: dead, reused, +0x6E0 changed, another pool, a party body
    volatile uint64_t moved;           // copies moved away at a close
    volatile uint64_t gallery;         // decisions left stock because of the Monster Gallery or a gallery chr
    volatile uint64_t band_publishes;  // band sets published (on change)
    volatile uint64_t orphaned;        // skipped frees kept for a retry
    volatile uint64_t orphan_freed;
    volatile uint64_t orphan_dropped;  // orphans forgotten: gone, reused, an older generation, or the list full
    volatile uint64_t generations;     // stage generation moves (chr pool pointer or location change)
    volatile uint64_t taken;           // became a party slot's field body (or hang on one)
    volatile uint64_t parent_mismatch; // weapons no longer on our body: forgotten
    volatile uint64_t leaked_refs;     // resource references left behind with a forgotten chr
    volatile uint64_t motion_waits;    // creates deferred: the base motion bank was not loaded yet
    volatile uint64_t motion_gave_up;  // copies made at MOTION_TRIES_MAX without their base bank
    volatile uint64_t weapon_late;     // weapons attached to a live copy after its create
    volatile uint64_t party_unread;    // a party slot was unreadable: retried
    volatile uint64_t ko_holds;        // KO motions started at a frame
    volatile uint64_t ko_frame_fallbacks;   // ... with KO_TAIL_FIRST only: the copy's clips were never read
    volatile uint64_t ko_waits;        // KO copies kept out of the draw until their motion started
    volatile uint64_t ko_wait_gave_up; // ... shown standing instead
    volatile uint64_t cam_clamps;      // resolves with the focus lowered to CAMERA_PITCH_MAX
    volatile uint64_t cam_restores;    // unclamped resolves on a way out of the stage
    volatile uint64_t cam_outlived;    // a clamp still set outside the full menu (no restore ran)
    volatile uint64_t cam_hooks_closed;   // ... seen by the co-op thread with the stage rows closed or not running
    volatile uint64_t ko_reseeks;      // KO seeks after the start
    volatile uint64_t ko_unsettled;    // KO copies shown short of their end (ticks out)
    volatile uint64_t ko_tails;        // KO copies shown after their motion ended by real playback
    volatile uint64_t ko_instant;      // ... with the whole motion played inside one LM-12
    volatile uint64_t ko_yaw_sets;     // KO copies turned back to their slot's yaw after the motion
    volatile uint64_t ko_gate_ticks;   // LM-12 ticks copies never drawn were held back for a KO copy
};
const counters* stats();

enum slot_state : uint8_t { SLOT_NONE = 0, SLOT_LIVE = 1, SLOT_RELEASING = 2 };
// A KO member's copy plays MOTION_KO from frame 0 to its end pose, in the drawn stance so 0x2008 resolves to the
// battle clips; a copy that cannot start it stays standing.
enum pose_kind : uint8_t { POSE_IDLE = 0, POSE_KO = 1, POSE_KO_STANDING = 2 };
// Frames a motion object still has to play before every clip that holds is at its last frame: 0 at the end, -1 when
// it cannot be read. Looping clips have no end and are not waited on.
float ko_frames_left(uint64_t m);

// The copies' camera: the focus that keeps the eye, the yaw and the eye-focus distance with the pitch at most max_pitch.
enum flat_result : int32_t { FF_BAD = -1, FF_LEVEL = 0, FF_CLAMPED = 1 };
int32_t flat_focus(const float eye[3], const float focus[3], float max_pitch, float out[3]);
// The slot 0x3820C0 picks: the first used one of the highest priority (above -1); 0 with none or unreadable.
uint64_t pick_slot();

struct slot_view {
    uint8_t state;            // slot_state
    uint8_t guest;
    uint16_t member;          // 0xFFFF none
    uint32_t id;              // the chr id the copy was made from
    uint32_t computed;        // 0x2EB7A0(0x31C250(root))
    uint32_t field;           // the field body chr's +0x6B0 (0 unreadable)
    int16_t idx;              // the copy's pool index, -1 none
    int16_t weapon_idx[WEAPONS];
    uint8_t resident;         // the body resource was there and ready
    uint8_t pose;             // pose_kind
    uint32_t weapon_id[WEAPONS];
    float pos[3];
    float yaw;
};
static_assert(sizeof(slot_view) == 48, "slot_view layout (host tests)");

struct status_view {
    uint8_t armed;
    uint8_t live;           // the last decision held and is recent
    uint8_t bands;          // band windows in the never-draw set now
    uint8_t copies;         // live copies
    uint32_t why;           // the last decision's why_bit (0 = live); WHY_MENU once no decision is recent
};
status_view status();
slot_view slot(uint32_t k);

// ---- host tests -----------------------------------------------------------------------------------------------------
struct game_api {
    void (*chr_pass)();
    void (*camera_submit)(uint32_t);
    void (*camera_resolve)();
    void (*fast_clear)(uint64_t ctx, float r, float g, float b, float a, uint8_t depth, uint8_t colour);
    uint64_t (*render_context)();
    void (*batch_begin)();
    void (*gallery_pass)(uint64_t ctx);
    void (*menu_chr_draw)();
    void (*batch_end)();
    uint32_t (*root_to_body_model)(uint64_t root);
    uint32_t (*model_remap)(uint32_t id);
    uint16_t (*equip_item)(uint64_t equip, int32_t part);
    int32_t (*item_to_model)(uint16_t item);
    int32_t (*record_to_bank)(uint64_t record, int32_t* k);
    uint64_t (*res_find)(uint32_t id);
    int16_t (*chr_create)(uint32_t handle, int32_t var, int32_t clut);
    int16_t (*attach_create)(uint16_t body, uint64_t res, uint16_t bone);
    void (*attach_refresh)(int16_t body);
    uint64_t (*motion_info)(uint64_t res);
    int32_t (*bank_loaded)(uint64_t res, int32_t k);
    void (*set_bank_weapon)(int16_t idx, uint32_t raw);
    void (*set_bank_base)(int16_t idx, uint32_t raw);
    void (*set_stance)(uint64_t obj, int32_t drawn);
    void (*motion_loop)(uint64_t obj);
    void (*motion_flag)(uint64_t obj, int16_t v);
    void (*chr_set_pos)(int16_t idx, float x, float y, float z, int32_t flag);
    void (*chr_set_rot)(int16_t idx, float rx, float yaw, float rz, uint32_t snap);
    void (*detach)(int16_t idx);
    void (*chr_free_body)(int32_t idx);
    void (*res_release)(uint64_t res);
    void (*play_motion)(uint64_t obj, uint32_t motion);
    void (*motion_range)(uint64_t obj, float start, float loop_back, float end);
    void (*motion_once)(uint64_t obj);
    void (*motion_update)(uint64_t m);
};
void test_reset();
void test_set_base(uintptr_t image_base);
void test_set_api(const game_api* api);         // nullptr: the game's
void test_force_armed(int32_t state);           // -1 the rows; 0 / 1 forced
void test_force_page(int32_t state);            // -1 the diorama; 0 / 1 forced
void test_force_coop(int32_t state);            // -1 control and RENDER; 0 / 1 forced
void test_force_ko_pins(int32_t state);         // -1 the KH rows; 0 / 1 forced
void test_force_cam_pins(int32_t state);        // -1 the SC rows; 0 / 1 forced
uint32_t test_cam_pins();                       // 0 not compared, 1 stock, 2 off
uint32_t test_cam_clamped();
void test_set_pin_base(uintptr_t base);         // where the KH rows are compared (0: the image base)
uint32_t test_ko_pins();                        // 0 not compared, 1 stock, 2 off
uint32_t test_orphans();                        // orphans held now
void test_age_retries();                        // every copy's retry wait (RETRY_MS) has passed
uint32_t test_gate_now();
int32_t test_query(patch::ctx* c);              // LM-12's handler
int32_t test_draw(patch::ctx* c);               // RI-01's handler
void test_draw_after(patch::ctx* c);            // RI-01's after-handler
int32_t test_tick(patch::ctx* c);               // RI-02's handler
void test_close_after(patch::ctx* c);           // RI-03's after-handler (rax = the close test's answer)
int32_t test_close(patch::ctx* c);              // RI-03's handler

}  // namespace ilc::overlay::diorama_stage
