"""Independent examples and required failures for semaphore qualification."""
from functools import lru_cache
from pathlib import Path
import re

from engine.search import explore
from . import model, tiers
from .scenarios import ORDERS, SCENARIOS


CATALOG = {
    key: {"outcome": "killed", "reason": reason}
    for key, reason in {
        "lose_waiter": "a new request is lost behind an existing waiter",
        "stale_prev": "unlinking the middle leaves a stale predecessor",
        "stale_tail": "unlinking the last of several waiters leaves a stale tail",
        "bypass": "a smaller request passes the blocked head",
        "grant_closed": "a closed semaphore still grants a request",
        "forget_pre": "submission ignores cancellation before enqueue",
        "lose_stop": "cancellation does not schedule the removed waiter",
        "pending_first": "pending work runs before queued cancellations",
        "revoke": "a late cancellation reverses a reserved grant",
        "free_grant": "admission does not charge quota",
        "double_credit": "return adds twice the weight",
        "copy_owner": "a move retains a second owner",
        "clear_guard": "nested drain clears the outer guard",
        "stop_early": "a leader retires without checking again",
        "keep_lock": "the receiver runs before unlock",
        "ignore_wait": "deregistration ignores a running foreign callback",
    }.items()
}


@lru_cache(maxsize=1)
def failure_manifest():
    expected = {}
    for row in Path(__file__).with_name("sensitivity.txt").read_text().splitlines():
        fields = row.partition("#")[0].split()
        if not fields:
            continue
        if len(fields) != 2 or not re.fullmatch(r"AS[1-9]", fields[1]) or fields[0] in expected:
            raise ValueError("invalid sensitivity row: " + row)
        expected[fields[0]] = fields[1]
    return expected


def declared(task):
    return task["name"] in failure_manifest()


def self_test():
    if ORDERS.keys() != SCENARIOS.keys():
        raise ValueError("each scenario must have explicit receiver-entry orders")
    for scenario in SCENARIOS:
        cfg = tiers.configuration(tiers.case(scenario))
        if not cfg.weight or not all(1 <= n <= cfg.limit for n in cfg.weights):
            raise ValueError(scenario + ": illegal weight")
        scripts = cfg.programs + tuple(cfg.bodies.values())
        starts = [s[1:] for script in scripts for s in script if s.startswith("+")]
        if sorted(starts) != sorted(cfg.weight):
            raise ValueError(scenario + ": each request needs one start")
    expected = failure_manifest()
    for tier in ("quick", "full"):
        rows = tiers.select(tier)
        names = [t["name"] for t in rows if t["mut"] or t["control"]]
        mutants = {t["mut"] for t in rows if t["mut"]}
        if sorted(names) != sorted(expected) or mutants != set(CATALOG):
            raise ValueError(tier + ": negative cases disagree with manifest or catalog")
    for task in tiers.negatives():
        name = task["name"]
        result = explore(model, tiers.configuration(task), stop_on_first=True, max_states=task["max"])
        actual = {v["category"].partition(":")[0] for v in result["violations"]}
        if not result["complete"] or actual != {expected[name]}:
            raise ValueError("%s: expected only %s, got %s" % (name, expected[name], sorted(actual)))
