/* main.c - demo: allocator behaviour + RTOS scheduling scenarios */
#include "allocator.h"
#include "rtos.h"
#include <stdio.h>
#include <stdlib.h>

/* ---------------------------------------------------------- allocator demo */

static unsigned char arena_a[128 * 1024] __attribute__((aligned(16)));
static unsigned char arena_b[128 * 1024] __attribute__((aligned(16)));

static void print_stats(const char *label, const heap_t *h)
{
    heap_stats_t s;
    heap_get_stats(h, &s);
    printf("  %-22s used=%6zu free=%6zu largest_free=%6zu blocks(u/f)=%zu/%zu frag=%4.1f%%\n",
           label, s.used, s.free_bytes, s.largest_free, s.blocks_used, s.blocks_free,
           s.fragmentation * 100.0);
}

static void demo_split_coalesce(void)
{
    puts("== 1. Split & coalesce ==");
    static unsigned char mem[4096] __attribute__((aligned(16)));
    heap_t h;
    heap_init(&h, mem, sizeof mem, HEAP_FIRST_FIT);

    void *a = heap_alloc(&h, 100), *b = heap_alloc(&h, 200);
    void *c = heap_alloc(&h, 300), *d = heap_alloc(&h, 100);
    puts(" after 4 allocs:");            heap_dump(&h);
    heap_free(&h, b); heap_free(&h, d);
    puts(" free(b), free(d) -> holes:"); heap_dump(&h);
    heap_free(&h, c);
    puts(" free(c) -> b+c+d merge into one block:"); heap_dump(&h);
    heap_free(&h, a);
    puts(" free(a) -> whole arena is one block again:"); heap_dump(&h);
    printf(" heap_check = %d\n\n", heap_check(&h));
}

static unsigned lcg_state;
static unsigned lcg(void) { lcg_state = lcg_state * 1664525u + 1013904223u; return lcg_state >> 8; }

static void run_policy(heap_t *h, unsigned char *arena, heap_policy_t p, const char *label)
{
    enum { SLOTS = 256, OPS = 20000 };
    void *slot[SLOTS] = {0};
    size_t fails = 0;
    heap_init(h, arena, sizeof arena_a, p);
    lcg_state = 12345;                                    /* identical workload */
    for (int i = 0; i < OPS; i++) {
        unsigned k = lcg() % SLOTS;
        if (slot[k]) { heap_free(h, slot[k]); slot[k] = NULL; }
        else {
            size_t n = (lcg() % 4 == 0) ? 1024 + lcg() % 2048 : 16 + lcg() % 400;
            slot[k] = heap_alloc(h, n);
            if (!slot[k]) fails++;
        }
    }
    char buf[64];
    snprintf(buf, sizeof buf, "%s (fails=%zu)", label, fails);
    print_stats(buf, h);
    printf("  %-22s heap_check=%d\n", "", heap_check(h));
}

static void demo_policies(void)
{
    puts("== 2. First-fit vs best-fit, 20k random ops, 128 KiB arena ==");
    heap_t h1, h2;
    run_policy(&h1, arena_a, HEAP_FIRST_FIT, "first-fit");
    run_policy(&h2, arena_b, HEAP_BEST_FIT,  "best-fit");
    puts("");
}

/* -------------------------------------------------------------- RTOS demos */

static rt_mutex_t lock;
static unsigned long high_got_lock;

static void low_task(void *arg)  { (void)arg;
    rt_mutex_lock(&lock);  rtos_log("LOW holds mutex, working 6 ticks");
    rtos_burn(6);
    rt_mutex_unlock(&lock); rtos_log("LOW released mutex"); }
static void med_task(void *arg)  { (void)arg;
    rtos_sleep(3); rtos_log("MED starts a 10-tick CPU burst");
    rtos_burn(10); rtos_log("MED done"); }
static void high_task(void *arg) { (void)arg;
    rtos_sleep(2); rtos_log("HIGH wants the mutex");
    rt_mutex_lock(&lock); high_got_lock = rtos_now();
    rtos_log("HIGH acquired mutex"); rtos_burn(1);
    rt_mutex_unlock(&lock); rtos_log("HIGH done"); }

static void inversion(heap_t *h, int pi)
{
    printf("== 3%c. Priority inversion, inheritance %s ==\n", pi ? 'b' : 'a', pi ? "ON" : "OFF");
    rtos_init(h, 4);
    rtos_set_priority_inheritance(pi);
    rt_mutex_init(&lock);
    rtos_create("LOW",  1, 16384, low_task,  NULL);
    rtos_create("MED",  2, 16384, med_task,  NULL);
    rtos_create("HIGH", 3, 16384, high_task, NULL);
    rtos_start();
    printf("  >> HIGH (prio 3) waited until t=%lu for a lock held by a prio-1 task\n\n", high_got_lock);
}

/* producer / consumer with counting semaphores */
static rt_sem_t items, spaces;
static int ring[4], head, tail;

static void producer(void *arg) { (void)arg;
    for (int i = 1; i <= 6; i++) {
        rt_sem_wait(&spaces);
        ring[head] = i * 10; head = (head + 1) % 4;
        rtos_log("produced %d", i * 10);
        rt_sem_post(&items);
        rtos_burn(1);
    } }
static void consumer(void *arg) { (void)arg;
    for (int i = 0; i < 6; i++) {
        rt_sem_wait(&items);
        int v = ring[tail]; tail = (tail + 1) % 4;
        rtos_log("consumed %d", v);
        rt_sem_post(&spaces);
        rtos_sleep(3);
    } }

static void prodcons(heap_t *h)
{
    puts("== 4. Producer/consumer (4-slot ring, semaphores, sleep) ==");
    rtos_init(h, 4);
    rt_sem_init(&items, 0); rt_sem_init(&spaces, 4);
    head = tail = 0;
    rtos_create("PROD", 2, 16384, producer, NULL);
    rtos_create("CONS", 3, 16384, consumer, NULL);
    rtos_start();
    puts("");
}

int main(void)
{
    demo_split_coalesce();
    demo_policies();

    static unsigned char rtos_mem[256 * 1024] __attribute__((aligned(16)));
    heap_t kheap;
    heap_init(&kheap, rtos_mem, sizeof rtos_mem, HEAP_BEST_FIT);
    inversion(&kheap, 0);
    inversion(&kheap, 1);
    prodcons(&kheap);
    heap_stats_t s; heap_get_stats(&kheap, &s);
    printf("kernel heap after all tasks exit: used=%zu (0 means no leaks), check=%d\n",
           s.used, heap_check(&kheap));
    return 0;
}
