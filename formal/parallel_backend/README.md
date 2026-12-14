# Default parallel scheduler backend model

This bounded model follows a submission through worker startup, publication
to the shared queue and completion, including the join of a bulk operation
[claim:PB-0047] [claim:PB-0042] [claim:PB-0144]. Its [source lock](source.lock)
covers [`default_pool.cpp`](../../src/std/parallel_scheduler/default_pool.cpp)
[claim:PB-0001]. The current model includes bulk work, which replaced the
earlier provisional qualification [signed:SPEC-r2:366].

The `sample_T` action represents the call to the
[worker policy](../../src/std/parallel_scheduler/default_workers.cpp) and
the pool's lower bound of two [claim:PB-0620]. The model tracks whether the
target has been retained for a retry. Platform discovery, temporary allocations and file reads inside
that call are outside the model. Use the [worker count checks](../../docs/testing.md#并行调度后端验收)
to test the policy and the [variant results](variants/OUTCOMES.md#worker-policy-replay)
to check the surrounding pool protocol.

A final executable or resident shared library can link the optional
`forge::std_parallel_scheduler` target privately to select this pool.
A program supplying its own provider links `forge::std` and defines the
backend query. See [provider selection](../../docs/backports/execution.md#选择并行调度后端)
for availability and lifetime requirements.

For a change to the implementation or its evidence, start with
[requalification](REQUALIFICATION.md). To investigate a result, find the
[acceptance case](#acceptance-cases), follow its [property](#property-checks)
to the event that triggered it, and check the [progress limits](#drain-and-progress)
before drawing conclusions about completion.

## Running

Run from this directory. The source check compares fingerprints and resolves
the model's references. Use the step listing to locate those decisions in
the C++ implementation.

```bash
python3 -B check.py --check-source
python3 -B check.py --steps
```

“The pin check runs on every invocation of `check.py`, `--steps` included.” [signed:SPECE-r1:29]
The [pins](source_pins.py) guard particular source forms [claim:PB-0003].
The source check resolves <!--g:anchors-->58<!--/g--> anchors for the
<!--g:steps-i1a-->42<!--/g--> actions retained from the ordinary-only model
[claim:PB-0004] [claim:PB-0130]. The [bulk actions](#bounds-and-source-coverage)
have separate references. Read the [source assessment](FIDELITY-I1A-L.md)
for the code between anchors [claim:PB-0200]. The lock normalizes CRLF
to LF when hashing the source [claim:PB-0007].

Use `quick` for feedback on a change and `full` to compare the complete
selection with the expected results. Separate output directories preserve
the two journals. These commands leave the lock and expected data intact.

```bash
python3 -B check.py --tier quick --jobs 12
python3 -B check.py --tier full --jobs 12
```

Read `summary.md` and `results.jsonl` in the tier's directory under
`build/formal/parallel_backend/`. A successful comparison can include
intentional failures of model edits and negative controls. Look for
unexpected outcomes, incomplete exploration or a difference from the
expected record.

### Witness replay

For a full qualification, work from the repository root. Use the output
directory `Q` from [the full run](REQUALIFICATION.md#5-compare-the-model-and-replay-its-witnesses).
Set `H` to the external qualification helper `replay_witness.py`. Confirm
that the helper can replay the saved choices from the issuing journal
before accepting the comparison [signed:SPEC-r2:360-362].

```bash
PYTHONPATH="$PWD/formal" python3 -B -c '
import runpy, sys
from parallel_backend import model, tiers
sys.argv.pop(0)
runpy.run_path(sys.argv[0], run_name="__main__")
' "$H" "$Q/full-refresh/results.jsonl"
```

## Finding the evidence

| Question | Where to look |
|---|---|
| Which input ran? | Find the configuration in [results](expected/results.tsv), then look up the input in [scenarios](scenarios.py), the edit or control in [mutants](mutants.py) and the tier in [tiers](tiers.py). Compare the failing names with [the failure manifest](sensitivity.txt) [claim:PB-0023]. |
| Which event triggered the check? | Start at the action in [the model](model.py), then follow its property code below. Use [self-tests](self_tests.py) for checks of the oracle and classifier [claim:PB-0019] [claim:PB-0109]. |
| What backs a citation? | Search the [claim registry](../evidence/parallel_backend/claims.json) for the PB identifier. Follow its pointers to the source, [registered excerpts](../evidence/parallel_backend/excerpts.json) or [run extract](../evidence/parallel_backend/run-extract.json). Use the [templates](../evidence/parallel_backend/templates.json) to reproduce the selections. |
| Which duties need other evidence? | Follow the [kind table](KIND-TABLE.md) to the [FORM records](FORM-RECORDS.md), [variant runbook](variants/README.md) and [replay outcomes](variants/OUTCOMES.md). Use the CL identifiers in the [residual checklist](REQUALIFICATION.md#residual-checks-by-source-location) to find the source to reread. |

## Qualification scope

<!-- gen:begin qualification -->
The full comparison includes 20,166 records for 81 base scenarios, 128 catalogue mutants and 27 controls.

| Population | Records | Passing | Failing | Coverage asserted |
|---|---|---|---|---|
| Base | 171 | 171 | 0 | 171 |
| Mutant | 19,968 | 13,455 | 6,513 | 0 |
| Control | 27 | 9 | 18 | 9 |

Coverage was asserted on 9 of 9 passing controls and 0 of 18 failing controls. The declared failure count is 18.
<!-- gen:end qualification -->

A base run or passing control must earn its required coverage tags and
avoid its forbidden tags [claim:PB-0266] [claim:PB-0022]. Happens-before
(HB) modes add the scenario's HB requirements [claim:PB-0267].
Different histories can earn different tags. When a tag links several
events through `wit`, the witness is part of the state key, so those
events must occur on the same history [claim:PB-0268].

Read the coverage column together with the outcome. Bases and passing
controls assert coverage [claim:PB-0269] [claim:PB-0272]. The runner
skips coverage assertions for mutants and failing controls [claim:PB-0270]
[claim:PB-0271]. Check the intended control outcomes against
[`CONTROLS`](mutants.py).

<!-- gen:begin mutant-scope -->
| Mode | Base scenarios | Scenarios with mutants | Mutant records |
|---|---|---|---|
| `sc` | 80 | 80 | 10,240 |
| `sc_hb` | 69 | 66 | 8,448 |
| `sc_stale` | 12 | 1 | 128 |
| `sc_stale_hb` | 10 | 9 | 1,152 |

For `m08_identity_reuse_t1` (M-08), the base has 1 record in `sc_stale` and 1 in `sc_stale_hb`. Of 128 mutant records for this case, 128 use `sc_stale`.
<!-- gen:end mutant-scope -->

The base for [M-08](#m-08--identity-reuse) exercises the recycled caller's
wait in both stale-read modes [claim:PB-0134]. The mutant selection for
that case is narrower, as shown above.

### Bounds and source coverage

The [scenarios](scenarios.py) bound the scripted threads, operations and
workers [claim:PB-0489]. The largest pools exercise ordinary submissions
[claim:PB-0600] [claim:PB-0132]. Bulk work has a smaller worker bound
[claim:PB-0131]. For a particular input, check its cold-start target `T`
[claim:PB-0490], whether it seeds the cursor for length `n` [claim:PB-0491],
and the stop requests it can issue [claim:PB-0492]. Exploration stops at
<!--g:max-states-->3,000,000<!--/g--> states per configuration.

The earlier ordinary-only pool used a fixed quota [claim:PB-0006]
[claim:PB-0133]. Ordinary and empty submissions still reserve a single
activation. Positive work reserves `k = min(ceil(n/c), W)` for chunk size
`c` and worker count `W`. Seeding the cursor changes where execution
starts, while the quota still uses the full length [claim:PB-0227].

Follow the <!--g:steps-i1b-->5<!--/g--> bulk actions `rdcur`, `claim`,
`exec`, `cancel` and `cancel_cas` from `PLANNED` to their source references
[claim:PB-0002] [claim:PB-0125]. The self-test checks that the step names
agree [claim:PB-0126]. For layout and alignment follow CL-19 in the
[source checklist](REQUALIFICATION-APPENDIX.md#residual-checks-by-source-location)
[signed:SPECE-r1:71-72]. The stop adapter has a
[separate model](../proxy_stop_adapter/README.md) [claim:PB-0138].

## Acceptance cases

Use the required coverage below to identify the event a passing base must expose.
Follow the row references to the corresponding protocol duties.

### M-01 and M-02 · ordinary and competing activations

| Case | Required coverage |
|---|---|
| M-01 · “T10-01, T10-09, T10-11, T10-12, T10-14, T10-16, T10-34, T10-46” [signed:T10-r3:168#c1] | Compare the ordinary value and final activation [claim:PB-0521] [claim:PB-0135] with notified and spurious wakes [claim:PB-0522] [claim:PB-0337]. On the parked input, compare the wait before submission with the parked count at notification [claim:PB-0505] [claim:PB-0523] [claim:PB-0338]. |
| M-01 · overlap and spill | The concurrent ordinary submissions hold their terminals until both are inside [claim:PB-0599] [claim:PB-0524] [claim:PB-0339]. On the spill path check allocation and the free before terminal entry [claim:PB-0525] [claim:PB-0372]. |
| M-02 · “T10-11, T10-18, T10-20, T10-29 to T10-31, T10-48, T10-49, T10-64, E-1 to E-5, the holder table” [signed:T10-r3:169#c1] | A lost claim and a non-final decrement exercise competing activations. HB adds the receiver-access check [claim:PB-0526] [claim:PB-0341] [claim:PB-0342] [claim:PB-0029]. Follow the spill through release [claim:PB-0527]. |
| M-02 · worker assignment | The parked input needs both the notification and overlapping workers [claim:PB-0506] [claim:PB-0528] [claim:PB-0338] [claim:PB-0339]. Compare the case where the same worker starts another activation of that operation [claim:PB-0529] [claim:PB-0340] [claim:PB-0141]. |

### M-03 · stop, cancellation and completion

“T10-08, T10-15 to T10-17, T10-21 to T10-28, T10-35 to T10-44, T10-51” [signed:T10-r3:170#c1]

- **Poll outcomes.** Compare ordinary stop and no-stop paths [claim:PB-0530] [claim:PB-0531] with the zero-length inputs
  [claim:PB-0532] [claim:PB-0533]. The live token without a request gives value [claim:PB-0499].
- **Competing exchanges.** In `m03_stop_un2_w2`, the final claim can win while cancellation
  is poised at the same value. That history then needs the losing cancel and value terminal
  [claim:PB-0535] [claim:PB-0343]. In the reverse order it needs the losing claim and stopped terminal [claim:PB-0344].
  A separate stopped history has a non-final decrement between winning cancellation and
  writing the mark [claim:PB-0345]. Check cancellation retries and the failed claim after a request [claim:PB-0536] [claim:PB-0542].
- **Timing.** Before terminal entry, the request distinguishes the empty linked prefix,
  queued credits and final claim, including whether calls are still pending. Terminal entry
  attaches the channel [claim:PB-0612] [claim:PB-0350]. The between-poll-and-exchange case needs the poised
  activation to try its exchange. A final claim can find a request pending [claim:PB-0351] [claim:PB-0352] [claim:PB-0534].
  Check stop before publication [claim:PB-0537] and cancellation while an item is held [claim:PB-0539] [claim:PB-0540].
- **Open poll.** The held-poller input requires both terminal channels [claim:PB-0538]. In
  `m03_held_poll_un2_w2`, a peer retires while the poll is open. The longer history
  continues through poll return, the poller’s own decrement and the terminal [claim:PB-0541] [claim:PB-0346] [claim:PB-0347].
  Another request lands between a negative sample and return [claim:PB-0348].
- **Forwarding.** The translated ordinary input includes registration and removal [claim:PB-0562].
  A forwarder still running at removal must return before outward delivery on the value
  and stopped histories. The latter needs a poll that saw the request [claim:PB-0369] [claim:PB-0370] [claim:PB-0136].
  Check the translated bulk overlap on both channels, the gated value case and the in-flight terminal tag
  [claim:PB-0543] [claim:PB-0544] [claim:PB-0371].
- **Errors with stop pending.** Compare launch and re-entry [claim:PB-0545] [claim:PB-0546] with size and
  spill failures [claim:PB-0547] [claim:PB-0548]. Each pairs a prepublication request with the error channel.

### M-04 · admission, failure and retry

“T8-10 to T8-20, T8-38, T8-39, T8-41, T8-43, T8-45, T8-47, T8-55, T8-56 (outside the contract), T8-59, edges S-1 to S-5” [signed:T8-r3:117#c1]

| Path | What to distinguish |
|---|---|
| First start and contention | READY on the initial path [claim:PB-0559]. Competing submitters exercise failed election, parking, wake and a comparison that avoids parking [claim:PB-0560] [claim:PB-0561]. |
| Waiters | Distinguish the number of parked submitters at IDLE publication from the count at notification [claim:PB-0353] [claim:PB-0354]. Trace the submitters in [`m04_two_waiters_retry_t1`](scenarios.py#L248) through `idle.with_waiters2`, `phase.notify.waiters2` and the same submitter parking again across retry [claim:PB-0566] [claim:PB-0355]. Compare the READY case [claim:PB-0582]. |
| Retention | After a transient launcher failure compare reuse by the same submitter [claim:PB-0563] with a delayed contender and overlapping owners’ notify debts [claim:PB-0564] [claim:PB-0359]. Check retry with waiters [claim:PB-0565], persistent failure [claim:PB-0568] and reuse of the block after core unwinding [claim:PB-0569] [claim:PB-0139]. |
| Election | Compare spurious failure [claim:PB-0584] with a stronger requirement. The immediate strong continuation of the initial weak failure must win across another attempt’s IDLE release [claim:PB-0567] [claim:PB-0356]. |
| Partial launch | Compare the retained prefix after a middle or last-slot failure [claim:PB-0570] [claim:PB-0571], including the waiting and single-submitter inputs [claim:PB-0572] [claim:PB-0575]. A swallowed detach fault permits a later launcher fault [claim:PB-0573] [claim:PB-0576] [claim:PB-0574]. |
| Re-entry | Exercise the block and launcher hooks, including wake in the gated case [claim:PB-0577] [claim:PB-0578] [claim:PB-0579]. The handoff history needs installation over the old mark, the old owner’s ineffective clear and the installer’s re-entry error [claim:PB-0580] [claim:PB-0362]. |
| Resubmission | The failed owner must receive its error, park a later submission on another winner’s attempt and finish that submission with value on the same history [claim:PB-0581] [claim:PB-0358]. |

### M-05 · cursor saturation

“T10-19” [signed:T10-r3:171#c1]. In the seeded case [claim:PB-0375], the winning claim takes the final interval while a peer
is poised at the same cursor. The peer loses and reads `n` on that history [claim:PB-0549] [claim:PB-0341] [claim:PB-0363].
Check interval coverage from the seed [claim:PB-0215], the uncontested exhausted read [claim:PB-0550] and
the separate size error [claim:PB-0551].

### M-06 · nested work and repeated wake

“T10-13, T10-34, T10-48, T10-50, T10-65; premises A-1, A-3, A-4, A-5; A-2 as a checked result” [signed:T10-r3:172#c1]

In the saturated case the child is linked while the workers are inside the parent, and that
child reaches its terminal [claim:PB-0552] [claim:PB-0339] [claim:PB-0364] [claim:PB-0365]. The spill gate holds an allocator call for an
independent thread [claim:PB-0373] [claim:PB-0201]. Follow its error, open-gate and terminal variants [claim:PB-0553] [claim:PB-0554] [claim:PB-0555]
and the successful spill through release and child completion [claim:PB-0556]. Compare spurious election
[claim:PB-0558] with repeated wake, where the unbounded wake budget exposes scheduling and contention
exclusions and the `pred-wait-wake` loop [claim:PB-0557] [claim:PB-0095] [claim:PB-0374] [claim:PB-0173].

### M-07 · catalogue

“T10-62” [signed:T10-r3:173#c1]

The quick tier includes controls, mutant cases on their nominated inputs
and the `QUICK_BASE` selection outside plain `sc_stale` [claim:PB-0618].
For an unfiltered tier, the [runner](../engine/runner.py#L241-L247)
requires a killing configuration for a mutant declared killed
[signed:SPEC-r2:360-362]. Use the issued full results for the catalogue
outcome [claim:PB-0140]. Filtering with `--only` omits that tier-wide check.

“A survivor needs its covering protection checked as an invariant plus a combined control that fails.” [signed:T10-r3:144#a]
Use the [control comparisons](#control-comparisons) to identify the
distinguishing input, then check the [first report](#reading-first-reports)
to see which property detected the edit.

### M-08 · identity reuse

“The default backend relies on the runtime ordering identity reuse: if a thread's `std::thread::id` equals that of a terminated thread, the terminated thread's completion happens before every operation of the new thread.” [signed:DEC:865-867#h]

In `m08_identity_reuse_t1`, the caller with the recycled identity waits
for a new election. Reuse follows the previous thread's exit and acquires
the synchronization from that exit [claim:PB-0377] [claim:PB-0587] [claim:PB-0607].
The caller can see an earlier installation of its identity in the mark
history below the value it reads. The observed mismatch sends the caller
to the phase wait [claim:PB-0583] [claim:PB-0367] [claim:PB-0368].

The tags distinguish installing a mark over an uncleared mark [claim:PB-0360]
from an owner's ineffective clear [claim:PB-0585]. The latter can also
occur when the mark is already clear [claim:PB-0585]. M-04 links these
events to the installer's re-entry error [claim:PB-0362].

Withholding the reuse edge fails S5 [claim:PB-0008]. The
[conformance ledger](../../docs/roadmap/execution-conformance-ledger.md#i1a-default-pool-core)
and [DEVIATIONS banner](../../backport/cpp26/execution.hpp) document
the ordering required from the runtime [signed:KT-r2:154#c2].

## Property checks

### From events to oracle state

The oracle records what actually happened. A dequeue gives a particular
worker the credit [claim:PB-0430]. A successful cancellation identifies its
winning activation [claim:PB-0431]. When allocation, core construction or
launch throws, the fault is recorded at the call that threw, with the
exception of `launcher_retried_once` [claim:PB-0595]. A fault scheduled
for a later call cannot justify a partial READY if that call was never
reached [claim:PB-0494] [claim:PB-0381] [claim:PB-0382].

The self-tests require a model edit to preserve the input scenario and
its expectation [claim:PB-0021]. They guard oracle calls and writes under
edit branches [claim:PB-0019]. These checks are syntactic [claim:PB-0020].
For instance, the separate writer check recognizes direct `change` calls
with constant protected field names other than `cred` [claim:PB-0596].
For direct assignments, trace the event that creates the state and the
checks that consume it.

| State | Lifetime and readers |
|---|---|
| `inv` | The per-thread stack records the operation, open foreign call and queue notification. A frame lasts from `submit` through actual `ret` or entry into a caller-side terminal [claim:PB-0416] [claim:PB-0417]. H2 forbids dequeue with an open publisher. N8 compares the innermost frame and queue debt across a step [claim:PB-0028] [claim:PB-0422]. |
| `owe` | Publishing unlock creates a debt until that invocation notifies or returns [claim:PB-0418]. N5 rejects returning with the debt [claim:PB-0216]. W1 checks the queue, lock, debt and parked workers without a fairness premise [claim:PB-0420] [claim:PB-0043]. |
| `powe` | Phase publication creates an owner’s debt until its notify or compare-and-clear [claim:PB-0419]. W3 rejects an old-value sleeper after a phase change with no notify owed [claim:PB-0421] [claim:PB-0082]. |

### Start and retry

| Duty | Check and residual |
|---|---|
| Election | S1/S2 exclude sizing before READY and launch after READY [claim:PB-0045] [claim:PB-0161]. S3/S4 require exclusive attempts and ownership of the phase store [claim:PB-0162] [claim:PB-0163]. N4 ties ATTEMPTING to the elected owner before its store [claim:PB-0165]. S8 checks the winning exchange [claim:PB-0071]. |
| Policy calls | S7 checks owner and mark, call order and repetition. Target sampling may occur at most once per run and precedes fallible calls [claim:PB-0495] [claim:PB-0613]. Check block, core and slot order [claim:PB-0614] [claim:PB-0615]. For the launch guard use the attempt’s recorded fault [claim:PB-0616]. Distinguish a swallowed detach exception [claim:PB-0433] [claim:PB-0574]. D1–D3 protect retained lifetime, construction and reuse [claim:PB-0083] [claim:PB-0167] [claim:PB-0073]. See CL-06 through CL-08. |
| Re-entry | S5 checks the caller against the elected owner. S6 forbids the inner call from storing the phase, waking waiters or clearing the mark [claim:PB-0046] [claim:PB-0164]. N1/N2 order store, notify and clear before reporting the owner’s fault. N7 checks that sequence before the owner’s first T10 action [claim:PB-0047] [claim:PB-0048] [claim:PB-0072]. |
| Worker handoff | W2 matches the published count to constructed workers at READY [claim:PB-0067]. The missing construction edge fails HB [claim:PB-0009]. S9 and the worker self-test restrict start-state access [claim:PB-0081] [claim:PB-0064]. Use CL-11 for the source outside `step_worker`. |

After election, W4 checks the outcome whenever an attempt is no longer
in progress [claim:PB-0494]. A block, core or initial launcher fault
leaves the phase IDLE with no constructed worker [claim:PB-0435]. A later
launcher fault publishes READY with the successful prefix [claim:PB-0436].
A swallowed detach exception leaves a joinable handle and records no
attempt fault [claim:PB-0433]. Without an executed fault, the selected
worker count must reach the target [claim:PB-0437]. W4 also checks
the launcher sequence through the throwing call [claim:PB-0438].

W4 reads values and calls [claim:PB-0439]. To check memory ordering,
follow a retry on another thread. Relaxing the IDLE store [claim:PB-0442]
exposes failures on these paths in the HB modes [claim:PB-0192]
[claim:PB-0443] [claim:PB-0444]. CL-09 identifies the remaining case
as “Order of a phase store with no later cross-thread acquirer (H11, V09)” [signed:SPEC-r2:378#c1].

### Publication and memory

A submitter waiting for a phase change compares and parks in one step.
After notification it repeats the comparison [claim:PB-0602] [claim:PB-0603].
A worker waiting on the queue releases the mutex as it parks [claim:PB-0604].
It can wake when the mutex is free and it has a notification or permission
to wake spuriously. The base then reacquires the mutex and tests the
predicate again [claim:PB-0605] [claim:PB-0606].

The queue relies on the library operations completing as specified
[signed:T10-r3:39]. “Locking, unlocking, waiting on and notifying the pool's mutex and condition variable do not fail.” [signed:T10-r3:157#a]

| Duty | Check and residual |
|---|---|
| Sizing and spill | P3 bounds the batch [claim:PB-0227]. R6 counts successful allocations and deallocations, rejects allocating on fit, repeating allocation or mismatching release, and checks balance at the published batch’s terminal [claim:PB-0510] [claim:PB-0511] [claim:PB-0512] [claim:PB-0513] [claim:PB-0514]. A throwing allocation takes the caller-side error path without publication [claim:PB-0498] [claim:PB-0220]. R7 counts attempts at entry and rejects a retry after a throw [claim:PB-0497]. See CL-10 and CL-19. |
| Queue | P1 rejects a partial batch visible with the mutex free [claim:PB-0042]. Q1/Q2 guard nonempty dequeue, the existing prefix and membership of the new suffix. Dequeue follows the actual linked order [claim:PB-0044] [claim:PB-0078]. L2 restricts steps under lock, including during an open poll, and L3 limits the publisher’s acquisition to linking its own batch [claim:PB-0079] [claim:PB-0160] [claim:PB-0066] [claim:PB-0166]. See CL-16 for the unlocked read. |
| Wake and return | N6 checks the effect of notification on parked workers [claim:PB-0074]. N8 permits a backend wait on the start phase or queue mutex, leaves the inside of a foreign call unjudged, and requires notification immediately after publishing unlock followed by return [claim:PB-0075] [claim:PB-0077] [claim:PB-0076]. See CL-12 and CL-13 for the guarded wake and handler boundary [claim:PB-0088] [claim:PB-0089]. |
| Access order | In the base, the election and cursor exchanges, credit decrement and mark clear use the latest value [claim:PB-0608]. The model uses relaxed cursor operations. The source also supplies acquire loads and acquire-release exchanges [claim:PB-0601]. For E-4, “Only successful exchanges are in the modification order. A failed compare observes some value and is not in it. This orders the cursor's own values only; it is not a happens-before edge for anything else, and nothing relies on one” [signed:T10-r3:107#c3]. |
| Receiver | In the base, follow block, receiver, stop-mark, queue and start-state accesses through `mem.access` [claim:PB-0517]. Compare the HB first reports by mode [claim:PB-0228]. HB2 compares the non-final activation’s last receiver access with final cleanup [claim:PB-0029]. The receiver-only control omits block and mark accesses and fails HB2 with a release-only decrement [claim:PB-0016]. |

### Polling and translated stop

“A **poll** is one evaluation of `r.try_query<inplace_stop_token>(get_stop_token)` followed, if it yields a token, by `stop_requested()`; the token is a temporary destroyed at the end of the poll.” [signed:T10-r3:7#a]

For a query whose sole effect is sampling a fixed projection, place the sample at the load
within the call. The unsplit token path reads there [claim:PB-0428]. A missing token makes no load
[claim:PB-0500]. For T10-22 the condition is “No request is ever visible to a poll: `nullopt`, `stop_possible()` false, a live token never requested, or an upstream request that the query does not project into the token” [signed:T10-r3:64#c1]. Its specified result is “Value. The cursor reaches `n` by claims; individual claim attempts may fail against another activation and are retried.” [signed:T10-r3:64#c2]

A held poll or the initial query of a translated token keeps the query
open across entry, observation and return. The indivisible-registration
controls combine registration and sampling [claim:PB-0423] [claim:PB-0426].
A request between observation and return cannot change the value already
sampled [claim:PB-0427] [claim:PB-0348].

At entry, the caller must be outside the queue mutex [claim:PB-0509].
Before publication, P2 rejects a poll [claim:PB-0158] [claim:PB-0518].
After publication, H3 checks the polling activation's live credit through
return, and TK1 checks for an open query by the live activation at the
stop-state read [claim:PB-0519] [claim:PB-0520] [claim:PB-0217] [claim:PB-0218].
An extra poll after the final decrement fails H3 [claim:PB-0011].

For a translated token, follow the request across registration and removal.
Before registration the outer source retains the request without starting
a callback [claim:PB-0610]. Registration publishes it with release order
[claim:PB-0609], and the base samples it in a later observation [claim:PB-0508].
After removal commits, a new request starts no callback [claim:PB-0611].
Trace `dereg`, `dereg_wait` and `outward` to see what happens to an existing
forwarder [claim:PB-0014]. F1 rejects outward completion while it is still
running. CH compares the delivered channel with the committed one
[claim:PB-0084] [claim:PB-0013].

### Activation and completion

| Duty | Check and residual |
|---|---|
| Query protocol | PQ1–PQ3 check repeated entry, completion, use of the previous result and the decrement [claim:PB-0054] [claim:PB-0055] [claim:PB-0053]. PQ4 checks the claim-free decision and mark. PQ5 checks the fresh result before a cursor read or cancellation. PQ6 requires a single sample for an engaged token and a negative result without sampling for an absent token. PQ7 checks the next action of that activation [claim:PB-0056] [claim:PB-0057] [claim:PB-0058]. T7 excludes cleanup or terminal entry during a poll [claim:PB-0035]. See CL-01 through CL-03. |
| Cursor | C1 excludes a claim after cancellation [claim:PB-0037]. C3 bounds the interval and C5 requires the latest observation [claim:PB-0154] [claim:PB-0155]. C4 requires a changed cursor on exchange failure. The claim controls distinguish an internal retry from a failed exchange followed by a poll [claim:PB-0496]. X1–X3 check single ownership of each index, entry and return of `execute` [claim:PB-0036] [claim:PB-0152] [claim:PB-0153]. |
| Access and retirement | H1 checks the publisher, credit holder or final activation’s right to access the operation [claim:PB-0026] [claim:PB-0027]. OD1 requires credit for mark and cursor operations [claim:PB-0059]. OD2 bars count loads, OD3 checks the read-modify-write and its order with the receiver-only exception [claim:PB-0221] [claim:PB-0016], and OD4 assigns cleanup and completion from its result [claim:PB-0060] [claim:PB-0062]. See CL-04 and CL-05. |
| Lifetime | K1–K3 check negative counts, unauthorized release and premature finality [claim:PB-0030] [claim:PB-0142] [claim:PB-0143]. R1/R2 guard block and receiver lifetime [claim:PB-0024] [claim:PB-0025]. R4/R5 check spill release and its matching allocation [claim:PB-0150] [claim:PB-0151]. At a published batch’s terminal, T6 requires copy, destruction, applicable release and terminal entry in order with the block lifetime ended [claim:PB-0503] [claim:PB-0504]. |
| Terminal | T1 rejects duplicate entry. T2 and T5 check execution returns and outstanding credits [claim:PB-0145] [claim:PB-0032] [claim:PB-0034]. T3/T4, T8 and A1 distinguish a caller-side error from the final worker’s completion [claim:PB-0033] [claim:PB-0146] [claim:PB-0147] [claim:PB-0148]. |
| Channel | CH checks the expected channel, outward delivery and stopped mark [claim:PB-0041] [claim:PB-0065]. Error must match submission failure. CH rejects an error after a claim [claim:PB-0501] [claim:PB-0502]. Claim-free value and stopped follow the dequeue poll [claim:PB-0222] [claim:PB-0516]. Positive bulk needs exhaustion by claim for value or a winning cancellation without a final claim for stopped [claim:PB-0222] [claim:PB-0515]. Winning cancels must agree on the boundary [claim:PB-0515]. Execution tiles from the seed to `n` or to that boundary [claim:PB-0215]. |

## Drain and progress

“The claim "every submission reaches its terminal and the queue drains" is made only for executions with finitely many submissions in total (descendants submitted from callbacks included), finitely many foreign calls each of which returns (A-3), and no circular wait among user code (T8-56 and the paragraph below).” [signed:T10-r3:83#a] “No claim is made under unbounded arrivals: a particular acquirer may then starve.” [signed:T10-r3:83#c]

<!-- gen:begin drain-scope -->
Drain analysis selected 7,102 records in `sc` and 0 in other modes.

| Population | Analysed | In `sc` | Across modes |
|---|---|---|---|
| Base | 55 | 80 | 171 |
| Mutant | 7,040 | 10,240 | 19,968 |
| Control | 7 | 8 | 27 |

Of 13,635 passing records, 13,536 are acyclic and 99 cyclic. The acyclicity field is unset on 6,531 of 6,531 failures. The separate completion-reachability check ran on 99 of 20,166 records.
<!-- gen:end drain-scope -->

A-2 states the property to establish. “A queued record is eventually dequeued.” [signed:T10-r3:154#a]
For a fully explored acyclic graph, paths end. At an end, R3 rejects
a blocked thread, lost wake or stranded queue entry. T0 requires a terminal
for each submission [claim:PB-0207] [claim:PB-0031] [claim:PB-0144].
When no attempt is in progress, N3 and M1 check that attempts finished
and the mark is clear [claim:PB-0493] [claim:PB-0050].

A cycle can sustain an infinite walk, so inspecting end states alone
cannot establish drain. The passing base `m06_repeated_wake_w2` illustrates
this distinction with a contention witness [claim:PB-0208] [claim:PB-0173].
On the analysed inputs, combine R3 and T0 with L1 under the
[progress premises](RANKING-START-RETRY.md) [claim:PB-0209] [claim:PB-0086]
[signed:KT-r2:132#c2]. “M-06 is discharged on the analysed scenarios by the fair-cycle check with executed-call labelling, plus the written ranking argument for the start retry.” [signed:SYN-r5:373#a]

The same scope applies wherever the kind table cites M-06 [claim:PB-0172].
Outside whole-graph analysis the local check can expose a stutter, but it
cannot exclude longer cycles. The [inventory](drain_inventory.py) rejects
a cyclic pass outside that analysis. See the [CL-14 inventory](REQUALIFICATION.md#cl-14-inventory)
and the result for `weak_election_stutter` [claim:PB-0090] [claim:PB-0171].
“A-2 stays a checked result on those scenarios, and large scenarios carry bounded evidence.” [signed:SYN-r5:374#c]

### Interpreting a cycle

The analysis looks for recurrence without foreign-call edges [claim:PB-0096]. A cycle through a foreign call
gets a scope tag outside T10-65 [claim:PB-0096]. For `sample_T`, `alloc_block` and `make_core`,
entry grows the policy-call record. Neither split resumption nor a retained hit
adds a call [claim:PB-0097] [claim:PB-0265] [claim:PB-0092]. Resetting that record grows the attempt count [claim:PB-0434].
A cycle returning to the same state therefore cannot include an entry edge.
Check the [ranking argument](RANKING-START-RETRY.md#cycles-with-an-exit) and CL-15 [claim:PB-0199] [claim:PB-0091].

Read `judge` in guard order. A state with nothing pending takes precedence
over thread checks [claim:PB-0210]. The completed-work label is `after_all_work_completed`
[claim:PB-0104]. Next comes the first qualifying thread in thread order that never steps.
A scheduling exclusion needs it runnable throughout, and a return exclusion
needs it held throughout [claim:PB-0211] [claim:PB-0212]. Only then does the classifier consider a
never-taken, enabled acquisition [claim:PB-0210].

- `excluded_by_admission` requires that nobody acquires [claim:PB-0213]. “A thread eligible to acquire the queue mutex eventually acquires it once contention ends.” [signed:T10-r3:153#a]
- `mutex_contention_never_ends` requires another thread to acquire [claim:PB-0214].
  “Relying on A-5 to admit a particular acquirer requires that contention for that acquisition eventually ends.” [signed:T10-r3:83#b] Mutex fairness is limited to the A-5 premise [claim:PB-0102] [claim:PB-0213].

After either acquisition verdict, refinement removes states enabling the
starved acquisition and judges the remaining strongly connected sets again [claim:PB-0101].
L1 rejects the states in a FAIR set [claim:PB-0103].

### How to check a witness

1. For FAIR, contention or admission, find the smallest reported set for the verdict
   [claim:PB-0404]. The walk starts at its lowest state, visits its states and covers its
   thread/action pairs before closing [claim:PB-0405]. Judging the walk alone must recover the
   verdict and thread [claim:PB-0406].
2. For admission and contention, the starved thread must remain still despite an
   enabled acquisition somewhere on the walk. A competing acquirer is required
   for contention and excluded for admission [claim:PB-0407] [claim:PB-0408].
3. Follow the exploration parents from the entry back to the initial state [claim:PB-0409].
   The saved prefix and walk record the thread, action and arguments, alternative
   and position among moves [claim:PB-0410]. Replay starts from the initial state, verifies
   the saved choices and positions and requires a nonempty walk returning to its
   entry state [claim:PB-0411].
4. The checker replays before recording the tag, which includes the readable prefix,
   walk and saved text [claim:PB-0412] [claim:PB-0413]. Compare the classifier self-test on hand-built
   graphs and the rejection of altered replay choices [claim:PB-0109] [claim:PB-0108].

<!-- gen:begin witness-scope -->
In the full comparison, 199 records carry these witness tags. By verdict, 73 carry FAIR, 127 contention and 1 admission. The populations overlap on 2 records.
<!-- gen:end witness-scope -->

The generated summary above counts records carrying a tag. The earlier replay log
counts individual saved witnesses [claim:PB-0107]. It gives the prefix
and walk lengths for the repeated-wake contention case [claim:PB-0173]
[claim:PB-0414] and the idle-sleeper admission case [claim:PB-0106]
[claim:PB-0415]. Replay the [issuing journal](#witness-replay) for a
current comparison.

## Control comparisons

| Control | What its input distinguishes | Comparison |
|---|---|---|
| `fair_spin_through_poll` | A failed claim on an unchanged cursor recurs through a proxy poll [claim:PB-0378]. The pass requires the foreign-call exclusion and forbids FAIR [claim:PB-0588] [claim:PB-0096]. | Without the intervening poll, `fair_spin_idle_sleeper` fails L1 with FAIR and admission witnesses [claim:PB-0380] [claim:PB-0106]. |
| `partial_ready_without_launcher_throw` | After the detach fault, the loop ends before the scheduled launcher fault. W4 rejects partial READY [claim:PB-0381] [claim:PB-0382] [claim:PB-0494]. | On the same input the base swallows the detach fault and reaches the launcher failure [claim:PB-0383] [claim:PB-0574]. |
| `fair_longer_empty_queue_loop` | Unlock, relock and test the empty queue again [claim:PB-0384] [claim:PB-0590]. The pass requires scheduling and contention exclusions with the longer loop. The witness is contention without FAIR [claim:PB-0589] [claim:PB-0386]. | Compare the shorter repeated-wake loop [claim:PB-0557] [claim:PB-0374] and `predicate_respin_holding_mutex`, which fails L1 with contention and FAIR witnesses [claim:PB-0105]. |
| `weak_retry_losing_then_fresh` | Holding the launcher for a waiter forces a distinction between winning the initial strong continuation and winning a fresh election after losing it [claim:PB-0388] [claim:PB-0356] [claim:PB-0357]. | The control passes with a spurious failure, requires the fresh win and forbids the continuation win that the base requires [claim:PB-0591] [claim:PB-0567]. |
| `resubmit_winner_reversed` | Gate the other submission behind the retry election [claim:PB-0390]. The passing control requires retry and parking but forbids the failed owner waiting on another winner and then completing with value [claim:PB-0592]. | The base requires that linked history [claim:PB-0358] [claim:PB-0581]. |
| `indivisible_first_registration` and its stale counterpart | The registering thread must sample a reflected request in the same step [claim:PB-0392] [claim:PB-0507]. The stale-plus-HB control passes with registration, reflection, that sample and an in-flight forwarder [claim:PB-0594] [claim:PB-0593]. | Both forbid the stopped overlap history [claim:PB-0012] [claim:PB-0593]. The ordinary translated base requires it [claim:PB-0562] [claim:PB-0136] [claim:PB-0370]. |
| `late_free_on_fit` | Put terminal entry before spill release on a fitting input. The control and `free_after_terminal` pass there [claim:PB-0396] [claim:PB-0397] [claim:PB-0398]. | Compare the spilling input [claim:PB-0525]. The mutant’s R4 failures are on spill paths [claim:PB-0150] [claim:PB-0447] [claim:PB-0484]. |
| `unbounded_spurious_unfair` | The declared pass reports contention on the unbounded wake input [claim:PB-0399] [claim:PB-0095]. Required coverage holds, with a contention witness and no FAIR witness [claim:PB-0400] [claim:PB-0401]. | Compare the base loop and its witness [claim:PB-0557] [claim:PB-0173]. |
| `expect_value_only` and `expect_stopped_only` | Narrowing the expected channel to value or stopped makes CH fail [claim:PB-0156] [claim:PB-0157]. | Compare the ordinary stop input with both channels [claim:PB-0530] and the scenario expectation check [claim:PB-0041]. |
| `wrong_outward_channel` | Removal waits correctly, then delivers stopped outward after a value commitment. CH rejects that mismatch [claim:PB-0402] [claim:PB-0403] [claim:PB-0013] [claim:PB-0137]. | `outward_without_wait` fails F1 [claim:PB-0169]. Compare the base’s translated histories [claim:PB-0562]. |

## Reading first reports

When checking a catalogue entry, start with the first reported category.
Errors detected during a step precede state invariant failures [claim:PB-0445].
At an end state the checker then considers R3, N3 and M1, and finally T0
[claim:PB-0446]. For example, withholding A-1 gives an R3 report for
`no_first_step` [claim:PB-0010]. Witnesses describe particular histories.
A run can carry more than one classification [claim:PB-0105] [claim:PB-0106].

| Duty | Examples and first reports |
|---|---|
| Re-entry | S6 for resetting the phase [claim:PB-0448], N1 for clearing the mark [claim:PB-0449]. |
| Election and policy | S8 for missing or insufficient acquisition [claim:PB-0479] [claim:PB-0467]. S7 or S10 for retrying the launcher [claim:PB-0463]. S7 for resampling the target [claim:PB-0464], allocating too early [claim:PB-0465] or installing the mark late [claim:PB-0468]. N7 for a late phase wake [claim:PB-0466]. |
| Phase and retry | W4 for READY after the initial throw or IDLE after a partial launch [claim:PB-0454] [claim:PB-0455], including the single-submitter cases [claim:PB-0440] [claim:PB-0441]. D3 for retaining an unallocated block [claim:PB-0257]. L1 for rechecking retained resources [claim:PB-0187] [claim:PB-0188] [claim:PB-0189] and stuttering weak elections [claim:PB-0190]. |
| Worker entry | S9 for reading the core pointer or waiting for READY [claim:PB-0477] [claim:PB-0478]. |
| Publication | P1 for partial publication with or without preaccounting [claim:PB-0481] [claim:PB-0482]. L3 for initialization under the queue mutex or taking it on the fast path [claim:PB-0473] [claim:PB-0474]. Q2 for adding at the head or taking from the tail [claim:PB-0471] [claim:PB-0472]. |
| Notification and wait | N6 for nested single wake [claim:PB-0170]. N8 for polling before notify [claim:PB-0182] and the nested handoff wait [claim:PB-0470] [claim:PB-0486]. |
| Poll | H3 for cleanup queries [claim:PB-0450] [claim:PB-0451], PQ1 for a discarded second query [claim:PB-0452], PQ2 for skipping the post-park query [claim:PB-0453]. TK1 for retaining the token past decrement [claim:PB-0460], L2 for sampling under the mutex [claim:PB-0461]. |
| Claim and cancel | C4 for weak cancel or claim exchanges [claim:PB-0469] [claim:PB-0480]. The weak claim passes the prestopped input [claim:PB-0485]. C5 for a stale expected value [claim:PB-0483]. |
| Retirement | PQ4 for the late or local claim-free decision [claim:PB-0456] [claim:PB-0457]. OD2 for rechecking the count [claim:PB-0458], OD3 for a release by store [claim:PB-0459], OD1 for a final cursor read [claim:PB-0462]. |
| Allocation | R6 for spilling on fit or allocating again [claim:PB-0475] [claim:PB-0476]. R4 for late free on a spill [claim:PB-0447] [claim:PB-0484]. |
