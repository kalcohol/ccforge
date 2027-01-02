"""Declared outcomes and model self-tests, independent of generated records."""
from functools import lru_cache
from pathlib import Path
import re

from engine.search import explore
from . import model, tiers

CATALOG = {
    key: {"outcome": "killed", "reason": reason}
    for key, reason in {
        "stale_tail": "the tail still names an unlinked record",
        "lose_suffix": "middle removal drops later waiters",
        "last_writer": "a receive takes the latest queued writer",
        "last_reader": "a send serves the latest queued reader",
        "omit_promotion": "a free slot does not admit the waiting writer",
        "prepend_promotion": "a promoted writer overtakes an older buffered message",
        "reverse_pair": "a promoted writer runs before its receiver",
        "discard_on_close": "close drops accepted messages",
        "keep_on_stop": "stop retains buffered messages",
        "ignore_ready": "a signal after registration displaces an available payload",
        "early_return": "try_recv returns before completing the matched sender",
        "stop_after_claim": "a stop callback claims an already matched receiver",
        "ignore_removal": "a stop callback leaves its waiter linked",
        "skip_recheck": "a signalled waiter survives the last in-lock check",
        "dispatch_locked": "a receiver runs under its dispatcher's mutex",
        "swallow_error": "a failed insertion counts as acceptance",
        "bypass": "a new offer skips the queue after failed promotion",
        "consume_rejected": "a full channel consumes the rejected try_send argument",
    }.items()
}


@lru_cache(maxsize=1)
def failure_manifest():
    expected = {}
    for row in Path(__file__).with_name("sensitivity.txt").read_text().splitlines():
        fields = row.partition("#")[0].split()
        if not fields:
            continue
        if len(fields) != 2 or not re.fullmatch(r"CH[1-9]", fields[1]) or fields[0] in expected:
            raise ValueError("invalid sensitivity manifest row: " + row)
        expected[fields[0]] = fields[1]
    return expected


def declared(task):
    return task["name"] in failure_manifest()


def replay(scenario):
    """Observe local callbacks and try returns on a single-actor script."""
    cfg = tiers.configuration(tiers.case(scenario))
    model.configure(cfg)
    w = model.initial()
    calls = []
    for _ in range(cfg.max):
        ready = model.successors(w)
        if not ready:
            if model.terminal_violations(w):
                raise ValueError(scenario + ": incomplete replay")
            return " ".join(calls)
        if len(ready) != 1:
            raise ValueError(scenario + ": replay must be deterministic")
        next_world = ready[0][1]
        calls.extend("%s=%s" % event for event in next_world.done if event not in w.done)
        w = next_world
    raise ValueError(scenario + ": replay exceeded bound")


def self_test():
    for scenario, calls in {
        "writers": "R1=S1 S1=accepted R2=S2 S2=accepted",
        "unlink_middle": "R2=stopped R1=S1 S1=accepted R3=S2 S2=accepted",
        "drain": "S1=accepted S2=stopped R1=S1 R2=stopped S3=stopped",
        "gap": "S1=accepted R1=S1 S2=error P1=retained S3=accepted G1=S3 R2=S4 S4=accepted",
        "try_pair": "P1=retained G1=empty R1=P2 P2=accepted S1=accepted G2=S1",
        "close_nested": "R1=S1 S2=stopped S1=accepted",
        "stop_nested": "S1=accepted R1=S1 S2=accepted",
    }.items():
        if replay(scenario) != calls:
            raise ValueError(scenario + ": unexpected dispatch order or result")

    expected = failure_manifest()
    for tier in ("quick", "full"):
        rows = tiers.select(tier)
        names = [task["name"] for task in rows if task["mut"] or task["control"]]
        mutants = {task["mut"] for task in rows if task["mut"]}
        if sorted(names) != sorted(expected) or mutants != set(CATALOG):
            raise ValueError(tier + ": negative cases do not match the manifest and catalog")
    for task in tiers.negatives():
        name = task["name"]
        result = explore(model, tiers.configuration(task), stop_on_first=task["stop"], max_states=task["max"])
        actual = {violation["category"].partition(":")[0] for violation in result["violations"]}
        if not result["complete"] or actual != {expected[name]}:
            raise ValueError("%s: expected only %s, got %s" % (name, expected[name], sorted(actual)))
