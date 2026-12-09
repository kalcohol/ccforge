# I1a-L Part B′ · queue/join protocol model of the default parallel scheduler backend

## Scope of the lock

> **Scope of the lock.** This package is the bounded model behind the I1a lock of
> `src/std/parallel_scheduler/default_pool.cpp`. The lock is **provisional until I1b's lock replaces it**: I1b adds
> the five bulk source steps, re-evaluates every FORM tag at k ≥ 2 and requalifies in full; until then the engine has
> no production caller.
>
> A passing run means that every reachable state of every **base configuration** satisfies the properties as the
> Properties table states them, each of the 114 catalogue mutants is killed in at least one configuration, and
> each control behaves as declared. Base and passing-control configurations assert their declared coverage.
> Failing controls must report their declared negative outcome, and mutants are judged by their kill. A
> property judges what its entry says and no more. What an entry does not judge is listed in `REQUALIFICATION.md`
> with the artefact that carries it (a source pin with its record, a C++ row, or a covering invariant with a failing
> combined control). The 55 anchors and the source pins are fail-closed locators and regression locks on named forms;
> they are not evidence about an edit nobody has written.
>
> **Bounds.** At most three scripted threads and three operations. Bulk operations run with at most two workers,
> so **k ≤ 2** records per operation; three workers appear only with ordinary operations (**W ≤ 3**). k = 3 and
> three-worker bulk have never been run. The I1a source has k = 1 only; the bulk scenarios qualify the model for
> I1b, not the I1a source. At most 3,000,000 states per configuration.
>
> **Drain evidence (M-06).** The fair-cycle check L1, with edges labelled by the call they executed, and A-2 as a
> checked result are evidence **on the analysed configurations only**: the `sc` configuration of every scenario not
> flagged `drain=False`, for the base (54 of the 79 base `sc` configurations), every mutant and every control. For
> the 25 flagged scenarios and for every HB and stale configuration, the comparison records `acyclic` on the
> graphs explored to completion without a violation, and does not classify any cycles. Violating records in
> this qualification have no `acyclic` measurement. Every signed row that cites M-06 (T10-13, T10-34,
> T10-48, T10-50, T10-65, J-T10-8 and A-2) inherits this scope for its model evidence; the requirement text is
> unchanged. The start retry also has a written ranking argument (`RANKING-START-RETRY.md`).

This repository form carries the I1a-M2 archive with the signed Part B′ model changes. It
uses the shared engine and retains the original transition identities and I1a anchors.
The qualification behind [`source.lock`](source.lock), `last_full_qualification`, is the restricted fix pass's
Step 5 `full-refresh` run. Its `summary.md` and `results.jsonl` are in the Step 5 model qualification bundle.
The explicit witness replay command below uses that journal.

## Layout

| Path | Content |
|---|---|
| `model.py` | State, transitions, oracle state, invariants, the fair-cycle analysis, the step table (`PLANNED`) |
| `scenarios.py` | Bounded scenarios by acceptance case; `CONTROL_SCENARIOS` for negative controls |
| `mutants.py` | Mutant catalogue, negative controls, the failure manifest reader |
| `tiers.py` | Quick and full selections |
| `self_tests.py` | Checks that need no exploration, including the classifier on hand-built components |
| `expected/results.tsv`, `sensitivity.txt` | One expected record per configuration; the reviewed list of configurations that must fail |
| `check.py` | Shared-engine runner with the I1a source preflight |
| `source_pins.py` | Fail-closed stripping, 61 count pins and 13 line pins |
| `source.lock` | Provisional byte, checker, and expected-data lock |
| [Requalification](REQUALIFICATION.md) | Limits, gate artefacts, and recheck steps |
| [Start retry](RANKING-START-RETRY.md) | Ranking argument for the start-retry edges |

## Boundary

Inside the model: admission of a publishing invocation against the three-state start phase (T8 section S) with registered phase waiters and an explicit notification; one start attempt with injected failures at the slot block, the core, each launch and each detach; the owner mark with compare-and-clear; the re-entrant inner error and a resubmission from its terminal (T8-47); sizing as far as it decides `c`, `k` and the spill; publication under the queue mutex; the worker loop with a mutex, a condition variable, spurious wakes and `notify_all`; the claim-free and the bulk activation with poll, claim, cancel, mark, credit decrement; cleanup and the terminal; nested submission from `execute` and from a terminal; the frontend's translated-token forwarder as far as it races the backend terminal (removal, wait, outward completion).

Outside the model: the rest of the frontend (signed T3–T6; the adapter internals stay abstract); the identity object's query (T9 section I); process exit (T9 section X); the byte-level layout and the overflow arithmetic of T10-07 (a failed check is one injected event; the wrap of the `k` formula is modeled at a scaled `SIZE_MAX`); the test policy's transition points (T10-52); the C++ lowering, real memory layout, and any platform.

Also inside since the I1a update: reuse of a terminated thread's identity by an independently created caller, under the platform reliance (M-08).

Bounds: at most three scripted threads; `W` up to 3 (interior-slot scenarios and `m06_nested_term_w3`), 1 or 2 elsewhere; `T` up to 3; one to three operations; `n` up to 3 (7 with a seeded cursor); one stop request per operation.

## Memory and library assumptions

