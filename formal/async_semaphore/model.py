"""A single weighted semaphore with interruptible admission and reentrant receivers."""
from dataclasses import dataclass, replace

from .oracle import Ledger
from .sites import STEPS, step_table
from .scenarios import ORDERS


@dataclass(frozen=True)
class Queue:
    head: str = ""
    tail: str = ""
    links: tuple = ()  # name -> (prev, next) for nodes currently on this chain

    def order(self):
        chain = dict(self.links)
        seq = []
        node, prev = self.head, ""
        while node:
            if node not in chain or chain[node][0] != prev:
                return None
            seq.append(node)
            prev, node = node, chain.pop(node)[1]
        if prev != self.tail or chain or len(seq) != len(self.links):
            return None
        return tuple(seq)

    def push(self, name):
        chain = dict(self.links)
        chain[name] = (self.tail, "")
        if self.tail:
            chain[self.tail] = (chain[self.tail][0], name)
        return Queue(self.head or name, name, tuple(sorted(chain.items())))

    def unlink(self, name):
        chain = dict(self.links)
        prev, nxt = chain.pop(name)
        if prev:
            chain[prev] = (chain[prev][0], nxt)
        if nxt and not (prev and C.mut == "stale_prev"):
            chain[nxt] = (prev, chain[nxt][1])
        head = self.head if prev else nxt
        tail = self.tail if nxt or (prev and C.mut == "stale_tail") else prev
        return Queue(head, tail, tuple(sorted(chain.items())))


@dataclass(frozen=True)
class World:
    actors: tuple
    free: int
    pending: Queue = Queue()
    cancelled: Queue = Queue()
    phases: tuple = ()
    closed: bool = False
    armed: frozenset = frozenset()
    requested: frozenset = frozenset()
    firing: tuple = ()    # (name, actor) while invoking the stop callback
    leader: int = -1      # owner of the drain across lock handoffs
    locked: int = -1
    reserved: tuple = ()  # selected but not yet handed to a receiver
    receiver: tuple = ()
    errors: tuple = ()    # installation errors never enter drain
    results: tuple = ()
    permits: tuple = ()   # (slot, originating grant)
    returning: tuple = () # disarmed, credit has not yet reached the mutex
    ref: Ledger = Ledger()


C = None
COV = set()


def configure(cfg):
    global C
    C = cfg
    COV.clear()


def initial():
    return World(C.programs, C.limit)


def key(w):
    return w


def state(k):
    return k


def store(pairs, name, value):
    d = dict(pairs)
    if value is None:
        del d[name]
    else:
        d[name] = value
    return tuple(sorted(d.items()))


def prepend(w, actor, *actions):
    pending = tuple(actions) + w.actors[actor]
    return replace(w, actors=w.actors[:actor] + (pending,) + w.actors[actor+1:])


def phase(w, name):
    return dict(w.phases).get(name, "initial")


def select(w, actor):
    # Under the mutex, after a change or on return from a receiver.
    # Ask the independent contract for the obligation before looking at
    # concrete availability, status bits or links.
    w = replace(w, ref=w.ref.reserve(C.limit, C.weight))
    if w.cancelled.head and w.pending.head:
        COV.add("priority")
    if w.cancelled.head != w.cancelled.tail:
        COV.add("queued_stops")
    use_stops = w.cancelled.head and not (w.pending.head and C.mut == "pending_first")
    queue = w.cancelled if use_stops else w.pending
    name = queue.head
    if name:
        grant = not w.closed and phase(w, name) == "waiting"
        if C.mut == "grant_closed" and w.closed and not use_stops:
            grant = True
        if grant and w.free < C.weight[name]:
            following = dict(queue.links)[name][1]
            if following and C.weight[following] <= w.free:
                COV.add("head_blocks_smaller")
                if C.mut == "bypass":
                    name = following
        if not grant or w.free >= C.weight[name]:
            q = queue.unlink(name)
            w = replace(w, cancelled=q) if use_stops else replace(w, pending=q)
            cost = C.weight[name] if grant and C.mut != "free_grant" else 0
            outcome = "value" if grant else "stop"
            w = replace(w, leader=actor, locked=actor, free=w.free-cost,
                        phases=store(w.phases, name, "selected"), reserved=((name, outcome),))
            return prepend(w, actor, "unlock", "reset", "deliver")
    return replace(w, leader=-1)


def drain(w, actor):
    if w.leader != -1:
        COV.add("reentrant" if w.leader == actor else "concurrent")
        if C.mut == "clear_guard":
            return replace(w, leader=-1)
        return w
    return select(w, actor)


def invoke(w, actor, name):
    w = replace(w, firing=store(w.firing, name, actor))
    return prepend(w, actor, "cancel:" + name, "end:" + name)


