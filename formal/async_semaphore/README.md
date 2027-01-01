# Weighted semaphore protocol

This checker explores admission, quota ownership and receiver calls for one
[`forge::async_semaphore`](../../include/forge/async_semaphore.hpp).
A grant reserves its weight **before** the receiver runs. If the receiver
returns the grant and then cancels another waiter, that return alone cannot
select the next waiter. The current drain must first return from the receiver
and check the queues again.

## Inputs and scheduling

Each [script](scenarios.py) has a capacity, a weight for each request A, B,
and so on, and a prefix of calls. Once the prefix finishes, the search
interleaves the actions of up to four more actors. Each actor follows its
own program in order. Submission may return with its request still waiting.
Each receiver can itself execute a script on the dispatching actor.

| Command | Meaning |
|---|---|
| `+A` | Start request A. Install its stop callback before submission. |
| `!A` | Request stop for A. The callback can wait for the mutex. |
| `-A` | Release the permit in slot A, if any. This also represents destruction. |
| `A>B` | Move the permit from slot A into B and release the previous occupant. |
| `close` | Close admission and drain outstanding requests. |

A value enters the slot named after the request. Scripts use distinct slots
or sequence access to a shared slot. `A>A` preserves the permit. A moved-from
slot can be released again. Each request has its own stop source.

The [model](model.py) represents the pending and cancelled queues by their
head, tail and bidirectional links. An operation that changes a queue,
returns quota or closes admission checks the drain guard under the same
mutex. If idle, it can also select the first result in that critical
section. The scheduler separates unlock, callback deregistration, receiver
entry, receiver return and the next in-lock decision. While the drain is
busy other callers can still change the queues. Only the drain owner can
deliver queued results.

- A stop already requested during registration invokes cancellation on the
  initiating actor before submission. An independent request can also run
  the callback between installation and submission.
- Cancellation can move a waiter to the cancelled queue or mark a request
  before submission. Once selected, the result stands. A foreign callback
  in progress must return before deregistration finishes. A callback that
  owns the drain can deregister itself during delivery.
- In the two registration error scripts, one request fails before enqueue.
  Its direct `set_error` call can overlap a queued receiver. Only entry
  and return are modeled for this error callback. The drain guard
  serializes the queued value and stopped deliveries.

Run `--steps` to see the [checked source positions](sites.py). Each
transition represents an abstract event. Helpers that execute together
under the mutex have their own source anchors.

## Independent checks

The [reference contract](oracle.py) uses one ordered list of outstanding
requests. A cancellation of an enqueued request gives it a new position at
the time of cancellation. A pre-cancelled request takes its position at
submission. The first cancelled request takes priority. Otherwise the
earliest outstanding request must fit in the quota left by all live grants,
unless closure requires a stopped result. The reference records the
originating grant for each transfer and recomputes capacity from live
grants without reading the implementation's links, drain guard or counter.

| Check | Obligation |
|---|---|
| AS1 | Each chain has consistent endpoints and links, and the two chains are disjoint. |
| AS2 | The order and kind of every reservation and delivery agree with the reference decisions. |
| AS3 | Both queues agree with the outstanding requests, their phases and closure. |
| AS4 | Free quota plus reserved, held and returning weights equals capacity. Every live grant has one owner. |
| AS5 | A queued receiver runs outside the mutex under its drain owner. |
| AS6 | Deregistration respects foreign callback completion. |
| AS7 | A claimable waiter always has a drain owner. |
| AS8 | Results are unique and only the designated installation failure reports an error. |
| AS9 | At quiescence all requests have results, actors and callbacks have returned, and all quota is free. |

Each positive script also declares the reachable receiver-entry orders
independently of the generated records. In those orders `A+` denotes a value,
`A-` a stopped result and `A!` an installation error. In `return_first`,
`return_cancel` and `cancel_return` a full-weight grant D initially blocks
A, B and C. The scripts vary what A does inside its receiver. A return
alone lets B acquire all the quota. Adding cancellation of B on either
side of the return instead lets C acquire after B receives stopped.

## Scope and limits

The scripts cover capacities one through three with at most four requests.
They provide enough releases, cancellations or closure to require completion.
Their full graphs are acyclic. A caller that retains a permit indefinitely
can keep a waiter blocked. There is no general fairness or throughput claim.

The model assumes sequential consistency, working mutex exclusion, valid
weights, live operation records through receiver entry, strong references
across the drain, and callbacks that return. It models stop registration
and deregistration by their protocol effects. It does not model allocation,
weak memory, reclamation, C++ object destruction, actual callback internals,
multiple semaphores or simultaneous access to a single permit. The error
scripts model failure before a functioning registration is published.
The result does not establish equivalence with arbitrary C++ executions.

## Run and maintain

From the repository root run the following commands.

```bash
python3 -B formal/async_semaphore/check.py --check-source
python3 -B formal/async_semaphore/check.py --steps
python3 -B formal/async_semaphore/check.py --tier quick --jobs 4
python3 -B formal/async_semaphore/check.py --tier full --jobs 4
```

Quick selects eight positive scripts. Full selects 25 and explores
4,366 positive states and 8,499 transitions. Both include 16 targeted
[mutants](mutants.py) and five output controls. Each negative search
stops at the first failure and must match the [manifest](sensitivity.txt).
The cap is 50,000 states per configuration. Output and shortest failure
traces go under `build/formal/async_semaphore/` by default.

Every header edit requires a fidelity review against these assumptions
and the [source lock](source.lock). For an assessed model-neutral header
change, verify quick and then repeat with
`--tier quick --refresh-lock --assessment '<fidelity review>'`.
Checker or data changes require full
qualification. Check the hand-written requirements before regenerating
[records](expected/results.tsv) with `--tier full --update-expected`.
Verify a separate full run before
`--tier full --refresh-lock --assessment '<fidelity review>'`. Finish with
`--check-source`.
