/*
 * rtos.c - deterministic user-space RTOS built on ucontext context switches.
 *
 * Determinism: time is a virtual tick counter. It advances only when a task
 * calls rtos_burn() (CPU work) or when every task is asleep (idle). Preemption
 * is evaluated at those tick boundaries, so the same program always produces
 * the same schedule - no signals, no wall clock, no races.
 *
 * Policy: fixed-priority preemptive, round-robin within a priority level
 * (time slice in ticks). TCBs and stacks come from our own heap allocator.
 * Mutexes implement (single-level) priority inheritance.
 */
#define _GNU_SOURCE
#include "rtos.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ucontext.h>

#define MAX_TASKS 16

enum { T_READY, T_RUNNING, T_SLEEP, T_BLOCKED, T_DEAD };

struct task {
    int           id;
    const char   *name;
    int           prio, base_prio;
    int           state;
    unsigned long wake_tick;
    void         *blocked_on;
    unsigned long blocked_seq, last_run;
    unsigned long cpu_ticks, switches;
    ucontext_t    ctx;
    void         *stack;
    task_fn       fn;
    void         *arg;
};

static struct {
    heap_t       *heap;
    task_t       *tasks[MAX_TASKS];
    task_t       *current;
    ucontext_t    sched;
    unsigned long tick, seq, idle_ticks, total_switches;
    unsigned      slice_len, slice_left;
    int           trace, pi;
} K;

/* ---------------------------------------------------------------- helpers */

static void advance_tick(int running)
{
    K.tick++;
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = K.tasks[i];
        if (t && t->state == T_SLEEP && t->wake_tick <= K.tick) t->state = T_READY;
    }
    if (running) {
        K.current->cpu_ticks++;
        if (K.slice_left) K.slice_left--;
    } else {
        K.idle_ticks++;
    }
}

static task_t *pick(void)
{
    task_t *best = NULL;
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = K.tasks[i];
        if (!t || t->state != T_READY) continue;
        if (!best || t->prio > best->prio ||
            (t->prio == best->prio && t->last_run < best->last_run))
            best = t;
    }
    return best;
}

static void to_scheduler(void) { swapcontext(&K.current->ctx, &K.sched); }

static void preempt_check(void)
{
    task_t *cur = K.current, *best = pick();
    if (best && (best->prio > cur->prio ||
                (best->prio == cur->prio && K.slice_left == 0))) {
        cur->state = T_READY;
        to_scheduler();
    } else if (K.slice_left == 0) {
        K.slice_left = K.slice_len;
    }
}

static task_t *best_waiter(void *obj)
{
    task_t *w = NULL;
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = K.tasks[i];
        if (!t || t->state != T_BLOCKED || t->blocked_on != obj) continue;
        if (!w || t->prio > w->prio ||
            (t->prio == w->prio && t->blocked_seq < w->blocked_seq)) w = t;
    }
    return w;
}

static void block_current(void *obj)
{
    K.current->state = T_BLOCKED;
    K.current->blocked_on = obj;
    K.current->blocked_seq = ++K.seq;
    to_scheduler();
}

static void trampoline(void)
{
    task_t *t = K.current;
    t->fn(t->arg);
    t->state = T_DEAD;
    swapcontext(&t->ctx, &K.sched);
}

/* ----------------------------------------------------------------- kernel */

void rtos_init(heap_t *heap, unsigned time_slice)
{
    memset(&K, 0, sizeof K);
    K.heap = heap;
    K.slice_len = time_slice ? time_slice : 4;
    K.pi = 1;
}

void rtos_set_trace(int on)                { K.trace = on; }
void rtos_set_priority_inheritance(int on) { K.pi = on; }
unsigned long rtos_now(void)               { return K.tick; }

task_t *rtos_create(const char *name, int prio, size_t stack_bytes, task_fn fn, void *arg)
{
    int slot = -1;
    for (int i = 0; i < MAX_TASKS && slot < 0; i++) if (!K.tasks[i]) slot = i;
    if (slot < 0) return NULL;

    task_t *t = heap_calloc(K.heap, 1, sizeof *t);
    void *stk = heap_alloc(K.heap, stack_bytes);
    if (!t || !stk) { heap_free(K.heap, t); heap_free(K.heap, stk); return NULL; }

    t->id = slot; t->name = name; t->prio = t->base_prio = prio;
    t->state = T_READY; t->fn = fn; t->arg = arg; t->stack = stk;
    getcontext(&t->ctx);
    t->ctx.uc_stack.ss_sp = stk;
    t->ctx.uc_stack.ss_size = stack_bytes;
    t->ctx.uc_link = &K.sched;
    makecontext(&t->ctx, trampoline, 0);
    K.tasks[slot] = t;

    if (K.current && prio > K.current->prio) preempt_check();
    return t;
}