- **Modes.** `sc`: sequentially consistent interleaving. `sc_hb`: the same interleavings with vector clocks; plain data and object lifetimes are checked for unordered conflicting accesses, and a happens-before edge exists only where the tables put one. `sc_stale`: an atomic load may return any value not older than what the thread must have seen (the engine's `memory.py`); the engine checks no plain-access race in this mode. `sc_stale_hb`: both at once (the engine's `Memory` takes the two switches independently), so races are checked on the histories that contain stale reads; it runs, for the base and for every mutant, on the nine scenarios flagged `stale_hb` (retry and retained data, the handoff of the owner mark, the two-record credit handoff). M-08 runs `sc_stale` and `sc_stale_hb` for the base, and `sc_stale` only for mutants. In all modes a compare-exchange and a `fetch_sub` read the latest value.
- **Cursor (edge E-4).** The cursor has a coherent modification order and **no** cross-object ordering duty: in the model its loads and exchanges neither acquire nor release. The C++ uses stronger orders; no HB result here depends on them. Block, mark and receiver accesses are ordered by the queue mutex (E-1) and the credit chain (E-2, E-3) alone.
- **Receiver and proxy.** Every poll, `execute` entry, `execute` return and terminal entry is recorded as an access to `r`; terminal entry is the lifetime end (a conflicting write). In the HB modes the clock of every activation's last receiver access is also kept (`rclk`) and compared directly with the final activation's clock when its cleanup begins (HB2), independently of the block and mark accesses. The block, the mark, the queue, retained start state and the worker entry data are recorded the same way.
- **Phase.** Release/acquire. `std::atomic::wait` is one step: compare with the comparand and, if equal, register as a waiter. A registered waiter runs again only after a `notify_all` step; a value change alone wakes nobody. `wait` does not return spuriously (as specified); after it returns the model re-reads. **Assumed, not checked here:** that the library's `wait`/`notify_all` have these semantics on each platform (I1a-04 carries it).
- **Owner mark and thread identity.** The mark is a relaxed atomic object with its own modification history: in the stale modes a load returns any value coherence allows. A thread has an identity (`Cfg.ident`), distinct among threads alive together. **Platform reliance (M-08, owner ruling):** an identity is reused only after its thread terminated, and that thread's completion happens before every operation of the new thread. In the model this is the edge taken by the `reuse` step from the `exit` step of the terminated thread; with it, a caller with a recycled identity cannot read the terminated owner's install and waits (T8-55). The control `no_identity_reuse_edge` withholds the edge and fails by a false re-entry error (S5). The reliance is a premise about the runtime (glibc, Apple libpthread, Windows); no fixture can establish it, and I1a records it in the conformance ledger and the DEVIATIONS banner. That B's mark survives A's later compare-and-clear is checked in `m04_handoff_reenter` and, with a reused identity arriving afterwards, in `m08_identity_reuse_t1`.
- **Mutex and condition variable.** Lock and unlock are a release/acquire pair. `wait` is an atomic unlock-and-park; a parked worker wakes when notified or, within the scenario's budget, spuriously. They do not fail (T10 F-2).
- **Thread construction.** Completion of `std::thread` construction synchronizes with the first step of the thread (edge S-3); the worker's first step reads entry data the launcher wrote before constructing. Whether the thread ever takes that step is premise A-1.
- **Stop state (T10-22).** A poll is one acquire load of the operation's stop state. Every poll step requires the **live record credit of the polling activation itself** (H3): the final right covers the cleanup and the terminal and authorizes no query, so a second query after the last decrement fails on the query, whatever it returns (control `extra_poll_under_final_right`, always-negative ordinary input). A held poll (T10-64 b) is three steps: entry (mutex, publication and this activation's own credit are checked there), the observation, and the return; a request may fall between the observation and the return, and the activation then acts on what it observed. **Reduction argument for the one-step poll:** for a token whose stop state is a fixed projection of one atomic (no effect of the query on anything the backend or another activation reads), the call's result is a function of one load, so one step at any point between entry and return is exact for the channel, and the live credit, held from before entry until after return, covers the whole call for E-5. This argument does not hold for a query with visible effects. The one such effect in scope is the frontend's lazy registration: it is modeled explicitly as a step of its own inside the first query (below), and the adapter's internals stay with `formal/proxy_stop_adapter`. A proxy whose query has other effects is outside the model; I1b-02 gates a real query. Token `none` stands for `nullopt` and for `stop_possible()` false (no load at all). A live token never requested is `m03_never_un2_w2`. An upstream request that the query does not project into the token is indistinguishable, for the backend, from no request and is covered by the same two cases.
- **Translated token.** The first query of the operation establishes the frontend's registration. That query is an open poll of four steps: entry, **completion of the registration**, the token sample, the return. A request made before the registration runs no callback: it stays with the outer source and is reflected by the registering thread in the registration step itself, so the sample that follows sees it. A forwarder runs only once the registration exists, and it can start between the registration and the sample: the ordinary operation then commits stopped while that forwarder is still running, and the removal must wait for it (`translated.registered_then_request_sampled_stopped_forwarder_overlaps_removal_returns_outward_stopped`, required beside the negative-sample/value history; the control `indivisible_first_registration` shows that a one-step first query cannot reach it). The frontend continuation carries the channel the backend committed; the channel actually delivered outward is recorded and must equal it (CH; control `wrong_outward_channel`), and the value witness requires an outward value. The forwarder is "in flight" between two script steps. The frontend's proxy terminal is three steps after the backend's terminal entry: the removal commits (no new callback), it waits for a forwarder in flight, then the outward completion, at which the receiver may destroy itself. The adapter's own protocol is the locked `formal/proxy_stop_adapter`.
- **Progress premises.** A-1 (a launched worker takes its first step), A-3 (foreign code returns and does not wait for a submission), A-4 (a non-blocked thread is scheduled), A-5 (an eligible acquirer gets the mutex once contention for it ends) are **premises**. A-2 (a queued record is eventually dequeued) is a **checked result** on the acyclic graphs: only a dequeue removes a record, every execution is finite, and every accepted end state has an empty queue.

## Oracle state

Kept apart from the implementation state it judges, written through helpers on the common path only (`self_tests.py` rejects a helper call, a direct assignment or a `change()` on these fields under a mutant or control branch):

| Field | Records | Judges |
|---|---|---|
| `cred`, `fin` | Who holds each record's credit (queue, a thread, released); which activation (thread, record) released the last one, until terminal entry | The implementation's count and every access to the block or `r`. Rights are keyed by the activation (operation, record) or the publishing invocation, never by the thread alone |
| `claims` | Every won interval, the activation (record) that won it, and its stage: won, entered, returned, each exactly once | Coverage per channel, exactly-once, `execute` without a claim, a return without an entry |
| `att` | One record per won election: owner thread, submission, stage (store, notify, compare-and-clear, observer error), stored phase, and the fault **executed** on that attempt (`block`, `core`, `launch.<slot>`), recorded at the policy call that threw | Each owner's own ordered events, with or without waiters; the observer error; re-entry |
| `rclk` | HB modes: the clock of each activation's last receiver access | HB2 at cleanup |
| `cl` | The cleanup stage per operation | Copy, destroy, free, terminal, in order |
| `pq` | Per record: logical queries entered, completed, and the result of the last completed one | PQ1 to PQ4 and the claim-free channel |
| `relv`, `cwin`, `samp` | Per record: whether its release happened and whether its read-modify-write returned 1; per operation: the record whose activation won the cancel and has not released; per thread: the sample of its open query | OD3, OD4, PQ4, PQ6 |
| `pol`, `tsamp` | The policy calls of the attempt in progress, and whether T was sampled in this run. For sampling, slot allocation and core construction, one call is recorded at entry, including the entry into a split call | S7, W4, L1 |
| `fifo`, `spl` | The oracle's link order of the queued records; per operation, the spill allocations and deallocations | Q2, R6 |
| `facts` | That and from where a cancel won; that the cursor reached `n` by a claim; which submission observed a fault | Channels, including which submission may end in error |
| `wit` | History witnesses: two activations poised at one `b`, a held poll outlasting a peer's decrement, where a request found the operation, a mark installed over another's, a strong election continuation that lost, a failed owner's resubmission parked on another thread's attempt, a forwarder overlapping the removal after either poll outcome | Required coverage that must hold on one history |
| `owe`, `powe` | The notification debts: the publishing unlock records the queue notify owed per publishing invocation, and `powe` tracks the phase notify owed per attempt owner. A call discharges the caller's own debt only | W1, N5, N8, W3 |
| `obligations` | One per submission | Exactly one terminal |
| `inv` | The open publishing invocations of each thread, the foreign call each is inside, whether it has notified | N8, H2 |

