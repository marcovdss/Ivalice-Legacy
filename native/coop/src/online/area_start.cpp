// See area_start.h.
#include "online/area_start.h"

#include "online/save_facts.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"

namespace ilc::online {
namespace {

namespace sf = save_facts;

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

constexpr bool fits(uint32_t row, uintptr_t va)
{
    return row < patch::SITE_COUNT && patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
           patch::SITES[row].rva == va - sf::IMAGE_VA && patch::island::is_call_row(row);
}

constexpr uint32_t WEATHER = find_row("MT-01");
static_assert(fits(WEATHER, sf::WEATHER_ROLL), "MT-01 is an optional CORE call row");

uintptr_t g_base = sf::IMAGE_VA;
int8_t g_weather = ANY_WEATHER;

int32_t on_weather(patch::ctx*, uint32_t)
{
    if (g_weather != ANY_WEATHER) {
        uint8_t* const image = reinterpret_cast<uint8_t*>(sf::WORKING - sf::IMAGE_VA + g_base);
        image[sf::AT_WEATHER] = static_cast<uint8_t>(g_weather);
        image[sf::AT_KEEP_WEATHER] = 1;
    }
    return patch::RUN_ORIGINAL;
}

}

void area_start_attach(uintptr_t image_base)
{
    g_base = image_base;
    g_weather = ANY_WEATHER;
    patch::set_site_armed(WEATHER, false);
    patch::set_pinned(WEATHER, true);
    patch::set_handler(WEATHER, on_weather);
}

void start_with_weather(int8_t slot)
{
    g_weather = slot >= 0 && slot < sf::WEATHERS ? slot : ANY_WEATHER;
    patch::set_site_armed(WEATHER, g_weather != ANY_WEATHER);
}

}
