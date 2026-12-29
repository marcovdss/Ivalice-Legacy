#include "skills/use_skill.h"

#include "bridge/bridge_internal.h"
#include "menu/menu_facts.h"
#include "patch/patch_engine.h"
#include "session/reader.h"
#include "session/session.h"
#include "session/world.h"
#include "skills/skills.h"
#include "skills/skills_facts.h"
#include "submit/submit.h"
#include "submit/submit_detail.h"
#include "submit/submit_facts.h"
#include "targets/live.h"
#include "wait/wait_facts.h"

namespace ilc::skills {
namespace {

using session::game_reader;
using session::session_record;

enum order_state : uint32_t { ORDER_FREE = 0, ORDER_CLAIMED = 1, ORDER_QUEUED = 2 };

// Claimed and filled by the caller of post_use, freed by the co-op thread.
struct order {
    volatile uint32_t state;
    uint32_t request_id;
    uint32_t ticket;
    uint64_t enqueued_ms;
};

order g_order[USE_MEMBERS];
volatile uint32_t g_registered = 0;

int32_t refuse(uint32_t code, uint32_t admission = 0)
{
    return USE_REJECT - static_cast<int32_t>(code | admission << 8);
}

bool field_of_job(const gtq::job& j, session_record* rec)
{
    return session::read(rec) && rec->head.epoch == j.epoch && rec->head.generation == j.generation &&
           (rec->head.flags & session::GATE_WORLD) != 0 &&
           (rec->phase == session::PHASE_FIELD || rec->phase == session::PHASE_MENU);
}

// The game stores an order during a pause and carries it out much later. P1's battle menu is no pause by itself.
bool standing_still(game_reader& r, const session_record& rec)
{
    uint32_t held = 0;
    return rec.reason == session::WR_MENU || rec.reason == session::WR_MODAL ||
           !r.u32(r.global(wait::facts::REASONS_HELD), &held) || (held & (1u << wait::facts::REASON_WAIT)) != 0;
}

}

bool class_skill(game_reader& r, uint16_t action)
{
    namespace mf = menu::facts;
    uint64_t resource = 0;
    uintptr_t header = 0;
    uint32_t count = 0;
    uint32_t rows = 0;
    uint16_t stride = 0;
    uint32_t flags = 0;
    uint8_t kind = 0;
    if (!r.u64(r.global(mf::RESOURCE_BASE_PTR), &resource) || resource != 0 ||
        !r.ptr(r.global(mf::ACTION_TABLE_PTR), &header) || header == 0 || !r.u32(header + mf::TABLE_COUNT, &count) ||
        action >= count || !r.u16(header + mf::TABLE_STRIDE, &stride) || stride < mf::ACT_ROW_MIN ||
        !r.u32(header + mf::TABLE_ROWS, &rows) || rows == 0) {
        return false;
    }
    const uintptr_t row = static_cast<uint32_t>(rows + uint32_t{action} * stride);
    return r.u8(row + mf::ACT_KIND, &kind) && kind == mf::KIND_QUICKENING && r.u32(row + facts::ROW_FLAGS, &flags) &&
           (flags & facts::ROW_CINEMATIC) == 0;
}

int32_t op_use(const gtq::job& j)
{
    const uint32_t member = static_cast<uint16_t>(j.arg[0]);
    const uint16_t action = static_cast<uint16_t>(j.arg[0] >> 16);
    const uint32_t target = static_cast<uint32_t>(j.arg[0] >> 32);
    if (!submit::enabled() || !live() || member >= USE_MEMBERS) {
        return refuse(ILC_USE_NOT_LIVE);
    }
    session_record rec;
    if (!field_of_job(j, &rec)) {
        return refuse(ILC_USE_NO_FIELD);
    }
    game_reader r(submit::detail::base());
    if (standing_still(r, rec)) {
        return refuse(ILC_USE_NO_FIELD);
    }
    uintptr_t block = 0;
    uint32_t leader = 0;
    if (!r.ptr(r.global(session::facts::BATTLE_STATE_PTR), &block) || block == 0 ||
        !r.u32(block + session::facts::LEADER_MEMBER, &leader)) {
        return refuse(ILC_USE_NO_FIELD);
    }
    if (leader == member || (session::human_members(rec) & (1u << member)) != 0) {
        return refuse(ILC_USE_HUMAN);
    }
    const uintptr_t record = block + submit::facts::MEMBER_RECORDS + uintptr_t{member} * submit::facts::MEMBER_RECORD_SIZE;
    session::party_actors party;
    session::scan_party(r, &party);
    const session::party_actor* me = nullptr;
    for (const session::party_actor& a : party.slot) {
        uintptr_t bound = 0;
        if (a.actor != 0 && r.ptr(a.actor + session::facts::ACTOR_BATTLE, &bound) && bound == record) {
            me = &a;
        }
    }
    if (me == nullptr) {
        return refuse(ILC_USE_NOT_IN_PARTY);
    }
    if (session::actor_alive(r, me->actor) != session::T_YES) {
        return refuse(ILC_USE_DOWN);
    }
    uint32_t status = 0;
    if (!session::battle_status(r, record, &status) || (status & session::facts::ST_NO_COMMAND) != 0) {
        return refuse((status & session::facts::ST_STONE) != 0 ? ILC_USE_DOWN : ILC_USE_STATUS);
    }
    uint64_t flags = 0;
    uint16_t current = 0;
    uint8_t phase = 0;
    uint64_t command = 0;
    if (!r.u64(me->actor + facts::ACTOR_FLAGS, &flags) || !r.u64(me->actor + facts::ACTOR_COMMAND, &command) ||
        !r.u16(me->actor + session::facts::ACTOR_ACTION, &current) ||
        !r.u8(me->actor + session::facts::ACTOR_ACTION_STATE, &phase) || (flags & facts::ACTOR_ORDER_WAITS) != 0 ||
        (current <= facts::ACTION_LAST &&
         (phase >= facts::PHASE_EXECUTING || command == me->actor + facts::ACTOR_OWN_ORDER))) {
        return refuse(ILC_USE_ACTING);
    }
    if (!class_skill(r, action)) {
        return refuse(ILC_USE_NOT_A_SKILL);
    }
    for (const session::party_actor& a : party.slot) {
        if (a.actor != 0 && a.handle == target) {
            return refuse(ILC_USE_TARGET);
        }
    }
    if (targets::live_actor(r, target, true) == 0) {
        return refuse(ILC_USE_TARGET);
    }
    const submit::game_fns f = submit::detail::live_fns();
    if (f.available(static_cast<uint8_t>(member), action, 0) != 1) {
        return refuse(ILC_USE_NOT_OWNED);
    }
    const int32_t admission = f.admission(static_cast<uintptr_t>(me->actor), action);
    if (admission != 0) {
        return refuse(ILC_USE_ADMISSION, static_cast<uint32_t>(admission) & 0xFF);
    }
    return f.submit(me->handle, target, action, 0) < 0 ? refuse(ILC_USE_REFUSED) : OPR_SENT;
}

uint32_t use_outcome(int32_t result)
{
    if (result == OPR_SENT) {
        return ILC_USE_SENT;
    }
    if (result <= USE_REJECT) {
        return static_cast<uint32_t>(USE_REJECT - result);
    }
    switch (result) {
    case gtq::REJECT_STALE_EPOCH:
    case gtq::REJECT_STALE_GENERATION:
    case gtq::REJECT_NO_WORLD: return ILC_USE_NO_FIELD;
    case gtq::REJECT_EXPIRED: return ILC_USE_EXPIRED;
    case gtq::RESULT_LOST: return ILC_USE_UNKNOWN;
    default: return ILC_USE_NOT_LIVE;
    }
}

bool attach_use()
{
    const bool ok = submit::enabled() && gtq::register_op(OP_USE_SKILL, ILC_SITE_SUBSYS_CORE, op_use);
    __atomic_store_n(&g_registered, ok ? 1u : 0u, __ATOMIC_RELEASE);
    return ok;
}

int32_t post_use(uint32_t request_id, uint32_t member, uint16_t action, uint32_t target)
{
    session_record rec;
    if (__atomic_load_n(&g_registered, __ATOMIC_ACQUIRE) == 0 || member >= USE_MEMBERS || !live() || !session::read(&rec)) {
        return ILC_E_NOT_READY;
    }
    order& o = g_order[member];
    uint32_t expected = ORDER_FREE;
    if (!__atomic_compare_exchange_n(&o.state, &expected, uint32_t{ORDER_CLAIMED}, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        return ILC_E_BUSY;
    }
    const uint64_t args[gtq::ARG_COUNT] = {uint64_t{member} | uint64_t{action} << 16 | uint64_t{target} << 32, 0, 0, 0};
    o.request_id = request_id;
    o.enqueued_ms = patch::now_ms();
    const int32_t pushed = gtq::push(OP_USE_SKILL, 0xFF, rec.head.epoch, rec.head.generation, USE_TTL_MS, args, &o.ticket);
    __atomic_store_n(&o.state, uint32_t{pushed == gtq::PUSH_OK ? ORDER_QUEUED : ORDER_FREE}, __ATOMIC_RELEASE);
    return pushed == gtq::PUSH_OK ? 0 : pushed == gtq::PUSH_FULL ? ILC_E_BUSY : ILC_E_NOT_READY;
}

void use_step()
{
    for (order& o : g_order) {
        if (__atomic_load_n(&o.state, __ATOMIC_ACQUIRE) != ORDER_QUEUED) {
            continue;
        }
        const int32_t result = gtq::await_result(o.ticket, o.enqueued_ms, USE_TTL_MS, nullptr);
        if (result == gtq::RESULT_PENDING) {
            continue;
        }
        const uint32_t request_id = o.request_id;
        __atomic_store_n(&o.state, uint32_t{ORDER_FREE}, __ATOMIC_RELEASE);
        bridge_note_command_result(request_id, ILC_CMD_USE_SKILL, use_outcome(result));
    }
}

void test_reset_use()
{
    for (order& o : g_order) {
        __atomic_store_n(&o.state, uint32_t{ORDER_FREE}, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&g_registered, 0u, __ATOMIC_RELEASE);
}

}
