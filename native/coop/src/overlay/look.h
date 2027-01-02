// The Ivalice picture (settings picture): sharpening, colour and glow over the 3D scene, before the game draws its UI on it.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::overlay::look {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t AFTER_PASS = 0x1F31D9;       // VA: LK-01, call 0x188730(scene) after the post-AA pass wrote the scene colour
constexpr uint64_t RECORD_CALLBACK = 0x5FEA50;  // VA: u32 (render interface, void (*)(packet*), data)
constexpr uint64_t FRAME_INDEX = 0x1F7F5A0;     // VA: u32, +1 each frame
constexpr uint32_t PACKET_DATA = 0x10;
constexpr uint32_t SCENE_INTERFACE = 0x08;      // u64
constexpr uint32_t SCENE_COLOUR = 0xB08;        // u64 handle* per screen index
constexpr uint32_t SCENE_SCREEN = 0xC30;        // u32, 0 or 1 in play, 3 the 4K capture
constexpr uint32_t SCENE_OTHER = 0xCD8;         // u32, 1 while another target stands in
constexpr uint32_t SCENE_CAPTURE = 0xDB8;       // u8
}  // namespace facts

void attach(uintptr_t image_base);
void configure_from_settings(const ilc_settings& s);   // co-op thread and the boot
uint8_t choice();                                      // ilc_picture

enum result : int32_t {
    DRAWN = 0,
    NO_TEXTURE = 1,
    BAD_TEXTURE = 2,      // size, samples or format
    CREATE_FAILED = 3,    // final for that device and size
    DEVICE_REMOVED = 4,
    FAULTED = 5,          // final
    BUSY = 6,
};

struct counters {
    volatile uint64_t recorded;
    volatile uint64_t drawn;
    volatile uint64_t missed;
    volatile uint32_t last;       // result of the last miss
    volatile uint32_t w, h, format, samples;
};
const counters* stats();

// Render thread. resource = the scene's ID3D11Texture2D.
int32_t draw(uint64_t resource);

}  // namespace ilc::overlay::look
