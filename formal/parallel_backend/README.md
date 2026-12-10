# I1a-L Part B′ · queue/join protocol model of the default parallel scheduler backend

## Scope of the lock

> **Scope of the lock.** This package is the bounded model behind the I1a lock of
> `src/std/parallel_scheduler/default_pool.cpp`. The lock is **provisional until I1b's lock replaces it**.
>
> Base and passing-control configurations assert their declared coverage.
> Failing controls must report their declared negative outcome, and mutants are judged by their kill. [claim:PB-0140]
> A property judges what its entry says and no more. What an entry does not judge is listed in `REQUALIFICATION.md`
> with the artefact that carries it (a source pin with its record, a C++ row, or a covering invariant with a failing
> combined control). The <!--g:anchors-->55<!--/g--> anchors and the source pins are fail-closed locators and regression locks on named forms;
> they are not evidence about an edit nobody has written. [claim:PB-0003]
>
> **Bounds.** At most three scripted threads and three operations. [claim:PB-0005] [claim:PB-0131] [claim:PB-0132]
> k = 3 and three-worker bulk have never been run. The I1a source has k = 1 only; the bulk scenarios qualify the model for
> I1b, not the I1a source. [claim:PB-0006] [claim:PB-0133] At most <!--g:max-states-->3,000,000<!--/g--> states per configuration.
>
> **Drain evidence (M-06).** The fair-cycle check L1, with edges labelled by the call they executed, and A-2 as a
> checked result are evidence **on the analysed configurations only**: <!--g:drain-scope-->54 of 79 base `sc` records, 6,156 of 9,006 mutant `sc` records and 7 of 8 control `sc` records.<!--/g--> Violating records in
> this qualification have no `acyclic` measurement. Every signed row that cites M-06 (T10-13, T10-34,
> T10-48, T10-50, T10-65, J-T10-8 and A-2) inherits this scope for its model evidence; the requirement text is
> unchanged. [claim:PB-0172] [claim:PB-0090] The start retry also has a written ranking argument (`RANKING-START-RETRY.md`).

This repository form carries the I1a-M2 archive with the Part B′ model changes. It
uses the shared engine and retains the original transition identities and I1a anchors.
The qualification behind [`source.lock`](source.lock), `last_full_qualification`, is the restricted Step 5 `full-refresh` run.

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
| `source_pins.py` | Fail-closed stripping, count pins and line pins |
| `source.lock` | Provisional byte, checker, and expected-data lock |
| [Requalification](REQUALIFICATION.md) | Limits, and recheck steps |
| [Start retry](RANKING-START-RETRY.md) | Ranking argument for the start-retry edges |

## Boundary

Inside the model: admission of a publishing invocation against the three-state start phase (T8 section S) with registered phase waiters and an explicit notification; one start attempt with injected failures at the slot block, the core, each launch and each detach; the owner mark with compare-and-clear; the re-entrant inner error and a resubmission from its terminal (T8-47); sizing as far as it decides `c`, `k` and the spill; publication under the queue mutex; the worker loop with a mutex, a condition variable, spurious wakes and `notify_all`; the claim-free and the bulk activation with poll, claim, cancel, mark, credit decrement; cleanup and the terminal; nested submission from `execute` and from a terminal; the frontend's translated-token forwarder as far as it races the backend terminal (removal, wait, outward completion).

Outside the model: the rest of the frontend (T3–T6; the adapter internals stay abstract); the identity object's query (T9 section I); process exit (T9 section X); the byte-level layout and the overflow arithmetic of T10-07 (a failed check is one injected event; the wrap of the `k` formula is modeled at a scaled `SIZE_MAX`); the test policy's transition points (T10-52); the C++ lowering, real memory layout, and any platform.

Also inside since the I1a update: reuse of a terminated thread's identity by an independently created caller, under the platform reliance (M-08).

Bounds: at most three scripted threads; `W` up to 3, 1 or 2 elsewhere; `T` up to 3; one to three operations; `n` up to 3 (7 with a seeded cursor); one stop request per operation.

## Memory and library assumptions

