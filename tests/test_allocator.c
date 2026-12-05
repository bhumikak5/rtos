/* test_allocator.c - unit + stress tests (assert-based, no framework) */
#include "../src/allocator.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned char mem[64 * 1024] __attribute__((aligned(16)));
static heap_t h;

static void test_basic(void)
{
    assert(heap_init(&h, mem, sizeof mem, HEAP_FIRST_FIT) == 0);
    void *p = heap_alloc(&h, 1);
    assert(p && ((uintptr_t)p % 16) == 0);
    assert(heap_alloc(&h, 0) == NULL);
    heap_free(&h, p);
    heap_stats_t s; heap_get_stats(&h, &s);
    assert(s.blocks_free == 1 && s.used == 0 && heap_check(&h) == 0);
}

static void test_coalesce_all_orders(void)
{
    int order[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    for (int o = 0; o < 6; o++) {
        heap_init(&h, mem, sizeof mem, HEAP_BEST_FIT);
        void *p[3] = { heap_alloc(&h, 100), heap_alloc(&h, 500), heap_alloc(&h, 50) };
        for (int i = 0; i < 3; i++) heap_free(&h, p[order[o][i]]);
        heap_stats_t s; heap_get_stats(&h, &s);
        assert(s.blocks_free == 1 && s.blocks_used == 0 && heap_check(&h) == 0);
    }
}

static void test_bad_free(void)
{
    heap_init(&h, mem, sizeof mem, HEAP_FIRST_FIT);
    void *p = heap_alloc(&h, 64);
    heap_free(&h, p);
    heap_free(&h, p);                 /* double free  */
    heap_free(&h, (void *)&h);        /* foreign ptr  */
    heap_free(&h, NULL);              /* legal no-op  */
    assert(h.bad_frees == 2 && heap_check(&h) == 0);
}

static void test_realloc_calloc(void)
{
    heap_init(&h, mem, sizeof mem, HEAP_FIRST_FIT);
    char *p = heap_alloc(&h, 32);
    memset(p, 'x', 32);
    char *q = heap_realloc(&h, p, 4000);
    assert(q && memcmp(q, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx", 32) == 0);
    unsigned char *z = heap_calloc(&h, 100, 8);
    for (int i = 0; i < 800; i++) assert(z[i] == 0);
    assert(heap_calloc(&h, (size_t)-1, 16) == NULL);
    heap_free(&h, q); heap_free(&h, z);
    assert(heap_check(&h) == 0);
}

static void test_exhaustion(void)
{
    heap_init(&h, mem, sizeof mem, HEAP_FIRST_FIT);
    assert(heap_alloc(&h, sizeof mem) == NULL);
    int n = 0; void *p;
    while ((p = heap_alloc(&h, 1000))) n++;
    assert(n > 50 && heap_check(&h) == 0);
}

static unsigned rng = 7;
static unsigned rnd(void) { rng = rng * 1103515245u + 12345u; return (rng >> 8) & 0xFFFFFF; }

static void test_stress(heap_policy_t pol)
{
    enum { N = 200 };
    void *ptr[N] = {0}; size_t len[N] = {0}; unsigned char tag[N] = {0};
    heap_init(&h, mem, sizeof mem, pol);
    for (int i = 0; i < 50000; i++) {
        unsigned k = rnd() % N;
        if (ptr[k]) {
            unsigned char *c = ptr[k];                        /* no one overwrote us */
            for (size_t j = 0; j < len[k]; j++) assert(c[j] == tag[k]);
            heap_free(&h, ptr[k]); ptr[k] = NULL;
        } else {
            len[k] = 1 + rnd() % 700; tag[k] = (unsigned char)(1 + rnd() % 250);
            ptr[k] = heap_alloc(&h, len[k]);
            if (ptr[k]) memset(ptr[k], tag[k], len[k]);
        }
        if (i % 500 == 0) assert(heap_check(&h) == 0);
    }
    for (int k = 0; k < N; k++) heap_free(&h, ptr[k]);
    heap_stats_t s; heap_get_stats(&h, &s);
    assert(s.blocks_free == 1 && s.used == 0 && heap_check(&h) == 0);
}

int main(void)
{
    test_basic();               puts("ok basic");
    test_coalesce_all_orders(); puts("ok coalesce (all free orders)");
    test_bad_free();            puts("ok double/foreign free");
    test_realloc_calloc();      puts("ok realloc/calloc");
    test_exhaustion();          puts("ok exhaustion");
    test_stress(HEAP_FIRST_FIT);puts("ok stress first-fit");
    test_stress(HEAP_BEST_FIT); puts("ok stress best-fit");
    puts("ALL TESTS PASSED");
    return 0;
}