def start(w, actor, name):
    if name == C.fail:
        # Direct set_error can run concurrently with a queued completion.
        if w.receiver:
            COV.add("error_overlap")
        errors = ((name, "error"),)
        if C.control == "repeat_error":
            errors += errors
        w = replace(w, errors=w.errors + (name,), results=w.results + errors)
        return prepend(w, actor, "error_exit:" + name)
    w = prepend(replace(w, armed=w.armed | {name}), actor, "submit:" + name)
    if name in w.requested:
        COV.add("pre_requested")
        return invoke(w, actor, name)
    return w


def submit(w, actor, name):
    w = replace(w, ref=w.ref.submit(name))
    if phase(w, name) == "cancelled" and C.mut != "forget_pre":
        w = replace(w, cancelled=w.cancelled.push(name))
    else:
        q = w.pending if w.pending.head and C.mut == "lose_waiter" else w.pending.push(name)
        w = replace(w, pending=q, phases=store(w.phases, name, "waiting"))
    return drain(w, actor)


def cancel(w, actor, name):
    w = replace(w, ref=w.ref.cancel(name))
    status = phase(w, name)
    if status == "selected":
        COV.add("cancel_after_claim")
        if C.mut == "revoke" and w.reserved == ((name, "value"),):
            return replace(w, reserved=((name, "stop"),))
        return w
    if status == "initial":
        COV.add("cancel_initial")
        return replace(w, phases=store(w.phases, name, "cancelled"))
    if status != "waiting":
        raise ValueError("repeated invocation of a stop callback")
    prev, nxt = dict(w.pending.links)[name]
    COV.add("cancel_middle" if prev and nxt else "cancel_tail" if prev else "cancel_head")
    w = replace(w, pending=w.pending.unlink(name), phases=store(w.phases, name, "cancelled"))
    if C.mut != "lose_stop":
        w = replace(w, cancelled=w.cancelled.push(name))
    return drain(w, actor)


def transfer(w, actor, src, dst=""):
    # Moving onto a live destination retires its old permit by destruction.
    w = replace(w, ref=w.ref.transfer(src, dst))
    if src == dst:
        COV.add("self_move")
        return w
    slots = dict(w.permits)
    old = slots.pop(dst or src, "")
    if dst:
        grant = slots.pop(src, "")
        if grant:
            slots[dst] = grant
            if C.mut == "copy_owner":
                slots[src] = grant
        if old:
            COV.add("overwrite")
    w = replace(w, permits=tuple(sorted(slots.items())))
    if not old:
        if not dst:
            COV.add("empty_release")
        return w
    return prepend(replace(w, returning=w.returning + (old,)), actor, "give:" + old)


def deliver(w, actor):
    name, status = w.reserved[0]
    if C.control == "substitute":
        status = "stop" if status == "value" else "value"
    event = ((name, status),)
    if C.control == "omit":
        event = ()
    elif C.control == "repeat":
        event += event
    slots = w.permits
    if status == "value":
        slots = store(slots, name, name)
    w = replace(w, receiver=(actor, name), reserved=(), permits=slots,
                results=w.results + event, ref=w.ref.publish(name))
    body = C.bodies.get((name, status), ())
    return prepend(w, actor, *body, "exit", "again")


def run(w, i, token):
    """One enabled action. Return None when a mutex or callback wait blocks it."""
    op, _, name = token.partition(":")
    if op in ("submit", "cancel", "give", "close", "again") and w.locked != -1:
        return None
    if op == "reset":
        target = w.reserved[0][0]
        owner = dict(w.firing).get(target)
        if owner is not None:
            if owner != i:
                COV.add("wait_foreign")
                if C.mut != "ignore_wait":
                    return None
            else:
                COV.add("reset_self")
    rest = w.actors[i][1:]
    w = replace(w, actors=w.actors[:i] + (rest,) + w.actors[i+1:])
    if token.startswith("+"):
        rid = token[1:]
        return ("error" if rid == C.fail else "start"), start(w, i, rid)
    if token.startswith("!"):
        rid = token[1:]
        if rid not in w.requested:
            w = replace(w, requested=w.requested | {rid})
            if rid in w.armed:
                if w.firing:
                    COV.add("two_callbacks")
                if phase(w, rid) == "initial":
                    COV.add("signal_during_start")
                w = invoke(w, i, rid)
            elif phase(w, rid) == "selected":
                COV.add("signal_after_reset")
        return "signal", w
    if token.startswith("-"):
        return "release", transfer(w, i, token[1:])
    if ">" in token:
        return "move", transfer(w, i, *token.split(">"))
    if op == "submit":
        return "submit", submit(w, i, name)
    if op == "cancel":
        return "cancel", cancel(w, i, name)
    if op == "end":
        return "callback_exit", replace(w, firing=store(w.firing, name, None))
    if op == "give":
        credit = C.weight[name] * (2 if C.mut == "double_credit" else 1)
        w = replace(w, returning=tuple(x for x in w.returning if x != name),
                    free=w.free+credit, ref=w.ref.give(name))
        return "give", drain(w, i)
    if op == "close":
        if w.reserved and w.reserved[0][1] == "value":
            COV.add("close_after_grant")
        w = replace(w, closed=True, ref=replace(w.ref, closed=True))
        return "close", drain(w, i)
    if op == "unlock":
        return "unlock", w if C.mut == "keep_lock" else replace(w, locked=-1)
    if op == "reset":
        return "reset", replace(w, armed=w.armed - {target})
    if op == "deliver":
        if C.control == "stall":
            return None
        return w.reserved[0][1], deliver(w, i)
    if op == "exit":
        return "exit", replace(w, receiver=())
    if op == "error_exit":
        return "error_exit", replace(w, errors=tuple(x for x in w.errors if x != name))
    if op == "again":
        if C.mut == "stop_early":
            return "again", replace(w, leader=-1)
        return "again", select(w, i)
    raise ValueError("unknown action " + token)


