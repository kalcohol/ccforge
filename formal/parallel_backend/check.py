#!/usr/bin/env python3
"""Check the signed parallel-backend model against the implemented landing."""
from pathlib import Path
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "formal"))

from engine.runner import main
from parallel_backend.self_tests import run

if __name__ == "__main__":
    run()
    raise SystemExit(main(ROOT, "parallel_backend", "src/std/parallel_scheduler/default_pool.cpp"))
