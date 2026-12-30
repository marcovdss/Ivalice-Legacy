// The title screen's pictures: the painting from its own file, the game's logo from the player's game archive. One sheet for the GPU.
#pragma once

#include <stdint.h>

namespace ilc::title::art {

constexpr uint32_t LEVELS = 4;

struct part {
    uint32_t x, y, w, h;   // on the sheet
};

struct sheet {
    uint32_t w, h;
    const uint8_t* level[LEVELS];   // premultiplied RGBA, rows packed, each level half the one before
    part painting, logo;
    float x, y, width;              // where the painting goes on the 1920x1080 canvas
};

enum why : uint32_t { READING = 0, READY = 1, NO_FILE = 2, BAD_FILE = 3, NO_LOGO = 4, NO_MEMORY = 5, NO_THREAD = 6 };

void attach(const wchar_t* x64_dir);   // at boot; reads on a thread of its own
const sheet* ready();                  // any thread; null until both pictures are there, then never changes
uint32_t state();
uint32_t took_ms();

bool test_load(const wchar_t* painting, const wchar_t* archive);
bool test_read(const uint8_t* file, uint32_t size);   // the painting's file is accepted

}
