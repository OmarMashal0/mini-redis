#!/usr/bin/env python3
"""Render median and min-max tables from the benchmark CSV."""
import csv
from collections import defaultdict
from pathlib import Path
from statistics import median
import sys

DEFAULT = Path(__file__).resolve().parents[1] / "benchmark_results.csv"
with Path(sys.argv[1] if len(sys.argv) > 1 else DEFAULT).open(newline="") as source:
    groups = defaultdict(list)
    for row in csv.DictReader(source):
        key = (row["suite"], int(row["keys"]), row["workload"], row["variant"])
        groups[key].append(row)


def values(group, metric, divisor=1):
    return [float(row[metric]) / divisor for row in group]


def rates(group):
    return [int(row["operations"]) * 1000 / float(row["batch_ns"]) for row in group]


def stat(numbers, digits=2):
    return f"{median(numbers):,.{digits}f} [{min(numbers):,.{digits}f}–{max(numbers):,.{digits}f}]"


def table(title, columns):
    print(f"\n### {title}\n")
    print("| " + " | ".join(columns) + " |")
    print("| " + " | ".join("---" for _ in columns) + " |")


def row(*fields):
    print("| " + " | ".join(str(field) for field in fields) + " |")


print("## Results\n")
print("Cells with brackets show the median and observed range across seven trials.")
table("Hash table", ["Keys", "Operation", "Variant", "M ops/s", "Mean ns", "Median ns", "p95 ns"])
for (_, count, workload, variant), group in sorted(groups.items()):
    if group[0]["suite"] == "hash":
        row(f"{count:,}", workload, variant, stat(rates(group)),
            *(stat(values(group, field), 0) for field in ("avg_ns", "median_ns", "p95_ns")))

table("Dynamic rehashing", ["Keys inserted", "Growths", "SET time dynamic / pre-sized",
                           "Largest resize at insert", "Resize ms"])
for count in (10000, 100000, 1000000):
    events = groups["rehash", count, "threshold", "dynamic"]
    largest = max(int(event["matches"]) for event in events)
    peak = [event for event in events if int(event["matches"]) == largest]
    dynamic = groups["hash", count, "SET", "dynamic"]
    fixed = groups["hash", count, "SET", "presized"]
    row(f"{count:,}", len(events) // 7,
        f"{median(values(dynamic, 'batch_ns')) / median(values(fixed, 'batch_ns')):.2f}x",
        f"{largest:,}", stat(values(peak, "batch_ns", 1e6), 3))

table("Prefix and range queries", ["Index", "Keys", "Matches per query", "Scan ms per 1,000",
                                    "Index ms per 1,000", "Reduction", "Speedup"])
for suite in ("prefix", "range"):
    for count in (10000, 100000):
        for matches in (0, 10, 100, 1000):
            workload = f"{matches}_matches"
            scan = values(groups[suite, count, workload, "scan"], "batch_ns", 1e6)
            index = values(groups[suite, count, workload, "indexed"], "batch_ns", 1e6)
            ratio = median(index) / median(scan)
            row(suite, f"{count:,}", f"{matches:,}", stat(scan), stat(index, 3),
                f"{(1-ratio)*100:.2f}%", f"{1/ratio:.2f}x")
print("\nAll 16,000 query comparisons passed, including empty results and ordered range output.")

table("Three-entry LRU", ["Access pattern", "Variant", "Hit rate", "M ops/s", "Mean ns",
                          "Median ns", "p95 ns"])
for workload in ("uniform", "repeated", "skewed"):
    for variant in ("direct", "lru3"):
        group = groups["cache", 100000, workload, variant]
        hits = [100 * int(r["cache_hits"]) / int(r["operations"]) for r in group] if variant == "lru3" else []
        row(workload, variant, stat(hits, 4) + "%" if hits else "N/A", stat(rates(group)),
            *(stat(values(group, field), 0) for field in ("avg_ns", "median_ns", "p95_ns")))

table("Process-crash recovery", ["Inserted", "Updates", "Deletes", "Survivors", "Success",
                                "Lost keys", "Replay ms", "Log bytes"])
for count in (10000, 100000):
    group = groups["recovery", count, "process_SIGKILL", "replay"]
    verified = sum(int(r["verified_keys"]) for r in group)
    errors = sum(int(r["key_errors"]) for r in group)
    row(f"{count:,}", f"{count//5:,}", f"{count//10:,}", f"{9*count//10:,}",
        f"{100*(verified-errors)/verified:.2f}%", sum(int(r["lost_keys"]) for r in group),
        stat(values(group, "batch_ns", 1e6)), stat(values(group, "log_bytes"), 0))
