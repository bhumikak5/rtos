/*
 * allocator.c - implicit-list allocator with boundary tags.
 *
 * Layout:  [hdr|payload][hdr|payload]...[end sentinel hdr]
 *   hdr.size      block size in bytes (header included); bit 0 = FREE flag
 *   hdr.prev_size size of the physically previous block (0 for the first)
 *
 * - Splitting: an oversized free block is cut when the remainder >= MIN_BLOCK.
 * - Coalescing: free() merges with the next and previous neighbours in O(1)
 *   using prev_size, so no two free blocks are ever adjacent.
 * - Policies: first-fit (fast) or best-fit (less fragmentation).
 * - Not thread-safe by itself; the RTOS is single-core/cooperative-tick.
 */
#include "allocator.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ALIGNMENT 16u
#define FREE_BIT  ((size_t)1)

typedef struct block {
    size_t size;
    size_t prev_size;
} __attribute__((aligned(16))) block_t;

#define HDR       sizeof(block_t)
#define MIN_BLOCK (HDR + ALIGNMENT)

static size_t align_up(size_t n)          { return (n + ALIGNMENT - 1) & ~(size_t)(ALIGNMENT - 1); }
static size_t bsize(const block_t *b)     { return b->size & ~FREE_BIT; }
static int    is_free(const block_t *b)   { return (int)(b->size & FREE_BIT); }
static block_t *next_blk(block_t *b)      { return (block_t *)((unsigned char *)b + bsize(b)); }
static block_t *prev_blk(block_t *b)      { return (block_t *)((unsigned char *)b - b->prev_size); }
static block_t *hdr_of(void *p)           { return (block_t *)((unsigned char *)p - HDR); }

int heap_init(heap_t *h, void *mem, size_t len, heap_policy_t policy)
{
    uintptr_t start = (uintptr_t)align_up((size_t)(uintptr_t)mem);
    size_t lost = (size_t)(start - (uintptr_t)mem);
    if (!h || len < lost) return -1;
    len = (len - lost) & ~(size_t)(ALIGNMENT - 1);
    if (len < 2 * HDR + MIN_BLOCK) return -1;

    memset(h, 0, sizeof *h);
    h->base = (unsigned char *)start;
    h->size = len;
    h->policy = policy;

    size_t total = len - HDR;                       /* last HDR bytes = sentinel */
    block_t *first = (block_t *)h->base;
    first->size = total | FREE_BIT;
    first->prev_size = 0;

    block_t *end = (block_t *)(h->base + total);    /* size 0, "used": stops walks */
    end->size = 0;
    end->prev_size = total;
    return 0;
}

static block_t *find_fit(heap_t *h, size_t need)
{
    block_t *best = NULL;
    for (block_t *b = (block_t *)h->base; bsize(b) != 0; b = next_blk(b)) {
        if (!is_free(b) || bsize(b) < need) continue;
        if (h->policy == HEAP_FIRST_FIT) return b;
        if (!best || bsize(b) < bsize(best)) {
            best = b;
            if (bsize(b) == need) break;            /* perfect fit */
        }
    }
    return best;
}

static void place(block_t *b, size_t need)
{
    size_t total = bsize(b);
    if (total - need >= MIN_BLOCK) {                /* split */
        size_t rem = total - need;
        b->size = need;                             /* used */
        block_t *r = next_blk(b);
        r->size = rem | FREE_BIT;
        r->prev_size = need;
        next_blk(r)->prev_size = rem;
    } else {
        b->size = total;                            /* take whole block */
    }
}

void *heap_alloc(heap_t *h, size_t n)
{
    if (!h || n == 0 || n > h->size) return NULL;
    size_t need = align_up(n + HDR);
    if (need < MIN_BLOCK) need = MIN_BLOCK;

    block_t *b = find_fit(h, need);
    if (!b) return NULL;
    place(b, need);
    h->alloc_calls++;
    return (unsigned char *)b + HDR;
}

static int in_heap(const heap_t *h, const void *p)
{
    const unsigned char *c = p;
    return c >= h->base + HDR && c < h->base + h->size - HDR &&
           ((uintptr_t)c % ALIGNMENT) == 0;
}

void heap_free(heap_t *h, void *p)
{
    if (!p) return;
    if (!in_heap(h, p)) { h->bad_frees++; return; }
    block_t *b = hdr_of(p);
    if (is_free(b))     { h->bad_frees++; return; } /* double free */

    h->free_calls++;
    b->size |= FREE_BIT;

    block_t *n = next_blk(b);                       /* merge forward */
    if (is_free(n)) b->size = (bsize(b) + bsize(n)) | FREE_BIT;

    if (b->prev_size != 0) {                        /* merge backward */
        block_t *pv = prev_blk(b);
        if (is_free(pv)) {
            pv->size = (bsize(pv) + bsize(b)) | FREE_BIT;
            b = pv;
        }
    }
    next_blk(b)->prev_size = bsize(b);
}

void *heap_calloc(heap_t *h, size_t count, size_t size)
{
    if (size != 0 && count > (size_t)-1 / size) return NULL;   /* overflow */
    void *p = heap_alloc(h, count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

void *heap_realloc(heap_t *h, void *p, size_t n)
{
    if (!p) return heap_alloc(h, n);
    if (n == 0) { heap_free(h, p); return NULL; }
    size_t old = bsize(hdr_of(p)) - HDR;
    if (n <= old) return p;
    void *q = heap_alloc(h, n);
    if (!q) return NULL;
    memcpy(q, p, old);
    heap_free(h, p);
    return q;
}

void heap_get_stats(const heap_t *h, heap_stats_t *s)
{
    memset(s, 0, sizeof *s);
    s->total = h->size - HDR;
    for (block_t *b = (block_t *)h->base; bsize(b) != 0; b = next_blk(b)) {
        if (is_free(b)) {
            s->free_bytes += bsize(b);
            s->blocks_free++;
            if (bsize(b) > s->largest_free) s->largest_free = bsize(b);
        } else {
            s->used += bsize(b);
            s->blocks_used++;
        }
    }
    s->fragmentation = s->free_bytes ? 1.0 - (double)s->largest_free / (double)s->free_bytes : 0.0;
}

int heap_check(const heap_t *h)
{
    size_t prev = 0, off = 0, total = h->size - HDR;
    int prev_free = 0;
    for (block_t *b = (block_t *)h->base; bsize(b) != 0; b = next_blk(b)) {
        if (bsize(b) < MIN_BLOCK || bsize(b) % ALIGNMENT) return -1;
        if (b->prev_size != prev)                          return -2;
        if (is_free(b) && prev_free)                       return -3; /* missed coalesce */
        prev = bsize(b);
        prev_free = is_free(b);
        off += prev;
        if (off > total)                                   return -4;
    }
    if (off != total)                                      return -5;
    block_t *end = (block_t *)(h->base + total);
    return end->prev_size == prev ? 0 : -6;
}

void heap_dump(const heap_t *h)
{
    int i = 0;
    for (block_t *b = (block_t *)h->base; bsize(b) != 0; b = next_blk(b), i++)
        printf("  #%02d @+%-6zu %-4s %6zu bytes\n", i,
               (size_t)((unsigned char *)b - h->base),
               is_free(b) ? "FREE" : "USED", bsize(b));
}
