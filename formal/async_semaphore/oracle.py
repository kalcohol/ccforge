"""Independent admission contract, with one ordered log and no mutable quota counter."""
from dataclasses import dataclass, replace


@dataclass(frozen=True)
class Ledger:
    # A request keeps its enqueue position until cancelled. A pending
    # cancellation gets the timestamp of cancellation. For pre-cancelled
    # requests, the timestamp is the later submission.
    outstanding: tuple = ()
    denied: frozenset = frozenset()
    closed: bool = False
    decisions: tuple = ()
    live: frozenset = frozenset()
    owners: tuple = ()  # originating grant -> current slot, after delivery

    def submit(self, name):
        return replace(self, outstanding=self.outstanding + (name,))

    def cancel(self, name):
        if name in dict(self.decisions):
            return self
        order = self.outstanding
        if name in order:
            order = tuple(n for n in order if n != name) + (name,)
        return replace(self, denied=self.denied | {name}, outstanding=order)

    def publish(self, name):
        if dict(self.decisions)[name] == "value":
            return replace(self, owners=self.owners + ((name, name),))
        return self

    def transfer(self, src, dst):
        # A release moves the origin out of user storage. The same is true
        # of the old destination in move assignment, except for self-move.
        if src == dst:
            return self
        owners = []
        for origin, slot in self.owners:
            if slot == dst:
                continue
            new_slot = dst if slot == src else slot
            if new_slot:
                owners.append((origin, new_slot))
        return replace(self, owners=tuple(owners))

    def give(self, name):
        return replace(self, live=self.live - {name})

    def waiting(self, denied):
        return tuple(n for n in self.outstanding if (n in self.denied) == denied)

    def due(self, limit, weight):
        if not self.outstanding:
            return None
        first = min(self.outstanding, key=lambda name: name not in self.denied)
        if self.closed or first in self.denied:
            return (first, "stop")
        if weight[first] + sum(weight[n] for n in self.live) <= limit:
            return (first, "value")
        return None

    def reserve(self, limit, weight):
        event = self.due(limit, weight)
        if event is None:
            return self
        name, result = event
        return replace(self, outstanding=tuple(n for n in self.outstanding if n != name),
                       decisions=self.decisions + (event,),
                       live=self.live | {name} if result == "value" else self.live)
