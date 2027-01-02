#include "online/still.h"

#include "firewall/firewall_facts.h"
#include "session/session.h"
#include "wait/wait_facts.h"

namespace ilc::online {
namespace {

namespace wf = wait::facts;

constexpr uint32_t BATTLE_MENU = 1;
constexpr uint32_t LEADER_MENU = 3;
constexpr uint32_t BATTLE_MENU_ACTIVE = 4;
constexpr uint32_t SHOP = 10;
constexpr uint32_t MENU_REASONS = 1u << 0 | 1u << 2;   // what the game may take for those three

bool paused(session::game_reader& r)
{
    uintptr_t a = 0;
    uintptr_t b = 0;
    r.ptr(r.global(firewall::facts::PAUSE_PRIMARY), &a);
    r.ptr(r.global(firewall::facts::PAUSE_SECONDARY), &b);
    return a != 0 || b != 0;
}

still_why in_a_menu(session::game_reader& r)
{
    uint32_t up = 0;
    uint32_t id = 0;
    uint32_t reasons = 0;
    if (!r.u32(r.global(wf::FRONTEND_FLAG), &up) || !r.u32(r.global(wf::FRONTEND_ID), &id) || !r.u32(r.global(wf::REASONS_HELD), &reasons)) {
        return STILL_MENU;
    }
    id &= wf::FRONTEND_ID_MASK;
    if (up != 1) {
        return STILL_TALK;
    }
    if (id == BATTLE_MENU || id == LEADER_MENU || id == BATTLE_MENU_ACTIVE) {
        return (reasons & MENU_REASONS) != 0 ? STILL_MENU : STILL_NO;
    }
    return id == SHOP ? STILL_SHOP : STILL_MENU;
}

}

still_why why_still(session::game_reader& r, uint8_t phase)
{
    switch (phase) {
    case session::PHASE_NO_WORLD: return STILL_TITLE;
    case session::PHASE_LOADING: return STILL_LOADING;
    case session::PHASE_CUTSCENE: return STILL_SCENE;
    case session::PHASE_MENU: return paused(r) ? STILL_PAUSED : in_a_menu(r);
    case session::PHASE_FIELD:
    case session::PHASE_PARTY_DOWN: return paused(r) ? STILL_PAUSED : STILL_NO;
    default: return STILL_NO;
    }
}

bool still_holds(uint8_t why)
{
    return why == STILL_SCENE || why == STILL_LOADING || why == STILL_TITLE;
}

const char* about_still(uint8_t why)
{
    switch (why) {
    case STILL_MENU: return " is in the menu";
    case STILL_SHOP: return " is in a shop";
    case STILL_TALK: return " is talking";
    case STILL_SCENE: return " is in a scene";
    case STILL_PAUSED: return " has paused";
    case STILL_TITLE: return " is at the title";
    case STILL_AHEAD: return " is in a scene, you follow after it";
    default: return nullptr;
    }
}

}