def successors(w):
    result = []
    for i, actions in enumerate(w.actors):
        # A prefix sets up a common situation before the actors race.
        if actions and (i == 0 or not w.actors[0]):
            action = run(w, i, actions[0])
            if action is not None:
                site, after = action
                if site not in STEPS:
                    raise ValueError("missing source anchor for " + site)
                result.append(((i, site, actions[0]), after))
    return result


def state_violations(w):
    pending, cancelled = w.pending.order(), w.cancelled.order()
    if pending is None or cancelled is None or set(pending) & set(cancelled):
        return ["AS1: inconsistent endpoints or links"]
    ordinary = tuple(event for event in w.results if event[1] != "error")
    if ordinary + w.reserved != w.ref.decisions:
        return ["AS2: result differs from the ordered admission contract"]
    if (pending != w.ref.waiting(False) or cancelled != w.ref.waiting(True)
            or any(phase(w, n) != "waiting" for n in pending)
            or any(phase(w, n) != "cancelled" for n in cancelled)
            or w.closed != w.ref.closed):
        return ["AS3: waiting requests disagree with submission and cancellation order"]
    credits = tuple(dict(w.permits).values()) + w.returning
    credits += tuple(name for name, status in w.reserved if status == "value")
    if ({(slot, origin) for origin, slot in w.ref.owners} != set(w.permits)
            or len(set(credits)) != len(credits) or set(credits) != w.ref.live or w.free < 0
            or w.free + sum(C.weight[n] for n in credits) != C.limit):
        return ["AS4: quota or grant ownership not conserved"]
    if w.receiver and (w.locked != -1 or w.leader != w.receiver[0] or w.reserved):
        return ["AS5: receiver under lock or without its drain owner"]
    if w.reserved:
        name = w.reserved[0][0]
        if name not in w.armed and dict(w.firing).get(name, w.leader) != w.leader:
            return ["AS6: delivery did not wait for a foreign stop callback"]
    if w.leader == -1 and w.ref.due(C.limit, C.weight) is not None:
        return ["AS7: claimable request left without a drainer"]
    if len(w.results) != len(dict(w.results)) or any(
            (name == C.fail) != (status == "error") for name, status in w.results):
        return ["AS8: incorrect terminal count or error channel"]
    return []


def terminal_violations(w):
    errors = state_violations(w)
    if (any(w.actors) or w.firing or w.armed or w.leader != -1 or w.locked != -1
            or w.reserved or w.receiver or w.errors or w.pending.head or w.cancelled.head
            or w.free != C.limit or w.permits or w.returning or set(dict(w.results)) != set(C.weight)):
        errors.append("AS9: incomplete delivery, task or quota return")
    if not errors:
        marks = {"value": "+", "stop": "-", "error": "!"}
        COV.add("results." + "".join(n + marks[v] for n, v in w.results))
    return errors


def is_blocked(w):
    return bool(w.reserved and w.actors[w.leader][0] == "reset"
                and dict(w.firing).get(w.reserved[0][0], w.leader) != w.leader)


def is_aborted(w):
    return False


def metrics():
    return {"max_store_buffer": 0}


def coverage():
    missing = set(C.required) - COV
    if not C.mut and not C.control:
        if missing:
            raise ValueError("uncovered branches in %s: %s" % (C.name, sorted(missing)))
        orders = {tag.split(".")[1] for tag in COV if tag.startswith("results.")}
        if orders != ORDERS[C.scenario]:
            raise ValueError("incorrect delivery orders for %s: %s" % (C.name, sorted(orders)))
    return sorted(COV)


def describe_initial(w):
    return "limit=%d weights=%s actors=%s" % (C.limit, C.weight, C.programs)


def describe(meta, w):
    actor, site, action = meta
    return ("actor %d %s (%s) free=%d pending=%s cancelled=%s owner=%s reserved=%s "
            "permits=%s returning=%s invoking=%s results=%s" %
            (actor, site, action, w.free, w.pending.order(), w.cancelled.order(), w.leader,
             w.reserved, w.permits, w.returning, w.firing, w.results))