The guard is syntactic. Semantic independence rests on the construction: these fields are derived from events (who dequeued, which exchange won, which fault fired), never from the implementation's counters or marks. `self_tests.py` also checks that no mutant or control changes its input's contract (operations, threads, faults, expectation).

## Properties

Each entry says what its oracle judges. 'Not judged' names what a confirmed finding showed the oracle does not see, with its entry in [`REQUALIFICATION.md`](REQUALIFICATION.md).

| ID | Property | Signed rows |
|---|---|---|
| R1 | No access to an operation block outside its lifetime | T10-30, T10-31 |
| R2 | No backend access to `r` or `s` after terminal entry | T10-33 |
| H1 | Holder table: the block and `r` are accessed only by the publishing access (until the unlock), the activation whose own record credit is live, or the final activation until terminal entry. A thread that holds another record's credit has no right through it | T10-09, T10-11, T10-29, T10-30, J-T10-6 |
| H2 | No dequeue by a thread that has an open publishing invocation (`inv`). | T10-11, T10-13 |
| HB2 | The last receiver access of every non-final activation happens before the final activation's cleanup (HB modes; checked on the clocks directly) | edges E-3, E-5 |
| K1, K2, K3 | The count never goes below zero; only a record-credit holder releases; finality is never decided while a record credit is live | T10-29 |
| R3, T0, T1 | R3 rejects blocked or stranded ends; T0 requires exactly one terminal per submission at an end; T1 rejects a second terminal at entry | T10-12, T10-34 |
| T2 | At terminal entry every claimed interval has been executed and has returned | T10-20, T10-29, edge E-5 |
| T3, T4, T8 | A caller-side terminal only before publication, only error, only on the submitting thread; value and stopped only by the final activation, on a worker (A1) | T10-36, T10-43, T10-53, J-T10-6 |
| T5, T6, R4, R5 | Terminal entry with the count at zero, after copy and destroy, and after one real free exactly when there is a spill (a fit goes from the destruction to the terminal directly); the spill is freed before and never after; no free without a live spill | T10-31, T10-05 |
| T7 | No cleanup and no terminal while a poll of the operation is open | T10-64 (b) |
| X1, X2, X3, C3 | No index claimed twice; `execute` only for an interval this activation won and has not entered; a return only for an entered one; every claim has `b < e <= n` | T10-19, T10-20 |
| C1 | No claim succeeds after a winning cancel | J-T10-1, T10-21 |
| C4, C5 | A failed (strong) exchange observed a different cursor; an exchange is attempted with the thread's latest observation | T10-21, T10-50 |
| CH | Channel oracle: value iff the cursor reached `n` by a claim and the returned intervals tile `[seed, n)` (positive bulk), or the single dequeue query returned no stop (claim-free; read from the query count `pq`, not from a tag); stopped iff exactly one cancel won, from `b < n`, and the returned intervals tile exactly `[seed, b)`, or the dequeue poll saw stop; error iff this submission observed a failure, with no claim; the outward completion happened; and each scenario's own allowed set | T10-36 to T10-44, T10-23, T8-13 |
| P1, P2, P3 | No partly linked batch visible with the mutex free; no poll before publication; `1 <= k <= bound`, with `bound = 1` for ordinary and zero-count operations and `min(n - seed, W)` for positive bulk | T10-09, T10-08, T10-02 |
| W1 | T10-46 as signed: queue nonempty, mutex free, no notify owed implies no worker parked. Fairness-free, every state, every scenario | T10-46 |
| Q1, L2 | No dequeue from an empty queue; no allocation, deallocation, poll, `execute` or terminal while the caller holds the queue mutex | T10-12, T10-10, T10-32 |
| S1, S2, S3, S4 | No sizing before READY; no launcher call after READY; one attempt at a time; only its owner stores the phase | T8-43, T8-16, T8-39, T8-47 |
| S5, S6 | A re-entry error only for the thread that owns the attempt in progress (judged on the election record, not on the mark); no phase store, wake or mark clear by that inner invocation | T8-47, T8-55, edge S-4 |
| N1, N2, N3, N4 | Per attempt and owner: store, notify, compare-and-clear in that order, once each, with or without waiters; the observer error only after them, only for the submission whose own attempt observed the injected fault; every attempt finished at the end; the phase is ATTEMPTING exactly while an elected owner has not stored | T8-11, T8-13, T8-41 |
| M1 | At the end, with no attempt in progress, the owner mark is clear | T8-13, T8-38, T8-41 |
| N5 | A publishing invocation returns only after its own queue notify | T10-11 |
| H3 | A poll (entry, registration, sample, return) only under the live record credit of the polling activation; the final right authorizes none | T10-16, T10-17, T10-29 |
| PQ1 to PQ5 | Poll accounting on the count of logical queries per activation (`pq`; never on a coverage tag). PQ3: a query is entered only with the previous one completed, completed only when open, and none is open at the decrement. PQ1 (judged at the entry): a claim-free activation enters no second query; a bulk activation enters a query only after acting on the result of the previous one. PQ2 (judged at the decrement): at least one query completed; a claim-free activation completed exactly one; a bulk activation acted on its last result. PQ4: a claim-free activation **sets the stopped mark to true** only with exactly one query entered and completed and that one returning stop; and (judged at the decrement) an activation that decided stop, by its claim-free query or by winning the cancel, has written the mark before its own decrement. Not judged: a write of `false` after a negative query (CL-01). PQ5: every cursor read of the loop acts on its own fresh completed query that returned no stop and every cancel on one that returned stop; a claim-free activation does neither. The registration, sample and return of an open call are parts of one query. Claim-free counts are exact; a bulk activation's counts saturate at one (its number of queries is unbounded; the per-query discipline is what is judged) | T10-15, T10-16, T10-17, T10-18, T10-29 |
| PQ6 | A query of a token returns the report of **the last sample taken inside it**: a return without a sample, or with another value than that sample, is rejected at the return. Not judged: the number of samples in one query (CL-02); a query with no token has no local check, a wrong result is seen only by CH (CL-03). | T10-15 |
| OD1 to OD4, TK1 | The activation's **own duties around its own release**, judged on what the thread does, not through the rights (a final activation keeps a right after its decrement) and not through happens-before (vacuous on one thread). OD1: the mark write, every cursor read and exchange are done by a thread holding a live record credit of the operation, so before its own decrement. OD2: the credit count is never loaded. OD3: the decrement that releases the activation’s credit is one read-modify-write with `acq_rel`. Not judged: further read-modify-writes that leave the count unchanged (CL-04). OD4: the cleanup and the terminal belong to an activation whose own read-modify-write returned 1. Not judged: that the caller branches on that returned value and not on the kind of operation; with one record per operation both select the same activation (CL-05). TK1: the stop state is read only inside an open query of the reading thread's live activation, so a token kept past the poll expression and used later is rejected. Every worker access to these four objects goes through the judging helper; `self_tests` rejects a direct access in `step_worker` | T10-15, T10-16, T10-29, T10-35 |
| CH (carrier) | The channel of the backend terminal equals the stopped mark: the mark is the only carrier of the decision to the cleanup | T10-16, T10-21, T10-31 |
| L2 (state) | No thread inside an open poll holds the queue mutex, in every state; and L2 at the entry, the registration, the sample and the return of a split query | T10-15 |
| W2, W4 | W2: READY implies published `W` equals the number of constructed workers. W4 (`model.phase_selection`): in every state with no attempt in progress the phase is the one selected by the last attempt's **executed** fault and the constructed slots: IDLE, nothing constructed, `W = 0` for a block, core or slot-0 launcher failure; READY with `W = k` and exactly slots `0..k-1` for a launcher failure at slot `k >= 1`; READY with `W = T` and exactly slots `0..T-1` with no failure (a swallowed detach failure is none). It is a state invariant, so it judges the state each phase store produces, whether or not anyone submits afterwards. The launcher calls of the attempt are part of the selection: exactly `k + 1` for a failure at slot `k`, exactly `T` on success, none after a block or core failure (T8-58). W4 judges the stored value, `W`, the slots and the launcher calls, not the memory order of the store. The order of the IDLE store is judged by HB alone, where another thread’s attempt follows (`idle_store_relaxed`: the five cross-thread retry scenarios `m04_handoff_reenter`, `m04_slot0_transient_other`, `m04_stale_mark_resubmit_t1`, `m04_two_waiters_retry_t1` and `m04_weak_retry_t1`, in the HB modes); with one submission or a same-thread retry it is not judged (CL-09). | T8-12, T8-13, T8-14, T8-17, T8-41, T8-58 |
| S7, S8, N7, D3 | The **start duties, judged at the steps of the attempt itself** (`policy_call`, on the common path of the hc sample, the block allocation, the core construction, every launcher and detacher call). S7: the caller owns the attempt in progress and its attempting mark is installed; no call is made twice in one attempt; T is computed once in the whole run and before any step that can fail; block before core before slot 0, 1, ...; no launcher call after a call of the attempt threw. For a detacher call S7 judges the owner, the mark, T sampled, and that the same detach is not made twice. Not judged: that the slot’s launcher returned and left a thread object, nor a detach of the slot whose launcher threw (CL-06). S8: the election succeeds with `acq_rel`. Not judged: the kind of the exchange that follows a spurious weak failure (CL-07). N7: the attempter's first T10 step comes after its store, wake and compare-and-clear. D3: **at the step that reuses** a retained block or core, its construction must have completed. Not judged: what a failed attempt leaves retained when no later attempt reuses it (CL-08). | T8-11, T8-12, T8-13, T8-14, T8-41, T8-45, T8-52, T8-58, J-T8-1, J-T8-2, J-T8-4, J-T8-6 |
| N6, N8, C4 (cancel) | N6: after the queue notify of a publishing invocation no parked worker is left unnotified, judged at the call **by its effect**. The kind of the call is not an event of the model: with at most one unnotified parked worker `notify_one` and `notify_all` are the same transition (CL-12). N8: judged on the oracle's record `inv` of every publishing invocation, on any thread, from its entry to its actual return (the `ret` step or entry into its caller-side error terminal). (a) In every state, while the innermost open invocation of a thread runs the backend's own code, its next step is a wait only on the queue mutex or the start phase; a wait on the condition variable or on an event another thread raises, with or without a timeout, is a violation. A wait inside a foreign call the invocation has entered and that has not returned is the foreign code's (A-3) and is not judged. (b) The invocation's next backend step after its notify call is its return. (c) The publishing unlock records that its own queue notification is due. The publisher's next backend action must actually issue that notification, even if another thread has already dequeued its records. The bounded V18 counterpart `publisher_polls_before_notify` is killed by (c). Residuals: CL-13. C4: a failed cancel exchange, like a failed claim exchange, observed a changed cursor | T10-11, T10-13, T10-48, T10-21, T10-50 |
| Q2 | The queue is first in, first out: after every link the queue equals the oracle's own link order (`fifo`), and every dequeued record is the oldest linked one | T10-09, T10-14 |
| L2 (every step), L3 | L2 is applied in `execute` to **every** step: a thread that holds the queue mutex takes only the steps of `UNDER_MUTEX` (the publisher's link and unlock; the worker's predicate test, unlink, wait and unlock). L3: a publishing invocation acquires the queue mutex only immediately before linking its own records | T8-10, T10-01, T10-09, T10-10, T10-12, T10-14 |
| R6 | Spill accounting by count of **successful** allocations and of deallocations (`spl`): no allocation for an operation whose block fits `s`; at most one allocation; the deallocation is the one deallocation of the one allocation; at the backend terminal exactly one of each for a spill and none for a fit. Not judged: an allocation attempt that throws; a second attempt after a throw passes (CL-10). | T10-04, T10-05, T10-31 |
| S9 | **The steps the worker stepper executes** (worker entry and the queue loop, every step of `step_worker`) touch no start state other than their entry arguments and never read the phase; `self_tests` rejects a direct mention of the phase, the mark, `W`, `w` or the slots in `step_worker`. Not judged: such a read made on a worker thread by a step another stepper executes; the role is taken from the stepping function (CL-11). | T8-39, T8-59 |
| W3 | The phase analogue of W1: phase changed, no notify owed implies no submitter parked on the old value | T8-13, T8-41, T8-43 |
| D1, D2, D3 | No lifetime end of the identity, `T`, the slot block, the core, `W`, a constructed thread object or a retained joinable handle; no thread object, core or slot block constructed over a retained one; D3: **at the step that reuses** a retained block or core, its construction must have completed. Not judged: what a failed attempt leaves retained when no later attempt reuses it (CL-08). A core construction that throws unwinds its own subobjects and is not a violation | T9-01, J-T8-2, T8-11, T8-17, T8-45 |
| F1 | No forwarder still running at the outward completion | T10-35, T10-51 |
| HB | No unordered conflicting access to plain data or to a lifetime (`sc_hb`, `sc_stale_hb`) | edges S-1 to S-3, E-1 to E-3 |
| L1 | L1: on the analysed configurations (Scope) no fair nonterminal cycle under A-1, A-3, A-4, A-5 inside T10-65's bounds. An edge leaves those bounds by the call it **executed**: for `sample_T`, `alloc_block` and `make_core` only at call entry, when the attempt's policy-call record grows (never at resumption or on a retained hit), for the other `FOREIGN` actions by name. Residuals: CL-14, CL-15. | T10-65; M-06 |

