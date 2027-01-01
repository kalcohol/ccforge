"""FIFO contract over unmatched offers and requests, independent of record links."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Contract:
    offers: tuple = ()
    readers: tuple = ()
    promised: tuple = ()
    closed: bool = False
    stopped: bool = False

    @property
    def buffered(self):
        # A failed promotion can leave space while later senders still wait.
        results = dict(self.promised)
        return tuple(name for name in self.offers if results.get(name) == "accepted")

    @property
    def waiting(self):
        return self.offers[len(self.buffered):]


def apply(old, op, *, capacity, target, signalled, fail, pre_stopped=False):
    """Account for an operation at its serialized decision, before dispatch."""
    offers = list(old.offers)
    readers = list(old.readers)
    results = dict(old.promised)
    closed, stopped = old.closed, old.stopped
    candidate = None

    if op in ("close", "stop"):
        closed |= op == "close"
        stopped |= op == "stop"
        for name in old.waiting + old.readers:
            results[name] = "stopped"
        offers = [] if stopped else list(old.buffered)
        readers.clear()
    elif op == "cancel":
        # A stop request cannot revoke a decision already made.
        if target in readers:
            readers.remove(target)
            results[target] = "stopped"
        if target in old.waiting:
            offers.remove(target)
            results[target] = "stopped"
    elif pre_stopped:
        results[op] = "stopped"
    elif op.startswith(("S", "P")):
        if closed or stopped or (op == target and signalled):
            results[op] = "retained" if op.startswith("P") else "stopped"
        elif op.startswith("P") and not readers and (old.waiting or len(offers) >= capacity):
            results[op] = "retained"
        else:
            if not old.waiting and len(offers) < capacity:
                candidate = op
            offers.append(op)
    elif op.startswith(("R", "G")):
        # After registration an available input wins over a concurrent
        # stop flag. A request already seen at the start precheck does not.
        if not offers and op.startswith("G"):
            results[op] = "empty"
        elif not offers and (closed or stopped or (op == target and signalled)):
            results[op] = "stopped"
        else:
            if old.buffered and old.waiting:
                candidate = old.waiting[0]
            readers.append(op)
    else:
        raise ValueError("unknown operation: " + op)

    while offers and readers:
        writer = offers.pop(0)
        results[readers.pop(0)] = writer
        results[writer] = "accepted"
    if candidate in offers:
        if candidate == fail:
            results[candidate] = "error"
            offers.remove(candidate)
        else:
            results[candidate] = "accepted"
    return Contract(tuple(offers), tuple(readers), tuple(sorted(results.items())), closed, stopped)
