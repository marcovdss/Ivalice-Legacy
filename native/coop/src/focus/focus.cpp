#include "focus/focus.h"

#include <windows.h>

#include <string.h>

#include "online/online.h"
#include "patch/patch_engine.h"
#include "runtime/probe.h"

namespace ilc::focus {
namespace {

// FFXII_TZA.exe 1.0.4.0 VAs (sites.inc).
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t VT_STATE_WINDOW = 0x1CB3F50;      // VA: VTS::Phyre::ScreenStateWindow vtable
constexpr uint64_t VT_STATE_BORDERLESS = 0x1CB4000;  // VA: VTS::Phyre::ScreenStateBorderless vtable
constexpr uint32_t STATE_ACTIVE = 0x18;              // u8: the state's active byte
constexpr uint64_t WINDOW_HANDLE = 0x2EA5248;        // VA: the game window's HWND (written at WM_CREATE)
constexpr uint64_t XI_FOCUSED_PATH = 0x7A223C;       // VA: XInput focused path: focus flag 0x2EA5213 = 1, then the real packet interpreted
constexpr uint64_t XI_VIBRATION_SENT = 0x7A2229;     // VA: after the call FP-05 sits on
constexpr uint64_t XI_GET_STATE = 0x8C2AB0;          // VA: the import slot of XInputGetState
constexpr uint64_t DI_PAD_FINALIZE = 0x7A1C9F;       // VA: mov rcx,rbx; call the shared finalizer (pad update)
constexpr uint32_t XI_STATE_AT_GATE = 0x28;          // XINPUT_STATE on the stack at IN-06: packet number, then 12 bytes of pad
constexpr uint32_t XI_INDEX = 0x458;                 // the pad object's XInput slot
constexpr uint32_t DI_PAD_BLOCK = 0x414;             // the device platform block, through +0x44E
constexpr uint32_t DI_PAD_BLOCK_SIZE = 0x3B;
constexpr uint64_t DI_MOUSE_FINALIZE = 0x7A1A1E;     // VA: mov rcx,rbx; call the shared finalizer (mouse update)
constexpr uint32_t DI_MOUSE_STATE = 0x1E8;           // deltas and buttons, through +0x1F6
constexpr uint32_t DI_MOUSE_STATE_SIZE = 15;
constexpr uint64_t ZERO_FLAG = 0x40;                 // NOTADDR: RFLAGS.ZF

constexpr uint64_t game(uint64_t va)
{
    return patch::IMAGE_BASE + (va - PINNED_BASE);
}

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (same_id(patch::SITES[row].id, id)) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr int32_t ROW_FP01 = find_row("FP-01");
constexpr int32_t ROW_FP03 = find_row("FP-03");
constexpr int32_t ROW_FP04 = find_row("FP-04");
constexpr int32_t ROW_IN06 = find_row("IN-06");
constexpr int32_t ROW_FP05 = find_row("FP-05");
constexpr bool core_patch(int32_t row)
{
    return row >= 0 && patch::SITES[row].policy == ILC_SITE_POLICY_PATCH &&
           patch::SITES[row].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[row].kind == ILC_SITE_KIND_DETOUR;
}
static_assert(core_patch(ROW_FP01) && core_patch(ROW_FP03) && core_patch(ROW_FP04) && core_patch(ROW_IN06),
              "the background rows are CORE detours: they act on the player's setting alone");
static_assert(ROW_FP05 >= 0 && patch::SITES[ROW_FP05].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[ROW_FP05].subsystem == ILC_SITE_SUBSYS_CORE && patch::SITES[ROW_FP05].kind == ILC_SITE_KIND_CALL &&
                  (patch::SITES[ROW_FP05].flags & ILC_SITE_FLAG_OPTIONAL) != 0,
              "FP-05 is an optional CORE call site");

// Off until the saved setting is read: the CORE rows act from the first armed loop.
volatile uint32_t g_keep_running = 0;   // co-op thread writes, game threads read
volatile uint32_t g_neutral_ready = 0;  // attach() decides
volatile int32_t g_foreground = -1;     // host tests only
volatile int32_t g_own_pad = -1;        // written once at the start
counters g_counters;

void count(volatile uint64_t& c)
{
    __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED);
}

template <typename T>
bool read_game(uint64_t address, T* out)
{
    return ilc::read_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

bool write_game(uint64_t address, const void* data, size_t n)
{
    return store_game(reinterpret_cast<void*>(address), data, n);
}

bool hooked(int32_t row)
{
    return row >= 0 && patch::trampoline(static_cast<uint32_t>(row)) != nullptr;
}

struct xinput_state {
    uint32_t packet;
    uint8_t pad[12];
};

// The game's first pad object reads this copy's controller, the other three find nothing.
void give_own_pad(patch::ctx* c, uint32_t slot)
{
    using get_state = DWORD(WINAPI*)(DWORD, xinput_state*);
    uint32_t index = 0;
    uint64_t import = 0;
    xinput_state state = {};
    if (!read_game(c->rbx + XI_INDEX, &index) || !read_game(game(XI_GET_STATE), &import) || import == 0) {
        count(g_counters.probe_failed);
        return;
    }
    if (index == 0 && slot == 0) {
        return;
    }
    const DWORD result = index == 0 ? reinterpret_cast<get_state>(import)(slot, &state) : ERROR_DEVICE_NOT_CONNECTED;
    if (!write_game(c->rsp + XI_STATE_AT_GATE, &state, sizeof(state))) {
        count(g_counters.probe_failed);
        return;
    }
    c->rdi = result;
}

}

void configure_from_settings(const ilc_settings& s)
{
    // Generation 0 is the native defaults record: it never turns the setting on.
    const bool on = s.header.generation != 0 && s.keep_running != 0;
    __atomic_store_n(&g_keep_running, on ? 1u : 0u, __ATOMIC_RELEASE);
}

bool keep_running()
{
    return __atomic_load_n(&g_keep_running, __ATOMIC_ACQUIRE) != 0;
}

bool neutral_ready()
{
    return __atomic_load_n(&g_neutral_ready, __ATOMIC_ACQUIRE) != 0;
}

// Unreadable, or no window yet (HWND 0), counts as focused.
bool window_focused()
{
    const int32_t forced = __atomic_load_n(&g_foreground, __ATOMIC_RELAXED);
    if (forced >= 0) {
        return forced == 1;
    }
    uint64_t hwnd = 0;
    if (!read_game(game(WINDOW_HANDLE), &hwnd) || hwnd == 0) {
        return true;
    }
    return reinterpret_cast<uint64_t>(GetForegroundWindow()) == hwnd;
}

bool running_unfocused()
{
    return keep_running() && !window_focused();
}

int32_t own_pad()
{
    return neutral_ready() ? __atomic_load_n(&g_own_pad, __ATOMIC_ACQUIRE) : -1;
}

bool other_copy_in_front()
{
    const int32_t forced = __atomic_load_n(&g_foreground, __ATOMIC_RELAXED);
    uint64_t hwnd = 0;
    if (own_pad() >= 0 || !running_unfocused()) {
        return false;
    }
    if (forced >= 0 || !read_game(game(WINDOW_HANDLE), &hwnd)) {
        return forced == 2;
    }
    wchar_t own[64] = {};
    wchar_t front[64] = {};
    const int n = GetClassNameW(reinterpret_cast<HWND>(hwnd), own, 64);
    return n > 0 && GetClassNameW(GetForegroundWindow(), front, 64) == n && memcmp(own, front, static_cast<size_t>(n) * sizeof(wchar_t)) == 0;
}

// FP-01, entry 0x7A4150: rcx = the current screen state, dl = its active byte.
int32_t fp01(patch::ctx* c, uint32_t epoch)
{
    (void)epoch;
    // Menus have a loop of their own that never reaches UT-01; this hook runs there too.
    online::step(online::MAIN_LOOP);
    if (!keep_running() || !neutral_ready()) {
        count(g_counters.declined);
        return patch::RUN_ORIGINAL;
    }
    uint64_t vtable = 0;
    if (!read_game(c->rcx, &vtable)) {
        count(g_counters.probe_failed);
        return patch::RUN_ORIGINAL;
    }
    if (vtable != game(VT_STATE_WINDOW) && vtable != game(VT_STATE_BORDERLESS)) {
        count(g_counters.passed);  // exclusive fullscreen and its transitions keep the stock pause
        return patch::RUN_ORIGINAL;
    }
    // dl = 1 keeps the app active. The state byte is forced to 1 only while focused, so the first loop FP-01 skips
    // passes 0 and the stock pause starts. WA_ACTIVE never sets it back to 1 after an alt-tab.
    if (window_focused()) {
        const uint8_t one = 1;
        if (!write_game(c->rcx + STATE_ACTIVE, &one, 1)) {
            count(g_counters.probe_failed);
            return patch::RUN_ORIGINAL;
        }
    }
    c->rdx = (c->rdx & ~uint64_t{0xFF}) | 1u;
    count(g_counters.forced);
    return patch::RUN_ORIGINAL;
}

// IN-06, XInput focus gate 0x7A2236 (jne, ZF clear = another window has the foreground). Stock, 0x7A2410 only clears
// the focus flag so the last pad stays latched; with the setting on, take 0x7A223C, with a pad at rest for another copy.
int32_t in06(patch::ctx* c, uint32_t epoch)
{
    (void)epoch;
    const int32_t own = own_pad();
    if (own >= 0) {
        give_own_pad(c, static_cast<uint32_t>(own));
    }
    if ((c->rflags & ZERO_FLAG) != 0 || !keep_running()) {
        return patch::RUN_ORIGINAL;  // focused, or the setting off: stock
    }
    uint32_t packet = 0;
    if (static_cast<uint32_t>(c->rdi) == 0 && other_copy_in_front() && read_game(c->rsp + XI_STATE_AT_GATE, &packet)) {
        const uint32_t rest[4] = {packet ^ 0x80000000u, 0, 0, 0};   // NOTADDR: a number of its own, so the game reads it once
        write_game(c->rsp + XI_STATE_AT_GATE, rest, sizeof(rest));
    }
    count(g_counters.xinput);
    c->resume = game(XI_FOCUSED_PATH);
    return patch::RESUME;
}

// FP-03, DirectInput pad update 0x7A1AAA (cmp eax, DIERR_INPUTLOST after failed Poll and Acquire); rbx = device.
int32_t fp03(patch::ctx* c, uint32_t epoch)
{
    (void)epoch;
    if (!keep_running() || window_focused()) {
        return patch::RUN_ORIGINAL;
    }
    const uint8_t neutral[DI_PAD_BLOCK_SIZE] = {};
    if (!write_game(c->rbx + DI_PAD_BLOCK, neutral, sizeof(neutral))) {
        count(g_counters.probe_failed);
        return patch::RUN_ORIGINAL;
    }
    count(g_counters.dinput_pad);
    c->resume = game(DI_PAD_FINALIZE);
    return patch::RESUME;
}

// FP-04, DirectInput mouse update 0x7A17E9 (right after GetDeviceState failed); rbx = device.
int32_t fp04(patch::ctx* c, uint32_t epoch)
{
    (void)epoch;
    if (!keep_running() || window_focused()) {
        return patch::RUN_ORIGINAL;
    }
    const uint8_t neutral[DI_MOUSE_STATE_SIZE] = {};
    if (!write_game(c->rbx + DI_MOUSE_STATE, neutral, sizeof(neutral))) {
        count(g_counters.probe_failed);
        return patch::RUN_ORIGINAL;
    }
    count(g_counters.dinput_mouse);
    c->resume = game(DI_MOUSE_FINALIZE);
    return patch::RESUME;
}

// FP-05, the call of XInputSetState at 0x7A2224: ecx = the pad object's number. The caller drops the result.
int32_t fp05(patch::ctx* c, uint32_t epoch)
{
    (void)epoch;
    const int32_t own = own_pad();
    // The other copy's pads: even a stop would end its vibration, and one is sent at every poll.
    if (own >= 0 ? static_cast<uint32_t>(c->rcx) != 0 : other_copy_in_front()) {
        c->resume = game(XI_VIBRATION_SENT);
        return patch::RESUME;
    }
    if (own >= 0) {
        c->rcx = static_cast<uint32_t>(own);
    }
    return patch::RUN_ORIGINAL;
}

bool attach()
{
    const struct {
        int32_t row;
        patch::handler_fn fn;
    } hooks[] = {{ROW_IN06, in06}, {ROW_FP01, fp01}, {ROW_FP03, fp03}, {ROW_FP04, fp04}, {ROW_FP05, fp05}};
    bool ok = true;
    for (const auto& h : hooks) {
        ok = patch::set_handler(static_cast<uint32_t>(h.row), h.fn) && ok;
    }
    // A held stick would keep driving P1 in the background.
    __atomic_store_n(&g_neutral_ready, ok && hooked(ROW_IN06) ? 1u : 0u, __ATOMIC_RELEASE);
    for (const auto& h : hooks) {
        ok = patch::set_site_armed(static_cast<uint32_t>(h.row), ok) && ok;
    }
    if (!ok) {
        __atomic_store_n(&g_neutral_ready, 0u, __ATOMIC_RELEASE);
        for (const auto& h : hooks) {
            patch::set_site_armed(static_cast<uint32_t>(h.row), false);
        }
    }
    return ok;
}

void read_own_pad(const wchar_t* x64_dir)
{
    static const wchar_t NAME[] = L"\\scripts\\config\\IvaliceLegacy\\controller.txt";
    constexpr size_t CAP = 600;
    wchar_t path[CAP];
    const size_t n = x64_dir != nullptr ? wcslen(x64_dir) : 0;
    if (n == 0 || n + sizeof(NAME) / sizeof(wchar_t) > CAP) {
        return;
    }
    memcpy(path, x64_dir, n * sizeof(wchar_t));
    memcpy(path + n, NAME, sizeof(NAME));
    const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    char first = 0;
    DWORD got = 0;
    if (ReadFile(file, &first, 1, &got, nullptr) != 0 && got == 1 && first >= '1' && first <= '4') {
        __atomic_store_n(&g_own_pad, first - '1', __ATOMIC_RELEASE);
    }
    CloseHandle(file);
}

const counters* stats()
{
    return &g_counters;
}

status_view status()
{
    status_view v = {};
    v.keep_running = keep_running() ? 1 : 0;
    v.fp01_armed = hooked(ROW_FP01) ? 1 : 0;
    v.in06_armed = hooked(ROW_IN06) ? 1 : 0;
    v.fp03_armed = hooked(ROW_FP03) ? 1 : 0;
    v.fp04_armed = hooked(ROW_FP04) ? 1 : 0;
    return v;
}

void test_set_keep_running(bool on)
{
    __atomic_store_n(&g_keep_running, on ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_set_foreground(int32_t forced)
{
    __atomic_store_n(&g_foreground, forced < 0 ? -1 : forced, __ATOMIC_RELAXED);
}

void test_set_neutral_ready(bool ready)
{
    __atomic_store_n(&g_neutral_ready, ready ? 1u : 0u, __ATOMIC_RELEASE);
}

void test_set_own_pad(int32_t slot)
{
    __atomic_store_n(&g_own_pad, slot, __ATOMIC_RELEASE);
}

void test_reset()
{
    test_set_own_pad(-1);
    memset(const_cast<counters*>(&g_counters), 0, sizeof(g_counters));
    __atomic_store_n(&g_keep_running, 1u, __ATOMIC_RELEASE);
    __atomic_store_n(&g_foreground, -1, __ATOMIC_RELAXED);
}

}
