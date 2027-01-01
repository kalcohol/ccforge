#!/usr/bin/env python3
"""Bounded protocol checks for forge::async_semaphore."""
import sys
from pathlib import Path

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "formal"))
from engine.runner import main
from async_semaphore.mutants import self_test

if __name__ == "__main__":
    if not {"--check-source", "--steps"}.intersection(sys.argv[1:]):
        try:
            self_test()
        except ValueError as exc:
            print(exc, file=sys.stderr)
            raise SystemExit(1)
    raise SystemExit(main(ROOT, "async_semaphore", "include/forge/async_semaphore.hpp"))
