#include "tdmm.h"
#include <sys/mman.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define MAX(a, b) ((a) > (b) ? (a) : (b))

/* Forward declaration — defined later, used inside buddy helpers above. */
static void record_sample(int is_alloc);

const size_t HEAP_SIZE = 65563 + sizeof(memList);

/* ═══════════════════════════════════════════════════════════════════════════
 * Buddy allocator
 *
 * Slabs are mmap'd on demand (each BUDDY_HEAP_SIZE = 2^BUDDY_MAX_ORDER bytes)
 * and stored in buddy_slabs[].  When all slabs are full a new one is added
 * automatically, so the allocator never fails due to exhaustion.
 *
 * Blocks are always power-of-2 sized and naturally aligned within their slab.
 *
 * Address math: given a block at byte-offset `off` from its slab base with
 * order `k` (block size = 1 << k), its buddy lives at:
 *
 *      buddy_off = off ^ (1 << k)
 *
 * To find which slab a block belongs to we scan buddy_slabs[] and check
 * whether the address falls within [base, base+BUDDY_HEAP_SIZE).  This is
 * O(number of slabs) but keeps the per-block header small and the logic
 * easy to follow.
 *
 * Free lists are indexed by order (O(log n) alloc and free per slab).
 * ═══════════════════════════════════════════════════════════════════════════ */

#define BUDDY_MIN_ORDER   4                        /* minimum block  = 16 B   */
#define BUDDY_MAX_ORDER  17                        /* maximum block  = 128 KiB */
#define BUDDY_HEAP_SIZE  ((size_t)1 << BUDDY_MAX_ORDER)
#define BUDDY_MAX_SLABS  256                       /* grow on demand up to this */

/* Header stored at the start of every buddy block. */
typedef struct buddy_hdr {
    uint8_t          order;    /* log2 of this block's total size (hdr+user) */
    uint8_t          is_free;
    struct buddy_hdr *next;    /* next in free list (valid only when free)   */
} buddy_hdr_t;

/* Compile-time check: header must fit inside the minimum block. */
typedef char _buddy_hdr_size_check[
    (sizeof(buddy_hdr_t) <= (1 << BUDDY_MIN_ORDER)) ? 1 : -1];

static buddy_hdr_t *buddy_free[BUDDY_MAX_ORDER + 1]; /* global free lists     */
static void        *buddy_slabs[BUDDY_MAX_SLABS];    /* registered slab bases */
static int          buddy_n_slabs = 0;

/* ── helpers ── */

/* Round requested user size up to the smallest order whose block can hold it
 * (after subtracting the header). */
static int buddy_order_for(size_t user_size) {
    size_t total = user_size + sizeof(buddy_hdr_t);
    int order = BUDDY_MIN_ORDER;
    while (order <= BUDDY_MAX_ORDER && ((size_t)1 << order) < total)
        order++;
    return order;
}

/* Find which slab a block belongs to by scanning buddy_slabs[]. */
static void *buddy_slab_of(buddy_hdr_t *b) {
    for (int i = 0; i < buddy_n_slabs; i++) {
        char *base = (char *)buddy_slabs[i];
        if ((char *)b >= base && (char *)b < base + BUDDY_HEAP_SIZE)
            return base;
    }
    return NULL;
}

/* Return the buddy of block `b` at the given order, or NULL if out of range. */
static buddy_hdr_t *buddy_of(buddy_hdr_t *b, int order) {
    void *base = buddy_slab_of(b);
    if (!base) return NULL;
    size_t off       = (size_t)((char *)b - (char *)base);
    size_t buddy_off = off ^ ((size_t)1 << order);
    if (buddy_off + ((size_t)1 << order) > BUDDY_HEAP_SIZE)
        return NULL;
    return (buddy_hdr_t *)((char *)base + buddy_off);
}

/* Remove a specific block from its free list (order must be correct). */
static void buddy_list_remove(buddy_hdr_t *b, int order) {
    buddy_hdr_t **pp = &buddy_free[order];
    while (*pp && *pp != b)
        pp = &(*pp)->next;
    if (*pp) *pp = b->next;
}

