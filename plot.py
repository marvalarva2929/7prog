#!/usr/bin/env python3
"""
plot_tdmm.py  –  Generate graphs from TDMM allocator benchmark CSVs.

Usage:
    python3 plot_tdmm.py [--csv-dir DIR] [--out-dir DIR]

Defaults:
    --csv-dir  .   (current directory)
    --out-dir  ./plots

Produces one PNG per chart in the output directory.
"""

import argparse
import collections
import csv
import os
import sys

# ── optional dependency check ────────────────────────────────────────────────
try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
    import matplotlib.ticker as ticker
except ImportError:
    sys.exit("matplotlib is required.  Run:  pip install matplotlib")

# ── constants ─────────────────────────────────────────────────────────────────
COLOURS = {
    "first_fit":  "#2196F3",
    "best_fit":   "#4CAF50",
    "worst_fit":  "#F44336",
    "buddy":      "#FF9800",
    "mixed":      "#9C27B0",
}
LABELS = {
    "first_fit":  "First Fit",
    "best_fit":   "Best Fit",
    "worst_fit":  "Worst Fit",
    "buddy":      "Buddy",
    "mixed":      "Mixed",
}
ORDER = ["first_fit", "best_fit", "worst_fit", "buddy", "mixed"]

# ── CLI ───────────────────────────────────────────────────────────────────────
parser = argparse.ArgumentParser(description="Plot TDMM benchmark CSVs.")
parser.add_argument("--csv-dir", default=".", help="Directory containing CSV files")
parser.add_argument("--out-dir", default="plots", help="Directory to write PNG files")
args = parser.parse_args()

CSV_DIR = args.csv_dir
OUT_DIR = args.out_dir
os.makedirs(OUT_DIR, exist_ok=True)

def csv_path(name):
    return os.path.join(CSV_DIR, name)

def out_path(name):
    return os.path.join(OUT_DIR, name)

# ── CSV loaders ───────────────────────────────────────────────────────────────

def load_avg_util(filename):
    """Returns {strategy: avg_utilization_pct}"""
    result = {}
    path = csv_path(filename)
    if not os.path.exists(path):
        return result
    with open(path) as f:
        for row in csv.DictReader(f):
            result[row["strategy"]] = float(row["avg_utilization_pct"])
    return result

def load_time_series(filename, y_col):
    """Returns {strategy: [(event_num, y_value), ...]} sorted by event_num."""
    result = collections.defaultdict(list)
    path = csv_path(filename)
    if not os.path.exists(path):
        return result
    with open(path) as f:
        for row in csv.DictReader(f):
            result[row["strategy"]].append(
                (int(row["event_num"]), float(row[y_col]))
            )
    for k in result:
        result[k].sort()
    return dict(result)

def load_speed(filename):
    """Returns {strategy: [(size_bytes, malloc_ns, free_ns), ...]}"""
    result = collections.defaultdict(list)
    path = csv_path(filename)
    if not os.path.exists(path):
        return result
    with open(path) as f:
        for row in csv.DictReader(f):
            result[row["strategy"]].append((
                int(row["size_bytes"]),
                float(row["malloc_ns"]),
                float(row["free_ns"]),
            ))
    for k in result:
        result[k].sort()
    return dict(result)

def load_overhead(filename):
    """Returns {strategy: [(event_num, overhead_pct), ...]}"""
    return load_time_series(filename, "overhead_pct")

# ── plotting helpers ──────────────────────────────────────────────────────────

def save(fig, filename):
    path = out_path(filename)
    fig.savefig(path, dpi=150, bbox_inches="tight")
    plt.close(fig)
    print(f"  Saved: {path}")


def bar_chart(data, title, ylabel, filename, note=None):
    """Grouped bar chart comparing strategies on a single scalar metric."""
    present = [s for s in ORDER if s in data]
    vals    = [data[s] for s in present]
    lbls    = [LABELS[s] for s in present]
    clrs    = [COLOURS[s] for s in present]

    fig, ax = plt.subplots(figsize=(8, 4))
    bars = ax.bar(lbls, vals, color=clrs, edgecolor="white", linewidth=0.8, width=0.55)

    for bar, v in zip(bars, vals):
        ax.text(bar.get_x() + bar.get_width() / 2,
                bar.get_height() + max(vals) * 0.015,
                f"{v:.1f}%", ha="center", va="bottom", fontsize=9)

    ax.set_title(title, fontsize=13, fontweight="bold", pad=10)
    ax.set_ylabel(ylabel, fontsize=10)
    ax.set_ylim(0, max(vals) * 1.22 + 1)
    ax.grid(axis="y", linestyle="--", alpha=0.4)
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)

    if note:
        fig.text(0.5, -0.04, note, ha="center", fontsize=8, color="grey",
                 style="italic")

    plt.tight_layout()
    save(fig, filename)


