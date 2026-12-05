/* allocator.h - boundary-tag heap allocator (malloc/free from scratch) */
#ifndef ALLOCATOR_H
#define ALLOCATOR_H

#include <stddef.h>

typedef enum { HEAP_FIRST_FIT, HEAP_BEST_FIT } heap_policy_t;

typedef struct {
    unsigned char *base;      /* 16-byte aligned start of arena          */
    size_t         size;      /* usable arena bytes (incl. end sentinel) */
    heap_policy_t  policy;
    size_t         alloc_calls, free_calls, bad_frees;
} heap_t;

typedef struct {
    size_t total, used, free_bytes, largest_free;
    size_t blocks_used, blocks_free;
    double fragmentation;     /* 1 - largest_free / free_bytes (0..1) */
} heap_stats_t;

int    heap_init(heap_t *h, void *mem, size_t len, heap_policy_t policy);
void  *heap_alloc(heap_t *h, size_t n);
void  *heap_calloc(heap_t *h, size_t count, size_t size);
void  *heap_realloc(heap_t *h, void *p, size_t n);
void   heap_free(heap_t *h, void *p);

void   heap_get_stats(const heap_t *h, heap_stats_t *out);
int    heap_check(const heap_t *h);   /* 0 = consistent, <0 = corruption */
void   heap_dump(const heap_t *h);

#endif
