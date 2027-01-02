# Bounded channel protocol

This checker explores the admission and completion decisions of
[`forge::bounded_channel`](../../include/forge/channel.hpp) at capacities zero,
one and two. It tracks distinct messages, waiting operations and the callbacks
owed to each caller. In particular, a send can already own an acceptance
while another actor closes the channel or discards its buffered message.

## Inputs and scheduling

Each [script](scenarios.py) names one channel and up to six actors. Each
actor issues its commands in order. Starting an operation can return with
its record still waiting. An actor must finish its own dispatch before
issuing another command. The search interleaves enabled actor steps.

| Command | Meaning |
|---|---|
| `S1`, `R1`, … | Start an async send or receive. The send's name identifies its payload. |
| `P1`, `G1`, … | Call the rvalue `try_send` or `try_recv`. A rejection retains the argument. |
| `cancel` | Request stop for the one operation named by the script. |
| `close` | Reject further sends, stop waiters and keep buffered values available for reading. |
| `stop` | Call `request_stop`, detach waiters and discard buffered values. |

The [model](model.py) separates the mutex-protected decision, unlock and
individual completions. The following mappings explain the main boundaries.
Run `--steps` for the checked source fragments, including helpers that run
inside a larger step.

- `__record_queue` has a head, a tail and a next link per record. Link updates
  occur under the state mutex. A read consumes the oldest buffered value
  before promoting at most one writer. A failed insertion on an async
  send or promotion produces an error. In `gap`, the failed promotion leaves
  space and a waiting writer. The next offer still cannot bypass that writer.
- `__send_op` and `__recv_op` check for stop before registration. After this
  check the stop callback may publish its flag independently of acquiring
  the mutex. The sender checks the flag before offering a message. A
  receiver prefers available input. A newly linked waiter checks again
  before unlocking. The callback can only cancel a record it unlinks.
- Under the mutex, `__state` reserves deliveries in an actor-local batch.
  Once unlocked, `__actions::run` calls a matched receiver before its
  paired sender. A synchronous caller returns after its local callbacks.
  Other actors may interleave their own decisions and deliveries. No global
  callback order is assumed. The nested scripts let a receiver call
  `close` or `request_stop` before the paired sender runs.
- The shutdown script issues `close` then `stop` from one actor, allowing
  other actors to run in between. The race scripts also exercise separate
  callers. Detached chains produce one stopped delivery per waiter.
- At capacity two, the resident-message scripts offer P1 and P2, start
  S3 and S4, receive once, then try three more reads. In the absence of
  cancellation or shutdown, receiving P1 admits S3 **behind** P2.
  The `pending_tail` markers require a shutdown while S3 is buffered but
  still owed its callback, with S4 still queued. In `close_resident` and
  `stop_resident` the first receiver enters shutdown and a separate actor
  can cancel S3. [The C++ regression](../../test/forge/runtime/test_forge_channel.cpp)
  `ReceiveCanStopTheSelectedSenderAndCloseBeforeItsCompletion` requests
  cancellation from that receiver before shutdown. In `race_resident`
  independent actors can close and stop at any point, even before P1.

## Checks and limits

The [reference contract](oracle.py) matches streams of offers and requests
in FIFO order at serialized decisions. It retains results independently of
dispatch. The accepted prefix of unmatched offers gives the buffered
payloads, and the remaining suffix names the waiting writers. It has no
record links, action batches or mutation switches.

| Check | Obligation |
|---|---|
| CH1 | Each waiter chain has consistent endpoints and reaches all its records exactly once. |
| CH2 | Ordered waiters match the reference contract. |
| CH3 | Buffered contents and the separate closed and stopped bits match the contract. |
| CH4 | An operation has at most one result across dispatch batches and delivered results. |
| CH5 | Each accepted payload occurs exactly once among buffered, discarded and assigned receive values. |
| CH6 | All promised results agree, including errors, stopped outcomes and rejected immediate offers. |
| CH7 | A dispatcher releases its own mutex before calling user code. |
| CH8 | Paired callbacks and synchronous returns respect local order. |
| CH9 | At a terminal state all actors and callbacks have finished and every issued operation has a result. |

The graph assumes sequential consistency, a functioning mutex, successful
registration, live records and returning callbacks. For an already running
foreign stop callback, deregistration waits for its attempt to unlink. The
callback that successfully cancels a record can deliver its own result.
The blocked-state count tracks the foreign-callback wait. The checker
requires unique claims before the records' defensive `done.exchange`.
It abstracts callback machinery, C++ memory ordering, object lifetimes,
destructors, buffer storage and allocator behavior. Faults are limited to
the named async buffer insertions. No exception from a try operation is
modeled.

The positive scripts supply a peer, cancellation or shutdown for each
waiter. Their complete graphs are acyclic and every terminal satisfies CH9.
A channel can of course wait indefinitely for an absent peer. The result
gives no fairness guarantee, larger-capacity bound or proof of equivalence
to the C++ implementation.

## Verification and maintenance

```bash
python3 -B formal/channel/check.py --check-source
python3 -B formal/channel/check.py --steps
python3 -B formal/channel/check.py --tier quick --jobs 4
python3 -B formal/channel/check.py --tier full --jobs 4
```

Quick covers eight positive scripts. Full covers all 26 and visits 9,854
positive states across 23,338 transitions. Both tiers also run 18 targeted
[mutants](mutants.py) and four negative controls that drop, duplicate,
substitute or stall a result. Each negative search stops at the first
failure. The [manifest](sensitivity.txt) fixes the required check for each
case independently of the generated [records](expected/results.tsv).
Tier self-tests also replay seven single-actor scripts against hand-written
callback orders and results. Every positive script has required coverage
markers. The cap is 50,000 states per configuration. Results and shortest
counterexamples go under `build/formal/channel/` by default.

Review every header edit against these mappings. The [source lock](source.lock)
checks source bytes, checker and data digests, and function-local fragments.
A model-neutral header edit can use a passing quick run followed by a quick
refresh with a written assessment. A checker or data change requires full
qualification. Inspect the named outcomes before updating records with
`--tier full --update-expected`. Verify a separate full run, then use
`--tier full --refresh-lock --assessment '<fidelity review>'` and recheck
`--check-source`.
