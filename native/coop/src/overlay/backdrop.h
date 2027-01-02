// Main menu backdrop behind the party stage (settings menu_backdrop): a procedural test card or a 3D zone scene from a
// local pack (backdrop_pack, backdrop_scene).
// Game thread: an RT-pool handle 0x182BE0(1, 1) is taken while the stage is live; once the render thread (OV-01) drew
// into its texture, RI-01 copies it with CopyBufferObj 0x18B8B0 into 0x186910(renderer, 0) after the black clear, at the
// current render size (0x182EB0 x 0x182E80). A release stops the copy at once and returns the handle (0x182CA0) two
// render-thread frames later.
// A pool texture gets its D3D11 resource only on the engine's first render-target bind, which a copy source never has:
// the render thread calls the engine's lazy create 0x61E200 once per handle.
// The scene is drawn once per zone into a cached image and composed into each handle's texture (grade, blur, an oval
// under each copy's feet). Every failure leaves the black clear.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "overlay/backdrop_scene.h"

namespace ilc::overlay::backdrop {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t RT_ACQUIRE = 0x182BE0;      // VA: handle* (float sx, float sy)
constexpr uint64_t RT_RELEASE = 0x182CA0;      // VA: (handle*)
constexpr uint64_t COPY_BUFFER = 0x18B8B0;     // VA: (ctx, src texture*, dst handle*, u32 mode, u8 flag at [rsp+0x28])
constexpr uint64_t SCENE_COLOUR = 0x186910;    // VA: handle* (renderer, u8 0)
constexpr uint64_t RENDERER = 0x189120;        // VA: returns [0x1F7F598]
constexpr uint64_t RENDER_W = 0x182EB0;        // VA: u32 render width (1920 without a target)
constexpr uint64_t RENDER_H = 0x182E80;        // VA: u32 render height (1080 without a target)
constexpr uint64_t RT_CREATE = 0x61E200;       // VA: u32 (texture*): 0 once record +0 exists; sets +0xBC even on failure
constexpr uint32_t COPY_MODE = 4;              // NOTADDR: the gallery's plain copy
constexpr uint32_t HANDLE_TEXTURE = 0x00;      // u64 -> PTexture2DD3D11
constexpr uint32_t HANDLE_INVALID = 0x08;      // u8
constexpr uint32_t TEX_FLAGS = 0x18;           // u32, bit 8 render target
constexpr uint32_t TEX_WIDTH = 0x28;           // u32
constexpr uint32_t TEX_HEIGHT = 0x2C;          // u32
constexpr uint32_t TEX_BUFFERS = 0x30;         // u32, bit 31 a flag
constexpr uint32_t TEX_RESOURCE = 0x38;        // u64: record +0 (the ID3D11Texture2D) inline while one buffer
constexpr uint32_t TEX_CREATED = 0xBC;         // u32: 1 once a lazy create ran
constexpr uint64_t LOCATION_ID = 0x21654C4;    // VA: u32 current location id
constexpr uint64_t GAME_MODE = 0x2064AD3;      // VA: u8 main-loop selector
constexpr uint8_t MODE_FIELD = 2;              // NOTADDR: the field loop, area loads included
constexpr uint8_t MODE_FULLMENU = 3;           // NOTADDR
}  // namespace facts

constexpr uint32_t RELEASE_FRAMES = 2;         // render-thread frames between the last copy and the release
constexpr uint32_t RELEASE_TICKS_MAX = 120;    // game ticks a release waits for the render thread at most
constexpr uint32_t WAIT_FRAMES_MAX = 300;      // render-thread frames the overlay's own objects may take to appear
constexpr uint32_t SETTLE_TICKS = 20;          // field-loop ticks in one location, after the HUD showed in its zone
constexpr uint64_t LOAD_TIMEOUT_MS = 60000;    // a zone load not shown within this is not reported
constexpr uint64_t FIELD_BEAT_MS = 250;        // the HUD heartbeat is this fresh while the field is shown
constexpr uint32_t FADE_MS = 180;              // a scene that arrives after the open fades in over this

