// See title_menu.h.
#include "title/title_menu.h"

#include <string.h>

#include "patch/patch_engine.h"
#include "title/title_facts.h"

namespace ilc::title {
namespace {

constexpr uint32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        const char* a = patch::SITES[r].id;
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == *b) {
            return r;
        }
    }
    return patch::SITE_COUNT;
}

constexpr uint32_t OPEN = find_row("TM-01");
static_assert(OPEN < patch::SITE_COUNT && patch::SITES[OPEN].subsystem == ILC_SITE_SUBSYS_CORE &&
              patch::SITES[OPEN].rva == facts::OPEN_MENU - facts::IMAGE_VA &&
              (patch::SITES[OPEN].flags & ILC_SITE_FLAG_OPTIONAL) != 0, "TM-01 is an optional CORE row");

uintptr_t g_base = facts::IMAGE_VA;
uint32_t g_first_row = 0;
bool g_open = false;
// The script reads and writes only the state in it.
alignas(16) uint8_t g_menu[facts::MENU_BYTES];

uintptr_t at(uintptr_t va)
{
    return g_base + (va - facts::IMAGE_VA);
}

template <typename T>
volatile T& global(uintptr_t va)
{
    return *reinterpret_cast<volatile T*>(at(va));
}

volatile uint32_t& state()
{
    return *reinterpret_cast<volatile uint32_t*>(g_menu + facts::MENU_STATE);
}

void close(uint8_t result)
{
    global<uint8_t>(facts::RESULT) = result;
    global<uintptr_t>(facts::MENU) = 0;
    g_open = false;
}

int32_t on_open(patch::ctx* c, uint32_t)
{
    const uintptr_t open = global<uintptr_t>(facts::MENU);
    if (global<uintptr_t>(facts::LOGO) == 0 || (open != 0 && !g_open)) {
        return patch::RUN_ORIGINAL;
    }
    if (open == 0) {
        g_first_row = static_cast<uint8_t>(c->rcx);
        memset(g_menu, 0, sizeof(g_menu));
        state() = facts::STATE_READY;
        global<uint8_t>(facts::RESULT) = facts::RESULT_OPEN;
        global<uintptr_t>(facts::MENU) = reinterpret_cast<uintptr_t>(g_menu);
        g_open = true;
    }
    c->resume = at(facts::RETURN);
    return patch::RESUME;
}

void leave_the_game()
{
    using fade_fn = void (*)(int32_t kind, int32_t frames, int32_t, int32_t);
    using music_fn = void (*)(uint32_t track, int32_t frames, int32_t);
    using one_fn = void (*)(int32_t);
    const int32_t frames =
        facts::FADE_FRAMES * (global<uint32_t>(facts::FAST_FRAMES) != 0 ? global<int32_t>(facts::FRAME_SCALE) : 1);
    reinterpret_cast<fade_fn>(at(facts::FADE_OUT))(3, frames, 0, 0);
    reinterpret_cast<music_fn>(at(facts::MUSIC_OUT))(global<uint32_t>(facts::TRACK), frames, 0);
    reinterpret_cast<one_fn>(at(facts::QUIT_AFTER))(frames * 2);
    reinterpret_cast<one_fn>(at(facts::INPUT_OFF))(0);
}

}

void menu_attach(uintptr_t image_base)
{
    g_base = image_base;
    patch::set_site_armed(OPEN, false);
    patch::set_pinned(OPEN, true);
    patch::set_handler(OPEN, on_open);
}

void menu_own(bool on)
{
    patch::set_site_armed(OPEN, on);
    if (!on && g_open) {
        close(facts::RESULT_CLOSED);
    }
}

void menu_step()
{
    if (g_open && (state() & facts::STATE_CLOSE) != 0) {
        close(facts::RESULT_CLOSED);
    }
}

bool menu_open()
{
    return g_open;
}

bool menu_has_saves()
{
    return global<uint8_t>(facts::SAVES) == 1;
}

uint32_t menu_first_row()
{
    return g_first_row;
}

bool menu_choose(choice c)
{
    if (!g_open) {
        return false;
    }
    if (c == EXIT) {
        leave_the_game();
    }
    close(c);
    return true;
}

}