The engine's own completion-reachability check ("livelock") also runs on every configuration.

## Drain (M-06) and the fair-cycle classifier

Scope of the acyclicity statement: **maximal runs of the bounded base model with a finite spurious-wake budget and holds that are released**. Every scenario starts with its workers launched but not entered (or not launched). Apart from `m06_repeated_wake_w2`, every base graph is acyclic, so each such run is finite and ends in a state that R3, T0 and CH accept, without fairness. This is the ranking of T10-50 seen from outside. C4 and C5 check its two local premises directly. A record carries `acyclic` (true or false) when exploration completed without a prior violation and reached the engine's whole-graph check. In this qualification that means all base records and all passing mutant and control records, and none of the negative records.

**Where the drain analysis runs (I1a-L).** In the `sc` configuration of every scenario, for the base, every mutant and every control, except the scenarios flagged `drain=False` in `scenarios.py` (the graphs above 20 000 states and `m06_nested_term_w3`); each of those has a smaller sibling that carries the analysis. A cycle in an analysed base graph is classified (L1 or a reported exclusion). For the flagged scenarios and every HB or stale mode, the record comparison checks `acyclic` where the whole-graph check ran, without classifying any cycles.

`m06_repeated_wake_w2` has unbounded spurious wakes while work is pending, so its graph has cycles. `model.fair_analysis` builds the whole reachable graph (every prefix is kept) and then looks for recurrent suffixes **inside T10-65's bounds**: a suffix that repeats a foreign call (`model.FOREIGN`: a submission, a poll, an item, a terminal, a policy or allocation call, anything a script does) makes infinitely many foreign calls and is outside the drain claim, so the recurrent sets are the strongly connected components of the graph **without the edges that executed a foreign call**. A cycle of the whole graph that does contain a foreign call is reported with the tag `fair.scope.cycle_with_recurring_foreign_call_outside_T10-65` and not judged. The recurrent sets are then searched for a fair cycle by the standard Emerson-Lei refinement (`model.fair_sets`, `model.judge`), on per-thread statuses: `run` (enabled, not an acquisition), `acq` (an outstanding mutex acquisition: `pop`, `q_lock`, or the wake of a **notified** worker), `sleep` (parked and not notified: a spurious wake is permitted, never owed), `held` (inside a foreign call that has not returned: an item, a terminal, a poll or a policy call held by the scenario), `gate` (a scenario gate outside every foreign call; no premise says that a gate opens, so it excludes nothing), `wait`, `done`.