/* Allocate and register one new slab. Returns 0 on failure. */
static int buddy_add_slab(void) {
    if (buddy_n_slabs >= BUDDY_MAX_SLABS) return 0;

    void *mem = mmap(NULL, BUDDY_HEAP_SIZE,
                     PROT_READ | PROT_WRITE,
                     MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (mem == MAP_FAILED) {
        fprintf(stderr, "buddy mmap failed\n");
        return 0;
    }

    buddy_slabs[buddy_n_slabs++] = mem;

    /* One free block covering the entire new slab. */
    buddy_hdr_t *root  = (buddy_hdr_t *)mem;
    root->order        = BUDDY_MAX_ORDER;
    root->is_free      = 1;
    root->next         = buddy_free[BUDDY_MAX_ORDER];
    buddy_free[BUDDY_MAX_ORDER] = root;

    g_stats.system_bytes  += BUDDY_HEAP_SIZE;
    g_stats.n_nodes++;
    g_stats.overhead_bytes = g_stats.n_nodes * sizeof(buddy_hdr_t);
    return 1;
}

static void buddy_init(void) {
    for (int i = 0; i <= BUDDY_MAX_ORDER; i++)
        buddy_free[i] = NULL;
    buddy_n_slabs = 0;
    buddy_add_slab();                             /* start with one slab */
}

static void *buddy_malloc(size_t user_size) {
    if (user_size == 0) return NULL;
    user_size = (user_size + 7) & ~(size_t)7;      /* 8-byte align */

    int order = buddy_order_for(user_size);
    if (order > BUDDY_MAX_ORDER) return NULL;      /* request too large for buddy */

    /* Find the smallest available order >= requested order.
     * If nothing is free, add a new slab and retry once. */
    int found = -1;
    for (int attempt = 0; attempt < 2; attempt++) {
        for (int k = order; k <= BUDDY_MAX_ORDER; k++) {
            if (buddy_free[k]) { found = k; break; }
        }
        if (found >= 0) break;
        if (!buddy_add_slab()) return NULL;        /* OOM at OS level */
    }
    if (found < 0) return NULL;

    /* Pop the block from its free list. */
    buddy_hdr_t *blk   = buddy_free[found];
    buddy_free[found]  = blk->next;
    blk->is_free       = 0;

    /* Split down to the desired order, pushing the upper half back each time. */
    while (found > order) {
        found--;
        buddy_hdr_t *split  = (buddy_hdr_t *)((char *)blk + ((size_t)1 << found));
        split->order        = (uint8_t)found;
        split->is_free      = 1;
        split->next         = buddy_free[found];
        buddy_free[found]   = split;

        g_stats.n_nodes++;
        g_stats.overhead_bytes = g_stats.n_nodes * sizeof(buddy_hdr_t);
    }

    blk->order = (uint8_t)order;

    size_t user_bytes = ((size_t)1 << order) - sizeof(buddy_hdr_t);
    g_stats.user_bytes    += user_bytes;
    g_stats.n_allocs++;
    record_sample(1);

    return (void *)(blk + 1);
}

static void buddy_free_ptr(void *ptr) {
    if (!ptr) return;

    buddy_hdr_t *blk = (buddy_hdr_t *)ptr - 1;
    int order        = blk->order;

    size_t user_bytes = ((size_t)1 << order) - sizeof(buddy_hdr_t);
    if (g_stats.user_bytes >= user_bytes)
        g_stats.user_bytes -= user_bytes;
    else
        g_stats.user_bytes = 0;

    blk->is_free = 1;

    /* Merge with buddy while possible. */
    while (order < BUDDY_MAX_ORDER) {
        buddy_hdr_t *bud = buddy_of(blk, order);
        if (!bud || !bud->is_free || bud->order != order)
            break;

        buddy_list_remove(bud, order);

        if (bud < blk) blk = bud;
        order++;
        blk->order   = (uint8_t)order;
        blk->is_free = 1;

        g_stats.n_nodes--;
        g_stats.overhead_bytes = g_stats.n_nodes * sizeof(buddy_hdr_t);
    }

    /* Push the (possibly merged) block onto its free list. */
    blk->next        = buddy_free[order];
    buddy_free[order] = blk;

    g_stats.n_frees++;
    record_sample(0);
}

alloc_strat_e  strategy;
memList       *list;
memList       *tail;
int            regions = 0;

allocator_stats_t g_stats;

/* ═══════════════════════════════════════════════════════════════════════════
 * Internal stats helpers
 * ═══════════════════════════════════════════════════════════════════════════ */

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static const char *strat_name(alloc_strat_e s) {
	switch(s) {
        case FIRST_FIT: return "first_fit";
        case BEST_FIT:  return "best_fit";
        case WORST_FIT: return "worst_fit";
        case BUDDY:     return "buddy";
        default:        return "unknown";
	}
}

void stats_reset(alloc_strat_e strat) {
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.strategy = strat;
}

static void record_sample(int is_alloc) {
    if (g_stats.n_samples >= MAX_SAMPLES) return;

    double util = (g_stats.system_bytes > 0)
        ? (double)g_stats.user_bytes / (double)g_stats.system_bytes
        : 0.0;

    stats_sample_t *s   = &g_stats.samples[g_stats.n_samples++];
    s->event_num        = g_stats.n_allocs + g_stats.n_frees;
    s->is_alloc         = is_alloc;
    s->user_bytes       = g_stats.user_bytes;
    s->system_bytes     = g_stats.system_bytes;
    s->utilization      = util;
    s->overhead_bytes   = g_stats.overhead_bytes;

    g_stats.util_sum   += util;
    g_stats.util_count++;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Allocator internals
 * ═══════════════════════════════════════════════════════════════════════════ */

static void collapseFree(memList *ist) {
    memList *tlist = ist;
    if (tlist->header.isFree && tlist->next != NULL) {
        while (tlist->next != NULL
               && tlist->next->header.isFree
               && tlist->header.region == tlist->next->header.region) {
            memList *n = tlist->next;
            tlist->header.size += n->header.size + sizeof(memList);
            tlist->next = n->next;
            if (tlist->next)
                tlist->next->prev = tlist;
            else
                tail = tlist;

            /* node was merged away */
            if (g_stats.n_nodes) g_stats.n_nodes--;
            g_stats.overhead_bytes = g_stats.n_nodes * sizeof(memList);
        }
    }
}

static void allocateMem(memList *mem, size_t requestedSize) {
    if (!mem->header.isFree) return;

    size_t totalNeeded = requestedSize + sizeof(memList);
    size_t remaining   = mem->header.size - requestedSize;

    if (remaining > sizeof(memList)) {
        memList *newnext        = (memList *)((char *)mem + totalNeeded);
        newnext->header.isFree  = 1;
        newnext->header.size    = remaining - sizeof(memList);
        newnext->header.region  = mem->header.region;
        newnext->prev           = mem;
        newnext->next           = mem->next;
        if (newnext->next)
            newnext->next->prev = newnext;

        mem->next        = newnext;
        mem->header.size = requestedSize;
        if (tail == mem)
            tail = mem->next;

        /* new node created by split */
        g_stats.n_nodes++;
        g_stats.overhead_bytes = g_stats.n_nodes * sizeof(memList);
    }

    mem->header.isFree = 0;
}

static memList *getMem(size_t size) {
    void *mem = mmap(NULL, size, PROT_READ | PROT_WRITE,
                     MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    if (mem == MAP_FAILED) {
        fprintf(stderr, "mmap failed\n");
        return NULL;
    }

    memList *ret        = (memList *)mem;
    ret->header.size    = size - sizeof(memList);
    ret->header.isFree  = 1;
    ret->header.region  = regions++;
    ret->next           = NULL;
    ret->prev           = NULL;

    /* track mmap */
    g_stats.system_bytes += size;
    g_stats.n_nodes++;
    g_stats.overhead_bytes = g_stats.n_nodes * sizeof(memList);

    return ret;
}

static void addList(memList *toAdd) {
    tail->next   = toAdd;
    toAdd->prev  = tail;
    tail         = tail->next;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Public allocator API
 * ═══════════════════════════════════════════════════════════════════════════ */

void t_init(alloc_strat_e strat) {
    strategy = strat;
    regions  = 0;
    stats_reset(strat);

    if (strat == BUDDY) {
        list = NULL;
        tail = NULL;
        buddy_n_slabs = 0;
        buddy_init();
    } else {
        list = getMem(HEAP_SIZE);
        tail = list;
    }
}

int r = 0;

void *t_malloc(size_t requestedSize) {
    if (requestedSize == 0) return NULL;

    if (strategy == BUDDY)
        return buddy_malloc(requestedSize);

    requestedSize = (requestedSize + 7) & ~7;  /* 8-byte align */

    memList *candidate = NULL;
    memList *tlist     = list;

	alloc_strat_e estrat = strategy;
	if (strategy == MIXED) {
		alloc_strat_e rr[3] = {FIRST_FIT, BEST_FIT, WORST_FIT};
		estrat = rr[r];
		r += 1;
		r = r % 3;
	}

    switch (estrat) {
        case FIRST_FIT:
            while (tlist) {
                if (tlist->header.isFree && tlist->header.size >= requestedSize) {
                    candidate = tlist; break;
                }
                tlist = tlist->next;
            }
            break;

        case BEST_FIT:
            while (tlist) {
                if (tlist->header.isFree && tlist->header.size >= requestedSize)
                    if (!candidate || tlist->header.size < candidate->header.size)
                        candidate = tlist;
                tlist = tlist->next;
            }
            break;

        case WORST_FIT:
            while (tlist) {
                if (tlist->header.isFree && tlist->header.size >= requestedSize)
                    if (!candidate || tlist->header.size > candidate->header.size)
                        candidate = tlist;
                tlist = tlist->next;
            }
            break;

        default: break;
    }

    if (!candidate) {
        memList *block = getMem(MAX(sizeof(memList) + requestedSize, HEAP_SIZE));
        if (!block) return NULL;
        addList(block);
        allocateMem(block, requestedSize);
        g_stats.user_bytes += requestedSize;
        g_stats.n_allocs++;
        record_sample(1);
        return (void *)(block + 1);
    }

    allocateMem(candidate, requestedSize);
    g_stats.user_bytes += requestedSize;
    g_stats.n_allocs++;
    record_sample(1);
    return (void *)(candidate + 1);
}

void t_free(void *ptr) {
    if (!ptr) return;

    if (strategy == BUDDY) {
        buddy_free_ptr(ptr);
        return;
    }

    memList *node = (memList *)ptr - 1;
    if (!node->header.isFree) {
        size_t freed = node->header.size;
        node->header.isFree = 1;
        collapseFree(node);
        if (node->prev && node->prev->header.isFree)
            collapseFree(node->prev);

        if (g_stats.user_bytes >= freed)
            g_stats.user_bytes -= freed;
        else
            g_stats.user_bytes = 0;
        g_stats.n_frees++;
        record_sample(0);
        return;
    }

    fprintf(stderr, "t_free: double-free or invalid pointer\n");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Speed benchmark
 * ═══════════════════════════════════════════════════════════════════════════ */

void stats_run_speed_benchmark(alloc_strat_e strat) {
    const int REPS = 500;
    t_init(strat);
    g_stats.n_speed = 0;

    for (int exp = 0; exp <= 23; exp++) {
        size_t sz             = (size_t)1 << exp;
        double malloc_total   = 0, free_total = 0;
        int    valid          = 0;

        for (int r = 0; r < REPS; r++) {
            double t0 = now_ns();
            void  *p  = t_malloc(sz);
            double t1 = now_ns();
            if (!p) continue;
            double t2 = now_ns();
            t_free(p);
            double t3 = now_ns();
            malloc_total += t1 - t0;
            free_total   += t3 - t2;
            valid++;
        }

        if (!valid) continue;
        speed_sample_t *sp = &g_stats.speed[g_stats.n_speed++];
        sp->request_size   = sz;
        sp->malloc_ns      = malloc_total / valid;
        sp->free_ns        = free_total   / valid;
    }
}

/* ═══════════════════════════════════════════════════════════════════════════
 * CSV writers
 * ═══════════════════════════════════════════════════════════════════════════ */

/* utilization_over_time.csv
   strategy, event_num, type, user_bytes, system_bytes, utilization_pct */
void stats_write_utilization_csv(const char *path, int append) {
    FILE *f = fopen(path, append ? "a" : "w");
    if (!f) { perror(path); return; }
    if (!append)
        fprintf(f, "strategy,event_num,type,user_bytes,system_bytes,utilization_pct\n");

    const char *sname = strat_name(g_stats.strategy);
    for (unsigned long i = 0; i < g_stats.n_samples; i++) {
        stats_sample_t *s = &g_stats.samples[i];
        fprintf(f, "%s,%lu,%s,%zu,%zu,%.4f\n",
                sname, s->event_num,
                s->is_alloc ? "alloc" : "free",
                s->user_bytes, s->system_bytes,
                s->utilization * 100.0);
    }
    fclose(f);
}

/* speed_vs_size.csv
   strategy, size_bytes, malloc_ns, free_ns */
void stats_write_speed_csv(const char *path, int append) {
    FILE *f = fopen(path, append ? "a" : "w");
    if (!f) { perror(path); return; }
    if (!append)
        fprintf(f, "strategy,size_bytes,malloc_ns,free_ns\n");

    const char *sname = strat_name(g_stats.strategy);
    for (int i = 0; i < g_stats.n_speed; i++) {
        speed_sample_t *sp = &g_stats.speed[i];
        fprintf(f, "%s,%zu,%.2f,%.2f\n",
                sname, sp->request_size, sp->malloc_ns, sp->free_ns);
    }
    fclose(f);
}

/* overhead_over_time.csv
   strategy, event_num, n_nodes, overhead_bytes, system_bytes, overhead_pct */
void stats_write_overhead_csv(const char *path, int append) {
    FILE *f = fopen(path, append ? "a" : "w");
    if (!f) { perror(path); return; }
    if (!append)
        fprintf(f, "strategy,event_num,n_nodes,overhead_bytes,system_bytes,overhead_pct\n");

    const char *sname = strat_name(g_stats.strategy);
    for (unsigned long i = 0; i < g_stats.n_samples; i++) {
        stats_sample_t *s = &g_stats.samples[i];
        double pct = s->system_bytes > 0
            ? (double)s->overhead_bytes / s->system_bytes * 100.0
            : 0.0;
        /* derive n_nodes from overhead_bytes at sample time */
        size_t n = (sizeof(memList) > 0) ? s->overhead_bytes / sizeof(memList) : 0;
        fprintf(f, "%s,%lu,%zu,%zu,%zu,%.4f\n",
                sname, s->event_num, n,
                s->overhead_bytes, s->system_bytes, pct);
    }
    fclose(f);
}

/* avg_utilization.csv
   strategy, avg_utilization_pct, total_allocs, total_frees, final_system_bytes */
void stats_write_avg_util_csv(const char *path, int append) {
    FILE *f = fopen(path, append ? "a" : "w");
    if (!f) { perror(path); return; }
    if (!append)
        fprintf(f, "strategy,avg_utilization_pct,total_allocs,total_frees,final_system_bytes\n");

    double avg = g_stats.util_count > 0
        ? g_stats.util_sum / (double)g_stats.util_count * 100.0
        : 0.0;
    fprintf(f, "%s,%.4f,%lu,%lu,%zu\n",
            strat_name(g_stats.strategy), avg,
            g_stats.n_allocs, g_stats.n_frees, g_stats.system_bytes);
    fclose(f);
}
