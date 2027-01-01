"""Function-local source anchors. Some steps include several in-lock helpers."""
from types import SimpleNamespace


def site(scope, fragment, description):
    return SimpleNamespace(lines="async_semaphore::" + scope + " | " + fragment, desc=description)


STEPS = {
    "start": site("operation::start", "callback.emplace(std::move(token), cancel_fn{this});",
                  "arm the callback before submission, including inline invocation"),
    "error": site("operation::start", "std::execution::set_error(std::move(receiver),",
                  "deliver an installation error without joining the drain"),
    "error_exit": site("operation::start", "std::current_exception());",
                       "return from the direct error receiver"),
    "submit": site("state::submit", "if (item.status == phase::cancelled) {",
                   "enqueue once according to the phase at submission"),
    "signal": site("operation::cancel_fn::operator()", "auto pin = op->owner;",
                   "a running callback can wait for the mutex"),
    "cancel": site("state::cancel", "if (item.status == phase::initial) {",
                   "cancel an initial request or move an unselected waiter"),
    "callback_exit": site("operation::cancel_fn::operator()", "pin->cancel(*op);",
                          "finish an invocation, including any drain it started"),
    "close": site("state::close", "closed = true;", "reject further grants"),
    "move": site("permit::operator=", "weight_ = std::exchange(other.weight_, 0);",
                 "transfer a permit and retire the previous permit of the destination"),
    "release": site("permit::release", "owner->give_back(std::exchange(weight_, 0));",
                    "disarm a live permit before returning its weight"),
    "give": site("state::give_back", "available += weight;", "credit the quota under the mutex"),
    "unlock": site("state::drain", "lock.unlock();", "release the mutex before finish"),
    "reset": site("operation::finish", "op.callback.reset();",
                  "deregister and wait for a foreign invocation"),
    "value": site("operation::finish", "std::execution::set_value(std::move(op.receiver),",
                  "pass the reserved quota to the receiver"),
    "stop": site("operation::finish", "std::execution::set_stopped(std::move(op.receiver));",
                    "finish without a permit"),
    "exit": site("state::drain", "item->complete(item, grant);", "return from the receiver"),
    "again": site("state::drain", "lock.lock();", "select again under the mutex"),
    "push": site("queue::push", "if (tail) tail->next = &item;", "append a queued waiter"),
    "unlink": site("queue::unlink", "if (item.next) item.next->prev = item.prev;",
                   "preserve the remaining links and endpoints"),
    "remove": site("state::cancel", "pending.unlink(item);", "remove a pending request"),
    "drain": site("state::drain", "if (draining) return;", "do not recursively dispatch"),
    "priority": site("state::drain", "auto& ready = cancelled.head ? cancelled : pending;",
                     "serve cancellations first"),
    "fifo": site("state::drain", "if (grant && item->weight > available) break;",
                 "do not bypass a blocked head"),
    "debit": site("state::drain", "if (grant) available -= item->weight;",
                  "reserve credits before publication"),
    "claim": site("state::drain", "item->status = phase::selected;", "commit exactly one result"),
    "idle": site("state::drain", "draining = false;", "retire only after checking for eligible work"),
}


def step_table():
    return [("semaphore", name, step.lines, "SC / mutex / caller", step.desc)
            for name, step in STEPS.items()]
