#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "runtime/guard.h"

#include <string.h>

#include "runtime/probe.h"

extern "C" {
// frame: RSP of the guard frame after the prolog, read by the handler.
int ilc_guard_call_raw(void (*f)(void*), void* arg, volatile uint64_t* frame);
extern const char ilc_guard_recover[];
}

// EAX 0 = f returned, 1 = resumed at ilc_guard_recover. Entry RSP = 8 mod 16: eight pushes then 0xC8 bytes, so the call
// is made at RSP = 0 mod 16 with shadow space; XMM6-15 at +0x20..+0xBF. The handler sets RSP = *frame and RIP =
// ilc_guard_recover, so the epilogue restores exactly what the prolog saved.
asm(".text\n"
    ".p2align 4\n"
    ".globl ilc_guard_call_raw\n"
    ".def ilc_guard_call_raw; .scl 2; .type 32; .endef\n"
    ".seh_proc ilc_guard_call_raw\n"
    "ilc_guard_call_raw:\n"
    "    pushq %rbp\n"
    "    .seh_pushreg %rbp\n"
    "    pushq %rbx\n"
    "    .seh_pushreg %rbx\n"
    "    pushq %rsi\n"
    "    .seh_pushreg %rsi\n"
    "    pushq %rdi\n"
    "    .seh_pushreg %rdi\n"
    "    pushq %r12\n"
    "    .seh_pushreg %r12\n"
    "    pushq %r13\n"
    "    .seh_pushreg %r13\n"
    "    pushq %r14\n"
    "    .seh_pushreg %r14\n"
    "    pushq %r15\n"
    "    .seh_pushreg %r15\n"
    "    subq $0xC8, %rsp\n"
    "    .seh_stackalloc 0xC8\n"
    "    movaps %xmm6, 0x20(%rsp)\n"
    "    .seh_savexmm %xmm6, 0x20\n"
    "    movaps %xmm7, 0x30(%rsp)\n"
    "    .seh_savexmm %xmm7, 0x30\n"
    "    movaps %xmm8, 0x40(%rsp)\n"
    "    .seh_savexmm %xmm8, 0x40\n"
    "    movaps %xmm9, 0x50(%rsp)\n"
    "    .seh_savexmm %xmm9, 0x50\n"
    "    movaps %xmm10, 0x60(%rsp)\n"
    "    .seh_savexmm %xmm10, 0x60\n"
    "    movaps %xmm11, 0x70(%rsp)\n"
    "    .seh_savexmm %xmm11, 0x70\n"
    "    movaps %xmm12, 0x80(%rsp)\n"
    "    .seh_savexmm %xmm12, 0x80\n"
    "    movaps %xmm13, 0x90(%rsp)\n"
    "    .seh_savexmm %xmm13, 0x90\n"
    "    movaps %xmm14, 0xA0(%rsp)\n"
    "    .seh_savexmm %xmm14, 0xA0\n"
    "    movaps %xmm15, 0xB0(%rsp)\n"
    "    .seh_savexmm %xmm15, 0xB0\n"
    "    .seh_endprologue\n"
    "    movq %rsp, (%r8)\n"
    "    movq %rcx, %rax\n"
    "    movq %rdx, %rcx\n"
    "    callq *%rax\n"
    "    xorl %eax, %eax\n"
    ".Lilc_guard_exit:\n"
    "    movaps 0x20(%rsp), %xmm6\n"
    "    movaps 0x30(%rsp), %xmm7\n"
    "    movaps 0x40(%rsp), %xmm8\n"
    "    movaps 0x50(%rsp), %xmm9\n"
    "    movaps 0x60(%rsp), %xmm10\n"
    "    movaps 0x70(%rsp), %xmm11\n"
    "    movaps 0x80(%rsp), %xmm12\n"
    "    movaps 0x90(%rsp), %xmm13\n"
    "    movaps 0xA0(%rsp), %xmm14\n"
    "    movaps 0xB0(%rsp), %xmm15\n"
    "    addq $0xC8, %rsp\n"
    "    popq %r15\n"
    "    popq %r14\n"
    "    popq %r13\n"
    "    popq %r12\n"
    "    popq %rdi\n"
    "    popq %rsi\n"
    "    popq %rbx\n"
    "    popq %rbp\n"
    "    ret\n"
    ".globl ilc_guard_recover\n"
    "ilc_guard_recover:\n"
    "    movl $1, %eax\n"
    "    jmp .Lilc_guard_exit\n"
    ".seh_endproc\n");