void attach(uintptr_t image_base);
void attach_files(const wchar_t* x64_dir);             // the boot: where the scene packs live
void configure_from_settings(const ilc_settings& s);   // co-op thread and the boot
uint8_t choice();                                      // ilc_menu_backdrop
bool is_d3d11_object(uint64_t p);                      // render thread: its vtable is d3d11.dll's
uint8_t focus();                                       // ilc_menu_focus (the scene only)

// ---- game thread (the stage's handlers) ----
void stage_live();                // LM-12 with the stage live: a handle is taken when the option asks for one
void stage_page();                // LM-12 on a sub-page: released (a sub-screen may rebuild the render targets)
void stage_off();                 // the stage is off, the menu closes or the gallery is up: released
void menu_closed();               // RI-02 outside FULLMENU: the scene pack is dropped as well
bool composite(uint64_t ctx);     // RI-01 after the black clear: true when the copy was queued (else maybe released)
void tick();                      // RI-02: a release in progress; a zone change drops the pack; the field prebuild
// LM-12: the live copies' feet (n <= scene::OVALS_MAX); a new oval generation when they moved, came or went.
void set_ovals(const scene::oval* v, uint32_t n);

// ---- render thread (OV-01) ----
// True when there is something to do this frame (cheap, outside the guard).
bool render_due();
// The card into the current handle's texture; renderer = rcx of the present wrapper. Run inside guard::call.
void render(uint64_t renderer);
void note_fault();                // render() faulted: the backdrop stays black for the rest of the run
void restore_after_fault();       // the pipeline state the scene draw saved, after a fault inside it

// ---- co-op thread ----
void step(uint64_t now_ms);       // pins and hook.log lines

struct counters {
    volatile uint64_t acquired;       // handles taken
    volatile uint64_t acquire_failed; // 0x182BE0 gave no usable handle
    volatile uint64_t released;
    volatile uint64_t forced;         // releases that stopped waiting for the render thread (RELEASE_TICKS_MAX)
    volatile uint64_t rendered;       // cards drawn into a handle's texture
    volatile uint64_t render_failed;  // a check or a D3D11 call failed: that handle stays black
    volatile uint64_t wait_resource;  // checks that found the texture without its D3D11 resource
    volatile uint64_t wait_overlay;   // render-thread frames the overlay's objects were not there yet
    volatile uint64_t creates;        // 0x61E200 calls
    volatile uint64_t create_failed;  // 0x61E200 returned non-zero
    volatile uint64_t composited;     // copies queued at RI-01
    volatile uint64_t pin_off;        // pin checks that found a row not stock
    volatile uint64_t stale;          // copies refused: the handle's texture or the render size changed
    volatile uint64_t leaked;         // handles dropped without 0x182CA0: their texture was no longer the card's
    volatile uint64_t scene_waits;    // render-thread frames a live handle waited for the scene upload
    volatile uint64_t scenes;         // scenes drawn into a handle's texture (also counted in rendered)
    volatile uint64_t area_drops;     // scene packs dropped by a change to a location in another zone
    volatile uint64_t prebuilds;      // packs wanted in the field for the zone's image
    volatile uint64_t prebuild_refused;   // field wants whose pack was refused (not tried again for that image)
    volatile uint64_t opens_ready;    // menu opens whose first handle got the cached image (ready before the open)
    volatile uint64_t opens_late;     // menu opens whose first handle waited for a pack and its image
    volatile uint64_t fades;          // late images faded in
    volatile uint64_t composes;       // pool textures composed again for a new oval generation
    volatile uint64_t zone_loads;     // location changes timed to the first HUD frame
};
const counters* stats();

