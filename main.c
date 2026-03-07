#include "libtdmm/tdmm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLOTS    256
#define OPS      2000

static void run_workload_random(void) {
    void  *ptrs[SLOTS];
    memset(ptrs, 0, sizeof(ptrs));
    srand(12345);

    for (int op = 0; op < OPS; op++) {
        int slot = rand() % SLOTS;
        if (ptrs[slot]) {
            t_free(ptrs[slot]);
            ptrs[slot] = NULL;
        } else {
            size_t sz = (size_t)(rand() % 16384) + 8;
            ptrs[slot] = t_malloc(sz);
        }
    }
    for (int i = 0; i < SLOTS; i++)
        if (ptrs[i]) { t_free(ptrs[i]); ptrs[i] = NULL; }
}

static void run_workload_small(void) {
    const int N = 512;
    void *ptrs[512];
    memset(ptrs, 0, sizeof(ptrs));

    /* Allocate all */
    for (int i = 0; i < N; i++)
        ptrs[i] = t_malloc(64);

    /* Free every other one to fragment */
    for (int i = 0; i < N; i += 2)
        if (ptrs[i]) { t_free(ptrs[i]); ptrs[i] = NULL; }

    /* Re-allocate slightly larger to stress coalescing */
    for (int i = 0; i < N; i += 2)
        ptrs[i] = t_malloc(80);

    /* Free all */
    for (int i = 0; i < N; i++)
        if (ptrs[i]) { t_free(ptrs[i]); ptrs[i] = NULL; }
}

static void run_workload_large_small(void) {
    void *large[8];
    for (int i = 0; i < 8; i++)
        large[i] = t_malloc(4096);
    for (int i = 0; i < 8; i++)
        t_free(large[i]);

    void *small_ptrs[64];
    for (int i = 0; i < 64; i++)
        small_ptrs[i] = t_malloc(64);
    for (int i = 0; i < 64; i++)
        t_free(small_ptrs[i]);
}

static void run_workload_pow2(void) {
    void *ptrs[24];
    memset(ptrs, 0, sizeof(ptrs));
    for (int exp = 0; exp < 24; exp++) {
        size_t sz = (size_t)1 << exp;
        ptrs[exp] = t_malloc(sz);
    }
    for (int exp = 23; exp >= 0; exp--)
        if (ptrs[exp]) t_free(ptrs[exp]);
}


int main(void) {
    alloc_strat_e strategies[] = { FIRST_FIT, BEST_FIT, WORST_FIT, BUDDY, MIXED };
    const char   *names[]      = { "FIRST_FIT","BEST_FIT","WORST_FIT","BUDDY","MIXED" };
    const int     N            = 5;

    printf("=== Workload 1: Random mixed alloc/free ===\n");
    for (int i = 0; i < N; i++) {
        t_init(strategies[i]);
        run_workload_random();
        stats_write_utilization_csv("utilization_over_time.csv", i > 0);
        stats_write_overhead_csv   ("overhead_over_time.csv",    i > 0);
        stats_write_avg_util_csv   ("avg_utilization.csv",       i > 0);
        printf("  %-12s  events=%lu  avg_util=%.2f%%\n",
               names[i], g_stats.n_samples,
               g_stats.util_count > 0
                   ? g_stats.util_sum / g_stats.util_count * 100.0 : 0.0);
    }

    printf("\n=== Workload 2: Small uniform + fragmentation ===\n");
    for (int i = 0; i < N; i++) {
        t_init(strategies[i]);
        run_workload_small();
        stats_write_utilization_csv("utilization_small.csv", i > 0);
        stats_write_overhead_csv   ("overhead_small.csv",    i > 0);
        stats_write_avg_util_csv   ("avg_util_small.csv",    i > 0);
        printf("  %-12s  events=%lu  avg_util=%.2f%%\n",
               names[i], g_stats.n_samples,
               g_stats.util_count > 0
                   ? g_stats.util_sum / g_stats.util_count * 100.0 : 0.0);
    }

    printf("\n=== Workload 3: Large then small (coalescing) ===\n");
    for (int i = 0; i < N; i++) {
        t_init(strategies[i]);
        run_workload_large_small();
        stats_write_utilization_csv("utilization_largesm.csv", i > 0);
        stats_write_avg_util_csv   ("avg_util_largesm.csv",    i > 0);
        printf("  %-12s  events=%lu  avg_util=%.2f%%\n",
               names[i], g_stats.n_samples,
               g_stats.util_count > 0
                   ? g_stats.util_sum / g_stats.util_count * 100.0 : 0.0);
    }

    printf("\n=== Workload 4: Power-of-2 staircase ===\n");
    for (int i = 0; i < N; i++) {
        t_init(strategies[i]);
        run_workload_pow2();
        stats_write_avg_util_csv("avg_util_pow2.csv", i > 0);
        printf("  %-12s  events=%lu  avg_util=%.2f%%\n",
               names[i], g_stats.n_samples,
               g_stats.util_count > 0
                   ? g_stats.util_sum / g_stats.util_count * 100.0 : 0.0);
    }

    printf("\n=== Speed benchmark (all strategies) ===\n");
    for (int i = 0; i < N; i++) {
        stats_run_speed_benchmark(strategies[i]);
        stats_write_speed_csv("speed_vs_size.csv", i > 0);
        printf("  %-12s  speed samples=%d\n", names[i], g_stats.n_speed);
    }

    printf("\nCSVs written:\n");
    printf("  utilization_over_time.csv\n");
    printf("  overhead_over_time.csv\n");
    printf("  avg_utilization.csv\n");
    printf("  utilization_small.csv\n");
    printf("  overhead_small.csv\n");
    printf("  avg_util_small.csv\n");
    printf("  utilization_largesm.csv\n");
    printf("  avg_util_largesm.csv\n");
    printf("  avg_util_pow2.csv\n");
    printf("  speed_vs_size.csv\n");
    return 0;
}
