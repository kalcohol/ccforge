"""Serialized channel decisions with independently scheduled cancellation and publication."""
from dataclasses import dataclass, replace
from types import SimpleNamespace

from . import oracle


STEPS = {
    name: SimpleNamespace(lines=fragment, desc=desc)
    for name, fragment, desc in (
        ("arm", "__send_op::start | if (!rec->install_stop_callback(st, rec)) { || "
                "__recv_op::start | if (!rec->install_stop_callback(st, rec)) {",
         "precheck passed and the callback can run"),
        ("before", "__send_op::start | rec->complete_stopped(); || "
                   "__recv_op::start | rec->complete_stopped();", "stop already observed"),
        ("signal", "__send_record::__stop_callback_fn::operator() | rec->stop_requested_flag.store || "
                   "__recv_record::__stop_callback_fn::operator() | rec->stop_requested_flag.store",
         "publish stop before trying to take the mutex"),
        ("cancel", "__state::cancel_send | stopped = pending_sends.remove(send); || "
                   "__state::cancel_recv | stopped = pending_recvs.remove(recv);", "try to unlink only this record"),
        ("push", "__record_queue::push_back | tail = std::move(record); || "
                 "__state::start_send | pending_sends.push_back(send); || "
                 "__state::start_recv | pending_recvs.push_back(recv);", "append to the waiter chain"),
        ("pop", "__record_queue::pop_front | head = std::move(record->next);", "remove first waiter"),
        ("unlink", "__record_queue::remove | tail = *previous;", "repair the tail after removing the last node"),
        ("detach", "__record_queue::take_all | return std::move(head);", "detach a whole chain"),
        ("send", "__state::start_send | else if (send->stop_requested()) { || "
                 "__state::start_send | recv->prepare_value(send->take_value());",
         "check for stop before matching, buffering or queuing"),
        ("buffer", "__state::start_send | buffer.push_back(send->take_value()); || "
                   "__state::start_send | actions.send_error = std::move(send);", "buffer or report an error"),
        ("recv", "__state::start_recv | recv->prepare_value(send->take_value()); || "
                 "__state::start_recv | else if (recv->stop_requested()) {",
         "prefer available input before checking stop or queuing"),
        ("consume", "__state::start_recv | buffer.pop_front();", "take buffered value before a waiting writer"),
        ("promote", "__state::promote_one_send_locked | buffer.push_back(send->take_value()); || "
                    "__state::promote_one_send_locked | actions.send_error = std::move(send);",
         "use at most one newly free slot"),
        ("put", "__state::try_send | recv->prepare_value(std::move(value)); || "
                "__state::try_send | buffer.push_back(std::move(value));", "attempt an immediate send"),
        ("get", "__state::try_recv | result.emplace(send->take_value()); || "
                "__state::try_recv | promote_one_send_locked(actions);", "attempt an immediate receive"),
        ("close", "__state::close | closed = true;", "detach waiters and retain buffered values"),
        ("stop", "__state::request_stop | discarded.swap(buffer);", "detach waiters and discard buffered values"),
        ("unlock", "__state::start_send | actions.run(); || __state::start_recv | actions.run(); || "
                   "__state::try_send | actions.run(); || __state::try_recv | actions.run(); || "
                   "__state::cancel_send | stopped->complete_stopped(); || "
                   "__state::cancel_recv | stopped->complete_stopped(); || "
                   "__state::close | while (recvs) { || __state::request_stop | while (recvs) {",
         "release state mutex before dispatch"),
        ("recheck", "__state::start_send | actions.send_stopped = pending_sends.remove(send); || "
                    "__state::start_recv | actions.recv_stopped = pending_recvs.remove(recv);",
         "stop observed after linking and before unlock"),
        ("dispatch", "__actions::run | if (auto record = std::move(recv_value)) { || "
                     "__actions::run | if (auto record = std::move(send_value)) {",
         "call the receiver before its paired sender"),
        ("callback", "__send_record::complete_value | stop_callback.reset(); || "
                     "__recv_record::complete_value | stop_callback.reset();",
         "a foreign callback already in flight must exit before user delivery"),
        ("deliver", "__send_record::complete_value | std::execution::set_value(std::move(rcvr)); || "
                    "__recv_record::complete_value | std::execution::set_value(std::move(rcvr), std::move(*value));",
         "one value terminal"),
        ("error", "__send_record::complete_error | std::execution::set_error(std::move(rcvr), std::move(error));",
         "one allocation error"),
        ("stopped", "__send_record::complete_stopped | std::execution::set_stopped(std::move(rcvr)); || "
                    "__recv_record::complete_stopped | std::execution::set_stopped(std::move(rcvr));",
         "one stopped terminal"),
        ("return", "__state::try_send | return accepted; || __state::try_recv | return result;",
         "synchronous return after local callbacks when present"),
    )
}


