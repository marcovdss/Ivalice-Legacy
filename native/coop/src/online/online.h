// The one owner of the network module's session. Requests wait in a mailbox; only step() talks to the module, on the
// game thread. FP-01 runs once per main loop pass in every game mode, UT-01 stands in for it where FP-01 is not armed.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::online {

enum source : uint32_t { MAIN_LOOP = 0, UI_TICK = 1 };

extern volatile uint32_t g_awake;   // a request waits, or a session is open
void step_awake(source from);

inline void step(source from)
{
    if (__atomic_load_n(&g_awake, __ATOMIC_ACQUIRE) != 0) {
        step_awake(from);
    }
}

// Any thread but the game's. 0 = queued, or an ilc_error. `local_route`: the LOCAL route is allowed.
int32_t request(const ilc_online_command& command, bool local_route);
void get(ilc_online* out);   // the header is the caller's
// Not the game's thread. Who has waited longest for the host's answer, 0 = nobody.
uint32_t first_asker(uint8_t name[ILC_ONLINE_NAME_MAX]);

// FF12Hcleanup: tells the others and refuses everything after. Waits at most SHUT_DOWN_WAIT_MS for a running step.
void shut_down();
constexpr uint32_t SHUT_DOWN_WAIT_MS = 300;

// Co-op thread. The log says what changed, never a name or a code.
void log_changes();
// Co-op thread: each friend who asks gets a line in the battle log, and one more after ASK_AGAIN_MS if the question is still open.
// A friend whose world waits with the host's reads why, for as long as it does.
void tell_questions(uint64_t now_ms);
constexpr uint64_t ASK_AGAIN_MS = 30000;

// Any thread: somebody else plays in this world, or this player in a host's. No battle menu stops it then.
bool shared_world();
// Any thread: friends play in this world.
bool hosts_friends();
// In a friend's game: bit n for each member who has a body in the host's. 0 everywhere else.
uint64_t hosts_bodies();

// Any thread: this player is in a host's world and no character is theirs. No command window, no button prompts.
bool only_watches();

void wipe(void* bytes, uint32_t n);
const char* build_id();

void test_set_image_base(uintptr_t image_base);
const struct scene& test_scene();
void test_visit_calls(const struct visit_calls* calls);   // null = the game's own
void test_force_ready(int32_t forced);   // < 0 = the live switch
void test_force_world(int32_t forced);   // < 0 = the session's world
int32_t test_open(const ilc_online_command& command, const char* code, const char* address);
uint32_t test_steps();
uint32_t test_polls();
void test_share(uint32_t sharing);       // 1 = hosts friends
void test_bodies(uint64_t bodies);
void test_watches(bool on);
void test_force_field(int32_t forced);   // < 0 = the session's phase
void test_hold();   // as if a step never returned

}
