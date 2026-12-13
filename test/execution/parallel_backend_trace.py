#!/usr/bin/env python3
"""Compare controlled I1b final-claim/cancel runs with m03_stop_un2_w2."""

from collections import Counter
from pathlib import Path
import re
import sys
from typing import NamedTuple

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "formal"))
from parallel_backend import model, tiers


class Event(NamedTuple):
    actor: int
    local: int
    name: str
    a: int
    b: int
    lo: int
    hi: int


def groups(lines):
    header = None
    for number, raw in enumerate(lines, 1):
        line = re.sub(r"^\s*(?:[0-9]+:\s*)?", "", raw).strip()
        if not line.startswith("I1B_"):
            continue
        begin = re.fullmatch(r"I1B_BEGIN ([0-9]+) (claim|cancel)", line)
        row = re.fullmatch(r"I1B_EVENT ([0-3]) ([0-9]+) ([a-z_]+) ([0-9]+) ([0-9]+) ([0-9]+) ([0-9]+)", line)
        if begin and header is None:
            header, events = begin.groups(), []
        elif row and header:
            actor, local, name, *args = row.groups()
            events.append(Event(int(actor), int(local), name, *map(int, args)))
        elif line == "I1B_END" and header:
            yield (*header, events)
            header = None
        else:
            raise ValueError(f"malformed or misplaced trace record at line {number}")
    if header:
        raise ValueError(f"unterminated trace for seed {header[0]}")


# Script threads are the submitter and stop requester, followed by worker slots.
THREAD = (0, 2, 3, 1)
HIDDEN = {"submit", "ph_load", "size", "init", "q_lock", "q_unlock", "notify", "ret",
          "enter", "pop", "pred", "w_unlock", "act", "exec_ret", "cl_read", "cl_destroy", "wait", "wake"}


def observation(before, thread, op, after):
    """The model action's observable arguments. A failed CAS also reports its actual read."""
    name = op[0]
    if name == "take":
        record = before.queue[0][1]
        return name, record + 1, record
    if name == "poll":
        return name, after.pq[0][op[2]][2], 0
    if name in ("rdcur", "cancel"):
        return name, after.curobs[thread], 0
    if name in ("claim", "cancel_cas"):
        # For this unchunked operation the claim advances by one, cancel sets n.
        return name, model.cursor_now(before, 0), op[3] + 1 if name == "claim" else 2
    if name == "exec":
        return name, op[3], op[4]
    if name == "retire":
        return name, model.count_now(before, 0), 0
    if name == "terminal":
        return name, {"value": 0, "stopped": 1}[op[2]], 0
    if name in ("link", "mark", "stop"):
        return name, 0, 0
    raise ValueError(f"unmapped model action {name}")


def advance(world, event):
    # In this prestarted SC-HB scenario each thread's silent prefix is
    # deterministic. Defer it until the next observation on that thread.
    # Finish queue critical sections immediately so the peer can take.
    thread = THREAD[event.actor]
    matched = False
    while True:
        moves = [(op, after) for (t, op), after in model.moves(world) if t == thread]
        if not moves:
            return None
        (op, after), = moves
        if model.state_violations(after):
            return None
        if op[0] not in HIDDEN:
            if matched or observation(world, thread, op, after) != event[2:5]:
                return None
            matched = True
        if matched and after.owner != thread:
            return after
        world = after


def complete(world, winner):
    # Require the race witness on this path, never the model's global coverage
    # (which includes moves considered on branches that did not match).
    if f"rc.{winner}_first.loser.0" not in world.wit:
        return False
    while moves := model.moves(world):
        (_, op), world = moves[0]
        if op[0] not in HIDDEN or model.state_violations(world):
            return False
    return not model.terminal_violations(world)


def admits(events, winner):
    # T10-61. File order has no significance. Only non-overlapping bounds,
    # local order and the controller's stop after record 0 read 1 add edges.
    events = sorted(events)
    stamps = set()
    for e in events:
        if e.lo > e.hi or e.lo in stamps or e.hi in stamps:
            return False
        stamps.update((e.lo, e.hi))
    for actor in range(4):
        local = [e.local for e in events if e.actor == actor]
        if local != list(range(len(local))):
            return False
    # This fixture uses both workers. Record 0 executes the first item and
    # approaches the final claim. Record 1 sees stop on its very first poll.
    workers = {e.b: e.actor for e in events if e.name == "take"}
    if set(workers) != {0, 1} or set(workers.values()) != {1, 2}:
        return False
    if not any(e.name == "exec" and e.a == 0 and e.actor == workers[0] for e in events):
        return False
    if any(e.name == "poll" and not e.a and e.actor == workers[1] for e in events):
        return False
    reads = [i for i, e in enumerate(events) if e.actor == workers[0] and e.name == "rdcur" and e.a == 1]
    if len(reads) != 1:
        return False
    predecessors = [sum(1 << i for i, p in enumerate(events)
                        if p.hi < e.lo or (p.actor == e.actor and p.local < e.local)
                        or (e.name == "stop" and i == reads[0])) for e in events]
    visited = set()

    def search(world, pending):
        if not pending:
            return complete(world, winner)
        key = (model.key(world), pending)
        if key in visited:
            return False
        visited.add(key)
        for i, event in enumerate(events):
            if pending & (1 << i) and not pending & predecessors[i]:
                after = advance(world, event)
                if after is not None and search(after, pending ^ (1 << i)):
                    return True
        return False

    initial = model.initial()
    return not model.state_violations(initial) and search(initial, (1 << len(events)) - 1)