- **Modes.** `sc`: sequentially consistent interleaving. `sc_hb`: the same interleavings with vector clocks; plain data and object lifetimes are checked for unordered conflicting accesses, and a happens-before edge exists only where the tables put one. `sc_stale`: an atomic load may return any value not older than what the thread must have seen (the engine's `memory.py`); the engine checks no plain-access race in this mode. `sc_stale_hb`: both at once (the engine's `Memory` takes the two switches independently), so races are checked on the histories that contain stale reads. In all modes a compare-exchange and a `fetch_sub` read the latest value.
- **Cursor (edge E-4).** The cursor has a coherent modification order and **no** cross-object ordering duty: in the model its loads and exchanges neither acquire nor release. The C++ uses stronger orders; no HB result here depends on them. Block, mark and receiver accesses are ordered by the queue mutex (E-1) and the credit chain (E-2, E-3) alone.
- **Receiver and proxy.** Every poll, `execute` entry, `execute` return and terminal entry is recorded as an access to `r`; terminal entry is the lifetime end (a conflicting write). In the HB modes the clock of every activation's last receiver access is also kept (`rclk`) and compared directly with the final activation's clock when its cleanup begins (HB2), independently of the block and mark accesses. The block, the mark, the queue, retained start state and the worker entry data are recorded the same way.
- **Phase.** Release/acquire. `std::atomic::wait` is one step: compare with the comparand and, if equal, register as a waiter. A registered waiter runs again only after a `notify_all` step; a value change alone wakes nobody. `wait` does not return spuriously (as specified); after it returns the model re-reads. **Assumed, not checked here:** that the library's `wait`/`notify_all` have these semantics on each platform (I1a-04 carries it).
- **Owner mark and thread identity.** The mark is a relaxed atomic object with its own modification history: in the stale modes a load returns any value coherence allows. A thread has an identity (`Cfg.ident`), distinct among threads alive together. **Platform reliance (M-08, owner ruling):** an identity is reused only after its thread terminated, and that thread's completion happens before every operation of the new thread. In the model this is the edge taken by the `reuse` step from the `exit` step of the terminated thread; with it, a caller with a recycled identity cannot read the terminated owner's install and waits (T8-55). The control `no_identity_reuse_edge` withholds the edge and fails by a false re-entry error (S5).
- **Mutex and condition variable.** Lock and unlock are a release/acquire pair. `wait` is an atomic unlock-and-park; a parked worker wakes when notified or, within the scenario's budget, spuriously. They do not fail (T10 F-2).
- **Thread construction.** Completion of `std::thread` construction synchronizes with the first step of the thread (edge S-3); the worker's first step reads entry data the launcher wrote before constructing. Whether the thread ever takes that step is premise A-1.
- **Stop state (T10-22).** A poll is one acquire load of the operation's stop state. Every poll step requires the **live record credit of the polling activation itself** (H3): the final right covers the cleanup and the terminal and authorizes no query, so a second query after the last decrement fails on the query, whatever it returns (control `extra_poll_under_final_right`, always-negative ordinary input). **Reduction argument for the one-step poll:** for a token whose stop state is a fixed projection of one atomic (no effect of the query on anything the backend or another activation reads), the call's result is a function of one load, so one step at any point between entry and return is exact for the channel, and the live credit, held from before entry until after return, covers the whole call for E-5. This argument does not hold for a query with visible effects. The one such effect in scope is the frontend's lazy registration: it is modeled explicitly as a step of its own inside the first query (below), and the adapter's internals stay with `formal/proxy_stop_adapter`. A proxy whose query has other effects is outside the model; I1b-02 gates a real query.
- **Progress premises.** A-1 (a launched worker takes its first step), A-3 (foreign code returns and does not wait for a submission), A-4 (a non-blocked thread is scheduled), A-5 (an eligible acquirer gets the mutex once contention for it ends) are **premises**. A-2 (a queued record is eventually dequeued) is a **checked result**. [claim:PB-0015]

## Drain (M-06) and the fair-cycle classifier

**Where the drain analysis runs (I1a-L).** <!--g:drain-scope-->54 of 79 base `sc` records, 6,156 of 9,006 mutant `sc` records and 7 of 8 control `sc` records.<!--/g--> A cycle in an analysed base graph is classified (L1 or a reported exclusion). [claim:PB-0086] [claim:PB-0099] [claim:PB-0100] [claim:PB-0102] [claim:PB-0173]

The analysis is the model's own code, not an engine facility. **Not checkable here:** that a real scheduler and a real mutex satisfy A-1, A-4 and A-5. The bounded C++ evidence is I1a-03 (two agents, held work) and the external-waiter fixtures of I1b-04; no fixture claims the unbounded-arrival case.

## Mutants

<!--g:mutant-scope-->Mutant records cover 79 of 80 scenarios in `sc`, 65 in `sc_hb`, 9 in `sc_stale_hb` and 1 in `sc_stale`.<!--/g--> `sensitivity.txt` is the reviewed list of configurations that must fail. [claim:PB-0023]

**Survivor rule.** “A survivor needs its covering protection checked as an invariant plus a combined control that fails.” [signed:T10-r3:144#a] [claim:PB-0140] A mutant survives in configurations whose executions do not expose its fault; those configurations are absent from `sensitivity.txt`. [claim:PB-0088]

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
| Process exit with live workers and retained state (T9 section X) | No exit in the model; D1 is the only T9 obligation here | The T9 exit fixtures |
| The adapter's removal protocol | Abstracted to commit, wait, outward | `formal/proxy_stop_adapter` (locked) |

## Running

From this directory:

```bash
python3 -B check.py --check-source
python3 -B check.py --steps
python3 -B check.py --tier quick --jobs 12
python3 -B check.py --tier full --jobs 12
```

Every command, step listing included, checks the pins. Source check also verifies the lock
digests and the same <!--g:anchors-->55<!--/g--> anchors as the archive’s I1a fragment check. The shared runner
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

The design is the implementer's candidate-1 mechanism, kept by name: `model.PLANNED` retains every step and every literal reference, the bulk ones included. `I1B_SOURCE_STEPS` names the <!--g:steps-i1b-->5<!--/g--> steps whose fragments arrive with I1b (`rdcur`, `claim`, `exec`, `cancel`, `cancel_cas`); `I1A_SOURCE_STEPS` is the fragment-bearing set minus those. `model.STEPS` and `step_table()` carry `deferred to I1b: <step>` for the five, so the unmodified engine resolves nothing for them, in the tier preflight and in `--check-source` alike; the set is part of the checker digest. `self_tests.py` checks that both views name the same set and counts the anchors.

`SOURCE_LOCKED = True` selects the <!--g:anchors-->55<!--/g--> I1a anchors here, the same set checked by
`check_fragments.py --landing I1a` in the archive. I1b adds the five deferred references
and switches to the bulk `size` anchor in `I1B_ANCHORS`, then requalifies in full.
