// See title_art.h. The painting's file: "ILTA", version, width, height, x, y, width on the canvas, CRC-32, then RGBA rows.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "title/title_art.h"

#include <string.h>

#include "overlay/bdpk.h"
#include "overlay/map_reader.h"

namespace ilc::title::art {
namespace {

namespace mr = overlay::map_reader;

constexpr wchar_t PAINTING[] = L"\\scripts\\config\\IvaliceLegacy\\title\\title.ilta";
constexpr wchar_t ARCHIVE[] = L"\\..\\FFXII_TZA.vbf";
constexpr char LOGO[] = "ps2data/effect_finish/us/event/q0075.efx";
constexpr uint32_t PATH_CHARS = 640;
constexpr uint32_t EDGE_MAX = 4096;
constexpr uint32_t GAP = 16;          // keeps the smaller levels of one picture out of the other
constexpr uint32_t STACK_BYTES = 256u << 10;

struct header {
    char magic[4];
    uint32_t version, w, h;
    float x, y, width;
    uint32_t crc;
};
static_assert(sizeof(header) == 32);

// The effect file: a 16-byte head, then the first picture's record. Alpha 128 is opaque.
constexpr uint32_t RECORD_AT = 0x10;
constexpr uint32_t RECORD_SIZES = 0x14;   // u16 width, height
constexpr uint32_t RECORD_BYTES = 0x20;
constexpr uint32_t LOGO_W = 1920;
constexpr uint32_t LOGO_H = 1080;
constexpr uint32_t LOGO_ROWS = 588;       // the subtitle is below

wchar_t g_painting[PATH_CHARS];
wchar_t g_archive[PATH_CHARS];
sheet g_sheet;
mr::index g_index = {};   // worker only
volatile uint32_t g_state = READING;
volatile uint32_t g_ms = 0;

uint8_t* take(size_t n)
{
    return static_cast<uint8_t*>(VirtualAlloc(nullptr, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
}

void give(void* p)
{
    if (p != nullptr) {
        VirtualFree(p, 0, MEM_RELEASE);
    }
}

bool finite_in(float v, float lo, float hi)
{
    return v >= lo && v <= hi;   // false for a NaN
}

const uint8_t* pixels_of(const uint8_t* file, uint32_t size, header* out)
{
    if (size < sizeof(header)) {
        return nullptr;
    }
    memcpy(out, file, sizeof(header));
    if (memcmp(out->magic, "ILTA", 4) != 0 || out->version != 1 || out->w < 16 || out->h < 16 || out->w > EDGE_MAX ||
        out->h > EDGE_MAX || size != sizeof(header) + out->w * out->h * 4 || !finite_in(out->x, -4000.0f, 4000.0f) ||
        !finite_in(out->y, -4000.0f, 4000.0f) || !finite_in(out->width, 100.0f, 8000.0f)) {
        return nullptr;
    }
    const uint8_t* const pixels = file + sizeof(header);
    return overlay::bdpk::crc32(pixels, out->w * out->h * 4, 0) == out->crc ? pixels : nullptr;
}

uint8_t* read_file(const wchar_t* path, uint32_t* size)
{
    const HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return nullptr;
    }
    LARGE_INTEGER n = {};
    uint8_t* out = nullptr;
    if (GetFileSizeEx(file, &n) && n.QuadPart > 0 && n.QuadPart <= static_cast<LONGLONG>(sizeof(header) + EDGE_MAX * EDGE_MAX * 4)) {
        out = take(static_cast<size_t>(n.QuadPart));
        DWORD got = 0;
        if (out != nullptr && (!ReadFile(file, out, static_cast<DWORD>(n.QuadPart), &got, nullptr) || got != n.QuadPart)) {
            give(out);
            out = nullptr;
        }
        *size = got;
    }
    CloseHandle(file);
    return out;
}

// The logo's whole picture, or null.
uint8_t* read_logo(const wchar_t* path)
{
    constexpr uint32_t BYTES = LOGO_W * LOGO_H * 4;
    mr::arena mem = {};
    mr::archive ar = {};
    uint8_t* out = nullptr;
    if (!mr::arena_init(mem, 64u << 20)) {
        return nullptr;
    }
    if (mr::open(ar, mem, g_index, path, nullptr, nullptr) == mr::RD_OK) {
        mr::entry e = {};
        uint8_t head[RECORD_AT + RECORD_BYTES];
        uint16_t size[2];
        if (mr::has(ar, LOGO, sizeof(LOGO) - 1, &e) && e.size >= sizeof(head) + BYTES &&
            mr::read(ar, e, 0, sizeof(head), head) == mr::RD_OK) {
            memcpy(size, head + RECORD_AT + RECORD_SIZES, sizeof(size));
            if (size[0] == LOGO_W && size[1] == LOGO_H) {
                out = take(BYTES);
                if (out != nullptr && mr::read(ar, e, sizeof(head), BYTES, out) != mr::RD_OK) {
                    give(out);
                    out = nullptr;
                }
            }
        }
    }
    mr::close(ar);
    mr::index_free(g_index);
    mr::arena_fini(mem);
    return out;
}

bool logo_box(const uint8_t* rgba, part* box)
{
    uint32_t x0 = LOGO_W, y0 = LOGO_ROWS, x1 = 0, y1 = 0;
    for (uint32_t y = 0; y < LOGO_ROWS; ++y) {
        for (uint32_t x = 0; x < LOGO_W; ++x) {
            if (rgba[(y * LOGO_W + x) * 4 + 3] != 0) {
                x0 = x < x0 ? x : x0;
                x1 = x + 1 > x1 ? x + 1 : x1;
                y0 = y < y0 ? y : y0;
                y1 = y + 1;
            }
        }
    }
    *box = {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    return box->w >= 64 && box->h >= 16;
}

void halve(const uint8_t* from, uint32_t w, uint32_t h, uint8_t* to)
{
    for (uint32_t y = 0; y < h / 2; ++y) {
        const uint8_t* a = from + y * 2 * w * 4;
        const uint8_t* b = a + w * 4;
        for (uint32_t x = 0; x < w / 2; ++x, a += 8, b += 8) {
            for (uint32_t c = 0; c < 4; ++c) {
                *to++ = static_cast<uint8_t>((a[c] + a[c + 4] + b[c] + b[c + 4] + 2) / 4);
            }
        }
    }
}

uint32_t round_up(uint32_t v)
{
    constexpr uint32_t step = 1u << (LEVELS - 1);
    return (v + step - 1) / step * step;
}

uint32_t make_sheet(const header& h, const uint8_t* painting, const uint8_t* logo)
{
    part box;
    if (!logo_box(logo, &box)) {
        return NO_LOGO;
    }
    sheet s = {};
    s.painting = {0, 0, h.w, h.h};
    s.logo = {GAP, h.h + GAP, box.w, box.h};
    s.w = round_up(h.w > box.w + 2 * GAP ? h.w : box.w + 2 * GAP);
    s.h = round_up(h.h + box.h + 2 * GAP);
    s.x = h.x;
    s.y = h.y;
    s.width = h.width;
    size_t bytes = 0;
    for (uint32_t k = 0; k < LEVELS; ++k) {
        bytes += static_cast<size_t>(s.w >> k) * (s.h >> k) * 4;
    }
    uint8_t* at = take(bytes);
    if (at == nullptr) {
        return NO_MEMORY;
    }
    for (uint32_t y = 0; y < h.h; ++y) {
        memcpy(at + static_cast<size_t>(y) * s.w * 4, painting + static_cast<size_t>(y) * h.w * 4, h.w * 4);
    }
    for (uint32_t y = 0; y < box.h; ++y) {
        const uint8_t* from = logo + static_cast<size_t>((box.y + y) * LOGO_W + box.x) * 4;
        uint8_t* to = at + (static_cast<size_t>(s.logo.y + y) * s.w + s.logo.x) * 4;
        for (uint32_t x = 0; x < box.w; ++x, from += 4, to += 4) {
            const uint32_t a = from[3] >= 128 ? 255u : from[3] * 2u;
            to[0] = static_cast<uint8_t>(from[0] * a / 255);
            to[1] = static_cast<uint8_t>(from[1] * a / 255);
            to[2] = static_cast<uint8_t>(from[2] * a / 255);
            to[3] = static_cast<uint8_t>(a);
        }
    }
    for (uint32_t k = 0; k < LEVELS; ++k) {
        s.level[k] = at;
        at += static_cast<size_t>(s.w >> k) * (s.h >> k) * 4;
        if (k + 1 < LEVELS) {
            halve(s.level[k], s.w >> k, s.h >> k, at);
        }
    }
    g_sheet = s;
    return READY;
}

uint32_t load()
{
    uint32_t size = 0;
    uint8_t* const file = read_file(g_painting, &size);
    if (file == nullptr) {
        return NO_FILE;
    }
    header h;
    const uint8_t* const pixels = pixels_of(file, size, &h);
    uint8_t* const logo = pixels != nullptr ? read_logo(g_archive) : nullptr;
    const uint32_t result = pixels == nullptr ? BAD_FILE : logo == nullptr ? NO_LOGO : make_sheet(h, pixels, logo);
    give(logo);
    give(file);
    return result;
}

DWORD WINAPI worker(void*)
{
    const ULONGLONG from = GetTickCount64();
    const uint32_t result = load();
    g_ms = static_cast<uint32_t>(GetTickCount64() - from);
    __atomic_store_n(&g_state, result, __ATOMIC_RELEASE);
    return 0;
}

bool join(wchar_t (&out)[PATH_CHARS], const wchar_t* dir, const wchar_t* tail)
{
    const size_t n = wcslen(dir);
    const size_t t = wcslen(tail) + 1;
    if (n == 0 || n + t > PATH_CHARS) {
        return false;
    }
    memcpy(out, dir, n * sizeof(wchar_t));
    memcpy(out + n, tail, t * sizeof(wchar_t));
    return true;
}

}

void attach(const wchar_t* x64_dir)
{
    if (x64_dir == nullptr || !join(g_painting, x64_dir, PAINTING) || !join(g_archive, x64_dir, ARCHIVE)) {
        __atomic_store_n(&g_state, NO_FILE, __ATOMIC_RELEASE);
        return;
    }
    const HANDLE thread = CreateThread(nullptr, STACK_BYTES, worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == nullptr) {
        __atomic_store_n(&g_state, NO_THREAD, __ATOMIC_RELEASE);
        return;
    }
    SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
    CloseHandle(thread);
}

const sheet* ready()
{
    return __atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == READY ? &g_sheet : nullptr;
}

uint32_t state()
{
    return __atomic_load_n(&g_state, __ATOMIC_ACQUIRE);
}

uint32_t took_ms()
{
    return g_ms;
}

bool test_load(const wchar_t* painting, const wchar_t* archive)
{
    if (!join(g_painting, painting, L"") || !join(g_archive, archive, L"")) {
        return false;
    }
    worker(nullptr);
    return ready() != nullptr;
}

bool test_read(const uint8_t* file, uint32_t size)
{
    header h;
    return pixels_of(file, size, &h) != nullptr;
}

}