@dataclass(frozen=True)
class Waiters:
    head: str = ""
    tail: str = ""
    links: tuple = ()  # (record, next) pairs, including a null link for the last node

    def order(self):
        links = dict(self.links)
        node = self.head
        seen = []
        while node:
            if node not in links:
                return None
            seen.append(node)
            node = links.pop(node)
        if links or len(seen) != len(self.links) or self.tail != (seen[-1] if seen else ""):
            return None
        return tuple(seen)

    def push(self, name):
        links = dict(self.links)
        if self.tail:
            links[self.tail] = name
        links[name] = ""
        return Waiters(self.head or name, name, tuple(sorted(links.items())))

    def remove(self, name):
        links = dict(self.links)
        node, prev = self.head, ""
        while node and node != name:
            prev, node = node, links[node]
        if not node:
            return self, False
        following = links.pop(node)
        if prev:
            if following and C.mut == "lose_suffix":
                following = ""
            links[prev] = following
        tail = self.tail if following or C.mut == "stale_tail" else prev
        return Waiters(self.head if prev else following, tail, tuple(sorted(links.items()))), True

    def pop(self, reverse):
        if reverse:
            return self.remove(self.tail)[0], self.tail
        links = dict(self.links)
        head = links.pop(self.head)
        return Waiters(head, self.tail if head else "", tuple(sorted(links.items()))), self.head


@dataclass(frozen=True)
class World:
    pc: tuple
    batches: tuple    # per-actor ordered (operation, result) obligations
    ref: oracle.Contract = oracle.Contract()
    buffer: tuple = ()
    discarded: tuple = ()
    writers: Waiters = Waiters()
    readers: Waiters = Waiters()
    done: tuple = ()
    closed: bool = False
    stopped: bool = False
    owner: int = -1
    tentative: bool = False
    armed: bool = False
    requested: bool = False
    firing: bool = False
    nested: int = -1
    called_locked: bool = False


C = None
COV = set()


def configure(cfg):
    global C
    C = cfg
    COV.clear()


def initial():
    n = len(C.programs)
    return World((0,) * n, ((),) * n)


def key(w):
    return w


def state(k):
    return k


def at(items, i, item):
    return items[:i] + (item,) + items[i + 1:]


def advance(w, i):
    return replace(w, pc=at(w.pc, i, w.pc[i] + 1))


def observed(w, op, pre=False):
    ref = oracle.apply(w.ref, op, capacity=C.capacity, target=C.target,
                       signalled=w.requested, fail=C.fail, pre_stopped=pre)
    return replace(w, ref=ref)


def insert(w, op, site):
    if op == C.fail:
        COV.add(site + ".error")
        return w, ((op, "accepted" if C.mut == "swallow_error" else "error"),)
    COV.add(site)
    if site == "promote" and C.mut == "prepend_promotion":
        return replace(w, buffer=(op,) + w.buffer), ((op, "accepted"),)
    return replace(w, buffer=w.buffer + (op,)), ((op, "accepted"),)


def send(w, op):
    immediate = op.startswith("P")
    if not w.closed and not w.stopped and not (op == C.target and w.requested):
        if w.readers.head:
            queue, reader = w.readers.pop(C.mut == "last_reader")
            COV.add("try.to_recv" if immediate else "send.direct")
            return replace(w, readers=queue), ((reader, op), (op, "accepted"))
        if w.writers.head and len(w.buffer) < C.capacity:
            COV.add("send.waiting_precedes_space")
        if (not w.writers.head or C.mut == "bypass") and len(w.buffer) < C.capacity:
            return insert(w, op, "try.buffer" if immediate else "send.buffer")
        if not immediate:
            COV.add("send.queue")
            return replace(w, writers=w.writers.push(op), tentative=op == C.target), ()
    if immediate:
        COV.add("try.retained")
        return w, ((op, "consumed" if C.mut == "consume_rejected" else "retained"),)
    COV.add("send.closed" if w.closed or w.stopped else "cancel.before_queue")
    return w, ((op, "stopped"),)


