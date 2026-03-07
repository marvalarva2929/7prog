#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <time.h>
#include "libtdmm/tdmm.h"

 int pass_count = 0;
 int fail_count = 0;

#define CHECK(cond, msg) do {                                      \
    if (cond) { printf("  [PASS] %s\n", msg); pass_count++; }     \
    else       { printf("  [FAIL] %s\n", msg); fail_count++; }    \
} while(0)

 void section(const char *s) { printf("\n── %s ──\n", s); }

/* ── helpers ─────────────────────────────────────────────────────────────── */

static double now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e9 + ts.tv_nsec;
}


void test_basic_alloc_free(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Basic alloc/free [%s]", name);
    section(buf);

    t_init(strat);

    void *p1 = t_malloc(64);
    CHECK(p1 != NULL, "t_malloc(64) returns non-NULL");

    /* write and read back */
    memset(p1, 0xAB, 64);
    unsigned char *bytes = (unsigned char *)p1;
    int ok = 1;
    for (int i = 0; i < 64; i++) if (bytes[i] != 0xAB) { ok = 0; break; }
    CHECK(ok, "Written bytes survive in allocated block");

    t_free(p1);
    CHECK(1, "t_free did not crash");

    void *p2 = t_malloc(64);
    CHECK(p2 != NULL, "t_malloc after free returns non-NULL");
    t_free(p2);
}

