# I1a-L source fidelity assessment

The frozen candidate's `src/std/parallel_scheduler/default_pool.cpp` has SHA-256
<!--g:source-digest-->`02c09ec6671458a5bdf9eb1e200067b5e717f0efcdf68763db38a4d56c9f281f`<!--/g--> .
This assessment reviews the statements between the <!--g:anchors-->55<!--/g--> I1a anchors, not just the anchored
expressions. There are <!--g:steps-i1a-->42<!--/g--> fragment-bearing I1a actions, with the <!--g:steps-i1b-->5<!--/g--> bulk actions deferred.
The source contains one-record ordinary publication only. The Part B′ observations change the
bounded checker, not the source, anchors or step set.

## Start, wait and retry

- `__submit` admits before either sizing or allocation. `__admit` dispatches on its acquire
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

- `__prepare` uses the fixed chunk and quota of 1, computes k using the admitted W, and
  fits the `__op_block` by checked size and alignment. A miss uses one aligned allocation,
  with no lock or retry, before construction. It creates the header and record, initializes
  the proxy, count, spill/base, header pointer and final next pointer before publication.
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
  return from `__submit`. The source's other return is the catch handler's
  `set_error(std::current_exception()); return;` shape. This matches the invocation frame
  closed at `ret` or at entry into the caller-side error terminal. The model does not
  synthesize a checkpoint between that terminal and the C++ return.
- In `__core::__run` the emptiness predicate is under the same mutex used for the head link.
  After the condition-variable wait returns with the lock held, the loop checks the predicate
  again, including after a spurious wake. A record is unlinked only on non-empty, oldest
  first, with the tail reset when the last record is removed. Unlock precedes record
  activation, operation processing and terminal callbacks. Queue lock and phase waits are
  distinct from a publisher waiting for pool work.

## Claim-free decision and cleanup

- `__activate` calls the claim-free body before retiring. That body queries once and uses
  short-circuit evaluation to sample the returned token only when present. A negative report
  does not write the mark. A positive report calls `__set_stopped` before the activation's
  release. There is no cursor claim or proxy-item execution in this source. The logical model
  poll, registration/observation and return anchors are in the same two statements of
  `__poll`; decomposition of the frontend adapter is an abstraction, not three source calls.
- `__retire` performs the sole count decrement with `acq_rel`. The returned comparison with 1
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