For `sample_T`, `alloc_block` and `make_core`, an executed policy call grows the oracle’s
`pol` record on the entry edge. A split allocator call is counted before it holds or re-enters.
Its resumption and the three retained hits add no entry. Starting a new attempt grows `attempts`.
Both are state, so an edge of
these three actions that makes its call can never lie on a cycle. Every recurring edge of them
is call-free and is judged. The other `FOREIGN` actions keep their name-based label, and none
has a call-free branch in the base model (CL-15).


The signed premises are the fairness constraints an infinite run inside a strongly connected set must satisfy:

- **A-1, A-4 (justice):** a thread that is `run` in every state of the set takes a step in it.
- **A-3 (justice):** no thread is `held` in every state of the set.
- **A-5 (as signed) and T10-65's scope.** Take a thread whose acquisition is *enabled* in some state of the set (it is `acq` there and the mutex is free) and that takes the mutex on no edge of the set. If no thread acquires in the set, contention for that acquisition has ended and A-5 says the thread acquires: no run that satisfies the premises stays in the set through those states (**excluded_by_admission**). If another thread acquires in the set, contention never ends there; A-5 says nothing and T10-65 puts such a run outside the drain claim (**mutex_contention_never_ends**: reported with its witness, not judged). In both cases the states in which the starved acquisition is enabled are removed and the rest is judged again. The model does not assume strong fairness of the mutex: a run in which one thread is overtaken forever is set aside as out of scope, not declared impossible.

`judge` gives one of these verdicts for a set, and `fair_sets` iterates:

- **excluded_by_scheduling**, **excluded_by_returns**: a justice constraint fails. It fails on every subset as well, so the set is dropped.
- **after_all_work_completed**: nothing is pending in the set; T10-65 is not about it (reported).
- **excluded_by_admission** or **mutex_contention_never_ends**: an enabled acquisition is never taken in the set. A recurrent suffix cannot keep visiting enabled states in this set without taking that acquisition. A finite prefix can visit them. To find a recurrent suffix that avoids the enabled states, **those states are removed, the strongly connected sets of the remainder are computed again, and each is judged again**, until nothing changes. The two tags only say what kind of run was set aside: with another thread acquiring in the set it is the case T10-65 puts outside the drain claim (contention for that acquisition never ends; **reported**, required coverage of `m06_repeated_wake_w2`, with the step set of the loop as `fair.contention.loop.<steps>`); with nobody acquiring it is A-5 as signed (nobody else acquires, so contention has ended).
- **FAIR**: every constraint holds on the set. The walk through all of it is then a fair run, so every state of the set lies on a fair nonterminal cycle: violation L1. A verdict is reported only for such a surviving set.

So a component that contains the excused contention loop is not excused as a whole: what remains of it after the enabled states are removed is judged on its own. A worker that re-tests the empty predicate forever while holding the mutex is such a remainder (the mutex is never free there, so no acquisition is enabled and nothing excuses it): control `predicate_respin_holding_mutex`, L1. A spinner that never acquires beside an unnotified sleeper is FAIR directly (`fair_spin_idle_sleeper`). A spinner next to a starved acquisition is set aside with it for as long as the starvation lasts, and is FAIR in the states where the starved thread got through.

