#!/usr/bin/env python3
"""Replay the parallel backend's saved walks from a complete model journal."""

import argparse
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "formal"))
from engine import runner
from parallel_backend import model, tiers


def reference():
    path = ROOT / "formal/parallel_backend/expected/results.tsv"
    rows = {}
    for line in path.read_text(encoding="utf-8").splitlines()[1:]:
        name = line.partition("\t")[0]
        if name in rows:
            raise ValueError(f"duplicate reference for {name}")
        rows[name] = line
    return rows


def replay(stream, tasks, expected):
    # replay_saved checks each step and cycle closure with Python assertions.
    if not __debug__:
        raise ValueError("witness replay requires Python assertions (no -O)")
    remaining = {task["name"]: task for task in tasks}
    records = cases = walks = 0
    for line in stream:
        row = json.loads(line)
        name = row["name"]
        task = remaining.pop(name, None)
        if task is None or row["task"] != task or row["complete"] is not True:
            raise ValueError(f"unknown, duplicate, mismatched or incomplete record: {name}")

        # Bind the coverage being replayed to the same semantic projection
        # that the runner compared. Timing and worker RSS can vary across runs.
        projected = runner.semantic(row, tiers.identity(task))
        if runner.canonical(projected) != runner.canonical(row["semantic"]):
            raise ValueError(f"inconsistent semantic record: {name}")
        if runner.expected_record(row) != expected.get(name):
            raise ValueError(f"difference from the expected record: {name}")

        records += 1
        tags = [entry for entry in row["coverage"] if entry.startswith("fair.witness.")]
        if not tags:
            continue
        cases += 1
        for tag in tags:
            cfg = tiers.configuration(task)
            cfg.fair = False
            model.configure(cfg)
            _, sep, saved = tag.partition("; replay=")
            if not sep or not model.replay_saved(saved):
                raise ValueError(f"failed to replay a witness: {name}")
            walks += 1
    if remaining:
        raise ValueError("missing record: " + min(remaining))
    return records, cases, walks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("journal", type=Path, help="results.jsonl from an unfiltered run")
    parser.add_argument("--tier", choices=("quick", "full"), default="full")
    args = parser.parse_args()
    try:
        tasks = tiers.select(args.tier)
        expected = reference()
        if args.tier == "full" and expected.keys() != {task["name"] for task in tasks}:
            raise ValueError("full tier and reference name sets differ")
        with args.journal.open(encoding="utf-8") as stream:
            records, cases, walks = replay(stream, tasks, expected)
    except (AssertionError, KeyError, OSError, TypeError, ValueError) as exc:
        parser.exit(1, f"witness replay failed: {exc}\n")
    print(f"{args.tier}: {records} records, {cases} with witnesses, {walks} saved walks replayed")


if __name__ == "__main__":
    main()