def line_chart(series, title, xlabel, ylabel, filename,
               xlog=False, note=None, hline=None):
    """Line chart; series = {strategy: [(x, y), ...]}"""
    fig, ax = plt.subplots(figsize=(9, 4.5))

    for strat in ORDER:
        if strat not in series:
            continue
        pts = series[strat]
        xs  = [p[0] for p in pts]
        ys  = [p[1] for p in pts]
        ax.plot(xs, ys, label=LABELS[strat],
                color=COLOURS[strat], linewidth=1.8)

    if xlog:
        ax.set_xscale("log", base=2)
        ax.xaxis.set_major_formatter(
            ticker.FuncFormatter(lambda v, _: f"{int(v):,}" if v >= 1 else str(v))
        )

    if hline is not None:
        ax.axhline(hline, linestyle=":", color="black", linewidth=0.8, alpha=0.6)

    ax.set_title(title, fontsize=13, fontweight="bold", pad=10)
    ax.set_xlabel(xlabel, fontsize=10)
    ax.set_ylabel(ylabel, fontsize=10)
    ax.legend(fontsize=9, loc="upper right")
    ax.grid(linestyle="--", alpha=0.3)
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)

    if note:
        fig.text(0.5, -0.04, note, ha="center", fontsize=8, color="grey",
                 style="italic")

    plt.tight_layout()
    save(fig, filename)


def multi_bar_chart(datasets, titles, suptitle, filename):
    """Side-by-side bar subplots for multiple workloads."""
    n    = len(datasets)
    fig, axes = plt.subplots(1, n, figsize=(4.5 * n, 4), sharey=False)
    if n == 1:
        axes = [axes]

    for ax, data, title in zip(axes, datasets, titles):
        present = [s for s in ORDER if s in data]
        vals    = [data[s] for s in present]
        lbls    = [LABELS[s] for s in present]
        clrs    = [COLOURS[s] for s in present]

        bars = ax.bar(lbls, vals, color=clrs, edgecolor="white",
                      linewidth=0.8, width=0.55)
        for bar, v in zip(bars, vals):
            ax.text(bar.get_x() + bar.get_width() / 2,
                    bar.get_height() + max(vals) * 0.02,
                    f"{v:.1f}%", ha="center", va="bottom", fontsize=8)

        ax.set_title(title, fontsize=10, fontweight="bold")
        ax.set_ylim(0, max(vals) * 1.28 + 1)
        ax.tick_params(axis="x", labelsize=8, rotation=15)
        ax.grid(axis="y", linestyle="--", alpha=0.35)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
        ax.set_ylabel("Avg utilization (%)", fontsize=9)

    fig.suptitle(suptitle, fontsize=13, fontweight="bold", y=1.02)
    plt.tight_layout()
    save(fig, filename)


def speed_chart(speed_data, metric, title, filename):
    """Log-x line chart for malloc or free latency."""
    series = {}
    for strat, pts in speed_data.items():
        idx = 1 if metric == "malloc" else 2
        series[strat] = [(p[0], p[idx]) for p in pts]
    line_chart(series, title,
               "Request size (bytes)", "Avg latency (ns)",
               filename, xlog=True,
               note="X-axis is log₂ scale")


