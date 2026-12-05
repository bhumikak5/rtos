/* rtos.h - tiny deterministic priority RTOS (tasks, mutex w/ PI, semaphores) */
#ifndef RTOS_H
#define RTOS_H

#include "allocator.h"

typedef void (*task_fn)(void *arg);
typedef struct task task_t;

typedef struct { int count; }     rt_sem_t;
typedef struct { task_t *owner; } rt_mutex_t;

/* kernel */
void     rtos_init(heap_t *heap, unsigned time_slice);
task_t  *rtos_create(const char *name, int prio, size_t stack_bytes, task_fn fn, void *arg);
void     rtos_start(void);              /* runs until every task has exited */
void     rtos_set_trace(int on);
void     rtos_set_priority_inheritance(int on);

/* called from inside tasks (higher number = higher priority) */
void     rtos_yield(void);
void     rtos_sleep(unsigned ticks);
void     rtos_burn(unsigned ticks);     /* consume CPU; may be preempted     */
unsigned long rtos_now(void);
void     rtos_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* synchronisation */
void rt_sem_init(rt_sem_t *s, int initial);
void rt_sem_wait(rt_sem_t *s);
void rt_sem_post(rt_sem_t *s);
void rt_mutex_init(rt_mutex_t *m);
void rt_mutex_lock(rt_mutex_t *m);
void rt_mutex_unlock(rt_mutex_t *m);

#endif
