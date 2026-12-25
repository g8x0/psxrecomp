/*
 * psx_fiber.c — Win32-Fiber / POSIX-ucontext backends for psx_fiber.h, and a
 * small arm64 one for Android, whose C library has no ucontext switching.
 */
#include "psx_fiber.h"

#if defined(_WIN32)

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

psx_fiber_t psx_fiber_convert_thread(void)
{
    /* Attempt the conversion unconditionally and check the error code on
     * failure. The 0x1E00000000000000 TEB sentinel for "not yet a fiber"
     * is MSVC-internal and not guaranteed by MinGW's GetCurrentFiber()
     * implementation — reading it before ConvertThreadToFiber is called
     * can return an unspecified TEB value that isn't the sentinel, causing
     * the sentinel check to silently skip ConvertThreadToFiber, leaving
     * the thread as a non-fiber, and crashing the first SwitchToFiber. */
    void* fib = ConvertThreadToFiber(NULL);
    if (!fib && GetLastError() == ERROR_ALREADY_FIBER)
        fib = GetCurrentFiber();
    return (psx_fiber_t)fib;
}

psx_fiber_t psx_fiber_current(void)      { return (psx_fiber_t)GetCurrentFiber(); }

psx_fiber_t psx_fiber_create(size_t stack_size, psx_fiber_entry entry, void* arg)
{
    return (psx_fiber_t)CreateFiber((SIZE_T)stack_size,
                                    (LPFIBER_START_ROUTINE)entry, arg);
}

void psx_fiber_switch(psx_fiber_t target) { SwitchToFiber((LPVOID)target); }
void psx_fiber_destroy(psx_fiber_t fiber) { if (fiber) DeleteFiber((LPVOID)fiber); }

#elif defined(__ANDROID__) || defined(PSX_FIBER_ARM64_ASM)

#if !defined(__aarch64__)
#  error "Android builds are arm64 only (ANDROID_ABI=arm64-v8a): psx_fiber.c has no stack switch for this processor"
#endif

#include <stdint.h>
#include <stdlib.h>

typedef struct psx_fiber_impl {
    void*           sp;       /* saved registers, while suspended */
    void*           stack;    /* NULL for the thread-fiber */
    size_t          stack_size;
    psx_fiber_entry entry;
    void*           arg;
} psx_fiber_impl;

/* What a function must keep for its caller (AAPCS64): x19-x28, the frame
 * pointer x29, the return address x30, sp and the low halves of v8-v15.
 * Everything else is already saved by the C code that calls the switch. */
#define PSX_FIBER_FRAME 160

/* psx_fiber_swap(&from->sp, to->sp): save this side on its own stack, take
 * the other side's. A new fiber "returns" into psx_fiber_start with its impl
 * in x19 (psx_fiber_create builds that frame). */
void psx_fiber_swap(void** save_sp, void* load_sp) __attribute__((visibility("hidden")));
void psx_fiber_start(void) __attribute__((visibility("hidden")));
__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl psx_fiber_swap\n"
    ".hidden psx_fiber_swap\n"
    ".type psx_fiber_swap, %function\n"
    "psx_fiber_swap:\n"
    ".cfi_startproc\n"
    "  sub  sp, sp, #160\n"
    ".cfi_adjust_cfa_offset 160\n"
    "  stp  x19, x20, [sp, #0]\n"
    "  stp  x21, x22, [sp, #16]\n"
    "  stp  x23, x24, [sp, #32]\n"
    "  stp  x25, x26, [sp, #48]\n"
    "  stp  x27, x28, [sp, #64]\n"
    "  stp  x29, x30, [sp, #80]\n"
    ".cfi_rel_offset x29, 80\n"
    ".cfi_rel_offset x30, 88\n"
    "  stp  d8,  d9,  [sp, #96]\n"
    "  stp  d10, d11, [sp, #112]\n"
    "  stp  d12, d13, [sp, #128]\n"
    "  stp  d14, d15, [sp, #144]\n"
    "  mov  x9, sp\n"
    "  str  x9, [x0]\n"
    "  mov  sp, x1\n"
    "  ldp  x19, x20, [sp, #0]\n"
    "  ldp  x21, x22, [sp, #16]\n"
    "  ldp  x23, x24, [sp, #32]\n"
    "  ldp  x25, x26, [sp, #48]\n"
    "  ldp  x27, x28, [sp, #64]\n"
    "  ldp  x29, x30, [sp, #80]\n"
    "  ldp  d8,  d9,  [sp, #96]\n"
    "  ldp  d10, d11, [sp, #112]\n"
    "  ldp  d12, d13, [sp, #128]\n"
    "  ldp  d14, d15, [sp, #144]\n"
    "  add  sp, sp, #160\n"
    ".cfi_adjust_cfa_offset -160\n"
    "  ret\n"
    ".cfi_endproc\n"
    ".size psx_fiber_swap, . - psx_fiber_swap\n"
    ".p2align 4\n"
    ".globl psx_fiber_start\n"
    ".hidden psx_fiber_start\n"
    ".type psx_fiber_start, %function\n"
    "psx_fiber_start:\n"
    ".cfi_startproc\n"
    ".cfi_undefined x30\n"      /* a crash report's stack walk ends here */
    "  mov  x0, x19\n"
    "  bl   psx_fiber_run\n"
    "  brk  #1\n"
    ".cfi_endproc\n"
    ".size psx_fiber_start, . - psx_fiber_start\n");

