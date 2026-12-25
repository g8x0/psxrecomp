/* psx_fiber: every backend must resume a fiber exactly where it stopped, with
 * the registers a function call keeps (integer and floating point) and its own
 * stack intact. PSX_FIBER_ARM64_ASM selects the Android backend on any arm64
 * system, so it can run without a phone. */
#include "psx_fiber.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

enum { FIBERS = 3, ROUNDS = 20000 };
static psx_fiber_t s_main, s_fiber[FIBERS];
static uint32_t s_turns[FIBERS];
static int s_fail;

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)

/* Keeps more values alive across a switch than there are saved registers. */
static NOINLINE void busy(psx_fiber_t to, uint32_t seed) {
    volatile uint32_t vs = seed;
    uint64_t i[12];
    double d[12];
    uint64_t a = vs * 3u, b = vs * 5u, c = vs * 7u, e = vs * 11u, f = vs * 13u, g = vs * 17u,
             h = vs * 19u, j = vs * 23u, k = vs * 29u, l = vs * 31u;
    double p = vs * 0.5, q = vs * 0.25, r = vs * 1.5, s = vs * 2.5, t = vs * 3.5, u = vs * 4.5,
           v = vs * 5.5, w = vs * 6.5;
    for (int n = 0; n < 12; ++n) { i[n] = (uint64_t)vs * (n + 41u); d[n] = vs * (n + 0.125); }
    psx_fiber_switch(to);
    CHECK(a == vs * 3u && b == vs * 5u && c == vs * 7u && e == vs * 11u && f == vs * 13u);
    CHECK(g == vs * 17u && h == vs * 19u && j == vs * 23u && k == vs * 29u && l == vs * 31u);
    CHECK(p == vs * 0.5 && q == vs * 0.25 && r == vs * 1.5 && s == vs * 2.5);
    CHECK(t == vs * 3.5 && u == vs * 4.5 && v == vs * 5.5 && w == vs * 6.5);
    for (int n = 0; n < 12; ++n) CHECK(i[n] == (uint64_t)vs * (n + 41u) && d[n] == vs * (n + 0.125));
}

/* Switch away from deep inside a call chain. */
static NOINLINE uint32_t deep(psx_fiber_t to, uint32_t seed, int depth) {
    volatile uint32_t here[16];
    for (int n = 0; n < 16; ++n) here[n] = seed + (uint32_t)(depth * 100 + n);
    uint32_t sum = depth ? deep(to, seed, depth - 1) : 0;
    if (!depth) busy(to, seed);
    for (int n = 0; n < 16; ++n) CHECK(here[n] == seed + (uint32_t)(depth * 100 + n));
    return sum + here[3];
}

static void entry(void *arg) {
    const uint32_t id = (uint32_t)(uintptr_t)arg;
    CHECK(id < FIBERS && psx_fiber_current() == s_fiber[id]);
    CHECK(((uintptr_t)__builtin_frame_address(0) & 7u) == 0);
    for (;;) {
        /* 0 -> 1 -> 2 -> the thread. */
        psx_fiber_t to = id + 1 < FIBERS ? s_fiber[id + 1] : s_main;
        uint32_t turn = ++s_turns[id];
        if (turn % 64 == 0) (void)deep(to, turn * 7 + id, 40);
        else busy(to, turn * 7 + id);
        CHECK(s_turns[id] == turn && psx_fiber_current() == s_fiber[id]);
    }
}

#if defined(__ANDROID__) || defined(PSX_FIBER_ARM64_ASM)
/* Stacks out of given memory: reused after a destroy, the heap when full. */
static void given_memory(void) {
    static char pool[64 * 65536 + 16];
    psx_fiber_t f[40];
    psx_fiber_use_stack_memory(pool, sizeof pool);
    for (int turn = 0; turn < 3; ++turn) {
        for (int n = 0; n < 40; ++n) {
            f[n] = psx_fiber_create(100000, entry, (void *)(uintptr_t)n);   /* two blocks: 32 fit */
            CHECK(f[n] != NULL);
        }
        for (int n = 0; n < 40; ++n) psx_fiber_destroy(f[(n * 7) % 40]);
    }
}
#else
static void given_memory(void) {}
#endif

int main(void) {
    given_memory();      /* and the stacks below come out of it */
    s_main = psx_fiber_convert_thread();
    CHECK(s_main && psx_fiber_current() == s_main && psx_fiber_convert_thread() == s_main);
    for (int n = 0; n < FIBERS; ++n) {
        s_fiber[n] = psx_fiber_create(256 * 1024, entry, (void *)(uintptr_t)n);
        CHECK(s_fiber[n] != NULL);
    }
    if (s_fail) return 1;
    psx_fiber_switch(s_main);      /* to itself: nothing happens */
    for (uint32_t n = 1; n <= ROUNDS && !s_fail; ++n) {
        busy(s_fiber[0], n);
        CHECK(psx_fiber_current() == s_main);
        for (int f = 0; f < FIBERS; ++f) CHECK(s_turns[f] == n);
    }
    for (int n = 0; n < FIBERS; ++n) psx_fiber_destroy(s_fiber[n]);
    if (!s_fail) printf("psx_fiber: %d rounds over %d fibers OK\n", ROUNDS, FIBERS);
    return s_fail;
}