def receive(w, op):
    immediate = op.startswith("G")
    if op == C.target and w.requested and (w.buffer or w.writers.head):
        COV.add("recv.signal_with_buffer" if w.buffer else "recv.signal_with_writer")
        if C.mut == "ignore_ready":
            return w, ((op, "stopped"),)
    if w.buffer:
        COV.add("recv.after_close" if w.closed else "recv.buffer")
        value = w.buffer[0]
        w = replace(w, buffer=w.buffer[1:])
        promotion = ()
        if w.writers.head and C.mut != "omit_promotion":
            queue, writer = w.writers.pop(False)
            w, promotion = insert(replace(w, writers=queue), writer, "promote")
        result = ((op, value),)
        if immediate or C.mut == "reverse_pair":
            return w, promotion + result
        return w, result + promotion
    if w.writers.head:
        queue, writer = w.writers.pop(C.mut == "last_writer")
        COV.add("try.from_send" if immediate else "recv.direct")
        batch = ((op, writer), (writer, "accepted"))
        if immediate and C.mut != "early_return":
            batch = batch[::-1]
        return replace(w, writers=queue), batch
    if immediate:
        COV.add("try.empty")
        return w, ((op, "empty"),)
    if w.closed or w.stopped or (op == C.target and w.requested):
        if not w.closed and not w.stopped:
            COV.add("cancel.before_queue")
        return w, ((op, "stopped"),)
    COV.add("recv.queue")
    return replace(w, readers=w.readers.push(op), tentative=op == C.target), ()


def detach(w, op):
    if any(name.startswith("R") and value.startswith("S") for batch in w.batches for name, value in batch):
        COV.add(op + ".after_match")
    if w.writers.head:
        COV.add(op + ".writers")
        # In the two-slot scripts, the promoted writer is at the back
        # of the buffer and still owed its callback. Another writer waits.
        if len(w.buffer) > 1 and any((w.buffer[-1], "accepted") in batch for batch in w.batches):
            COV.add(op + ".pending_tail")
    if w.readers.head:
        COV.add(op + ".readers")
    names = w.readers.order() + w.writers.order()
    if op == "stop":
        w = replace(w, stopped=True)
        if w.buffer:
            COV.add("stop.discard")
    else:
        w = replace(w, closed=True)
    if (op == "stop" and C.mut != "keep_on_stop") or (op == "close" and C.mut == "discard_on_close"):
        w = replace(w, discarded=w.discarded + w.buffer, buffer=())
    return replace(w, readers=Waiters(), writers=Waiters()), tuple((n, "stopped") for n in names)


def cancel(w):
    side = "writers" if C.target.startswith("S") else "readers"
    queue = getattr(w, side)
    rest, found = queue.remove(C.target)
    if found:
        if not w.tentative:
            COV.add("cancel.unlinked")
        where = "head" if C.target == queue.head else "tail" if C.target == queue.tail else "middle"
        COV.add("cancel." + where)
        if C.mut == "ignore_removal" and not w.tentative:
            return w, ()
        return replace(w, **{side: rest}), ((C.target, "stopped"),)
    if any(op == C.target and status != "stopped" for batch in w.batches for op, status in batch):
        COV.add("cancel.committed")
        if C.mut == "stop_after_claim":
            return w, ((C.target, "stopped"),)
    return w, ()


def acquire(w, i, op):
    if op == "cancel":
        w, batch = cancel(w)
    elif op in ("stop", "close"):
        w, batch = detach(w, op)
    elif op.startswith(("S", "P")):
        w, batch = send(w, op)
    else:
        w, batch = receive(w, op)
    if C.control == "change_value":
        batch = tuple((k, "S2" if k.startswith("R") else v) for k, v in batch)
    if C.control == "drop_completion" and op == "close":
        batch = ()
    if C.control == "duplicate":
        batch = batch + batch
    w = observed(w, op)
    return replace(w, owner=i, batches=at(w.batches, i, batch + w.batches[i]))


def unlock(w):
    i = w.owner
    command = C.programs[i][w.pc[i] - 1]
    # The oracle consults the submitted command independently of whether
    # the concrete record was linked. Already reserved results survive.
    if w.requested and command == C.target:
        w = observed(w, "cancel")
    if w.tentative and w.requested:
        COV.add("cancel.recheck")
        if C.mut != "skip_recheck":
            w, batch = cancel(w)
            w = replace(w, batches=at(w.batches, i, batch))
    # A foreign callback that failed to remove its target can now return.
    # A successful cancellation owns its own stopped completion.
    firing = w.firing and command != "cancel"
    return replace(w, owner=-1, tentative=False, firing=firing)


def signal(w, i):
    w = replace(w, requested=True)
    if not w.armed:
        COV.add("cancel.before_start")
    elif C.target in dict(w.done):
        COV.add("cancel.after_return")
    else:
        return replace(w, firing=True)
    return advance(w, i)


def deliver(w, i):
    item = w.batches[i][0]
    nested = w.nested
    if C.reenter and item[0] == C.reenter[0]:
        nested = i
    return replace(w, batches=at(w.batches, i, w.batches[i][1:]),
                   done=tuple(sorted(w.done + (item,))), nested=nested,
                   called_locked=w.owner == i)