/* Cooperative + single-threaded, so a plain static tracks who's running. */
static psx_fiber_impl* s_current = NULL;

__attribute__((used, visibility("hidden"))) void psx_fiber_run(psx_fiber_impl* f)
{
    f->entry(f->arg);
    /* As below: a BIOS thread entry never returns. */
    abort();
}

psx_fiber_t psx_fiber_convert_thread(void)
{
    if (!s_current) s_current = (psx_fiber_impl*)calloc(1, sizeof(*s_current));
    return (psx_fiber_t)s_current;
}

psx_fiber_t psx_fiber_current(void) { return (psx_fiber_t)s_current; }

/* The given stack memory, in 64 equal blocks; a bit is a block in use. */
static char*    s_pool;
static size_t   s_pool_block;
static uint64_t s_pool_used;

void psx_fiber_use_stack_memory(void* memory, size_t size)
{
    const uintptr_t start = ((uintptr_t)memory + 15) & ~(uintptr_t)15;
    s_pool = (char*)start;
    s_pool_block = ((uintptr_t)memory + size - start) / 64 & ~(size_t)15;
    s_pool_used = 0;
}

static uint64_t pool_mask(size_t size)
{
    const size_t n = s_pool_block ? (size + s_pool_block - 1) / s_pool_block : 65;
    return n >= 64 ? 0 : ((uint64_t)1 << n) - 1;
}

static void* stack_alloc(size_t size)
{
    const uint64_t mask = pool_mask(size);
    if (mask)
        for (int at = 0; mask << at >> at == mask; ++at)
            if (!(s_pool_used & mask << at)) {
                s_pool_used |= mask << at;
                return s_pool + (size_t)at * s_pool_block;
            }
    return malloc(size);
}

static void stack_free(psx_fiber_impl* f)
{
    char* stack = (char*)f->stack;
    if (s_pool && stack >= s_pool && stack < s_pool + 64 * s_pool_block)
        s_pool_used &= ~(pool_mask(f->stack_size) << ((size_t)(stack - s_pool) / s_pool_block));
    else
        free(stack);
}

psx_fiber_t psx_fiber_create(size_t stack_size, psx_fiber_entry entry, void* arg)
{
    if (stack_size < 16384) stack_size = 16384;
    psx_fiber_impl* f = (psx_fiber_impl*)calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->stack = stack_alloc(stack_size);
    f->stack_size = stack_size;
    if (!f->stack) { free(f); return NULL; }
    f->entry = entry;
    f->arg   = arg;
    /* The stack grows down and is 16-byte aligned at every call. */
    const uintptr_t top = ((uintptr_t)f->stack + stack_size) & ~(uintptr_t)15;
    uint64_t* frame = (uint64_t*)(top - PSX_FIBER_FRAME);
    for (int i = 0; i < PSX_FIBER_FRAME / 8; ++i) frame[i] = 0;
    frame[0]  = (uint64_t)(uintptr_t)f;                  /* x19 */
    frame[11] = (uint64_t)(uintptr_t)&psx_fiber_start;   /* x30 */
    f->sp = frame;
    return (psx_fiber_t)f;
}

