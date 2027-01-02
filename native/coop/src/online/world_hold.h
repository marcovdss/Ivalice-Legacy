// Stops this game's own decisions while another host's world is shown: choices of foes and gambits, rolls, hits, costs, rewards,
// distance removal and exits. Orders, walking and animations go on. Released, the game's own code runs untouched.
#pragma once

#include <stdint.h>

namespace ilc::online {

// A menu's order while the world is held: false = refused. Game thread.
using order_taker = bool (*)(uint32_t source, uint32_t target, uint8_t reserve, uint16_t action);
// A blow that would land here while the world is held: both actors. Game thread.
using contact_fn = void (*)(uintptr_t caster, uintptr_t target);
// The player pressed in front of somebody or something while the world is held. Game thread.
using press_taker = void (*)();
void world_hold_presses(press_taker take);
void world_hold_contacts(contact_fn heard);
void world_hold_orders(order_taker take);

// Every unit of the area on every frame while the world is held, by its script. Game thread.
using foe_watcher = void (*)(uintptr_t thread);
void world_hold_foes(foe_watcher watch);

// An area sets up a chest while the world is held: `row` of the map's data and its script. Game thread.
enum chest_answer : int32_t { CHEST_GONE = 0, CHEST_STANDS = 1, CHEST_OWN_ROLL = 2 };
using chest_taker = chest_answer (*)(uintptr_t row, uintptr_t thread);
void world_hold_chests(chest_taker take);

void world_hold_attach(uintptr_t image_base);   // at boot, before the hooks are armed
// All or none: false when another mod owns one of the points, and then nothing is held.
bool hold_world();
void release_world();
bool world_held();
// The spawners let nobody in by themselves. Can be false while the world is held: another mod owns that point.
bool foes_held();
// The spawners decide while a scene runs here: its script waits for them.
void foes_free(bool scene);
// The area changes its scripts ask for happen: an area this player is only passing through may open with a scene.
void exits_free(bool on);
bool exits_are_free();
// Any thread: rises on every tick this game would have opened its own Game Over while the world is held.
uint32_t game_overs_held();

}