**Witness.** For each of FAIR, `mutex_contention_never_ends` and `excluded_by_admission`, `covering_walk` builds a closed walk of the smallest set reported with that verdict. It visits every state and takes an edge of every (thread, action) pair in the set. `judged_walk` judges the walk alone and requires the verdict of the set. For contention and admission it also checks that the starved thread never steps and that its acquisition is enabled somewhere. Another thread acquires in a contention walk, and no thread acquires in an admission walk. The admission witness is in `fair_spin_idle_sleeper.x_fair_spin_idle_sleeper.sc`: t1 repeats `claim`, t2's `pop` is enabled, and no one acquires. The witness is **saved with its choices** (`save_walk`): every step of the prefix and walk records the thread, action with all its arguments, alternative and position among the state's moves. `replay_saved` finds each step by its stable arguments, requires a valid alternative ordinal (O-M-D) and the saved position, and checks that the walk closes. The analysis replays the saved text itself. The readable form and the saved text (`replay=`) appear in the configuration's coverage in the journal. The archive script replays every saved witness with the analysis switched off. Damaged texts are rejected (`self_tests.round2`).


The judgment, the refinement and the walk builder are exercised without exploration on hand-built graphs (`self_tests.classifier`: the cases above, the round-2 counterexample as a graph, the longer empty-queue loop, two workers taking turns, a set with nothing pending) and on the real graph by the failing controls `predicate_respin_holding_mutex` and `fair_spin_idle_sleeper` and the passing control `fair_longer_empty_queue_loop`.

The analysis is the model's own code, not an engine facility. **Not checkable here:** that a real scheduler and a real mutex satisfy A-1, A-4 and A-5. The bounded C++ evidence is I1a-03 (two agents, held work) and the external-waiter fixtures of I1b-04; no fixture claims the unbounded-arrival case, as signed.

## Coverage by acceptance case

Base configurations and passing controls assert their required coverage (`model.coverage`), so one that stops reaching its case fails. Failing controls must produce their declared violation, and mutants are judged by their kill, not by coverage assertions. Tags built from `wit` hold on one history. A scenario may also name `forbidden_coverage`: tags that no history of that input may earn. A base or passing-control configuration asserts their absence over its whole graph; this is how a negative witness is pinned (the three `x_*` inputs of review round 1). Three witnesses are bound to one history since that round: the strong election retry is the **immediate** continuation of the weak failure on the initial IDLE (the continuation carries the identity of the IDLE modification it failed on and is consumed by winning or losing); the stale-mark resubmission binds the failed owner, its delivered error, its resubmission parked on an attempt another thread won, and that resubmission's value; a phase notify made while another owner still owes its own (`phase.notify.another_owner_still_owes`) is required in `m04_slot0_transient_other`.

| Case | Scenarios | What they must reach |
|---|---|---|
| M-01 | `m01_*` | notified and spurious wakes; both workers parked before publication; two workers inside two ordinary operations at once; spill freed before the terminal |
| M-02 | `m02_*` | two and three indices, `c` = 1 and 2, one and two workers; non-final decrements; lost claims; one worker running two records of one operation (T10-49); both workers held inside one batch (T10-47) |
| M-03 | `m03_*` | both poll outcomes for the ordinary and the zero-count operation; absent token; live token never requested. **T10-25 with two workers** (`race.claim_first.witnessed`, `race.cancel_first.witnessed`): two activations poised at the same final-eligible `b`, one after a negative and one after a positive poll; each exchange order; the loser's failed exchange; the matching terminal. One worker: the two outcomes separately. **T10-64 (a)** `delayed_mark_writer.stopped`; **(b)** `m03_held_poll_un2_w2`: the peer's non-final decrement falls while the poll is open (a decrement before entry opens nothing), then the poller's return, its own decrement and the terminal, on one history; a request between the observation and the return. **T10-18 (4)** `m03_failed_claim_after_request_w2`: an activation held before its exchange (T10-60 point), the request made meanwhile, the exchange fails, the next poll sees the request, stopped with exactly `[0, 1)`. **T10-51 milestones** (`stop.<where>.<channel>`): request while queued, between a negative poll and the exchange that the same activation then really attempts on that history (both channels), after the final claim, after every claimed `execute` returned, before publication. A held item with the request arriving meanwhile, one and two workers. The translated token on one realizable history: registration established by a query, no poll saw the request, value committed, a forwarder (started after the registration) overlapping the removal, its return, then the outward value; also a request before the registration, and a forwarder after the removal. **T10-08**: a pending request at a start failure, at the inner re-entry error, at a sizing failure and at a spill failure, with no poll |
| M-04 | `m04_*` | failure at slot 0, an interior slot and the last slot; transient and persistent; block and core failures; a detach failure at the first and at the last slot; concurrent first submitters with a parked waiter, a notified wake, and a late arrival that does not park; **two identified waiters parked on the failing attempt when its launcher is released** (`idle.with_waiters2`), one winning the retry, the other waiting across it (`phase.wait.spanned_retry`); a delayed contender; B installing its mark before A's compare-and-clear, A's clear leaving it, B re-entering, on one history; the inner error and a resubmission from its terminal; the weak exchange failing spuriously on the initial IDLE, another attempt's release store of IDLE, and the strong retry reading that store (three distinct phase modifications); the failed owner resubmitting during another thread's retry and waiting (`m04_stale_mark_resubmit_t1`); READY with two parked submitters (`m04_two_waiters_ready_t1`); the error on the submitting thread of the submission that observed the fault (CH, T8) |
| M-08 | `m08_identity_reuse_t1` (stale modes) | a terminated owner's identity reused by an independently created caller; B's install before A's no-op clear; the old install below what the caller can read; the caller parks (T8-55) |
| M-05 | `m05_*` | two claimers poised at the last interval below the scaled `SIZE_MAX`, one wins, the loser's exchange fails and its next read is the exhausted cursor (one history); the sizing-check error |
| M-06 | `m06_*`, with acyclicity measured on completed violation-free explorations | nested submission from `execute` and from a terminal with one and two workers; **the child published while every worker is inside the parent**, and completed; the nested spill failure and the four finite spill-gate cases (`m06_nested_spill_gate_w1`, `m06_nested_spill_gate_open_w1`, `m06_nested_term_spill_gate_w1`, `m06_nested_spill_gate_ok_w1`); the repeated-wake pre-publication state with its witness |
| M-07 | every scenario × every mutant | below |

Added in slice I1a-M2: `m04_slot1_throw_single_t2` (a launcher throw at slot 1 of 2 with a single submission and nobody after it), `m03_ord_never_w1` (a claim-free operation with a live token that is never requested: value only), `m06_nested_term_w3` (three workers, so that a nested publisher has two parked peers; `sc` only, no drain analysis).

## Mutants and the survivor rule

Each mutant is one change to the transitions, switched by `C.mut`. The full tier runs every mutant against every scenario in `sc`, in `sc_hb` wherever the scenario has an HB configuration (scenarios flagged `heavy` run mutants in `sc` only; each has a small HB sibling), in `sc_stale_hb` on the nine `stale_hb` scenarios, and in `sc_stale` on the M-08 scenario. `sensitivity.txt` is the reviewed list of configurations that must fail; every other configuration must pass. The Step 5 `full-refresh` summary and journal give, per mutant, the kill count and the **actual first-kill categories**.