void psx_fiber_switch(psx_fiber_t target)
{
    psx_fiber_impl* to   = (psx_fiber_impl*)target;
    psx_fiber_impl* from = s_current;
    if (!to || to == from) return;
    s_current = to;
    psx_fiber_swap(&from->sp, to->sp);
    /* Resumed: s_current was set back to `from` by whoever switched here. */
}

void psx_fiber_destroy(psx_fiber_t fiber)
{
    psx_fiber_impl* f = (psx_fiber_impl*)fiber;
    if (!f) return;
    if (f->stack) stack_free(f);
    free(f);
}

#else /* POSIX: ucontext */

#ifndef _XOPEN_SOURCE
#  define _XOPEN_SOURCE 700
#endif
#ifdef __APPLE__
#  define _DARWIN_C_SOURCE 1
#endif

#include <ucontext.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <signal.h>    /* SIGSTKSZ — minimum fiber stack floor */

/* glibc >= 2.34 no longer exposes SIGSTKSZ as a compile-time constant under
 * _XOPEN_SOURCE; provide a portable fallback (used only as a stack floor). */
#ifndef SIGSTKSZ
#  define SIGSTKSZ 16384
#endif

#if defined(__clang__) || defined(__GNUC__)
#  pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif

typedef struct psx_fiber_impl {
    ucontext_t      ctx;
    void*           stack;    /* NULL for the thread-fiber */
    psx_fiber_entry entry;
    void*           arg;
} psx_fiber_impl;

/* Cooperative + single-threaded, so a plain static tracks who's running. */
static psx_fiber_impl* s_current = NULL;

/* makecontext only passes ints; split the fiber pointer across two. */
static void psx_fiber_trampoline(unsigned int hi, unsigned int lo)
{
    uintptr_t p = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    psx_fiber_impl* f = (psx_fiber_impl*)p;
    f->entry(f->arg);
    /* The BIOS thread entry never returns normally (it switches back to its
     * scheduler target, or trap_crashes). Reaching here is a bug. */
    abort();
}

psx_fiber_t psx_fiber_convert_thread(void)
{
    if (!s_current) {
        psx_fiber_impl* f = (psx_fiber_impl*)calloc(1, sizeof(*f));
        f->stack = NULL;       /* runs on the real thread stack */
        s_current = f;
    }
    return (psx_fiber_t)s_current;
}

psx_fiber_t psx_fiber_current(void) { return (psx_fiber_t)s_current; }

psx_fiber_t psx_fiber_create(size_t stack_size, psx_fiber_entry entry, void* arg)
{
    if (stack_size < SIGSTKSZ) stack_size = SIGSTKSZ;
    psx_fiber_impl* f = (psx_fiber_impl*)calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->stack = malloc(stack_size);
    if (!f->stack) { free(f); return NULL; }
    f->entry = entry;
    f->arg   = arg;
    if (getcontext(&f->ctx) != 0) { free(f->stack); free(f); return NULL; }
    f->ctx.uc_stack.ss_sp   = f->stack;
    f->ctx.uc_stack.ss_size = stack_size;
    f->ctx.uc_link          = NULL;   /* entry never returns; see trampoline */
    uintptr_t p = (uintptr_t)f;
    makecontext(&f->ctx, (void (*)(void))psx_fiber_trampoline, 2,
                (unsigned int)(p >> 32), (unsigned int)(p & 0xFFFFFFFFu));
    return (psx_fiber_t)f;
}

void psx_fiber_switch(psx_fiber_t target)
{
    psx_fiber_impl* to   = (psx_fiber_impl*)target;
    psx_fiber_impl* from = s_current;
    if (!to || to == from) return;
    s_current = to;
    swapcontext(&from->ctx, &to->ctx);
    /* Resumed: s_current was set back to `from` by whoever switched here. */
}

void psx_fiber_destroy(psx_fiber_t fiber)
{
    psx_fiber_impl* f = (psx_fiber_impl*)fiber;
    if (!f) return;
    free(f->stack);
    free(f);
}

#endif /* _WIN32 */
