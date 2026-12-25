// Host tests only: the main menu party stage.
#include <string.h>

#include "overlay/backdrop.h"
#include "overlay/diorama_stage.h"
#include "overlay/gpu.h"
#include "overlay/menu_aa.h"
#include "patch/patch_engine.h"
#include "runtime/guard.h"

using namespace ilc;
using namespace ilc::overlay;
namespace ds = ilc::overlay::diorama_stage;

namespace {

// (id, a, b); ids follow ds::game_api order.
constexpr uint32_t LOG_CAP = 128;
struct call_rec {
    uint32_t id;
    uint32_t reserved;
    uint64_t a;
    uint64_t b;
};
call_rec g_log[LOG_CAP];
uint32_t g_n = 0;

// Resources by id, the next pool index, a body model per root.
constexpr uint32_t RES_MAX = 16;
uint32_t g_res_id[RES_MAX];
uint64_t g_res_ptr[RES_MAX];
int16_t g_next_idx = 10;
uint64_t g_pool = 0;
uint64_t g_context = 0;
uint32_t g_body_model = 0;
uint16_t g_items[2] = {0xFFFF, 0xFFFF};
int32_t g_item_model = -1;
uint64_t g_info = 0;
int32_t g_attach_fail = 0;

void rec(uint32_t id, uint64_t a, uint64_t b)
{
    if (g_n < LOG_CAP) {
        g_log[g_n] = {id, 0, a, b};
        ++g_n;
    }
}

uint64_t bits(float f)
{
    uint32_t u = 0;
    memcpy(&u, &f, 4);
    return u;
}

// A made chr carries the id the module put in [0x1F7F508]; the test passes it.
uint32_t g_made_id = 0;
void make_alive(int16_t idx, uint32_t id)
{
    if (g_pool == 0 || idx < 0) {
        return;
    }
    uint8_t* obj = reinterpret_cast<uint8_t*>(g_pool + static_cast<uint64_t>(idx) * ds::facts::CHR_STRIDE);
    const uint32_t alive = 1;
    memcpy(obj + ds::facts::CHR_ALIVE, &alive, 4);
    memcpy(obj + ds::facts::CHR_ID, &id, 4);
}

// The chr pass takes each request as the game does: +0x3B4 into +0x3FA, then +0x3B4 = 0. Unbound mode: a made chr has no
// motion instance (+0xCC 0xFFFF); its create pass keeps the request and a later pass binds it.
int32_t g_pass_starts = 1;
// Seek model: a range since the last pass seeks g_seek_m to its start frame, for two holding clips (the second at
// g_seek_start1). Range start -1 starts at frame 0 without a seek and plays one step. A seek or start clears M +0x2C8
// bit 12. g_seek_real: rangeless passes and every 0x41C410 call play one step; g_seek_finish: the last clip's end sets
// bit 12. g_seek_turn: at the end the chr at g_turn_obj turns to that yaw (+0x124).
uint64_t g_seek_m = 0;
uint16_t g_seek_count[2] = {};
float g_seek_start1 = -1.0f;
int32_t g_seek_real = 0;
int32_t g_seek_finish = 0;
int32_t g_seek_live = 0;
float g_seek_f = 0.0f;
float g_seek_step = 1.0f;
int32_t g_range_pending = 0;
float g_range_start = 0.0f;
uint64_t g_turn_obj = 0;
float g_seek_turn = 0.0f;
uint32_t g_updates = 0;
const char* const CLIP_NAMES[2] = {"dmg19", "ded22"};
void seek_track(uint32_t i, int32_t clip, float frame, uint16_t count)
{
    uint8_t* t = reinterpret_cast<uint8_t*>(g_seek_m + ds::facts::M_TRACKS + uint64_t{i} * ds::facts::M_TRACK_STRIDE);
    const float last = static_cast<float>(count) - 1.0f;
    const uint16_t state = frame >= last ? 2 : 1;
    const float shown = frame >= last ? last : frame;
    const int16_t type = 1;
    memcpy(t + ds::facts::TRACK_CLIP, &clip, 4);
    memcpy(t + ds::facts::TRACK_STATE, &state, 2);
    memcpy(t + ds::facts::TRACK_TYPE, &type, 2);
    memcpy(t + ds::facts::TRACK_FRAME, &shown, 4);
    memcpy(t + ds::facts::TRACK_COUNT, &count, 2);
    memcpy(t + ds::facts::TRACK_LOOP, &count, 2);
    memset(t + ds::facts::TRACK_NAME, 0, ds::facts::TRACK_NAME_MAX);
    memcpy(t + ds::facts::TRACK_NAME, CLIP_NAMES[i & 1u], strlen(CLIP_NAMES[i & 1u]));
}
float seek_start1()
{
    return g_seek_start1 >= 0.0f ? g_seek_start1 : static_cast<float>(g_seek_count[0]) - 1.0f + 2.0f * g_seek_step;
}
float seek_end()
{
    return g_seek_count[1] != 0 ? seek_start1() + static_cast<float>(g_seek_count[1]) - 1.0f
                                : static_cast<float>(g_seek_count[0]) - 1.0f;
}
void seek_tracks(float f)
{
    const float start1 = seek_start1();
    seek_track(0, 21, f, g_seek_count[0]);
    if (g_seek_count[1] != 0 && f >= start1) {
        seek_track(1, 22, f - start1, g_seek_count[1]);
    } else {
        const int32_t none = -1;
        memcpy(reinterpret_cast<uint8_t*>(g_seek_m + ds::facts::M_TRACKS + ds::facts::M_TRACK_STRIDE), &none, 4);
    }
}
uint64_t seek_done() { return g_seek_m + ds::facts::M_DONE; }
void seek_step()
{
    uint64_t done = 0;
    memcpy(&done, reinterpret_cast<const void*>(seek_done()), 8);
    if (g_seek_live == 0 || (done & (uint64_t{1} << 12)) != 0) {
        return;
    }
    g_seek_f += g_seek_step;
    seek_tracks(g_seek_f);
    if (g_seek_f >= seek_end()) {
        if (g_seek_finish != 0) {
            done |= uint64_t{1} << 12;
            memcpy(reinterpret_cast<void*>(seek_done()), &done, 8);
        }
        if (g_turn_obj != 0) {
            memcpy(reinterpret_cast<uint8_t*>(g_turn_obj) + ds::facts::CHR_YAW, &g_seek_turn, 4);
        }
    }
}
void seek_model()
{
    if (g_seek_m == 0) {
        return;
    }
    if (g_range_pending == 0) {
        if (g_seek_real != 0) {
            seek_step();
        }
        return;
    }
    uint64_t done = 0;
    memcpy(&done, reinterpret_cast<const void*>(seek_done()), 8);
    g_range_pending = 0;
    g_seek_live = 1;
    g_seek_f = g_range_start >= 0.0f ? g_range_start : 0.0f;
    done &= ~(uint64_t{1} << 12);
    memcpy(reinterpret_cast<void*>(seek_done()), &done, 8);
    seek_tracks(g_seek_f);
    if (g_range_start < 0.0f && g_seek_real != 0) {
        seek_step();
    }
}
int32_t g_pass_skips = 0;   // the next passes that take nothing
int32_t g_unbound = 0;
uint8_t g_fresh[ds::facts::CHR_SLOTS];
void s_chr_pass()
{
    rec(1, 0, 0);
    if (g_pass_skips > 0) {
        --g_pass_skips;
        return;
    }
    if (g_pool == 0 || g_pass_starts == 0) {
        return;
    }
    seek_model();
    for (uint32_t k = 0; k < ds::facts::CHR_SLOTS; ++k) {
        uint8_t* obj = reinterpret_cast<uint8_t*>(g_pool + uint64_t{k} * ds::facts::CHR_STRIDE);
        if (g_fresh[k] != 0) {
            g_fresh[k] = 0;
            continue;
        }
        uint16_t pending = 0;
        memcpy(&pending, obj + ds::facts::CHR_PLAYED, 2);
        if (pending != 0) {
            memcpy(obj + ds::facts::CHR_STARTED, &pending, 2);
            if (g_unbound != 0) {
                memcpy(obj + ds::facts::CHR_MOTION, &pending, 2);
            }
            pending = 0;
            memcpy(obj + ds::facts::CHR_PLAYED, &pending, 2);
        }
    }
}
// Submit fills slot g_cam_slot (used, priority, mode, eye, focus); resolve takes the focus of the slot the pick replica
// names and clears every used flag.
uint64_t g_image = 0;
int32_t g_cam_slot = -1;
int32_t g_cam_prio = 0;
uint32_t g_cam_mode = 0;
float g_cam_eye[3] = {};
float g_cam_focus[3] = {};
float g_resolved[3] = {};
uint32_t g_resolves = 0;
uint8_t* cam_slot(uint32_t k)
{
    return reinterpret_cast<uint8_t*>(g_image + (ds::facts::CAMERA_SLOTS - ds::facts::PINNED_BASE) +
                                      uint64_t{k} * ds::facts::CAMERA_SLOT_STRIDE);
}
void s_submit(uint32_t e)
{
    rec(2, e, 0);
    if (g_image == 0 || g_cam_slot < 0) {
        return;
    }
    uint8_t* s = cam_slot(static_cast<uint32_t>(g_cam_slot));
    const uint32_t used = 1;
    memcpy(s + ds::facts::SLOT_EYE, g_cam_eye, 12);
    memcpy(s + ds::facts::SLOT_FOCUS, g_cam_focus, 12);
    memcpy(s + ds::facts::SLOT_MODE, &g_cam_mode, 4);
    memcpy(s + ds::facts::SLOT_USED, &used, 4);
    memcpy(s + ds::facts::SLOT_PRIO, &g_cam_prio, 4);
}
void s_resolve()
{
    rec(3, 0, 0);
    if (g_image == 0) {
        return;
    }
    const uint64_t pick = ds::pick_slot();
    if (pick != 0) {
        memcpy(g_resolved, reinterpret_cast<const uint8_t*>(pick) + ds::facts::SLOT_FOCUS, 12);
        ++g_resolves;
    }
    for (uint32_t k = 0; k < ds::facts::CAMERA_SLOT_COUNT; ++k) {
        memset(cam_slot(k) + ds::facts::SLOT_USED, 0, 4);
    }
}
void s_clear(uint64_t ctx, float r, float g, float b, float a, uint8_t depth, uint8_t colour)
{
    rec(4, ctx, bits(r) | bits(g) << 32);
    rec(4, bits(b) | bits(a) << 32, uint64_t{depth} | uint64_t{colour} << 8);
}
uint64_t s_context() { return g_context; }
void s_begin() { rec(6, 0, 0); }
void s_pass(uint64_t ctx) { rec(7, ctx, 0); }
// Mode 3 draw set (alive, +0x6E0 == 1), bit per pool index below 64.
uint64_t g_drawn = 0;
void s_draw()
{
    rec(8, 0, 0);
    g_drawn = 0;
    for (uint32_t k = 0; g_pool != 0 && k < 64 && k < ds::facts::CHR_SLOTS; ++k) {
        const uint8_t* obj = reinterpret_cast<const uint8_t*>(g_pool + uint64_t{k} * ds::facts::CHR_STRIDE);
        uint32_t alive = 0;
        uint32_t gallery = 0;
        memcpy(&alive, obj + ds::facts::CHR_ALIVE, 4);
        memcpy(&gallery, obj + ds::facts::CHR_GALLERY, 4);
        g_drawn |= alive != 0 && gallery == 1 ? uint64_t{1} << k : 0;
    }
}
void s_end() { rec(9, 0, 0); }
void s_aa() { rec(40, 0, 0); }
uint32_t s_root_model(uint64_t root)
{
    (void)root;
    return g_body_model;
}
uint32_t s_remap(uint32_t id) { return id == 0 ? 0x630000 : id; }
uint16_t s_equip(uint64_t equip, int32_t part)
{
    (void)equip;
    return part >= 0 && part < 2 ? g_items[part] : 0xFFFF;
}
int32_t s_item_model(uint16_t item) { return item != 0xFFFF ? g_item_model : -1; }
int32_t s_bank(uint64_t record, int32_t* k)
{
    (void)record;
    *k = 3;
    return 0;
}
uint64_t s_res_find(uint32_t id)
{
    for (uint32_t k = 0; k < RES_MAX; ++k) {
        if (g_res_id[k] == id && id != 0) {
            return g_res_ptr[k];
        }
    }
    return 0;
}
int16_t s_create(uint32_t handle, int32_t var, int32_t clut)
{
    rec(16, handle, uint64_t(uint32_t(var)) | uint64_t(uint32_t(clut)) << 32);
    const int16_t idx = g_next_idx++;
    make_alive(idx, g_made_id);
    if (g_unbound != 0 && g_pool != 0 && idx >= 0 && static_cast<uint32_t>(idx) < ds::facts::CHR_SLOTS) {
        const uint16_t none = 0xFFFF;
        memcpy(reinterpret_cast<uint8_t*>(g_pool + static_cast<uint64_t>(idx) * ds::facts::CHR_STRIDE) +
                   ds::facts::CHR_MOTION,
               &none, 2);
        g_fresh[idx] = 1;
    }
    return idx;
}
int16_t s_attach(uint16_t body, uint64_t res, uint16_t bone)
{
    rec(17, body, uint64_t{bone} << 48 | (res & 0xFFFFFFFFFFFFull));
    if (res != 0) {
        int16_t refs = 0;
        memcpy(&refs, reinterpret_cast<uint8_t*>(res) + ds::facts::RES_REFS, 2);
        ++refs;
        memcpy(reinterpret_cast<uint8_t*>(res) + ds::facts::RES_REFS, &refs, 2);
    }
    if (g_attach_fail != 0) {
        return -1;
    }
    const int16_t idx = g_next_idx++;
    uint32_t id = 0;
    for (uint32_t k = 0; k < RES_MAX; ++k) {
        if (g_res_ptr[k] == res) {
            id = g_res_id[k];
        }
    }
    make_alive(idx, id);
    if (g_pool != 0) {
        const int16_t parent = static_cast<int16_t>(body);
        memcpy(reinterpret_cast<uint8_t*>(g_pool + static_cast<uint64_t>(idx) * ds::facts::CHR_STRIDE) +
                   ds::facts::CHR_PARENT,
               &parent, 2);
    }
    return idx;
}
void s_attach_refresh(int16_t body) { rec(18, static_cast<uint16_t>(body), 0); }
uint64_t s_info(uint64_t res)
{
    (void)res;
    return g_info;
}
int32_t s_bank_loaded(uint64_t res, int32_t k)
{
    (void)res;
    return k == 3 ? 1 : 0;
}
uint8_t* chr_at(int16_t idx)
{
    return g_pool != 0 && idx >= 0 ? reinterpret_cast<uint8_t*>(g_pool + static_cast<uint64_t>(idx) * ds::facts::CHR_STRIDE)
                                   : nullptr;
}
void s_bank_weapon(int16_t idx, uint32_t raw)
{
    rec(21, static_cast<uint16_t>(idx), raw);
    if (uint8_t* c = chr_at(idx)) {
        memcpy(c + ds::facts::CHR_BANK_WEAPON, &raw, 4);
    }
}
void s_bank_base(int16_t idx, uint32_t raw)
{
    rec(22, static_cast<uint16_t>(idx), raw);
    if (uint8_t* c = chr_at(idx)) {
        memcpy(c + ds::facts::CHR_BANK_BASE, &raw, 4);
    }
}
void s_stance(uint64_t obj, int32_t drawn)
{
    rec(23, obj, static_cast<uint32_t>(drawn));
    if (obj != 0) {
        uint8_t* c = reinterpret_cast<uint8_t*>(obj);
        c[ds::facts::CHR_STANCE] = static_cast<uint8_t>((c[ds::facts::CHR_STANCE] & ~3u) | (drawn != 0 ? 1u : 0u));
    }
}
int32_t g_refuse_motion = 0;   // 1: no motion starts (+0x3B4 left as it was)
void played(uint64_t obj, uint16_t motion)
{
    if (g_refuse_motion == 0 && obj != 0) {
        memcpy(reinterpret_cast<uint8_t*>(obj) + ds::facts::CHR_PLAYED, &motion, 2);
    }
}
void s_loop(uint64_t obj)
{
    rec(24, obj, 0);
    played(obj, ds::facts::MOTION_IDLE);
}
void s_flag(uint64_t obj, int16_t v) { rec(25, obj, static_cast<uint16_t>(v)); }
void s_pos(int16_t idx, float x, float y, float z, int32_t flag)
{
    rec(26, static_cast<uint16_t>(idx) | bits(x) << 32, bits(y) | bits(z) << 32);
    (void)flag;
}
uint32_t g_snap = 0xFFFFFFFFu;
void s_rot(int16_t idx, float rx, float yaw, float rz, uint32_t snap)
{
    rec(27, static_cast<uint16_t>(idx) | bits(yaw) << 32, bits(rx) | bits(rz) << 32);
    g_snap = snap;
    if (uint8_t* c = chr_at(idx)) {
        memcpy(c + ds::facts::CHR_YAW, &yaw, 4);
    }
}
void s_detach(int16_t idx) { rec(28, static_cast<uint16_t>(idx), 0); }
void s_free_body(int32_t idx)
{
    rec(29, static_cast<uint32_t>(idx), 0);
    if (g_pool != 0 && idx >= 0) {
        const uint32_t dead = 0;
        memcpy(reinterpret_cast<uint8_t*>(g_pool + static_cast<uint64_t>(idx) * ds::facts::CHR_STRIDE) +
                   ds::facts::CHR_ALIVE,
               &dead, 4);
    }
}
void s_res_release(uint64_t res) { rec(30, res, 0); }
// 0x427547: motion classes 1 and 2 come from the weapon-type bank when drawn, else the base bank; an unset bank falls
// back to the other.
void s_play_motion(uint64_t obj, uint32_t motion)
{
    rec(31, obj, motion);
    played(obj, static_cast<uint16_t>(motion));
    if (obj != 0 && g_refuse_motion == 0) {
        uint8_t* c = reinterpret_cast<uint8_t*>(obj);
        uint32_t weapon = 0;
        uint32_t base = 0;
        memcpy(&weapon, c + ds::facts::CHR_BANK_WEAPON, 4);
        memcpy(&base, c + ds::facts::CHR_BANK_BASE, 4);
        const bool drawn = (c[ds::facts::CHR_STANCE] & 3u) != 0;
        uint32_t used = drawn ? weapon : base;
        used = used != 0 ? used : (drawn ? base : weapon);
        memcpy(c + ds::facts::CHR_BANK_USED, &used, 4);
    }
}
// (32, obj, start bits); loop-back and end kept for ILCT_StgLastRange.
float g_range[3] = {};
void s_motion_range(uint64_t obj, float start, float loop_back, float end)
{
    rec(32, obj, bits(start));
    g_range[0] = start;
    g_range[1] = loop_back;
    g_range[2] = end;
    g_range_pending = 1;
    g_range_start = start;
}
void s_motion_once(uint64_t obj) { rec(33, obj, 0); }
// 0x41C410 on M: recorded once per run (34, M, calls so far); one seek-model step when M is its object.
void s_motion_update(uint64_t m)
{
    if (g_n == 0 || g_log[g_n - 1].id != 34 || g_log[g_n - 1].a != m) {
        rec(34, m, 0);
    }
    ++g_updates;
    g_log[g_n - 1].b = g_updates;
    if (m != 0 && m == g_seek_m) {
        seek_step();
    }
}

const ds::game_api STUBS = {s_chr_pass,  s_submit,  s_resolve, s_clear,     s_context,   s_begin,  s_pass,
                            s_draw,      s_end,     s_root_model, s_remap,  s_equip,     s_item_model, s_bank,
                            s_res_find,  s_create,  s_attach,  s_attach_refresh, s_info, s_bank_loaded,
                            s_bank_weapon, s_bank_base, s_stance, s_loop,  s_flag,      s_pos,    s_rot,
                            s_detach,    s_free_body, s_res_release, s_play_motion, s_motion_range,
                            s_motion_once, s_motion_update};

int32_t run(int32_t (*fn)(patch::ctx*), uint64_t rax_in, uint64_t* resume, uint64_t* rax)
{
    guard::attach();
    patch::ctx c = {};
    c.rax = rax_in;
    const int32_t r = fn(&c);
    *resume = c.resume;
    *rax = c.rax;
    return r;
}

}