def scatter_util_vs_speed(avg_util, speed_data, filename):
    """Scatter: avg utilization vs avg malloc latency (at 128 B)."""
    fig, ax = plt.subplots(figsize=(7, 5))

    for strat in ORDER:
        if strat not in avg_util or strat not in speed_data:
            continue
        util  = avg_util[strat]
        pts   = {p[0]: p[1] for p in speed_data[strat]}
        # pick closest to 128 B
        sz    = min(pts.keys(), key=lambda k: abs(k - 128))
        lat   = pts[sz]
        ax.scatter(lat, util, color=COLOURS[strat], s=120, zorder=5,
                   label=LABELS[strat])
        ax.annotate(LABELS[strat], (lat, util),
                    textcoords="offset points", xytext=(6, 4),
                    fontsize=9, color=COLOURS[strat])

    ax.set_title("Utilization vs. Malloc Latency @ 128 B",
                 fontsize=13, fontweight="bold", pad=10)
    ax.set_xlabel("Avg malloc latency (ns)", fontsize=10)
    ax.set_ylabel("Avg utilization — W1 random workload (%)", fontsize=10)
    ax.grid(linestyle="--", alpha=0.35)
    ax.spines["top"].set_visible(False)
    ax.spines["right"].set_visible(False)
    plt.tight_layout()
    save(fig, filename)


def alloc_free_split_chart(util_series, filename):
    """Stacked area chart separating alloc events from free events."""
    fig, axes = plt.subplots(len(ORDER), 1,
                              figsize=(10, 2.5 * len(ORDER)),
                              sharex=False)

    for ax, strat in zip(axes, ORDER):
        if strat not in util_series:
            ax.set_visible(False)
            continue
        pts = util_series[strat]
        xs  = [p[0] for p in pts]
        ys  = [p[1] for p in pts]
        ax.fill_between(xs, ys, alpha=0.35, color=COLOURS[strat])
        ax.plot(xs, ys, color=COLOURS[strat], linewidth=1.2,
                label=LABELS[strat])
        ax.set_ylabel("Util %", fontsize=8)
        ax.set_ylim(0, 105)
        ax.legend(loc="upper right", fontsize=8)
        ax.grid(linestyle="--", alpha=0.25)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)

    axes[-1].set_xlabel("Event number", fontsize=10)
    fig.suptitle("Utilization Over Time — Per Strategy",
                 fontsize=13, fontweight="bold", y=1.01)
    plt.tight_layout()
    save(fig, filename)


# ════════════════════════════════════════════════════════════════════════════
# Load all CSVs
# ════════════════════════════════════════════════════════════════════════════

print(f"\nReading CSVs from: {os.path.abspath(CSV_DIR)}")

avg_w1   = load_avg_util("avg_utilization.csv")
avg_w2   = load_avg_util("avg_util_small.csv")
avg_w3   = load_avg_util("avg_util_largesm.csv")
avg_w4   = load_avg_util("avg_util_pow2.csv")

util_ts  = load_time_series("utilization_over_time.csv",  "utilization_pct")
util_sm  = load_time_series("utilization_small.csv",      "utilization_pct")
util_lg  = load_time_series("utilization_largesm.csv",    "utilization_pct")

oh_ts    = load_overhead("overhead_over_time.csv")
oh_sm    = load_overhead("overhead_small.csv")

spd      = load_speed("speed_vs_size.csv")

found = sum(1 for d in [avg_w1, avg_w2, avg_w3, avg_w4, util_ts, spd] if d)
if found == 0:
    sys.exit(f"No CSV files found in '{CSV_DIR}'. "
             "Run the allocator benchmark first (./run_main or bash my_tests.sh).")

print(f"Writing plots to:  {os.path.abspath(OUT_DIR)}\n")

# ════════════════════════════════════════════════════════════════════════════
# Generate charts
# ════════════════════════════════════════════════════════════════════════════

# 1. Bar: avg utilization per workload
if avg_w1:
    bar_chart(avg_w1,
              "W1 – Random Workload: Average Utilization",
              "Avg utilization (%)",
              "01_avg_util_w1_random.png",
              note="2 000 random alloc/free ops, sizes 8–16 384 B")

if avg_w2:
    bar_chart(avg_w2,
              "W2 – Fragmentation Stress: Average Utilization",
              "Avg utilization (%)",
              "02_avg_util_w2_frag.png",
              note="512 × 64 B alloc, free evens, re-alloc 80 B")

if avg_w3:
    bar_chart(avg_w3,
              "W3 – Large then Small: Average Utilization",
              "Avg utilization (%)",
              "03_avg_util_w3_largesm.png",
              note="8 × 4 096 B freed, then 64 × 64 B")

