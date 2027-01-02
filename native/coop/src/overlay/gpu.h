// D3D11 side of the overlay, the only code that talks to the GPU. Render thread, inside the OV-01 handler and
// guard::call, between the game's last draw and its present wrapper. Uses the game's device, context and swap chain
// (renderer +0x108 / +0x110 / +0x118, OV-V1..V3). The back buffer's render target view is made and released every
// frame so the game's teardown can free the buffer. Every pipeline state the draw changes is saved and restored.
// Any failure draws nothing; a creation failure is final for that device.
#pragma once

#include <stdint.h>

#include "overlay/batch.h"

struct ID3D11DeviceContext;

namespace ilc::overlay::gpu {

enum result : int32_t {
    DRAWN = 0,             // the batch was drawn
    READY = 1,             // the device is usable; nothing to draw (empty batch)
    NO_RENDERER = 2,       // a renderer field is null or unreadable
    MISMATCH = 3,          // the swap chain's device is not the renderer's device
    CREATE_FAILED = 4,     // one of the overlay's objects could not be created (final for this device)
    DEVICE_REMOVED = 5,
    NO_BACK_BUFFER = 6,    // GetBuffer failed
    BAD_BACK_BUFFER = 7,   // smaller than 640x360, or a format the overlay cannot draw to
    RTV_FAILED = 8,
    MAP_FAILED = 9,
    TARGET_QUERY = 10,     // draw_into: the resource is not an ID3D11Texture2D
    TARGET_DESC = 11,      // draw_into: size, samples, bind flags, mips, slices or format do not fit
    TARGET_DEVICE = 12,    // draw_into: the texture belongs to another device
};

enum object_id : uint32_t {
    OBJ_NONE = 0, OBJ_VS, OBJ_PS, OBJ_LAYOUT, OBJ_VB, OBJ_ATLAS, OBJ_SRV, OBJ_SAMPLER, OBJ_BLEND, OBJ_RASTER, OBJ_DEPTH,
    OBJ_ATLAS_DATA,        // the atlas could not be decoded (no D3D call made)
    OBJ_ICONS,             // the status icon set's texture or view (not final: the set is dropped, the next one drawn)
};

struct frame_info {
    uint32_t w, h;         // back buffer
    uint32_t format;       // DXGI_FORMAT
    uint32_t samples;
    uint32_t quads;        // drawn
};

// The texture follows the theme: a switch (theme::atlas_generation) re-creates it on the next frame.
bool prepare_atlas();

// Render thread: the status icon set this frame draws with. A texture that cannot be made is reported to
// icons::note_texture_failed and not tried again.
void want_icons(uint32_t set_id);
// Render thread: the texture of that set is held and bound by frame() (the scene may emit SPRITE quads for it).
bool icons_ready(uint32_t set_id);

// Render thread: the next frame() draws its SPRITE quads from this picture instead of the icon set; a frame without one lets it go.
struct picture {
    uint32_t w, h, levels;
    const uint8_t* const* level;   // premultiplied RGBA, rows packed
};
void want_picture(const picture* p);
bool picture_ready();              // the last frame() held it

// Draws `b` (may be empty: then only the device is checked and prepared). renderer = rcx of the present wrapper.
int32_t frame(uint64_t renderer, const batch& b, frame_info* info);
// After a fault inside frame(): put back the state frame() saved, if it saved any and has not restored it.
void restore_after_fault();
// Render thread: the pipeline state frame() keeps (every slot of test_saved_states), for the overlay's other draws.
void save_state(ID3D11DeviceContext* c);
void restore_state();

struct target_info {
    uint32_t w, h;
    uint32_t format;       // DXGI_FORMAT
    uint32_t samples;
    uint32_t bind;         // D3D11_BIND_FLAG bits
};
// Draws `b` into a texture the engine owns (the backdrop's RT-pool texture, its ID3D11Texture2D at `resource`): it must
// belong to the renderer's device, be w x h with one sample, one slice, render-target bound and in a format the draw
// takes. It is cleared to `clear` (rgba) first. The render target view lives for this call only; the overlay's objects
// must already exist for that device (frame() made them).
int32_t draw_into(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, uint32_t clear, const batch& b,
                  target_info* info);

struct status_view {
    uint64_t device;       // the device the overlay's objects belong to (0 = none yet)
    uint32_t ready;        // the overlay's objects exist for it
    uint32_t failed_object;// object_id that failed (0 = none)
    int32_t failed_hr;     // its HRESULT
    uint32_t last_w, last_h, last_format;
};
status_view status();
// Any thread: the back buffer of the last frame, width << 32 | height; 0 before the first.
uint64_t frame_size();

// Names for the log.
const char* object_name(uint32_t id);
const char* result_name(int32_t r);

// ---- host tests -------------------------------------------------------------------------------------------------------
// The state slots the guard saves and the ones the draw binds (names), to check the save list covers the bind list.
uint32_t test_saved_states(const char** out, uint32_t cap);
uint32_t test_bound_states(const char** out, uint32_t cap);
// A format the draw accepts.
bool test_format_ok(uint32_t dxgi_format);
// 1: the next frame() faults (load from address 8) after binding its pipeline state, before the draw. 0: off.
void test_set_fault(uint32_t where);
void test_set_frame_size(uint32_t w, uint32_t h);

}  // namespace ilc::overlay::gpu
