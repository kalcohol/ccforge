#!/usr/bin/env python3
"""Run fresh scheduler processes, keep raw CSVs and summarize across processes."""

import argparse
import csv
import datetime
import hashlib
import json
import os
import platform
import statistics
import subprocess
import sys
from collections import defaultdict
from pathlib import Path


def read_samples(path, jobs, order):
    timings = defaultdict(list)
    configurations = set()
    with path.open(newline="", encoding="utf-8") as src:
        for row in csv.DictReader(src):
            configurations.add((int(row["hardware_concurrency"]), int(row["policies"])))
            key = row["kernel"], int(row["depth"]), int(row["items"])
            count = int(row["iterations"])
            if row["order"] != order or count <= 0 or int(row["ns"]) < 0:
                raise ValueError(f"Invalid sample in {path}")
            if row["kernel"] in {"throughput", "just_wait"} and count != jobs:
                raise ValueError(f"Invalid sample in {path}")
            timings[key].append(int(row["ns"]) / count)

    (hc, policies), = configurations
    latencies = sorted(timings.pop(("schedule_warm", 1, 0)))
    expected = {("query_first", 0, 0), ("query_warm", 0, 0), ("schedule_first", 1, 0), ("just_wait", 1, 0)}
    expected.update(("throughput", d, 0) for d in (1, 8, 64))
    if policies:
        for name in ("serial", "bulk_chunked", "bulk_unchunked"):
            expected.update((name, 1, n) for n in (64, 1024, 16384))
    if len(latencies) != jobs or timings.keys() != expected:
        raise ValueError(f"Incomplete run in {path}")
    metrics = {
        ("schedule_warm", 1, 0, "p50_ns"): latencies[(jobs * 50 - 1) // 100],
        ("schedule_warm", 1, 0, "p99_ns"): latencies[(jobs * 99 - 1) // 100],
    }
    for (name, depth, items), (ns,) in timings.items():
        if name == "throughput":
            metrics[name, depth, items, "ops_per_sec"] = 1e9 / ns
        else:
            metrics[name, depth, items, "ns_per_call"] = ns
    return (hc, policies), metrics


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path, help="new results directory")
    parser.add_argument("--runs", type=int, default=8)
    parser.add_argument("--jobs", type=int, default=2048)
    args = parser.parse_args()
    if args.runs < 2 or not 64 <= args.jobs <= 1000000:
        parser.error("expected at least two runs and 64..1000000 jobs")

    binary = args.binary.resolve(strict=True)
    args.output.mkdir(parents=True)
    metadata = {
        "utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
        "system": [platform.system(), platform.release(), platform.machine()],
        "affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
        "runs": args.runs,
        "jobs": args.jobs,
    }
    (args.output / "run.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")

    samples = defaultdict(list)
    configurations = set()
    for i in range(args.runs):
        order = "reverse" if i % 2 else "forward"
        path = args.output / f"run-{i + 1:02}.csv"
        with path.open("wb") as out:
            subprocess.run([str(binary), str(args.jobs), order], stdout=out, check=True)
        configuration, metrics = read_samples(path, args.jobs, order)
        configurations.add(configuration)
        for key, value in metrics.items():
            samples[key].append(value)
    if len(configurations) != 1 or any(len(x) != args.runs for x in samples.values()):
        raise ValueError("Measurement configuration changed between runs")

    summary = args.output / "summary.csv"
    with summary.open("w", newline="", encoding="utf-8") as out:
        writer = csv.writer(out)
        writer.writerow(["kernel", "depth", "items", "metric", "runs", "min", "q1", "median", "q3", "max"])
        for key, values in sorted(samples.items()):
            quartiles = statistics.quantiles(values, n=4, method="inclusive")
            stats = [min(values), *quartiles, max(values)]
            writer.writerow([*key, len(values), *(f"{x:.3f}" for x in stats)])
    sys.stdout.write(summary.read_text(encoding="utf-8"))


if __name__ == "__main__":
    main()