namespace ilc::guard {
namespace {

enum : long { NOT_INSTALLED = 0, INSTALLING = 1, INSTALLED = 2, FAILED = 3 };

long g_state = NOT_INSTALLED;
void* g_handler = nullptr;

// Slot 0: call(), any fault site. Slot 1: call_filtered(), slot 2: call_service(): faults in our module, the game image
// or the CRT only. Slot 3: call_picture(), any fault site.
struct slot {
    volatile uint32_t active;
    volatile uint64_t owner;    // TEB ClientId.UniqueThread
    volatile uint64_t frame;    // RSP of its guard frame
};
constexpr int32_t SLOTS = 4;
slot g_slots[SLOTS] = {};

struct range {
    uint64_t lo, hi;
};
range g_modules[3] = {};   // ours, the game image, ucrtbase.dll

volatile uint64_t g_faults = 0;
volatile uint32_t g_last_code = 0;
volatile uint64_t g_last_rip = 0;

// TEB gs:[0x48], without an import call.
uint64_t thread_id()
{
    uint64_t id;
    asm volatile("movq %%gs:0x48, %0" : "=r"(id));
    return id;
}

bool ours(DWORD code)
{
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case EXCEPTION_DATATYPE_MISALIGNMENT:
        return true;
    default:
        return false;
    }
}

bool in_modules(uint64_t rip)
{
    for (const range& r : g_modules) {
        if (rip >= r.lo && rip < r.hi) {
            return true;
        }
    }
    return false;
}

// [base, base + SizeOfImage), or empty.
range image_of(const void* base)
{
    const uint8_t* b = static_cast<const uint8_t*>(base);
    if (b == nullptr || b[0] != 'M' || b[1] != 'Z') {
        return range{};
    }
    uint32_t nt = 0;
    memcpy(&nt, b + 0x3C, 4);
    if (nt == 0 || nt > 0x1000 || memcmp(b + nt, "PE\0\0", 4) != 0) {
        return range{};
    }
    uint32_t size = 0;
    memcpy(&size, b + nt + 0x50, 4);   // OptionalHeader.SizeOfImage (PE32+)
    return range{reinterpret_cast<uint64_t>(b), reinterpret_cast<uint64_t>(b) + size};
}

// The last slot first: neither worker nests a slot 0 call.
slot* owned(uint64_t tid)
{
    for (int32_t k = SLOTS - 1; k >= 0; --k) {
        slot& s = g_slots[k];
        if (__atomic_load_n(&s.active, __ATOMIC_ACQUIRE) != 0 && __atomic_load_n(&s.owner, __ATOMIC_RELAXED) == tid) {
            return &s;
        }
    }
    return nullptr;
}

LONG CALLBACK guard_handler(EXCEPTION_POINTERS* info)
{
    if (!ours(info->ExceptionRecord->ExceptionCode)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    CONTEXT* c = info->ContextRecord;
    slot* s = owned(thread_id());
    if (s == nullptr || probe_fault_site(c->Rip)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (s != &g_slots[0] && s != &g_slots[3] && !in_modules(c->Rip)) {
        return EXCEPTION_CONTINUE_SEARCH;   // another module's own fault
    }
    const uint64_t frame = __atomic_load_n(&s->frame, __ATOMIC_RELAXED);
    if (frame == 0) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    g_last_code = info->ExceptionRecord->ExceptionCode;
    g_last_rip = c->Rip;
    __atomic_add_fetch(&g_faults, 1, __ATOMIC_RELAXED);
    // One shot: a fault in the recovery path is not ours. The slot stays taken until call_in() has cleared it.
    __atomic_store_n(&s->owner, 0ull, __ATOMIC_RELEASE);
    c->Rsp = frame;
    c->Rip = reinterpret_cast<DWORD64>(ilc_guard_recover);
    c->EFlags &= ~static_cast<DWORD>(0x400);  // DF clear, as the ABI requires at a function boundary
    return EXCEPTION_CONTINUE_EXECUTION;
}

struct handler_teardown {
    ~handler_teardown()
    {
        if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == INSTALLED && g_handler != nullptr) {
            RemoveVectoredExceptionHandler(g_handler);
            g_handler = nullptr;
            __atomic_store_n(&g_state, NOT_INSTALLED, __ATOMIC_RELEASE);
        }
    }
};

handler_teardown g_teardown;

}

bool attach()
{
    long expected = NOT_INSTALLED;
    if (__atomic_compare_exchange_n(&g_state, &expected, INSTALLING, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<const void*>(&guard_handler), &mbi, sizeof(mbi)) != 0) {
            g_modules[0] = image_of(mbi.AllocationBase);
        }
        g_modules[1] = image_of(GetModuleHandleW(nullptr));
        g_modules[2] = image_of(GetModuleHandleW(L"ucrtbase.dll"));
        void* handler = AddVectoredExceptionHandler(1, guard_handler);
        g_handler = handler;
        __atomic_store_n(&g_state, handler != nullptr ? INSTALLED : FAILED, __ATOMIC_RELEASE);
    }
    long state;
    while ((state = __atomic_load_n(&g_state, __ATOMIC_ACQUIRE)) == INSTALLING) {
        __builtin_ia32_pause();
    }
    return state == INSTALLED;
}

bool ready()
{
    return __atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == INSTALLED;
}

namespace {

int32_t call_in(slot& s, fn f, void* arg)
{
    if (!ready() || f == nullptr) {
        return NOT_READY;
    }
    uint32_t idle = 0;
    if (!__atomic_compare_exchange_n(&s.active, &idle, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        return BUSY;
    }
    __atomic_store_n(&s.owner, thread_id(), __ATOMIC_RELEASE);
    const int raw = ilc_guard_call_raw(f, arg, &s.frame);
    __atomic_store_n(&s.frame, 0ull, __ATOMIC_RELAXED);
    __atomic_store_n(&s.owner, 0ull, __ATOMIC_RELAXED);
    __atomic_store_n(&s.active, 0u, __ATOMIC_RELEASE);
    return raw == 0 ? RETURNED : FAULTED;
}

}

int32_t call(fn f, void* arg) { return call_in(g_slots[0], f, arg); }

int32_t call_filtered(fn f, void* arg) { return call_in(g_slots[1], f, arg); }

int32_t call_service(fn f, void* arg) { return call_in(g_slots[2], f, arg); }

int32_t call_picture(fn f, void* arg) { return call_in(g_slots[3], f, arg); }

bool test_filter_takes(uint64_t rip) { return in_modules(rip); }

fault_view last_fault()
{
    fault_view v = {};
    v.faults = __atomic_load_n(&g_faults, __ATOMIC_RELAXED);
    v.code = g_last_code;
    v.rip = g_last_rip;
    return v;
}

void test_reset()
{
    __atomic_store_n(&g_faults, 0ull, __ATOMIC_RELAXED);
    g_last_code = 0;
    g_last_rip = 0;
}

}