The catalogue has 114 entries: 103 from I1a-M2, ten from Part B′ and the restricted fix pass's `publisher_polls_before_notify` (V18). The I1a-M2 entries were the 48 of the signed round-2 model (the 22 of T10-62, three round-1 additions, five from the fidelity review, 18 from the first probe), the 24 of the round-2 re-probe, two that isolate carried obligations (`spill_flag_read_after_destroy`, `slot_block_reallocated_on_retry`), the four mandatory controls of slice I1a-M2, and the 25 distinct survivors of the I1a-M2 adversarial probe (29 reported; four of the last family repeat earlier ones). The ten additions are `retained_block_recheck`, `retained_target_recheck`, `retained_core_recheck`, `publisher_polls_until_taken`, `publisher_polls_until_deadline`, `publisher_waits_terminal_or_deadline`, `nested_wait_child_terminal`, `nested_wait_child_terminal_queued`, `nested_wait_child_terminal_ret_kept` and `idle_store_relaxed`. Notes on interpretation:

- `free_after_terminal` uses the copied locals: with no spill nothing is freed and the mutant is the base (its fit configurations pass; the control `late_free_on_fit` records that). It is killed on the spill scenarios only (R4).
- `inner_error_resets_phase` and `inner_error_clears_mark` run the owner's steps from the inner invocation and are judged by S6 and N1.
- `cleanup_polls` and `final_repolls_in_cleanup` are the same slip found by two probe lenses; both are kept, as the owner's list has both.

- `discarded_second_query`, `skip_poll_after_park` (I1a-M2): the two poll-accounting counterexamples of review round 2; killed by PQ1 at the second entry and by PQ2 at the decrement, on every input that reaches a claim-free activation, whatever the queries return.
- `ready_zero_after_slot0_throw`, `idle_after_positive_slot_throw` (I1a-M2): the two phase-selection counterexamples; killed by W4 in the state the wrong store produces, with a single submission (`m03_start_fail_stopped`, `m04_slot1_throw_single_t2`).
- `cf_mark_after_own_retire`, `cf_decision_in_local`, `final_count_recheck`, `cf_release_by_store`, `cf_token_kept_past_decrement`, `translated_sample_under_queue_mutex`, `final_cursor_read` (I1a-M2, the seven survivors of the adversarial probe of the poll family): killed by PQ4 (at the decrement), PQ4, OD2, OD3, TK1, L2 and OD1.
- `launcher_retried_once`, `target_resampled_every_attempt`, `slot_block_allocated_before_T`, `unallocated_slot_block_retained`, `phase_wake_after_owner_publication`, `election_success_acquire_only`, `attempting_mark_after_hc_sample` (probe survivors, start family): S7, S7, S7, D3, N7, S8, S7.
- `weak_cancel_cas`, `nested_notify_one`, `nested_handoff_wait` (probe survivors, fair family): C4 (and L1 from the drain analysis, which now runs on that scenario), N6 on the three-worker scenario `m06_nested_term_w3`, N8.
- `batch_linked_at_head`, `take_from_tail`, `init_under_queue_mutex`, `fast_path_takes_queue_lock`, `spill_although_fit`, `spill_allocated_twice`, `worker_entry_reads_core_pointer`, `worker_waits_ready_at_entry` (probe survivors, other rows): Q2, Q2, L3 (and L2), L3, R6, R6, S9, S9.
- `election_without_acquire` keeps the release half and drops only the acquire.
- `weak_cursor_cas` is killed by C4, the rank premise of T10-50 on completed exchanges, on configurations that reach the distinguishing exchange. For example, `weak_cursor_cas.m03_prestop_un2_w2.sc` passes. This is not a drain failure.
- `weak_election_stutter` and the three retained-resource rechecks are killed only by L1 in analysed SC configurations; their closed walks are in the coverage of their killing configurations.
- `publisher_polls_before_notify` is killed by N8 (c) on 142/154 configurations. The trace of `publisher_polls_before_notify.m06_nested_term_w1.sc` ends on the first poll, the action immediately after the publishing unlock.
- `non_atomic_publication` changes two things (split and count-as-you-go); `split_publication_preaccounted` isolates the split. Both are caught by P1.
- `cancel_cas_stale_expected` is caught by C5 before the engine's livelock check.

**Survivor rule.** A mutant with no killing configuration in a whole tier fails the run (the shared runner enforces it for every catalogue entry). A mutant survives in configurations whose executions do not expose its fault; those configurations are absent from `sensitivity.txt`. No catalogue mutant survives either tier. One edit outside the catalogue, High 7’s `notify_one` with exactly one parked worker, is equivalent on every scenario and is recorded as limit CL-12 under the signed limits rule: covering invariant W1, failing combined control `nested_notify_one`.

## Negative controls

None overrides its input's contract; a deliberately wrong contract is a scenario of its own (`CONTROL_SCENARIOS`).

