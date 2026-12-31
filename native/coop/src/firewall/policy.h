// Pure firewall rules: derive() builds the contract, masks() per-device masks (bit = semantic id - 0x0B), pulses map
// edges to one semantic. The co-op menus count only while their presenter is live.
#pragma once

#include <stdint.h>

#include "firewall/firewall_facts.h"

namespace ilc::firewall {

constexpr uint32_t sem_bit(uint32_t id)
{
    return id >= facts::SEM_FIRST && id <= facts::SEM_LAST ? 1u << (id - facts::SEM_FIRST) : 0u;
}
constexpr uint32_t SEM_ALL = (1u << (facts::SEM_LAST - facts::SEM_FIRST + 1)) - 1u;  // 17 bits
constexpr uint32_t M_COMMAND = sem_bit(facts::SEM_COMMAND);
constexpr uint32_t M_CONFIRM = sem_bit(facts::SEM_CONFIRM);
constexpr uint32_t M_CANCEL = sem_bit(facts::SEM_CANCEL);
constexpr uint32_t M_PARTY = sem_bit(facts::SEM_PARTY);
constexpr uint32_t M_LB = sem_bit(facts::SEM_LB);
constexpr uint32_t M_RB = sem_bit(facts::SEM_RB);
constexpr uint32_t M_PAUSE = sem_bit(facts::SEM_PAUSE);
constexpr uint32_t M_UP = sem_bit(facts::SEM_UP);
constexpr uint32_t M_RIGHT = sem_bit(facts::SEM_RIGHT);
constexpr uint32_t M_DOWN = sem_bit(facts::SEM_DOWN);
constexpr uint32_t M_LEFT = sem_bit(facts::SEM_LEFT);
constexpr uint32_t M_DIRECTIONS = M_UP | M_RIGHT | M_DOWN | M_LEFT;
constexpr uint32_t M_VERTICAL = M_UP | M_DOWN;
constexpr uint32_t M_HORIZONTAL = M_LEFT | M_RIGHT;

// Plus the leader select while the co-op leader selector can be shown.
constexpr uint32_t GATE_REFUSED_BATTLE = (1u << facts::FRONTEND_BATTLE) | (1u << facts::FRONTEND_TREE_ACTIVE);
constexpr uint32_t GATE_REFUSED_LEADER = 1u << facts::FRONTEND_LEADER;
constexpr uint32_t GATE_REFUSED = GATE_REFUSED_BATTLE | GATE_REFUSED_LEADER;
constexpr bool gate_refuses(uint32_t refused_mask, uint32_t id)
{
    return id < 32 && (refused_mask & (1u << id)) != 0;
}

// QB_CHAIN: a native Quickening chain runs (native input allowed); QB_COMMAND / QB_CONFIRM: a guest presses that link,
// so P1's own button for it is withheld.
enum quickening_block : uint8_t { QB_COMMAND = 0x01, QB_CONFIRM = 0x02, QB_CHAIN = 0x80 };

// record_head.flags; firewall.h adds the device-identity bits.
enum policy_flag : uint32_t {
    FWF_ACTIVE = 0x0001,
    FWF_GATE = 0x0002,
    FWF_SUPPRESS_P1_AXES = 0x0040,   // while the stock command tree is the active menu
    FWF_SUPPRESS_WHEEL = 0x0080,     // consumed and reads 0
    FWF_SUPPRESS_MOUSE_LOOK = 0x0100 // cleared before the desktop finalizer
};

struct policy_inputs {
    uint8_t active;           // subsystem live, co-op on, session running
    uint8_t p1_menus;         // battle and leader frontends
    uint8_t control;          // no cutscene or scripted lock
    uint8_t passthrough;      // native input allowed this beat
    uint8_t suppressed;       // an external frontend was adopted
    uint8_t p1_open;          // open, in a transition or inside its release guard
    uint8_t any_open;
    uint8_t leader_selector;
    uint8_t leader_pending;
    uint8_t party_request;
    uint8_t quickening;
    uint8_t desktop_guest;    // a guest seat has the keyboard and mouse
    uint8_t presenter;        // p1_menus and leader_* count only then
    uint8_t leader_gate;      // the stock leader select stays shut
    uint8_t vanilla_block;    // FORCED_OFF: battle menu refused without a presenter or p1_menus
};

struct contract {
    uint8_t p1_replacement;
    uint8_t other_command;
    uint8_t directional_owner;
    uint8_t p1_lb;
    uint8_t party_blocked;
    uint8_t quickening_command;
    uint8_t quickening_confirm;
    uint8_t leader_replacement;
    uint8_t mouse_look;
    uint8_t gate;
    uint8_t gate_leader;
    uint8_t p1_stock;
};

struct policy {
    uint32_t p1_mask;     // P1's device reads 0 for these ids
    uint32_t other_mask;  // every other pad device
    uint32_t flags;       // FWF_ACTIVE and FWF_GATE included
    uint32_t refused;     // while FWF_GATE
};

// Only while drawn; vanilla_block arms the gate without it.
constexpr bool menus_own(const policy_inputs& in)
{
    return in.presenter != 0 && in.p1_menus != 0;
}

contract derive(const policy_inputs& in);

// With P1's menu closed and a prompt ready, CONFIRM stays unmasked so the game sees A like Enter; a guest's
// Quickening link keeps it withheld.
uint32_t p1_prompt_mask(uint32_t p1_mask, const contract& c, bool prompt_ready);

// LEADER_ALL_DIRECTIONS exists only for the host tests' parity oracle.
enum leader_rule : uint32_t { LEADER_VERTICAL = 0, LEADER_ALL_DIRECTIONS = 1 };
policy masks(const contract& c, uint32_t rule = LEADER_VERTICAL);

inline policy compose(const policy_inputs& in)
{
    return in.active != 0 ? masks(derive(in)) : policy{};
}

// P1's D-pad Left toggles our Target Info card (target_info::left_press reads the raw pad). Stock, Left and Right open the
// field target mode (0x253FB3), whose request fades the combat log out (0x2BE1CE) and so stops the HD-01 heartbeat.
struct lr_inputs {
    uint8_t active;
    uint8_t target_info;    // the element is on
    uint8_t overlay_live;
    uint8_t field_open;
    uint8_t menu_closed;    // no seat menu, selector, stock frontend or native screen; unreadable counts as open
    uint8_t join_question;  // a friend waits for the host's answer
};
constexpr bool p1_lr_free(const lr_inputs& in)
{
    return in.active != 0 && in.overlay_live != 0 && in.field_open != 0 && in.menu_closed != 0;
}
constexpr bool p1_lr_owned(const lr_inputs& in)
{
    return p1_lr_free(in) && (in.target_info != 0 || in.join_question != 0);
}

constexpr uint64_t PULSE_MS = 65;              // one ring sample and one frame at least
constexpr uint64_t PULSE_GAP_MS = 40;          // then low this long (a release edge)
constexpr uint64_t PULSE_STALE_MS = 250;       // a queued edge not delivered by then is dropped
constexpr uint64_t TARGET_INFO_CLOSE_MS = 500;

// Parity rules: the semantic id, or 0.
struct p1_inputs {
    uint8_t replacement;      // P1's COMMAND/CONFIRM/CANCEL are withheld
    uint8_t menu_open;        // it consumes CONFIRM and CANCEL itself
    uint8_t target_page;
    uint8_t leader_selector;
    uint8_t driver;           // P1 waits
    uint8_t confirm_edge;     // on P1's pad; the keyboard reaches the game itself
    uint8_t cancel_edge;      // on P1's pad
    uint8_t prompt_state;     // 0 none, 1 highlighted, 2 selected; a live foe reads 0
    uint8_t target_info;
    uint8_t target_info_due;  // the 0.5 s limiter allows a close now
    uint8_t confirm_native;   // last beat left CONFIRM unmasked: P1's A reached the game,
                              // so no CONFIRM pulse may double it
};
enum p1_pulse_kind : uint32_t { P1P_NONE = 0, P1P_CANCEL = 1, P1P_CONFIRM = 2, P1P_TARGET_INFO = 3 };
uint32_t p1_pulse(const p1_inputs& in, uint32_t* kind);

// PAUSE goes whenever may_pause. With a native screen open, one edge by priority: CANCEL > PARTY > CONFIRM > LB > RB >
// directions (an opposite pair cancels out).
uint32_t guest_pulse(uint32_t act_pressed, uint32_t act_held, bool native_screen, bool may_pause = true);

}
