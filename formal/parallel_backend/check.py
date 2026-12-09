#!/usr/bin/env python3
"""Check the I1a-L parallel-backend model and its provisional source lock."""
from pathlib import Path
import sys

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
SOURCE = 'src/std/parallel_scheduler/default_pool.cpp'
sys.path.insert(0, str(ROOT / 'formal'))

from engine import source_lock
from engine.runner import main
from parallel_backend import model, source_pins
from parallel_backend.self_tests import run


if __name__ == '__main__':
    run()
    args = sys.argv[1:]
    try:
        source_pins.check(ROOT / SOURCE)
        # argparse accepts any unambiguous prefix of --check-source.
        if any(len(arg) > 2 and '--check-source'.startswith(arg) for arg in args):
            text = (ROOT / SOURCE).read_text(encoding='utf-8')
            source_lock.analyze(text)
            for action, (reference, _) in model.PLANNED.items():
                if action in model.I1A_SOURCE_STEPS:
                    source_lock.resolve(text, reference)
    except (OSError, ValueError) as exc:
        print(exc, file=sys.stderr)
        raise SystemExit(1)
    raise SystemExit(main(ROOT, 'parallel_backend', SOURCE))