struct status_view {
    uint8_t choice;            // ilc_menu_backdrop
    uint8_t pins;              // 0 unknown, 1 stock, 2 a row is not
    uint8_t state;             // slot_state
    uint8_t ready;             // the current handle holds the card
    uint32_t why;              // the last render failure (render_why)
    uint32_t width, height;    // the last texture drawn into (its D3D11 desc)
    uint32_t format;           // its DXGI format
    int32_t gpu;               // the last draw_into result (gpu::result), -1 none yet
    // The pool texture as the handle check read it, after any create.
    uint32_t pool_w, pool_h;
    uint32_t pool_buffers;     // +0x30 without bit 31
    uint32_t pool_flags;       // +0x18
    uint32_t pool_created;     // +0xBC
    uint32_t pool_resource;    // record +0 non-null
    uint32_t create_code;      // the last 0x61E200 result
    int32_t pin_row;           // the site row not stock, -1 none
    uint32_t kind;             // what the ready texture holds: 0 nothing, 1 the card, 2 the scene
    int32_t scene;             // the last scene pump or draw result (scene::result), -1 none yet
    uint32_t oval_gen;         // the generation published by the game thread
    uint32_t oval_drawn;       // the one in the ready texture
    uint32_t ovals;            // ovals in the published set
    uint32_t reserved;
};
status_view status();

enum slot_state : uint8_t { SLOT_NONE = 0, SLOT_LIVE = 1, SLOT_RELEASING = 2 };
enum render_why : uint32_t {
    RW_NONE = 0, RW_HANDLE = 1, RW_BUFFERS = 2, RW_VTABLE = 3, RW_QUERY = 4, RW_DESC = 5, RW_DEVICE = 6, RW_DRAW = 7,
    RW_WAITED = 8,          // the overlay's objects were still missing after WAIT_FRAMES_MAX frames
    RW_NO_RESOURCE = 9,     // no record +0 after the engine create
    RW_CREATE = 10,         // 0x61E200 returned non-zero
    RW_PACK = 11,           // the scene pack was refused (backdrop_pack's why and bdpk error)
    RW_UPLOAD = 12,         // a scene object could not be created (backdrop_scene's object and HRESULT)
    RW_SCENE = 13,          // the scene draw's views or constants failed
};
const char* why_text(uint32_t why);

// ---- host tests ----
struct game_api {
    uint64_t (*acquire)(float sx, float sy);
    void (*release)(uint64_t handle);
    void (*copy)(uint64_t ctx, uint64_t src, uint64_t dst, uint32_t mode, uint8_t flag);
    uint64_t (*scene_colour)(uint64_t renderer, uint8_t slot);
    uint64_t (*renderer)();
    uint32_t (*render_w)();
    uint32_t (*render_h)();
    uint32_t (*create)(uint64_t texture);
};
void test_reset();
void test_set_base(uintptr_t image_base);
void test_set_api(const game_api* api);   // nullptr: the game's
void test_force_pins(int32_t ok);         // -1 the rows; 0 / 1 forced
void test_set_choice(uint8_t choice);
void test_set_focus(uint8_t focus);
void test_force_location(int64_t location);   // -1 the game's
// The render thread's draw without D3D11 (the handle checks and the create still run): 1 drawn, 0 failed,
// 2 the overlay's objects not there yet.
void test_render_result(int32_t drawn);
uint32_t test_frames();                   // render-thread frames counted
// -1 the game's field gate; 0 neither; 1 the field loop with the HUD shown; 2 the field loop, HUD not up (a load).
void test_force_field(int32_t settled);
void test_set_beat(uint64_t ms);          // the HUD beat's stamp while the field is forced (0: newer than any change)
void test_age_load(uint32_t ms);          // a timed zone load started this much earlier
void test_set_fade(uint32_t ms, int64_t elapsed_ms);   // the fade's length; elapsed forced (-1 the clock)
uint32_t test_read_ovals(scene::oval* out, uint32_t cap, uint32_t* gen);   // the render thread's read of the set
void test_reset_ovals();                  // the oval record and the render thread's view of it, without a publish
void test_hold_ovals(uint32_t on);        // 1: the record reads as being written (odd sequence) until 0

}  // namespace ilc::overlay::backdrop