| Control | What it shows | Declared |
|---|---|---|
| `no_first_step` | A-1 withheld: the record is stranded (R3, T0) | fails |
| `no_construction_handoff` | S-3 withheld: the worker's read of its entry data is unordered (HB) | fails |
| `destroy_retained_on_failure`, `destroy_slots_on_partial_failure`, `destroy_joinable_on_detach_failure`, `destroy_identity_on_failure` | D1 fires for the slot block, constructed thread objects, the joinable handle left by a throwing detach, and the identity; the legitimate unwinding of a throwing core construction does not fire it | fail |
| `outside_contract_cx1` | **T8-56, recorded as outside the contract**: the attempt's owner waits, inside the attempt, for the terminal of the other thread's submission, whichever thread won the election; both block (R3, T0). Ruling 4 stands; this is not a defect of the protocol | fails |
| `expect_value_only`, `expect_stopped_only` | The channel oracle rejects each reachable terminal of the stop race under a contract that allows only the other. These show that the scenario expectation is enforced; a wrong *delivery* against an unchanged contract is what the channel mutants show | fail |
| `outward_without_wait` | F1: the outward completion does not wait for a forwarder in flight | fails |
| `fair_spin_idle_sleeper` | The classifier calls a backend-only spin (no foreign call in the repeating suffix) beside an unnotified sleeper FAIR (L1), not contention | fails |
| `fair_spin_through_poll` | Passing scope control: each round of the claim loop executes the proxy poll. It earns the recurring-foreign-call scope tag and no FAIR set | passes |
| `no_identity_reuse_edge` | M-08 without the platform reliance: the caller with the recycled identity reads the terminated owner's install and gets a re-entry error although it owns no attempt (S5); `sc_stale` | fails |
| `receiver_only_credit_chain` | The receiver witness alone: a release-only decrement with the block and mark accesses withheld from the race check, so only HB2 can fail (`sc_hb`) | fails |
| `delayed_first_activation_access` | Rights are per activation: a worker that holds record 1 performs a delayed access of its finished record-0 activation (H1); the positive case is `m02_one_worker_two_records` itself | fails |
| `extra_poll_under_final_right` | H3: on the always-negative ordinary input the final activation queries once more after its last decrement; the base passes with the single dequeue poll | fails |
| `partial_ready_without_launcher_throw` | W4 on the executed fault: with a detach fault at slot 0 and a launcher fault at slot 1 configured for the same attempt, ending the launch loop at the detach failure stores READY(1) without any launcher throw; the base on the same input (`m04_detach_then_launch_t2`) is the positive partial path | fails |
| `wrong_outward_channel` | CH: the forwarder is waited for correctly, the backend committed value, the frontend delivers stopped outward | fails |
| `fair_longer_empty_queue_loop` | A correct longer worker loop over the empty queue is the contention exception, with its own loop tag and no L1 | passes |
| `weak_retry_losing_then_fresh` | Negative witness: the strong continuation of the weak failure on the initial IDLE can only lose; the later fresh election must not earn the strong-retry coverage (`forbidden_coverage`), and the losing-then-fresh sequence itself is required | passes |
| `resubmit_winner_reversed` | Negative witness: with the callers reversed (the failed owner wins the retry, the other thread parks) the resubmission history is not earned | passes |
| `indivisible_first_registration` | Negative witness: with the registration and the first sample in one step, stopped with a forwarder still running at the removal is unreachable for the ordinary operation | passes |
| `indivisible_first_registration_stale` | O-M-E: the same control with stale loads and race checks (`sc_stale_hb`); the registering thread samples the request it has just reflected (asserted) | passes |
| `predicate_respin_holding_mutex` | Finding C of round 2: inside the component that holds the excused contention loop, a worker that has parked before re-tests the empty predicate while holding the mutex with a publisher waiting; the refinement finds the self-loop: L1 | fails |
| `late_free_on_fit` | With no spill, "free after the terminal" is the base order: nothing is freed | passes |
| `unbounded_spurious_unfair` | The repeated-wake scenario passes and must carry the contention tag with its re-checked witness (required coverage is asserted for passing controls) | passes |

## What this engine cannot check, and the fixture that carries it

| Property | Why not here | Carried by |
|---|---|---|
| The statements between the anchors of the real `default_pool.cpp` execute in the model's order on every path | The source lock is lexical | Fidelity review at the first lock; I1a-04 and I1a-05 (start and ordinary paths), I1b-02 (bulk paths) |
| `std::atomic::wait`/`notify_all`, `std::mutex`, `std::condition_variable` and `std::thread` construction behave as assumed on each platform | Library premises | I1a-03, I1a-04 on Linux, Windows, macOS |
| Scheduling and mutex admission (A-1, A-4, A-5) | Premises about the platform | I1a-03 (two agents by held work), I1b-04 (external waiter) |
| Happens-before for the scenarios that run `sc` only, and stale reads outside the `stale_hb` set | State space (see the Step 5 `full-refresh` summary); gated HB siblings cover the edges, not every interleaving; the combined mode covers the small retry, handoff and credit cases | The TSan lane over I1a-03/04 and I1b-02 (TSan cannot establish the allowed read-from set) |
| The platform reliance on identity reuse (M-08) | A premise about the runtime; the model shows what follows with and without it | None can: recorded in the conformance ledger and the DEVIATIONS banner in the I1a landing |
| A query with visible effects other than the frontend's lazy registration | The one-step poll is exact only for a fixed projection (see "Stop state") | I1b-02 gates a real query and releases the peer inside the interval |
| Two identified waiters across the retry plus a late arrival, on the real `atomic::wait` | The model has the schedule (`m04_two_waiters_retry_t1`); the library semantics are assumed | I1a-04 |
| Exactly one core construction across a retry; launcher calls = T and W = T after a swallowed detach failure | The model has D2, D3 and W4; the counts on the real policy are the fixture's | I1a-04's counting policy |
| Receiver self-destruction inside each terminal (T10-64 d) | The model revokes access at terminal entry; it has no receiver storage | I1a-05 (ordinary), I1b-02 (bulk), under ASan |
| Byte-level layout, alignment and the checked arithmetic of T10-07 | Modeled as one injected failure and a scaled wrap | I1b unit fixture for sizing (T10-07) |
| Process exit with live workers and retained state (T9 section X) | No exit in the model; D1 is the only T9 obligation here | The signed T9 exit fixtures |
| The adapter's removal protocol | Abstracted to commit, wait, outward | `formal/proxy_stop_adapter` (locked) |

## Running

From this directory:

```bash
python3 -B check.py --check-source
python3 -B check.py --steps
python3 -B check.py --tier quick --jobs 12
python3 -B check.py --tier full --jobs 12
```

Every command, step listing included, checks the 74 pins. Source check also verifies the lock
digests and the same 55 anchors as the archive’s I1a fragment check. The shared runner
writes results and the replay journal to the ignored `build/formal/parallel_backend/<tier>/`
directory by default. See [Requalification](REQUALIFICATION.md) for lock refresh and the
[shared formal guide](../README.md) for CLI conventions.

To replay the **Step 5 `full-refresh`** journal that issued `source.lock`, run from the repository root with `H`
set to the witness-replay helper from the review records and `Q` set to the Step 5 model qualification bundle (containing `full-refresh/`):

```bash
PYTHONPATH="$PWD/formal" python3 -B -c '
import runpy, sys
from parallel_backend import model, tiers
sys.argv.pop(0)
runpy.run_path(sys.argv[0], run_name="__main__")
' "$H" "$Q/full-refresh/results.jsonl"
```

## The per-landing step set

The design is the implementer's candidate-1 mechanism, kept by name: `model.PLANNED` retains every step and every literal reference, the bulk ones included. `I1B_SOURCE_STEPS` names the five steps whose fragments arrive with I1b (`rdcur`, `claim`, `exec`, `cancel`, `cancel_cas`); `I1A_SOURCE_STEPS` is the fragment-bearing set minus those. `model.STEPS` and `step_table()` carry `deferred to I1b: <step>` for the five, so the unmodified engine resolves nothing for them, in the tier preflight and in `--check-source` alike; the set is part of the checker digest and removes no behavioral step from exploration. `self_tests.py` checks that both views name the same set and counts the anchors.

`SOURCE_LOCKED = True` selects the 55 I1a anchors here, the same set checked by
`check_fragments.py --landing I1a` in the archive. I1b adds the five deferred references
and switches to the bulk `size` anchor in `I1B_ANCHORS`, then requalifies in full.