void test_null_and_zero(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "NULL / zero [%s]", name);
    section(buf);

    t_init(strat);

    void *p = t_malloc(0);
    CHECK(p == NULL, "t_malloc(0) returns NULL");

    t_free(NULL);  /* must not crash */
    CHECK(1, "t_free(NULL) does not crash");
}

 void test_multiple_allocs(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Multiple allocs [%s]", name);
    section(buf);

    t_init(strat);
    const int N = 50;
    void *ptrs[50];

    for (int i = 0; i < N; i++) {
        ptrs[i] = t_malloc(128);
        CHECK(ptrs[i] != NULL, "t_malloc(128) succeeds");
    }

    /* Check no two pointers overlap */
    int overlap = 0;
    for (int i = 0; i < N && !overlap; i++)
        for (int j = i+1; j < N && !overlap; j++) {
            char *a = (char *)ptrs[i], *b = (char *)ptrs[j];
            if (!((a + 128 <= b) || (b + 128 <= a))) overlap = 1;
        }
    CHECK(!overlap, "No two allocations overlap");

    for (int i = 0; i < N; i++) t_free(ptrs[i]);
    CHECK(1, "All frees completed");
}

 void test_coalescing(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Coalescing [%s]", name);
    section(buf);

    t_init(strat);

    void *a = t_malloc(128);
    void *b = t_malloc(128);
    void *c = t_malloc(128);

    CHECK(a && b && c, "Alloc a,b,c succeed");

    t_free(a);
    t_free(b);
    t_free(c);

    /* After freeing all, a large alloc should succeed (coalesced space) */
    void *big = t_malloc(300);
    CHECK(big != NULL, "Large alloc succeeds after coalescing a+b+c");
    if (big) t_free(big);
}

 void test_reuse_after_free(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Reuse after free [%s]", name);
    section(buf);

    t_init(strat);

    void *p = t_malloc(256);
    CHECK(p != NULL, "Initial alloc succeeds");
    t_free(p);

    void *q = t_malloc(256);
    CHECK(q != NULL, "Re-alloc same size succeeds");
    /* On most strategies q == p (block reused) */
    t_free(q);
}

 void test_fragmentation(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Fragmentation pattern [%s]", name);
    section(buf);

    t_init(strat);
    const int N = 64;
    void *ptrs[64];

    for (int i = 0; i < N; i++)
        ptrs[i] = t_malloc(64);

    /* free every other block */
    for (int i = 0; i < N; i += 2)
        if (ptrs[i]) t_free(ptrs[i]);

    /* allocate slightly larger to use freed gaps */
    int alloc_ok = 1;
    for (int i = 0; i < N/2; i++) {
        void *p = t_malloc(48);
        if (!p) alloc_ok = 0;
        else t_free(p);
    }
    CHECK(alloc_ok, "Allocs after fragmentation succeed");

    for (int i = 1; i < N; i += 2)
        t_free(ptrs[i]);
}

 void test_stats_tracking(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Stats tracking [%s]", name);
    section(buf);

    t_init(strat);

    size_t before_sys = g_stats.system_bytes;
    void *p1 = t_malloc(100);
    void *p2 = t_malloc(200);

    CHECK(g_stats.n_allocs == 2, "n_allocs == 2 after two mallocs");
    CHECK(g_stats.user_bytes >= 300, "user_bytes >= 300 after two mallocs");
    CHECK(g_stats.system_bytes >= before_sys, "system_bytes grew");

    t_free(p1);
    t_free(p2);

    CHECK(g_stats.n_frees == 2, "n_frees == 2 after two frees");
    CHECK(g_stats.user_bytes == 0, "user_bytes == 0 after freeing all");
}

 void test_buddy_power_of_two(void) {
    section("Buddy: allocations are power-of-2 sized");
    t_init(BUDDY);

    /* Buddy rounds up to next power of 2, so internal size should be >= request */
    void *p1 = t_malloc(100);   /* rounded to 128 */
    void *p2 = t_malloc(500);   /* rounded to 512 */
    void *p3 = t_malloc(1000);  /* rounded to 1024 */

    CHECK(p1 != NULL, "Buddy alloc 100 bytes");
    CHECK(p2 != NULL, "Buddy alloc 500 bytes");
    CHECK(p3 != NULL, "Buddy alloc 1000 bytes");

    /* Write to ensure usability */
    if (p1) memset(p1, 0x11, 100);
    if (p2) memset(p2, 0x22, 500);
    if (p3) memset(p3, 0x33, 1000);
    CHECK(1, "Wrote to all buddy-allocated regions");

    if (p3) t_free(p3);
    if (p2) t_free(p2);
    if (p1) t_free(p1);
    CHECK(1, "Buddy frees completed");
}

 void test_mixed_round_robin(void) {
    section("Mixed: round-robin cycles through strategies");
    t_init(MIXED);

    /* After 9 allocs (3 full cycles) stats should show 9 allocs */
    void *ptrs[9];
    for (int i = 0; i < 9; i++)
        ptrs[i] = t_malloc(64);

    CHECK(g_stats.n_allocs == 9, "Mixed: 9 allocs recorded");

    for (int i = 0; i < 9; i++)
        if (ptrs[i]) t_free(ptrs[i]);
    CHECK(g_stats.n_frees == 9, "Mixed: 9 frees recorded");
}

 void test_large_alloc(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Large alloc (>heap) [%s]", name);
    section(buf);

    t_init(strat);
    /* Larger than default HEAP_SIZE to force a new mmap */
    void *p = t_malloc(200000);
    CHECK(p != NULL, "t_malloc(200000) succeeds (new mmap region)");
    if (p) {
        memset(p, 0x55, 200000);
        t_free(p);
        CHECK(1, "Large alloc written and freed successfully");
    }
}

 void test_many_small_allocs(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Many small allocs (8 bytes) [%s]", name);
    section(buf);

    t_init(strat);
    const int N = 200;
    void *ptrs[200];
    int all_ok = 1;

    for (int i = 0; i < N; i++) {
        ptrs[i] = t_malloc(8);
        if (!ptrs[i]) all_ok = 0;
    }
    CHECK(all_ok, "200 x 8-byte allocs all succeed");

    for (int i = N-1; i >= 0; i--)
        if (ptrs[i]) t_free(ptrs[i]);
    CHECK(1, "All freed in reverse order");
}

 void bench_throughput(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Throughput [%s]", name);
    section(buf);

    t_init(strat);

    const int   N   = 1000;
    const size_t SZ = 128;
    void *ptrs[1000];

    double t0 = now_ns();
    for (int i = 0; i < N; i++) ptrs[i] = t_malloc(SZ);
    double t1 = now_ns();
    for (int i = 0; i < N; i++) if (ptrs[i]) t_free(ptrs[i]);
    double t2 = now_ns();

    double alloc_ns = (t1 - t0) / N;
    double free_ns  = (t2 - t1) / N;
    printf("  avg t_malloc: %.1f ns/op   avg t_free: %.1f ns/op\n",
           alloc_ns, free_ns);
    CHECK(alloc_ns < 50000, "t_malloc avg < 50 us");
    CHECK(free_ns  < 50000, "t_free  avg < 50 us");
}

 void bench_fragmentation_rate(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Fragmentation rate [%s]", name);
    section(buf);

    t_init(strat);

    /* Allocate 100 x 64B, free even indices, then try 50 x 80B */
    void *ptrs[100];
    for (int i = 0; i < 100; i++) ptrs[i] = t_malloc(64);
    for (int i = 0; i < 100; i += 2) { t_free(ptrs[i]); ptrs[i] = NULL; }

    int succeeded = 0;
    for (int i = 0; i < 50; i++) {
        void *p = t_malloc(80);
        if (p) { succeeded++; t_free(p); }
    }
    printf("  %d/50 re-allocs succeeded after fragmentation\n", succeeded);
    CHECK(succeeded > 0, "At least some re-allocs succeed post-fragmentation");

    for (int i = 1; i < 100; i += 2) if (ptrs[i]) t_free(ptrs[i]);
}

 void bench_avg_utilization(alloc_strat_e strat, const char *name) {
    char buf[64];
    snprintf(buf, sizeof(buf), "Avg utilization [%s]", name);
    section(buf);

    t_init(strat);

    /* Random workload */
    void *ptrs[128];
    memset(ptrs, 0, sizeof(ptrs));
    srand(42);
    for (int op = 0; op < 1000; op++) {
        int slot = rand() % 128;
        if (ptrs[slot]) { t_free(ptrs[slot]); ptrs[slot] = NULL; }
        else { ptrs[slot] = t_malloc((size_t)(rand() % 4096) + 8); }
    }
    for (int i = 0; i < 128; i++)
        if (ptrs[i]) { t_free(ptrs[i]); ptrs[i] = NULL; }

    double avg = g_stats.util_count > 0
        ? g_stats.util_sum / (double)g_stats.util_count * 100.0 : 0.0;
    printf("  avg utilization: %.2f%%\n", avg);
    CHECK(avg > 0.0, "Average utilization > 0%%");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Main
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void) {
    alloc_strat_e strats[] = { FIRST_FIT, BEST_FIT, WORST_FIT, BUDDY, MIXED };
    const char   *names[]  = { "FIRST_FIT","BEST_FIT","WORST_FIT","BUDDY","MIXED" };
    const int     N        = 5;

    /* ── Unit tests for each strategy ── */
    for (int i = 0; i < N; i++) {
        test_basic_alloc_free (strats[i], names[i]);
        test_null_and_zero    (strats[i], names[i]);
        test_multiple_allocs  (strats[i], names[i]);
        test_coalescing       (strats[i], names[i]);
        test_reuse_after_free (strats[i], names[i]);
        test_fragmentation    (strats[i], names[i]);
        test_stats_tracking   (strats[i], names[i]);
        test_large_alloc      (strats[i], names[i]);
        test_many_small_allocs(strats[i], names[i]);
    }

    /* ── Strategy-specific unit tests ── */
    test_buddy_power_of_two();
    test_mixed_round_robin();

    /* ── Performance benchmarks ── */
    for (int i = 0; i < N; i++) {
        bench_throughput         (strats[i], names[i]);
        bench_fragmentation_rate (strats[i], names[i]);
        bench_avg_utilization    (strats[i], names[i]);
    }

    /* ── Summary ── */
    printf("Results: %d passed,  %d failed\n",
           pass_count, fail_count);

    return fail_count > 0 ? 1 : 0;
}