def successors(w):
    result = []
    for i, program in enumerate(C.programs):
        if w.owner == i:
            if C.mut == "dispatch_locked" and w.batches[i] and w.batches[i][0][0].startswith("R"):
                result.append((("dispatch", i), deliver(w, i)))
            else:
                step = "recheck" if w.tentative and w.requested else "unlock"
                result.append(((step, i), unlock(w)))
        elif w.nested == i:
            if w.owner == -1:
                op = C.reenter[1]
                COV.add("nested." + op)
                result.append(((op, i), acquire(replace(w, nested=-1), i, op)))
        elif w.batches[i]:
            op, status = w.batches[i][0]
            if C.control == "stall" and op == "S1":
                continue
            if op == C.target and w.firing:
                continue  # Wait for an already-running stop callback before delivery.
            step = "return" if op.startswith(("P", "G")) else (
                status if status in ("error", "stopped") else "deliver")
            result.append(((step, i), deliver(w, i)))
        elif w.pc[i] < len(program):
            op = program[w.pc[i]]
            if op == "cancel" and not w.requested:
                result.append((("signal", i), signal(w, i)))
            elif op == C.target and not w.armed:
                if w.requested:
                    v = observed(advance(w, i), op, pre=True)
                    v = replace(v, batches=at(v.batches, i, ((op, "stopped"),)))
                    result.append((("before", i), v))
                else:
                    result.append((("arm", i), replace(w, armed=True)))
            elif w.owner == -1:
                step = {"S": "send", "R": "recv", "P": "put", "G": "get"}.get(op[0], op)
                result.append(((step, i), acquire(advance(w, i), i, op)))
    return result


def state_violations(w):
    writers, readers = w.writers.order(), w.readers.order()
    if writers is None or readers is None or set(writers) & set(readers):
        return ["CH1: broken waiter chain"]
    if writers != w.ref.waiting or readers != w.ref.readers:
        return ["CH2: pending queues disagree with the unmatched suffix"]
    if w.buffer != w.ref.buffered or (w.closed, w.stopped) != (w.ref.closed, w.ref.stopped):
        return ["CH3: buffered prefix or shutdown mode diverged"]

    results = w.done + tuple(item for batch in w.batches for item in batch)
    if len(dict(results)) != len(results):
        return ["CH4: multiple terminal claims for the same operation"]
    accepted = sorted(op for op, status in results if status == "accepted")
    delivered = tuple(value for op, value in results if op.startswith(("R", "G")) and value.startswith(("S", "P")))
    if accepted != sorted(w.buffer + w.discarded + delivered):
        return ["CH5: accepted payloads do not balance"]
    if tuple(sorted(results)) != w.ref.promised:
        return ["CH6: missing or incorrect obligation"]
    if w.called_locked:
        return ["CH7: own mutex retained across dispatch"]
    for batch in w.batches:
        if any(op.startswith(("P", "G")) for op, _ in batch[:-1]):
            return ["CH8: try result returned before local dispatch"]
        if any(left[0].startswith("S") and right[0].startswith("R") for left, right in zip(batch, batch[1:])):
            return ["CH8: sender precedes its paired receiver"]
    return []


def terminal_violations(w):
    errors = state_violations(w)
    expected = {op for program in C.programs for op in program if op.startswith(("S", "R", "P", "G"))}
    if (w.owner != -1 or w.nested != -1 or w.firing or w.tentative or any(w.batches)
            or w.writers.head or w.readers.head or w.pc != tuple(map(len, C.programs))
            or set(dict(w.done)) != expected):
        errors.append("CH9: incomplete script, waiter or dispatch left at quiescence")
    return errors


def is_blocked(w):
    return w.firing and any(batch and batch[0][0] == C.target for batch in w.batches)


def is_aborted(w):
    return False


def metrics():
    return {"max_store_buffer": 0}


def coverage():
    missing = set(C.required) - COV
    if not C.mut and not C.control and missing:
        raise ValueError("uncovered branches in %s: %s" % (C.name, sorted(missing)))
    return sorted(COV)


def step_table():
    helpers = {"push", "pop", "unlink", "detach", "buffer", "consume", "promote", "callback"}
    return [("helper" if name in helpers else "protocol", name, step.lines, "SC / mutex / caller", step.desc)
            for name, step in STEPS.items()]


def describe_initial(w):
    return "capacity=%s actors=%s initial=%s" % (C.capacity, C.actors, w)


def describe(meta, w):
    step, actor = meta
    return "%s %s: %s" % (actor, step, w)