void rtos_start(void)
{
    for (;;) {
        task_t *t = pick();
        if (!t) {
            int sleepers = 0;
            for (int i = 0; i < MAX_TASKS; i++)
                if (K.tasks[i] && K.tasks[i]->state == T_SLEEP) sleepers = 1;
            if (!sleepers) break;               /* all dead (or deadlocked) */
            advance_tick(0);
            continue;
        }
        K.current = t;
        t->state = T_RUNNING;
        t->last_run = ++K.seq;
        t->switches++; K.total_switches++;
        K.slice_left = K.slice_len;
        if (K.trace)
            printf("[t=%4lu] ---- switch to %-6s (prio %d)\n", K.tick, t->name, t->prio);

        swapcontext(&K.sched, &t->ctx);
        K.current = NULL;

        if (t->state == T_DEAD && t->stack) {   /* reclaim stack to the heap */
            heap_free(K.heap, t->stack);
            t->stack = NULL;
        }
    }

    puts("\n  task      prio  cpu_ticks  dispatches  end_state");
    int stuck = 0;
    for (int i = 0; i < MAX_TASKS; i++) {
        task_t *t = K.tasks[i];
        if (!t) continue;
        printf("  %-8s  %4d  %9lu  %10lu  %s\n", t->name, t->base_prio, t->cpu_ticks,
               t->switches, t->state == T_DEAD ? "done" : "BLOCKED (deadlock?)");
        if (t->state != T_DEAD) { stuck = 1; heap_free(K.heap, t->stack); }
        heap_free(K.heap, t);
        K.tasks[i] = NULL;
    }
    printf("  total ticks=%lu idle=%lu context switches=%lu%s\n", K.tick, K.idle_ticks,
           K.total_switches, stuck ? "  [WARNING: tasks left blocked]" : "");
}

/* ------------------------------------------------------- task-side calls */

void rtos_yield(void)
{
    K.current->state = T_READY;
    to_scheduler();
}

void rtos_sleep(unsigned ticks)
{
    if (!ticks) { rtos_yield(); return; }
    K.current->wake_tick = K.tick + ticks;
    K.current->state = T_SLEEP;
    to_scheduler();
}

void rtos_burn(unsigned ticks)
{
    while (ticks--) { advance_tick(1); preempt_check(); }
}

void rtos_log(const char *fmt, ...)
{
    va_list ap;
    printf("[t=%4lu] %-6s | ", K.tick, K.current ? K.current->name : "kernel");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

/* ---------------------------------------------------------- semaphores */

void rt_sem_init(rt_sem_t *s, int initial) { s->count = initial; }

void rt_sem_wait(rt_sem_t *s)
{
    if (s->count > 0) { s->count--; return; }
    block_current(s);                           /* post() hands the token over */
}

void rt_sem_post(rt_sem_t *s)
{
    task_t *w = best_waiter(s);
    if (w) { w->blocked_on = NULL; w->state = T_READY; }
    else   { s->count++; }
    preempt_check();
}

/* ------------------------------------------------------------- mutexes */

void rt_mutex_init(rt_mutex_t *m) { m->owner = NULL; }

void rt_mutex_lock(rt_mutex_t *m)
{
    task_t *cur = K.current;
    if (!m->owner) { m->owner = cur; return; }
    if (K.pi && m->owner->prio < cur->prio) {
        rtos_log("blocked on mutex; boosting %s %d -> %d", m->owner->name,
                 m->owner->prio, cur->prio);
        m->owner->prio = cur->prio;
    }
    block_current(m);                           /* unlock() hands ownership over */
}

void rt_mutex_unlock(rt_mutex_t *m)
{
    task_t *cur = K.current;
    if (m->owner != cur) return;
    cur->prio = cur->base_prio;                 /* drop inherited priority */
    task_t *w = best_waiter(m);
    if (w) { m->owner = w; w->blocked_on = NULL; w->state = T_READY; }
    else   { m->owner = NULL; }
    preempt_check();
}