if avg_w4:
    bar_chart(avg_w4,
              "W4 – Power-of-2 Staircase: Average Utilization",
              "Avg utilization (%)",
              "04_avg_util_w4_pow2.png",
              note="Alloc sizes 1 B … 8 MB in doubling steps")

# 2. Side-by-side bars across all workloads
loaded_multi = [(d, t) for d, t in [
    (avg_w1, "W1 Random"),
    (avg_w2, "W2 Frag"),
    (avg_w3, "W3 Large/Sm"),
    (avg_w4, "W4 Pow-2"),
] if d]
if loaded_multi:
    datas, titles = zip(*loaded_multi)
    multi_bar_chart(list(datas), list(titles),
                    "Average Utilization Across All Workloads",
                    "05_all_workloads_util_comparison.png")

# 3. Utilization over time – W1
if util_ts:
    line_chart(util_ts,
               "W1 – Utilization Over Time",
               "Event number", "Utilization (%)",
               "06_util_over_time_w1.png")

# 4. Utilization over time – W2 fragmentation
if util_sm:
    line_chart(util_sm,
               "W2 – Utilization Over Time (Fragmentation Workload)",
               "Event number", "Utilization (%)",
               "07_util_over_time_w2_frag.png")

# 5. Utilization over time – W3
if util_lg:
    line_chart(util_lg,
               "W3 – Utilization Over Time (Large/Small Workload)",
               "Event number", "Utilization (%)",
               "08_util_over_time_w3_largesm.png")

# 6. Per-strategy stacked area – W1
if util_ts:
    alloc_free_split_chart(util_ts,
                           "09_util_per_strategy_area_w1.png")

# 7. Overhead % over time – W1
if oh_ts:
    line_chart(oh_ts,
               "W1 – Metadata Overhead Over Time",
               "Event number", "Overhead (% of system bytes)",
               "10_overhead_over_time_w1.png",
               note="Overhead = total memList header bytes / system bytes")

# 8. Overhead % over time – W2
if oh_sm:
    line_chart(oh_sm,
               "W2 – Metadata Overhead Over Time (Fragmentation Workload)",
               "Event number", "Overhead (% of system bytes)",
               "11_overhead_over_time_w2.png")

# 9. Speed: malloc latency vs size
if spd:
    speed_chart(spd, "malloc",
                "t_malloc Latency vs. Request Size",
                "12_malloc_latency_vs_size.png")

# 10. Speed: free latency vs size
if spd:
    speed_chart(spd, "free",
                "t_free Latency vs. Request Size",
                "13_free_latency_vs_size.png")

# 11. Combined malloc + free on same chart
if spd:
    fig, axes = plt.subplots(1, 2, figsize=(13, 5), sharey=False)
    for ax, metric, title in [
        (axes[0], 1, "t_malloc Latency"),
        (axes[1], 2, "t_free Latency"),
    ]:
        for strat in ORDER:
            if strat not in spd:
                continue
            pts = sorted(spd[strat])
            xs  = [p[0] for p in pts]
            ys  = [p[metric] for p in pts]
            ax.plot(xs, ys, label=LABELS[strat],
                    color=COLOURS[strat], linewidth=1.8)
        ax.set_xscale("log", base=2)
        ax.xaxis.set_major_formatter(
            ticker.FuncFormatter(lambda v, _: f"{int(v):,}" if v >= 1 else str(v)))
        ax.set_title(title, fontsize=11, fontweight="bold")
        ax.set_xlabel("Request size (bytes)", fontsize=10)
        ax.set_ylabel("Avg latency (ns)", fontsize=10)
        ax.legend(fontsize=9)
        ax.grid(linestyle="--", alpha=0.3)
        ax.spines["top"].set_visible(False)
        ax.spines["right"].set_visible(False)
    fig.suptitle("Allocation Speed: malloc vs. free (log₂ x-axis)",
                 fontsize=13, fontweight="bold", y=1.01)
    plt.tight_layout()
    save(fig, "14_speed_malloc_and_free_combined.png")

# 12. Scatter: utilization vs latency trade-off
if avg_w1 and spd:
    scatter_util_vs_speed(avg_w1, spd,
                          "15_utilization_vs_latency_tradeoff.png")

# ── done ──────────────────────────────────────────────────────────────────────
print(f"\nDone — {len(os.listdir(OUT_DIR))} plots written to '{OUT_DIR}/'")
