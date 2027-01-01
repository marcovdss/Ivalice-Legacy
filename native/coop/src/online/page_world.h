// The host's world goes on under the host's main menu and shops while friends play in it. Game thread, where nothing else is said.
#pragma once

#include <stdint.h>

namespace ilc::online {

void page_world_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// Every frame. `wanted`: friends are in this world.
void page_world_frame(bool wanted);
// Any thread: the world took a step under a page within PAGE_FRESH_MS.
bool page_world_runs();
constexpr uint64_t PAGE_FRESH_MS = 250;
// Any thread: the game's mode byte without the 2 it holds during such a step.
uint8_t mode_shown(uint8_t mode);

// Every frame. `shared`: several players are in this world, here or in the host's game. Then no battle menu stops it.
void battle_menus_frame(bool shared);

// A talk of the host's: every command of a script is told to talk_runs_command, and actions with a scene of their own wait.
void watch_commands(bool on);
bool commands_watched();
void apply_pauses_now();

// The game's own functions of one step.
struct page_calls {
    int32_t (*tick)(int32_t stands, int32_t first);                                // 0x314020
    uint8_t (*map_waits)();                                                       // 0x1800E0
    uint8_t (*bodies_wait)();                                                     // 0x1800C0
    uint8_t (*screen_waits)();                                                    // 0x1EC560
    void (*let_go)(int32_t reason, int32_t all);                                  // 0x225CD0
    void (*apply_pauses)();                                                       // 0x226280
    void (*menu_keys)();                                                          // 0x182CD0
    void (*doors)();                                                              // 0x36F400
    void (*motions)();                                                            // 0x3323D0
    void (*effects)();                                                            // 0x258D70
    void (*lines)(uintptr_t part);                                                // 0x289970
    void (*bags)(uintptr_t part);                                                 // 0x3FA790
    void (*numbers)();                                                            // 0x3BBA60
    void (*may_swap)(uintptr_t actor);                                            // 0x2FEAD0
    uintptr_t (*body_of)(uint8_t member);                                         // 0x31B770
    void (*place_of)(uintptr_t object, float* x, float* y, float* z);             // 0x265020
    float (*facing_of)(uintptr_t object);                                         // 0x265200
};
page_calls page_calls_at(uintptr_t image_base);
void test_page_calls(const page_calls* calls);   // null = the game's own
void test_page_runs(int32_t forced);             // < 0 = as it is
// The hook bodies. Each returns what the dispatcher gets; `state` is the fifth argument of 0x2621D0.
int32_t test_page_tick();
int32_t test_page_closes();
int32_t test_script_command(uintptr_t object, uintptr_t stack, uint32_t word, uintptr_t state, bool in_step);

}