def compare(lines):
    counts = Counter()
    for seed, winner, events in groups(lines):
        if not admits(events, winner):
            raise ValueError(f"no matching model trace for seed {seed}, {winner} first")
        counts[winner] += 1
    if not counts["claim"] or not counts["cancel"]:
        raise ValueError("expected both final-claim/cancel outcomes")
    return counts


def self_test():
    # Physical worker 2 takes record 0. Report the decrement returning 2
    # after terminal entry, with bounds overlapping the final decrement.
    def example(cancel):
        prefix = [(0, "link", 0, 0), (2, "take", 1, 0), (1, "take", 2, 1),
                  (2, "poll", 0, 0), (2, "rdcur", 0, 0), (2, "claim", 0, 1),
                  (2, "exec", 0, 1), (2, "poll", 0, 0), (2, "rdcur", 1, 0),
                  (3, "stop", 0, 0), (1, "poll", 1, 0), (1, "cancel", 1, 0)]
        race = ([(1, "cancel_cas", 1, 2), (2, "claim", 2, 2), (1, "mark", 0, 0)] if cancel else
                [(2, "claim", 1, 2), (1, "cancel_cas", 2, 2), (2, "exec", 1, 2)])
        suffix = [(2, "poll", 1, 0), (2, "cancel", 2, 0), (1, "retire", 2, 0),
                  (2, "retire", 1, 0), (2, "terminal", cancel, 0)]
        local = Counter()
        rows = []
        for i, (actor, name, a, b) in enumerate(prefix + race + suffix):
            hi = 50 if name == "retire" and a == 2 else 2 * i + int(name != "link")
            rows.append(Event(actor, local[actor], name, a, b, 2 * i, hi))
            local[actor] += 1
        return rows

    lines = []
    for cancel, winner in enumerate(("claim", "cancel")):
        rows = example(cancel)
        lines += [f"7: I1B_BEGIN {cancel} {winner}"]
        lines += ["7: I1B_EVENT " + " ".join(map(str, row)) for row in reversed(rows)]
        lines += ["7: I1B_END"]
        swapped = [e._replace(actor=3 - e.actor) if e.actor in (1, 2) else e for e in rows]
        if not admits(swapped, winner):
            raise ValueError("swapped physical workers rejected")
        for i, changes in ((1, dict(lo=0)), (1, dict(b=1)), (3, dict(a=1)), (5, dict(b=2)), (8, dict(a=0)),
                           (13, dict(a=1)), (17, dict(a=1)), (17, dict(lo=40)),
                           (19, dict(a=1 - cancel)), (19, dict(local=0))):
            bad = rows.copy()
            bad[i] = rows[i]._replace(**changes)
            if admits(bad, winner):
                raise ValueError(f"negative trace control accepted at {i} with {changes}")
        if admits(rows[:-1], winner) or admits(rows, "claim" if cancel else "cancel"):
            raise ValueError("missing terminal or swapped race winner accepted")
    compare(lines)
    for bad in ([], lines[:-1], lines + ["I1B_END"], lines + ["I1B_EVENT 0 0 stop 0 0 1 2"]):
        try:
            compare(bad)
        except ValueError:
            continue
        raise ValueError("malformed trace log accepted")


if __name__ == "__main__":
    try:
        if len(sys.argv) != 2:
            raise ValueError("expected a log path or --self-test")
        model.configure(tiers.configuration(tiers.task("m03_stop_un2_w2", "sc_hb")))
        self_test()
        if sys.argv[1] == "--self-test":
            print("I1b trace comparison controls passed")
        else:
            with Path(sys.argv[1]).open(encoding="utf-8") as stream:
                totals = compare(stream)
            print(f"I1b m03_stop_un2_w2.sc_hb matched {totals['claim']} claim and {totals['cancel']} cancel traces")
    except (ValueError, OSError) as error:
        sys.exit(f"I1b trace comparison failed: {error}")
