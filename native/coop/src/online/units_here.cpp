#include "online/units_here.h"

#include <math.h>
#include <string.h>

#include "hud/snapshot_facts.h"
#include "hud/target_info_facts.h"
#include "menu/menu_facts.h"
#include "movement/movement_facts.h"
#include "online/foe_facts.h"
#include "online/save_facts.h"
#include "online/unit_facts.h"
#include "session/game_facts.h"
#include "targets/targets_facts.h"

namespace ilc::online {

namespace gf = session::facts;
namespace mf = movement::facts;
namespace sf = hud::snapfacts;
namespace tf = targets::facts;
using namespace unit_facts;
using session::game_reader;

bool area_loads(game_reader& r)
{
    uint8_t lock = 0;
    return r.u8(r.global(save_facts::JUMP_LOCK), &lock) && lock != 0;
}

bool area_here(game_reader& r, uint32_t* location)
{
    uintptr_t place = 0;
    uint32_t shown = 0;
    return !area_loads(r) && r.ptr(r.global(gf::LOCATION_PTR), &place) && place != 0 && r.u32(place + gf::LOCATION_CURRENT, location) &&
           r.u32(place + gf::LOCATION_UI, &shown) && *location == shown && *location != gf::LOCATION_NONE;
}

bool each_unit(game_reader& r, unit_fn visit, void* self)
{
    uintptr_t manager = 0;
    uint32_t count = 0;
    if (!r.ptr(r.global(tf::ACTOR_MANAGER_PTR), &manager) || manager == 0 || !r.u32(manager + tf::MANAGER_COUNT, &count) || count == 0 ||
        count > tf::MANAGER_COUNT_MAX) {
        return false;
    }
    for (uint32_t index = 0; index < count; ++index) {
        uintptr_t entry = 0;
        uint64_t flags = 0;
        unit_here u = {};
        if (r.ptr(manager + tf::MANAGER_ENTRIES + 8ull * index, &entry) && entry != 0 && r.ptr(entry + tf::ENTRY_ACTOR, &u.actor) && u.actor != 0 &&
            r.u64(u.actor + tf::ACTOR_FLAGS, &flags) && (flags & tf::ACTOR_ACTIVE) != 0 && (flags & tf::ACTOR_HIDDEN) == 0 &&
            r.ptr(u.actor + tf::ACTOR_BATTLE, &u.battle) && u.battle != 0 && r.u32(u.actor + tf::ACTOR_HANDLE, &u.number) && u.number != 0 &&
            (u.number & gf::HANDLE_INDEX_MASK) == index && r.u8(entry + gf::ENTRY_PARTY_SLOT, &u.slot)) {
            visit(self, u);
        }
    }
    return true;
}

uint8_t slot_of(game_reader& r, uintptr_t actor)
{
    uintptr_t list = 0;
    uint8_t group = 0;
    uint8_t count = 0;
    uint8_t slot = NO_SLOT;
    if (!r.ptr(actor + foe_facts::ACTOR_SLOTS, &list) || list == 0 || !r.u8(actor + foe_facts::ACTOR_GROUP, &group) || !r.u8(list, &count) ||
        group >= count || !r.u8(list + 1 + group, &slot)) {
        return NO_SLOT;
    }
    return slot;
}

uint8_t cover_of(game_reader& r, uintptr_t actor)
{
    uintptr_t slot = 0;
    uint32_t flags = 0;
    return r.ptr(actor + tf::ACTOR_BATTLE_EXT, &slot) && slot != 0 && r.u32(slot, &flags) ? static_cast<uint8_t>(flags & foe_facts::COVERS) : 0;
}

bool who_is(game_reader& r, const unit_here& u, const uint16_t* layout, unit_in_record* out)
{
    uintptr_t unit = 0;
    uintptr_t cls = 0;
    uint32_t copy = 0;
    out->number = u.number;
    out->member = u.slot < 4 ? layout[u.slot] : NO_MEMBER;
    out->foe = NO_FOE;
    out->slot = u.slot < 4 ? NO_SLOT : slot_of(r, u.actor);
    if (!r.ptr(u.actor + tf::ACTOR_UNIT, &unit) || unit == 0 || !r.u8(unit + tf::UNIT_TYPE, &out->type) || !r.u32(unit + tf::UNIT_INSTANCE, &copy)) {
        return false;
    }
    out->type &= 0x0F;
    out->copy = static_cast<uint16_t>(copy);
    if (u.slot > 3 && r.ptr(u.actor + hud::tifacts::ACTOR_CLASS, &cls) && cls != 0) {
        r.u16(cls + hud::tifacts::CLASS_BESTIARY, &out->foe);
    }
    return true;
}

bool read_layout(game_reader& r, uint32_t which, uint16_t* out)
{
    uintptr_t battle = 0;
    return r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) && battle != 0 &&
           r.read(battle + gf::LAYOUT_TABLE + which * gf::LAYOUT_STRIDE, out, PARTY_LAYOUT * sizeof(*out));
}

bool layout_here(game_reader& r, uint16_t* out)
{
    return read_layout(r, gf::LAYOUT_CURRENT, out);
}

bool roster_here(game_reader& r, uint16_t* out)
{
    return read_layout(r, gf::LAYOUT_ROSTER, out);
}

bool leader_here(game_reader& r, uint16_t* member)
{
    uintptr_t battle = 0;
    uint32_t leader = 0;
    if (!r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0 || !r.u32(battle + gf::LEADER_MEMBER, &leader)) {
        return false;
    }
    *member = static_cast<uint16_t>(leader);
    return true;
}