extern "C" {

uint32_t ILCT_StgSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(ds::gate_in), sizeof(ds::counters), sizeof(ds::status_view), sizeof(ds::slot_view)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}
uint32_t ILCT_StgGate(const ds::gate_in* in) { return ds::gate(*in); }
int32_t ILCT_StgPlace(const float* m, const float* eye, float sx, float sy, float w, float h, float px, float* out)
{
    return ds::place_on_ray(m, eye, sx, sy, w, h, px, out) ? 1 : 0;
}
// The back buffer the stage places its copies for; 0 x 0: none seen yet.
void ILCT_StgWindow(uint32_t w, uint32_t h) { gpu::test_set_frame_size(w, h); }
void ILCT_StgFeetTarget(uint32_t k, uint32_t w, uint32_t h, float* out)
{
    ds::feet_target(k, margins_of(make_space(w, h)), out);
}
float ILCT_StgYaw(const float* eye, const float* p) { return ds::face_yaw(eye, p); }
int32_t ILCT_StgFeetOval(const float* m, const float* pos, float* out) { return ds::feet_oval(m, pos, out) ? 1 : 0; }
float ILCT_StgFramesLeft(uint64_t m) { return ds::ko_frames_left(m); }
// Second count 0: one clip; m 0 turns it off.
void ILCT_StgSeekModel(uint64_t m, uint32_t count0, uint32_t count1)
{
    g_seek_m = m;
    g_seek_count[0] = static_cast<uint16_t>(count0);
    g_seek_count[1] = static_cast<uint16_t>(count1);
    g_seek_start1 = -1.0f;
    g_seek_real = 0;
    g_seek_finish = 0;
    g_seek_live = 0;
    g_seek_f = 0.0f;
    g_range_pending = 0;
}
// start1 -1: where the first clip ends.
void ILCT_StgSeekPlay(int32_t real, float start1, int32_t finish)
{
    g_seek_real = real;
    g_seek_start1 = start1;
    g_seek_finish = finish;
}
void ILCT_StgRefuseMotion(int32_t on) { g_refuse_motion = on; }
// The menu plays 0.5 frames per update.
void ILCT_StgSeekStep(float step) { g_seek_step = step; }
void ILCT_StgSeekTurn(uint64_t obj, float yaw)
{
    g_turn_obj = obj;
    g_seek_turn = yaw;
}
uint32_t ILCT_StgUpdates(void) { return g_updates; }
void ILCT_StgReset(void)
{
    ds::test_reset();
    ilc::overlay::backdrop::test_reset_ovals();
    menu_aa::test_reset();
    menu_aa::test_set_enqueue(s_aa);
    g_refuse_motion = 0;
    g_n = 0;
    memset(g_res_id, 0, sizeof(g_res_id));
    memset(g_res_ptr, 0, sizeof(g_res_ptr));
    g_next_idx = 10;
    g_pool = 0;
    g_context = 0;
    g_body_model = 0;
    g_items[0] = g_items[1] = 0xFFFF;
    g_item_model = -1;
    g_info = 0;
    g_made_id = 0;
    g_attach_fail = 0;
    memset(g_range, 0, sizeof(g_range));
    g_pass_starts = 1;
    g_seek_m = 0;
    g_seek_count[0] = g_seek_count[1] = 0;
    g_seek_start1 = -1.0f;
    g_seek_real = 0;
    g_seek_finish = 0;
    g_seek_live = 0;
    g_seek_f = 0.0f;
    g_range_pending = 0;
    g_range_start = 0.0f;
    g_seek_step = 1.0f;
    g_turn_obj = 0;
    g_seek_turn = 0.0f;
    g_updates = 0;
    g_pass_skips = 0;
    g_unbound = 0;
    memset(g_fresh, 0, sizeof(g_fresh));
    g_drawn = 0;
    g_snap = 0xFFFFFFFFu;
    g_cam_slot = -1;
    g_cam_prio = 0;
    g_cam_mode = 0;
    memset(g_resolved, 0, sizeof(g_resolved));
    g_resolves = 0;
}
// pins and gates: -1 read, 0 / 1 forced; the enqueue is recorded as call id 40.
void ILCT_StgAa(uint32_t choice, int32_t pins, int32_t gates)
{
    menu_aa::test_set_choice(static_cast<uint8_t>(choice));
    menu_aa::test_force_pins(pins);
    menu_aa::test_force_gates(gates);
}
void ILCT_StgSetBase(uint64_t base)
{
    g_image = base;
    ds::test_set_base(static_cast<uintptr_t>(base));
}
void ILCT_StgUseStubs(int32_t on) { ds::test_set_api(on != 0 ? &STUBS : nullptr); }
void ILCT_StgWorld(uint64_t pool, uint64_t context, uint32_t body_model, uint32_t made_id, int16_t next_idx)
{
    g_pool = pool;
    g_context = context;
    g_body_model = body_model;
    g_made_id = made_id;
    g_next_idx = next_idx;
}
void ILCT_StgRes(uint32_t k, uint32_t id, uint64_t res)
{
    if (k < RES_MAX) {
        g_res_id[k] = id;
        g_res_ptr[k] = res;
    }
}
void ILCT_StgWeapons(uint32_t item0, uint32_t item1, int32_t model, uint64_t info)
{
    g_items[0] = static_cast<uint16_t>(item0);
    g_items[1] = static_cast<uint16_t>(item1);
    g_item_model = model;
    g_info = info;
}
void ILCT_StgForceArmed(int32_t s) { ds::test_force_armed(s); }
void ILCT_StgForcePage(int32_t s) { ds::test_force_page(s); }
void ILCT_StgForceCoop(int32_t s) { ds::test_force_coop(s); }
void ILCT_StgForceKoPins(int32_t s) { ds::test_force_ko_pins(s); }
void ILCT_StgPassStarts(int32_t on) { g_pass_starts = on; }
void ILCT_StgUnbound(int32_t on) { g_unbound = on; }
void ILCT_StgPassSkips(int32_t n) { g_pass_skips = n; }
uint64_t ILCT_StgDrawn(void) { return g_drawn; }
uint32_t ILCT_StgLastSnap(void) { return g_snap; }
// slot -1: none. Returns resolves so far.
void ILCT_StgCamera(int32_t slot, int32_t prio, uint32_t mode, const float* eye, const float* focus)
{
    g_cam_slot = slot;
    g_cam_prio = prio;
    g_cam_mode = mode;
    memcpy(g_cam_eye, eye, 12);
    memcpy(g_cam_focus, focus, 12);
}
uint32_t ILCT_StgResolved(float* focus)
{
    memcpy(focus, g_resolved, 12);
    return g_resolves;
}
int32_t ILCT_StgFlatFocus(const float* eye, const float* focus, float max_pitch, float* out)
{
    return ds::flat_focus(eye, focus, max_pitch, out);
}
uint64_t ILCT_StgPickSlot(void) { return ds::pick_slot(); }
void ILCT_StgForceCamPins(int32_t s) { ds::test_force_cam_pins(s); }
uint32_t ILCT_StgCamPins(void) { return ds::test_cam_pins(); }
uint32_t ILCT_StgCamClamped(void) { return ds::test_cam_clamped(); }
void ILCT_StgPinBase(uint64_t base) { ds::test_set_pin_base(static_cast<uintptr_t>(base)); }
uint32_t ILCT_StgKoPins(void) { return ds::test_ko_pins(); }
void ILCT_StgLastRange(float* out)
{
    for (uint32_t k = 0; k < 3; ++k) {
        out[k] = g_range[k];
    }
}
uint32_t ILCT_StgOrphans(void) { return ds::test_orphans(); }
void ILCT_StgAgeRetries(void) { ds::test_age_retries(); }
void ILCT_StgAttachFail(int32_t on) { g_attach_fail = on; }
uint32_t ILCT_StgGateNow(void)
{
    guard::attach();
    return ds::test_gate_now();
}
int32_t ILCT_StgQuery(uint64_t* resume, uint64_t* rax) { return run(ds::test_query, 0x5A5A, resume, rax); }
int32_t ILCT_StgDraw(uint64_t* resume, uint64_t* rax) { return run(ds::test_draw, 0x5A5A, resume, rax); }
void ILCT_StgDrawAfter(void)
{
    guard::attach();
    patch::ctx c = {};
    ds::test_draw_after(&c);
}
int32_t ILCT_StgTick(uint64_t* resume, uint64_t* rax) { return run(ds::test_tick, 0x5A5A, resume, rax); }
int32_t ILCT_StgCloseQuery(void)
{
    guard::attach();
    patch::ctx c = {};
    return ds::test_close(&c);
}
void ILCT_StgClose(uint32_t answer)
{
    guard::attach();
    patch::ctx c = {};
    c.rax = answer;
    ds::test_close_after(&c);
}
uint32_t ILCT_StgCalls(uint32_t* ids, uint64_t* a, uint64_t* b, uint32_t cap)
{
    const uint32_t n = g_n < cap ? g_n : cap;
    for (uint32_t k = 0; k < n; ++k) {
        ids[k] = g_log[k].id;
        a[k] = g_log[k].a;
        b[k] = g_log[k].b;
    }
    g_n = 0;
    return n;
}
void ILCT_StgStats(ds::counters* out) { memcpy(out, const_cast<ds::counters*>(ds::stats()), sizeof(*out)); }
void ILCT_StgStatus(ds::status_view* out) { *out = ds::status(); }
void ILCT_StgSlot(uint32_t k, ds::slot_view* out) { *out = ds::slot(k); }
void ILCT_StgStep(uint64_t now)
{
    guard::attach();
    ds::step(now);
}
void ILCT_StgStop(void) { ds::stop(); }
void ILCT_StgExit(void) { ds::restore_at_exit(); }

}  // extern "C"
