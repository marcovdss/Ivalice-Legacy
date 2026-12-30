#include "online/clipboard.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "online/online.h"

namespace ilc::online::clipboard {
namespace {

volatile uint32_t g_outcome = IDLE;
party_code g_code;   // the worker's while RUNNING, else the caller's
bool g_pasting = false;

bool open(HWND owner)
{
    for (uint32_t i = 0; i < TRIES; ++i) {
        if (OpenClipboard(owner)) {
            return true;
        }
        Sleep(TRY_EVERY_MS);
    }
    return false;
}

outcome put()
{
    // Windows refuses new data from a clipboard without an owner window.
    const HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (owner == nullptr || !open(owner)) {
        DestroyWindow(owner);
        return HELD;
    }
    const HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, sizeof(g_code.text) * sizeof(wchar_t));
    wchar_t* const to = data != nullptr ? static_cast<wchar_t*>(GlobalLock(data)) : nullptr;
    bool done = false;
    if (to != nullptr) {
        for (size_t i = 0; i < sizeof(g_code.text); ++i) {
            to[i] = static_cast<wchar_t>(g_code.text[i]);
        }
        GlobalUnlock(data);
        done = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, data) != nullptr;
    }
    if (!done && data != nullptr) {
        GlobalFree(data);
    }
    CloseClipboard();
    DestroyWindow(owner);
    return done ? DONE : HELD;
}

outcome get()
{
    if (!open(nullptr)) {
        return HELD;
    }
    bool good = false;
    const HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data != nullptr) {
        const wchar_t* const text = static_cast<const wchar_t*>(GlobalLock(data));
        if (text != nullptr) {
            const size_t room = GlobalSize(data) / sizeof(wchar_t);
            size_t n = 0;
            while (n < room && text[n] != L'\0') {
                ++n;
            }
            good = read_code(text, n, &g_code);
            GlobalUnlock(data);
        }
    }
    CloseClipboard();
    return good ? DONE : NOT_A_CODE;
}

DWORD WINAPI worker(void*)
{
    const outcome end = g_pasting ? get() : put();
    if (!g_pasting) {
        wipe(&g_code, sizeof(g_code));
    }
    __atomic_store_n(&g_outcome, static_cast<uint32_t>(end), __ATOMIC_RELEASE);
    return 0;
}

bool begin(const party_code* code)
{
    if (busy()) {
        return false;
    }
    g_pasting = code == nullptr;
    if (code != nullptr) {
        g_code = *code;
    }
    __atomic_store_n(&g_outcome, static_cast<uint32_t>(RUNNING), __ATOMIC_RELEASE);
    const HANDLE thread = CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
    if (thread == nullptr) {
        wipe(&g_code, sizeof(g_code));
        __atomic_store_n(&g_outcome, static_cast<uint32_t>(IDLE), __ATOMIC_RELEASE);
        return false;
    }
    CloseHandle(thread);
    return true;
}

}

bool copy(const party_code& code)
{
    return begin(&code);
}

bool paste()
{
    return begin(nullptr);
}

outcome finish(party_code* out)
{
    const outcome now = static_cast<outcome>(__atomic_load_n(&g_outcome, __ATOMIC_ACQUIRE));
    if (now == IDLE || now == RUNNING) {
        return now;
    }
    if (now == DONE && g_pasting) {
        *out = g_code;
    }
    wipe(&g_code, sizeof(g_code));
    __atomic_store_n(&g_outcome, static_cast<uint32_t>(IDLE), __ATOMIC_RELEASE);
    return now;
}

bool busy()
{
    return __atomic_load_n(&g_outcome, __ATOMIC_ACQUIRE) != IDLE;
}

}
