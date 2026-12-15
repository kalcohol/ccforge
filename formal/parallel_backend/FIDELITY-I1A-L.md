# I1b source fidelity assessment

The frozen candidate's `src/std/parallel_scheduler/default_pool.cpp` has SHA-256
<!--g:source-digest-->`e64803c9cd017755239d79342477b524e10d7ddfa6e16b08a0f58a610b0c46d6`<!--/g--> .
The <!--g:anchors-->58<!--/g--> shared anchors cover <!--g:steps-i1a-->42<!--/g--> I1a actions.
The <!--g:steps-i1b-->5<!--/g--> bulk actions have their own anchors [claim:PB-0002] [claim:PB-0125].
The original ordinary-only assessment used the [I1a input](variants/README.md) and its earlier anchor set [signed:SPEC-r2:351-353].
This assessment follows the source between the current anchors, including the private factory.

`__instance` establishes the production backend once in aligned static storage and
returns a shared pointer aliased from an empty owner. Dropping a handle does not
destroy the engine. The three virtuals reach `__enqueue` with a borrowed proxy and span.
The private factory neither selects the public backend nor installs a target.

## I1b source checks

The counts in the quoted I1a procedure are historical. The [I1b map](variants/README.md#i1b-source-map)
ties the shared and bulk references to the [current pins](source_pins.py)
[claim:PB-0003] [claim:PB-0130]. For CL-04 follow `__old` from the credit
decrement to the comparison with one. For CL-07 distinguish election and
mark clearing from claim and cancellation. For CL-10 and CL-13 inspect the
catch handler in [`__engine::__enqueue`](../../src/std/parallel_scheduler/default_pool.cpp).
Both submission forms reach this error path.

## Start, wait and retry

- `__enqueue` admits before either sizing or allocation. `__admit` dispatches on its acquire
  phase load, and its strong compare-exchange from IDLE uses acquire on failure and dispatches on
  the observed replacement value. It does not use a stale pre-CAS local or retry a weak exchange.
  READY returns the plain W published before the READY release store. ATTEMPTING compares only
  the caller's identity with the relaxed owner mark. A match throws before any wait or state
  change. The wait path calls the production-empty test hook and compares against ATTEMPTING
  with acquire. It then loops to dispatch again rather than taking another owner's failure as
  the caller's own. The atomic-wait and reused-thread-identity premises are not proved here.
- `__attempt` installs its mark and starts with a private count of zero. The three tests precede
  the loop and run once per attempt. Their assignment RHSs return before their values are
  retained. A core-construction throw, for example, leaves the block but not the core available
  to the next attempt. The cache-hit branches make no sampling, allocation or construction
  call and have no branch back to the same test. The model's executed-call label distinguishes
  these from cache misses by recording `sample_T`, `alloc_block` and `make_core` once at
  call entry. The split allocator edge in `base.m04_reenter_block.sc` is the entry even
  though it yields to re-entry. Resuming that call or reading any retained value adds no
  executed-call label. The reached-edge self-test exercises all three distinctions.
- A launch constructs the slot before its detach, and only a returning launch reaches detach.
  The inner catch swallows detach failure, retains the joinable handle and still increments the
  private count. A launch fault ends the loop. The outer catch chooses IDLE only at count zero,
  otherwise publishes READY with precisely the constructed prefix. Both READY paths write W
  before the release store. Both phase stores notify all before compare-and-clear, even with
  no waiters. The mark CAS only clears the old owner's own mark so a later owner's installation
  is not lost. The failing owner rethrows; the caller reports its caught exception exactly once
  before the return. The relaxed-IDLE mutant demonstrates the model's cross-thread HB dependency
  but does not judge a store with no later cross-thread acquirer.
- The worker entry receives the pool core and slot index established when construction
  completes. It transfers control to the core's queue loop and has no production access path
  to the engine's phase or ownership state. The loop checks only the core and its entry
  arguments. A production task can re-enter the backend through a receiver outside the queue
  lock, which is a different invocation, not part of the worker-entry transition.

## Publication, worker handoff and lifetime

- `__prepare` uses c = 1 for unchunked work. For chunked work it divides n by W
  and then by four, clamping the result to at least one. The quota for n > 0 uses
  quotient plus a nonzero-remainder bit. This avoids rounding-addition overflow.
  W comes from admission and limits the quota. Empty work keeps a single activation.
  P3 checks k independently with the modeled chunk size [claim:PB-0227]. Synthetic
  fixed chunks and a seeded cursor are inputs to the model.
- The size check subtracts the header size before dividing the remaining capacity
  by record size. A fit uses the adjusted address. A miss uses an aligned allocation
  before construction, without retry. The header and contiguous record array have
  separate lifetimes within the same storage. Static assertions check the record
  offset and single-activation extent. Initialization sets the proxy, work,
  range, spill descriptor, k and credit count, then forms the chain including its
  null tail. The C++ sizing and fit tests cover byte arithmetic outside the model.
  Either admission or preparation throwing goes straight to the handler and does not link a
  record. Allocation internals and finite foreign waits are governed by A-3 rather than
  classified as backend waits.
- `__publish` acquires the core mutex, appends the whole prepared interval by updating the
  head or old tail link and the tail, and runs the production-empty publish hook under the
  lock. It then unlocks and calls `notify_all` on the immortal core as its next backend
  action. N8 records the debt at the publishing unlock and rejects the bounded V18
  counterpart for polling instead of notifying. There is no access to the operation block
  after unlock, no visit to the worker dequeuer, and no branch, poll, wait or call after the
  notify. The return from the helper is immediately followed by the
  return from `__enqueue`. The source's other return is the catch handler's
  `set_error(std::current_exception()); return;` shape. This matches the invocation frame
  closed at `ret` or at entry into the caller-side error terminal. The model does not
  synthesize a checkpoint between that terminal and the C++ return.
- In `__core::__run` the emptiness predicate is under the same mutex used for the head link.
  After the condition-variable wait returns with the lock held, the loop checks the predicate
  again, including after a spurious wake. A record is unlinked only on non-empty, oldest
  first, with the tail reset when the last record is removed. Unlock precedes record
  activation, operation processing and terminal callbacks. Queue lock and phase waits are
  distinct from a publisher waiting for pool work.

## Positive bulk work

- `__run_bulk` starts an iteration by polling. After a negative result it reads
  the cursor. Exhaustion ends the activation. Otherwise the desired value adds
  the smaller of c and the remaining length. A strong exchange grants the
  half-open interval to the winner. Execution returns before the next poll.
  A lost exchange leads directly to another poll.
- A positive result enters `__cancel`. It loads the cursor and attempts to set it
  to n while work remains. On failure the updated expected value supplies the
  next observation. Reaching n returns without a mark. A successful exchange
  writes the mark before retirement. A final claim precludes a later winning
  cancellation, even if the item call has yet to return.
- The source uses acquire cursor reads and acquire-release exchanges with acquire
  failure. The model checks the cursor with relaxed ordering [claim:PB-0601].
  Its ownership argument uses the observed old values and the modification order.
  The count carries activation effects to cleanup independently of the cursor.
  The controlled C++ run records the inputs and results of the exchanges.
  The comparison checks bootstrap separately because the selected model starts ready.

## Claim-free decision and cleanup

- For ordinary or empty work `__activate` calls the claim-free body before retiring. That body queries once and uses
  short-circuit evaluation to sample the returned token only when present. A negative report
  does not write the mark. A positive report calls `__set_stopped` before the activation's
  release. This branch makes no claim or item call. The logical model
  poll, registration/observation and return anchors are in the same two statements of
  `__poll`; decomposition of the frontend adapter is an abstraction, not three source calls.
- `__retire` performs one `acq_rel` count decrement per activation. A non-final
  activation uses only its saved result afterwards. Even a delayed test report
  goes to storage owned by the harness. The returned comparison with 1
  is the branch in `__activate` that authorizes `__finish`, not the kind of operation. In
  `__finish`, all six copied values, including the record pointer, precede the two destruction
  calls. Conditional release tests and uses the copied spill information and matches the
  allocation's alignment. The only subsequent operation is the single chosen terminal on
  the saved proxy. It uses the saved mark and does not re-read the record, header, receiver
  storage or span after the terminal.

See [Requalification](REQUALIFICATION.md) for the form, observable duties and residuals.
See [the start retry ranking](RANKING-START-RETRY.md) for the progress argument [claim:PB-0199].
Use the anchors and pins as fail-closed locators [claim:PB-0003]. Check the statements between
them against this assessment, and review the [kind table](KIND-TABLE.md) and
[lane replay](variants/OUTCOMES.md) separately.
