// See save_lock.h.
#include "online/save_lock.h"

#include "online/save_facts.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"

namespace ilc::online {
namespace {

using patch::ctx;
namespace sf = save_facts;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr uint32_t find_row(const char* id)
{
    uint32_t r = 0;
    while (r < patch::SITE_COUNT && !same_id(patch::SITES[r].id, id)) {
        ++r;
    }
    return r;
}

constexpr bool fits(uint32_t row, uintptr_t va, bool call)
{
    return row < patch::SITE_COUNT && patch::SITES[row].policy == ILC_SITE_POLICY_PATCH &&
           patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && (patch::SITES[row].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
           patch::SITES[row].rva == va - sf::IMAGE_VA && patch::island::is_call_row(row) == call;
}

constexpr uint32_t GIVE = find_row("SV-01");
constexpr uint32_t WRITE = find_row("SV-02");
constexpr uint32_t DELETE_ = find_row("SV-03");
constexpr uint32_t AUTO = find_row("SV-04");
static_assert(fits(GIVE, sf::GIVE_DATA, true) && fits(WRITE, sf::WRITE_FILE, false) && fits(DELETE_, sf::DELETE_FILE, true) &&
                  fits(AUTO, sf::AUTOSAVE_TEST, true),
              "SV-01, SV-03 and SV-04 are optional CORE call rows, SV-02 an optional CORE MinHook row");

volatile uintptr_t g_base = sf::IMAGE_VA;
volatile uint32_t g_locked = 0;
exit_fn g_exit = nullptr;

uintptr_t at(uintptr_t va)
{
    return __atomic_load_n(&g_base, __ATOMIC_ACQUIRE) + (va - sf::IMAGE_VA);
}

bool locked()
{
    return __atomic_load_n(&g_locked, __ATOMIC_ACQUIRE) != 0;
}

// Locked: as if the callee had returned 0.
int32_t skip(ctx* c, uintptr_t call)
{
    if (!locked()) {
        return patch::RUN_ORIGINAL;
    }
    c->rax = 0;
    c->resume = at(call + sf::CALL_BYTES);
    return patch::RESUME;
}

int32_t on_give(ctx* c, uint32_t)
{
    if (locked()) {
        *reinterpret_cast<volatile uint32_t*>(at(sf::RESULT)) = static_cast<uint32_t>(c->r8);
    }
    return skip(c, sf::GIVE_DATA);
}

int32_t on_write(ctx* c, uint32_t)
{
    if (locked() && c->rcx != 0) {
        *reinterpret_cast<volatile uint32_t*>(c->rcx + sf::HANDLE_MODE) = sf::MODE_READ;
    }
    return patch::RUN_ORIGINAL;
}

int32_t on_delete(ctx* c, uint32_t)
{
    return skip(c, sf::DELETE_FILE);
}

int32_t on_autosave(ctx* c, uint32_t)
{
    if (g_exit != nullptr && !locked()) {
        g_exit(static_cast<uint32_t>(c->rcx));
    }
    return skip(c, sf::AUTOSAVE_TEST);
}

struct lock_row {
    uint32_t row;
    patch::handler_fn handler;
};
// The writer first: whatever comes after it can no longer reach a file.
constexpr lock_row ROWS[] = {{WRITE, on_write}, {GIVE, on_give}, {DELETE_, on_delete}, {AUTO, on_autosave}};

// Changed between the data step and the close step, a save would end half done.
bool file_task_runs()
{
    return *reinterpret_cast<const volatile uint32_t*>(at(sf::FILE_TASK)) != 0;
}

bool all_closed_to_files()
{
    return patch::row_open(WRITE) && patch::row_open(GIVE) && patch::row_open(DELETE_);
}

void open_up()
{
    for (const lock_row& r : ROWS) {
        patch::set_site_armed(r.row, r.row == AUTO && g_exit != nullptr);
    }
    __atomic_store_n(&g_locked, 0u, __ATOMIC_RELEASE);
}

}

void save_lock_attach(uintptr_t image_base)
{
    __atomic_store_n(&g_base, image_base, __ATOMIC_RELEASE);
    for (const lock_row& r : ROWS) {
        patch::set_site_armed(r.row, false);
        patch::set_pinned(r.row, true);
        patch::set_handler(r.row, r.handler);
    }
}

void watch_exits(exit_fn seen)
{
    if (g_exit != seen) {
        g_exit = seen;
        patch::set_site_armed(AUTO, seen != nullptr || locked());
    }
}

void test_exit(uint32_t location)
{
    ctx c = {};
    c.rcx = location;
    on_autosave(&c, 0);
}

bool save_lock()
{
    if (file_task_runs()) {
        return save_locked();
    }
    __atomic_store_n(&g_locked, 1u, __ATOMIC_RELEASE);
    for (const lock_row& r : ROWS) {
        patch::set_site_armed(r.row, true);
    }
    if (!all_closed_to_files()) {
        open_up();
        return false;
    }
    return true;
}

bool save_unlock()
{
    if (file_task_runs()) {
        return !locked();
    }
    open_up();
    return true;
}

bool save_locked()
{
    return locked() && all_closed_to_files();
}

}