bool gambits_here(game_reader& r, uint16_t member, uint8_t* on)
{
    uintptr_t battle = 0;
    uint8_t bits = 0;
    if (member >= gf::MEMBER_IDS || !r.ptr(r.global(gf::BATTLE_STATE_PTR), &battle) || battle == 0 ||
        !r.u8(battle + gf::MEMBER_RECORDS + uint64_t{member} * gf::MEMBER_RECORD_SIZE, &bits)) {
        return false;
    }
    *on = (bits & menu::facts::REC_GAMBITS_ON) != 0 ? 1 : 0;
    return true;
}

uint32_t time_scale(game_reader& r)
{
    uint32_t scale = 0;
    if (!r.u32(r.global(sf::TICK_SCALE), &scale)) {
        return 0;
    }
    return scale == 0 || scale > 4 ? 1 : scale;
}

bool read_place(game_reader& r, uintptr_t actor, move_entry* out)
{
    uintptr_t root = 0;
    uintptr_t body = 0;
    float turn[2];
    static_assert(mf::PHYS_VISUAL == mf::PHYS_HEADING + 4, "read together");
    if (!r.read(actor + tf::ACTOR_POSITION, out->at, sizeof(out->at)) || !r.ptr(actor + gf::ACTOR_ROOT, &root) || root == 0 ||
        !r.ptr(root + mf::ROOT_PHYSICS, &body) || body == 0 || !r.read(body + mf::PHYS_HEADING, turn, sizeof(turn)) ||
        !r.read(body + mf::PHYS_MAGNITUDE, &out->speed, sizeof(out->speed))) {
        return false;
    }
    out->heading = turn[0];
    out->facing = turn[1];
    return isfinite(out->at[0]) && isfinite(out->at[1]) && isfinite(out->at[2]) && isfinite(turn[0]) && isfinite(turn[1]) && isfinite(out->speed);
}

uintptr_t action_row(game_reader& r, uint16_t action)
{
    namespace mf = menu::facts;
    uintptr_t table = 0;
    uint32_t count = 0;
    uint32_t rows = 0;
    uint16_t stride = 0;
    const bool there = r.ptr(r.global(mf::ACTION_TABLE_PTR), &table) && table != 0 && r.u32(table + mf::TABLE_COUNT, &count) && action < count &&
                       r.u16(table + mf::TABLE_STRIDE, &stride) && r.u32(table + mf::TABLE_ROWS, &rows) && rows != 0;
    return there ? uintptr_t{rows} + uintptr_t{action} * stride : 0;
}

bool is_class_skill(uint16_t action) { return action >= menu::facts::QUICKENING_FIRST && action <= menu::facts::QUICKENING_LAST; }

uint16_t skill_effect(game_reader& r, uint16_t action)
{
    uint16_t effect = 0;
    const uintptr_t row = is_class_skill(action) ? action_row(r, action) : 0;
    return row != 0 && r.u16(row + ROW_EFFECT, &effect) && effect <= EFFECT_LAST ? effect : uint16_t{0};
}

bool read_action(game_reader& r, uintptr_t actor, action_here* out)
{
    return r.u16(actor + gf::ACTOR_ACTION, &out->action) && r.u8(actor + gf::ACTOR_ACTION_STATE, &out->phase) &&
           r.u32(actor + gf::ACTOR_TARGET, &out->target);
}

uintptr_t outcome_of(game_reader& r, uintptr_t actor, uintptr_t target)
{
    uint32_t count = 0;
    uintptr_t field = 0;
    if (!r.ptr(target + ACTOR_FIELD, &field) || field == 0 || !r.u32(actor + ACTOR_TARGETS, &count) || count > TARGETS) {
        return 0;
    }
    for (uint32_t i = 0; i < count; ++i) {
        const uintptr_t at = actor + ACTOR_TARGET_FIRST + i * TARGET_SIZE;
        uintptr_t there = 0;
        if (r.ptr(at, &there) && there == field) {
            return at + TARGET_RESULT;
        }
    }
    return 0;
}

bool read_values(game_reader& r, uintptr_t battle, uint32_t scale, unit_record* out)
{
    int32_t left[STATUSES];
    uint8_t foe = 0;
    if (!r.u32(battle + sf::REC_HP, &out->hp) || !r.u32(battle + sf::REC_HP_MAX, &out->hp_max) ||
        !r.u16(battle + REC_MP, reinterpret_cast<uint16_t*>(&out->mp)) || !r.u16(battle + REC_MP_MAX, reinterpret_cast<uint16_t*>(&out->mp_max)) ||
        !r.u16(battle + REC_MIST, reinterpret_cast<uint16_t*>(&out->mist)) || !r.u32(battle + sf::REC_STATUS_TIMED, &out->timed) ||
        !r.u8(battle + sf::REC_LEVEL, &out->level) || !r.u32(battle + sf::REC_STATUS_LASTING, &out->lasting) || !r.read(battle + sf::REC_DURATIONS, left, sizeof(left)) ||
        !r.u8(battle + foe_facts::REC_IS_FOE, &foe) || (foe != 0 && !r.u32(battle + sf::REC_WEAKNESS, &out->affinity))) {
        return false;
    }
    for (uint32_t i = 0; i < STATUSES; ++i) {
        // 300 ticks a second, times the timing scale.
        const bool counts = (out->timed >> i & 1) != 0 && left[i] > 0;
        out->left_ms[i] = counts ? static_cast<uint32_t>(static_cast<uint64_t>(left[i]) * 10 / (3 * scale)) : 0;
    }
    return true;
}

}
