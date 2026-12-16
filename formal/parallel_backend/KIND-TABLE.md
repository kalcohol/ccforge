# Parallel backend kind table

## I1b evidence kinds

This section supersedes the singleton decisions below. [R1–R5](FORM-RECORDS.md#i1b-form-reassessment)
reassess the paired edits at k ≥ 2. F1, F2, F4 and F18 retain FORM
on the [revised replay](variants/OUTCOMES.md#i1b-bulk-replay).
For the following OBS rows the [protocol fixture](../../test/execution/runtime/test_execution_parallel_backend_protocol.hpp)
must pass on V00 and report the named assertion on the paired edit wherever the row runs.
Check that both runs reach the distinguishing branch. A pin failure, timeout or crash cannot
discharge either row. Line numbers in this section refer to `variants/input/default_pool.orig.cpp` at `975fb21d`.

| Finding | Discriminator | Required failure |
|---|---|---|
| F5 · T10-29 · **OBS** | `protocol-orders` holds the second retirement until the worker that released the first credit (old = 2) parks without completion. Only the final activation (old = 1) may finish. At `__final` the fixture checks that agent's own `__released` value before cleanup, independent of report order. | V04 · `non-final credit attempted cleanup`. The matching model edit is `discard_retire_result` on `m02_one_worker_two_records` (H1, OD4). `final_by_last_claim` changes another decision. |
| F14 · T10-11 · **OBS** | `protocol-wake` observes two parked workers under the mutex before publishing the batch. It holds the first poll until both takes and checks `notify_all`. The condition wrapper identifies the called primitive even with spurious wakes. | V14 · `multi-record publication must wake all waiters`. V14 unconditionally replaces `notify_all` with `notify_one` at 413. The exact-line pin changes from 1 to 0 [claim:PB-0128]. Guarded E6 cannot justify V14. Model counterpart `single_wake` uses N6 and W1 [claim:PB-0074] [claim:PB-0043]. |

### Bulk OBS coverage

The additional bulk behaviour is OBS. The FORM exceptions above and the
platform and caller assumptions below retain their own scope.

| Requirement | Evidence |
|---|---|
| T10-02/03/17 | P3 checks the record count. The SPI rows exercise both virtuals and empty work. The public policy rows check the distinct frontend shapes. |
| T10-07 | `05_protocol-fit` calls `__fit` before construction. V00 passes and V17 reports `adjusted fit did not return aligned address` on the [revised replay](variants/OUTCOMES.md#i1b-bulk-replay). Require the [named assertion](variants/README.md#i1b-designated-additions) on every lane, including Zig. Keep P8 and the allocation rows [claim:PB-0181] [claim:PB-0619]. A trap or crash cannot discharge this check. |
| T10-18–21 | C4/C5 check failed exchanges and expected values. C6 checks exact progress. PQ7 checks the continuation. The range row exercises the boundary arithmetic. |
| T10-50 | Use the retry argument below with the [drain evidence](README.md#drain-and-progress). |

For positive work the cursor lies in [0, n]. A successful claim advances at
least one index and a winning cancel reaches n. Thus n minus the cursor strictly
decreases on success. A completed strong exchange can fail only after progress
relative to its expected value. Atomic coherence prevents that activation
from returning to an older observation. Its retries are therefore finite.
Several contenders can observe the same advance. This argument bounds retries
of completed exchanges per activation. Progress of calls and queue admission
still requires the stated assumptions and the S4 scope.

## I1b model obligations

The S8 obligations below use [model.py](model.py), with
[scenario contracts](scenarios.py), [mutants and controls](mutants.py) and [direct tests](self_tests.py).

| Duty | Check and distinguishing input |
|---|---|
| T10-02/03/07/17 | P3 checks the quota independently as `min(1 + (n - 1) // c, W)` for positive n, even with a seeded cursor. Ordinary and zero-count operations use k = 1 [claim:PB-0227]. `truncate_record_count` loses the partial chunk. Fixed synthetic chunks leave production arithmetic, overflow and alignment to `protocol-range`, `protocol-sizing` and `protocol-fit`. |
| O-M2-BULK-EXIT | PQ7 derives the next action from the observation for this activation. Exhaustion at `rdcur`, `cancel` or a failed `cancel_cas` requires retirement. A failed cancellation observing less than n retries the exchange. Success requires the mark then retirement. A lost claim polls anew. A won claim executes and returns before polling. A peer cannot supply these events. See `repoll_exhausted`, `repoll_won_cancel`, `repoll_lost_cancel` and `repoll_failed_cancel_cas`. |
| T10-18–21, T10-29 | C6 checks the current cursor and exact interval on success, catching `short_chunk` even with complete coverage. OD3 checks the decrement delta at the modification. |
| O-M2-BATCH-ORDER | Q2 keeps the old prefix and actual new permutation through FIFO removal [claim:PB-0078]. The control `reverse_fresh_batch` permits descending storage order with one worker serving both records. `duplicate_batch_record` violates membership. P1 excludes partial publication. |
| O-M2-FRONTEND-TIMING | Model F2 requires removal after proxy terminal entry and before any wait or outward delivery, on the same agent and once per operation. Compare `dereg_at_poll_return` and `dereg_after_wait`. F1 excludes a running forwarder at delivery. HB distinguishes `dereg_wait_relaxed`. Ungated `m03_translated_un2_w2` requires removal overlap and return before delivery for both value and stopped. |
| H4a | S10 requires one detach attempt immediately after successful launch, tracking retained handles across faults. The next launch and phase store check for omissions. Reject `detach_before_launch` and `detach_failed_slot` while permitting a throwing detach. |
| High 6 · F12 | L4 checks ownership for predicate, link and unlink. Wait requires an empty test and take a nonempty test during this lock hold, including after wake. `h6_peek_after_unlock` needs no conflicting access. |
| High 9 · F17 | R7 records entry before a foreign gate and checks the outcome at terminal. Resumption stays within that attempt. R6 counts obtained blocks [claim:PB-0497]. Reject `h9_spill_retry_once` on second entry under persistent failure and on `m03_bulk_spill_once`. The latter forbids successful allocation, publication, poll and execution. |
| High 12 · F3 | PQ6 requires no sample and false on nullopt, otherwise one sample and its result [claim:PB-0058]. `nullopt_reads_stop` isolates this on `m04_last_t2_waiter`. |
| O-M-D | `replay_saved` requires integer ordinals in range, exact positions and a nonempty closed walk [claim:PB-0411]. `round2` checks negatives, Booleans and displacement. |
| O-M-E | In `indivisible_first_registration_stale` the registering thread must sample the stop value it just published for a pending request. The control requires that history and forbids the stopped overlap possible with a split registration and sample. |

**O-M2-PATCHES.** These executable ports replace context-dependent patches. Probe 19 moves allocation before sampling T and abandons
the pending sample on throw (`slot_block_allocated_before_T`, S7 on `m04_block_transient`). Probe 24
defers the stopped mark until after retirement (`cf_mark_after_own_retire`, PQ4 on `m03_ord_stop_w1`).
Reproduce the plan, throw continuation and retirement checks at repository root.

```sh
PYTHONPATH=formal python3 -B -c 'from parallel_backend.self_tests import historical_patches; historical_patches()'
```

**O-M2-DRAIN-INVENTORY · High 14 · F20.** S4 still limits progress evidence [claim:PB-0172].
[Tier selection](tiers.py) uses whole-graph SCC analysis on eligible SC graphs. See
`fair_analysis` and `path_to` for the SCC and prefix bounds and the
[comparison checklist](REQUALIFICATION.md#5-compare-the-model-and-replay-its-witnesses)
for the exploration and wall-time limits.

Outside that selection, `check_stutter` collects exact self-edges at each reached state, excluding
edges that execute foreign calls. It judges them together under the same fairness premises.
For a fair violation it judges a covering walk again, reconstructs the prefix and replays both.
`drain_checks` requires both callers in the `weak_election_stutter` walk on `m04_weak_two_t2`.
Absence of self-edges cannot exclude longer cycles.

Compare the static selection with the issuing journal. Set `JOURNAL` to the complete full-tier
results file. From the repository root, run these checks alongside [witness replay](README.md#witness-replay).

```sh
PYTHONPATH=formal python3 -B - <<'PYTHON'
from collections import Counter
from parallel_backend import tiers

def selection(task):
    kind = 'mutant' if task['mut'] else 'control' if task['control'] else 'base'
    return kind, task['model'], tiers.configuration(task).fair

for key, count in sorted(Counter(map(selection, tiers.full())).items()):
    print(*key, count)
PYTHON
python3 -B formal/parallel_backend/drain_inventory.py "$JOURNAL"
```

The inventory checks membership, uniqueness, completeness, selection and FAIR witness presence
for L1. Passing records need an acyclicity result. A cyclic pass outside whole-graph analysis
blocks acceptance.

## I1a-L kind table

The following decisions and replay history concern I1a-L. Generated counts follow the issuing lock.

Use section 2 to trace a finding to its duty, section 3 for the parent row and section 4 for the premises.
For the C++ evidence, follow the P identifier to the fixture design in section 5 and the D identifier to the
frozen registration in section 6. CL references point to the [requalification checklist](REQUALIFICATION.md).

- “**Clause splits.** Where a finding concerns one clause of a signed row, the clause is tagged on its own line under the parent row's ID, with a cross-reference; the remainder of the row keeps its line in section 3.” [signed:KT-r2:19-20]
- “Kill counts are full-tier "failing / run" with the first-report category. C++ row names omit `execution_i1a_`.” [signed:KT-r2:24#u]
- “**Named failures are A (assertion) and S (sanitizer violation report) only.** K (a sanitizer-runtime CHECK), D (a deadly signal the runtime caught), C, T and P mean "did not survive" for the kind rule and discharge nothing.” [signed:KT-r2:13-15#c]
- “A named failure is either an assertion, which must fire on every lane where the row runs, or a sanitizer report on a named row, which must fire on every lane that runs the row under that sanitizer.” [signed:SYN-r5:406-408#b]

## 1. Recorded variants

Consult the [manifest](variants/manifest.json) [claim:PB-0123] and the [post-fix lane matrix](variants/OUTCOMES.md#after-the-step-5-fix-pass-the-post-fix-replay).
Use the [designated rows](variants/OUTCOMES.md#designated-rows) for the individual fixture results.
“Both macOS modes and both GCC helper configurations stay separate measured configurations of their signed lane.” [signed:KT-r2:243]

**Coverage at signing.** For the Linux real-limit and restore rows, MSVC affinity, allocation skips,
sanitizer controls and `remove_control_proofs`, use the registration inventory of amendment A3
[claim:PB-0263] [signed:KT-r2:54-57] [signed:KT-r2:345#u]. Apply the allocation-replacement rule to the
configurations where the row runs [claim:PB-0259] [signed:KT-r2:237#u]. The post-fix V00 skip record is separate [claim:PB-0264].

| Variant (finding) | Role | Post-fix replay |
|---|---|---|
| V01 (H1) | form analogue | R1 [claim:PB-0230] |
| V02 (H12a) | form analogue | R2 [claim:PB-0231] |
| V03 (H13a) | form analogue | R3 [claim:PB-0232] |
| V04 (H13b) | “form analogue at k = 1” [signed:KT-r2:33#c11] | R4 [claim:PB-0233] |
| V05 (H3) | unbounded weak retry | F7 [claim:PB-0234] |
| V06 (H4a) | detach before launch | P1 [claim:PB-0239] [claim:PB-0240] [claim:PB-0241] |
| V07 (H4b) | “detach after a failed launch” [signed:KT-r2:36#c11] | P1 [claim:PB-0242] [claim:PB-0243] [claim:PB-0244] [claim:PB-0245], D9 [claim:PB-0176] |
| V08 (H8) | unallocated block retained | P3 [claim:PB-0115], D11 [claim:PB-0177] |
| V09 (H11) | relaxed IDLE store | P7 [claim:PB-0249] [claim:PB-0250] |
| V10 (H5) | Unbounded publisher wait | D18 [claim:PB-0120], allocation row [claim:PB-0487] |
| V10b (H5) | bounded publisher wait | F10 [claim:PB-0235] |
| V11 (H9) | “spill retried after a throw” [signed:KT-r2:41#c11] | D14/D15 [claim:PB-0246] [claim:PB-0247], P4 [claim:PB-0248] [claim:PB-0178] |
| V12 (H10) | “restructured: phase load at worker entry” [signed:KT-r2:42#c11] | R5 [claim:PB-0236] |
| V13 (H2) | “spin with a retained block and a null core” [signed:KT-r2:43#c11] | P6 [claim:PB-0112] |
| V14 (H7) | `notify_one` on every publication | F14 [claim:PB-0237] |
| V16 (fit) | “`__space <= __bytes`: an exact fit spills” [signed:KT-r2:45#c11] | D3 [claim:PB-0119] |
| V17 (alignment) | “`std::align` dropped: unaligned block in the adjusted-fit case (T10-07, carried to I1b; corroboration in I1a, amendment A1)” [signed:KT-r2:46#c11] | P8 [claim:PB-0121] [claim:PB-0180] |
| V15 | “**control**: a null-token poll returns stop; rows fail by `wrong terminal channel`” [signed:KT-r2:47#c11] | D1 [claim:PB-0111] |
| V18 (F10) | Polling between publishing unlock and notify [claim:PB-0182] | F10 [claim:PB-0238] |
| V19 (F16, F17) | Aligned-allocation retry with a returning `new_handler` [claim:PB-0597] [claim:PB-0117] | P4 [claim:PB-0117] [claim:PB-0179] |
| V99 | “**publication canary**: aborts on entry to `__publish`, before the lock and the link; its survivors are the rows that never enter it” [signed:KT-r2:48#c11] | [Canary outcomes](variants/OUTCOMES.md#v99-publication-canary-rows-that-passed-so-did-not-reach-publication) |

## 2. Confirmed findings

For the basis of each FORM decision, read the [review records](FORM-RECORDS.md) with the equivalence arguments
in the appendix. For OBS, separate the discharging check from the replay of the corresponding variant
[signed:SYN-r5:401-406#a].

| # | Parent row, clause (finding) | Kind | Basis | Artefact | Post-fix replay | Corroboration | Designated rows (section 6) | CL |
|---|---|---|---|---|---|---|---|---|
| F1 | “T10-16, J-T10-2: "no stop → nothing is written" (H1). Remainder: section 3, J-T10-2” [signed:KT-r2:63#c1] | **FORM** | “V01 survives all ten; argument E1” [signed:KT-r2:63#c3] | “Pin `__stopped_` 3; record R1” [signed:KT-r2:63#c4] [claim:PB-0127] [claim:PB-0194] | [claim:PB-0230] | “`[M2]` PQ4 judges the write of `true`” [signed:KT-r2:63#c6] | none | CL-01 |
| F2 | “T10-15, poll definition: one `stop_requested()` per poll (H12a). Remainder: section 3, T10-15” [signed:KT-r2:64#c1] | **FORM** | “V02 survives all ten; argument E2” [signed:KT-r2:64#c3] | “Pins `try_query` 1, `stop_requested` 1; record R2” [signed:KT-r2:64#c4] [claim:PB-0127] [claim:PB-0195] | [claim:PB-0231] | `[M2]` PQ1, repeat query [claim:PB-0054] [claim:PB-0452] | none | CL-02 |
| F3 | “T10-15: no token means no stop (H12b; the model's local check is an I1b obligation)” [signed:KT-r2:65#c1] | OBS | “A wrong result changes the terminal channel” [signed:KT-r2:65#c3] | D1, V00 control and V15 assertion [signed:KT-r2:65#c4] [claim:PB-0111] | [claim:PB-0111] | `[M2]` CH “CH corroborates. The model's local no-token check is carried to I1b.” [signed:SPECE-r1:48-49#c] | D1 | CL-03 |
| F4 | “T10-29: exactly one read-modify-write on the count (H13a). Remainder: section 3, T10-29” [signed:KT-r2:66#c1] | **FORM** | “V03 survives all ten; argument E3 (every k)” [signed:KT-r2:66#c3] | “Pins `fetch_sub` 1, `__credits_` 3, `fetch_sub(1, std::memory_order_acq_rel) == 1` 1; record R3” [signed:KT-r2:66#c4] [claim:PB-0127] [claim:PB-0196] | [claim:PB-0232] | `[M2]` OD2, OD3 [claim:PB-0060] [claim:PB-0221] | none | CL-04 |
| F5 | “T10-29: "the value it returns is the only finality test" (H13b). Remainder: section 3, T10-29” [signed:KT-r2:67#c1] | “**FORM, only at k = 1**” [signed:KT-r2:67#c2] | “V04 survives all ten; argument E4” [signed:KT-r2:67#c3] | “Pin `if (__retire())` 1 and line `if (__retire()) {`; record R4” [signed:KT-r2:67#c4] [claim:PB-0127] [claim:PB-0128] [claim:PB-0197] | [claim:PB-0233] | `[M2]` `final_by_last_claim` (k = 2 analogue), H1 | “none. At the first k ≥ 2 source every FORM tag is re-evaluated and this clause needs the non-final-retirement C++ row with V04 as positive control (S8)” [signed:KT-r2:67#c7] | CL-05 |
| F6 | “T10-34 progress, T10-65: the start retry terminates (H2)” [signed:KT-r2:68#c1] | OBS (progress), scope S4 | V13, D19 [claim:PB-0112]. “A timeout, or a crash that is not a named failure, never discharges a row.” [signed:SYN-r5:410-411#b] | L1 with the [start-retry ranking](RANKING-START-RETRY.md) and F20 [claim:PB-0086] [claim:PB-0199]. Executed calls at entry, split resumption and retained hits [claim:PB-0097] [claim:PB-0265] [claim:PB-0092]. L1 rejects the block, target and core rechecks [claim:PB-0187] [claim:PB-0188] [claim:PB-0189]. Compare the recurring proxy poll [claim:PB-0096] [claim:PB-0588]. | [claim:PB-0112] | P6 watchdog “`start-core` watchdog: a named deadline assertion in `04_start-core` in place of the CTest limit” [signed:KT-r2:172#c1] [claim:PB-0181] | D19 (corroboration) | CL-14, CL-15 |
| F7 | “T8-11: after a spurious weak failure, elect again with a strong exchange (H3)” [signed:KT-r2:69#c1] | OBS (progress), scope S4 | “V05 survives all ten, but permits unbounded spurious retry; survival supplies no input-based equivalence” [signed:KT-r2:69#c3] | L1 rejects the unbounded retry [claim:PB-0190]. “**E7 (the bounded weak, weak, strong edit only).** The bound: after one further spurious failure on an unchanged IDLE, the next exchange is strong; a failure that observes a changed phase re-dispatches as before. The edit therefore adds at most one failed exchange, which writes nothing, per election, and the retry stays finite. Without the bound it is `weak_election_stutter` and fails L1. E7 says nothing about V05.” [signed:KT-r2:284-287#u] | [claim:PB-0234] | “Pins `compare_exchange_weak` 0, `compare_exchange_strong` 2 (regression locks)” [signed:KT-r2:69#c6] | none | “CL-07 (changes from FORM to this OBS limit)” [signed:KT-r2:69#c8] |
| F8 | “T8-17, T8-49: the detacher is called only after this slot's launcher returned (H4a)” [signed:KT-r2:70#c1] | OBS | “V06 (first detach precedes the launch of slot 0) on its rows; V07 (detach in the launcher's handler, on the saved slot reference) on the launcher-fault rows” [signed:KT-r2:167#c3] | `[plan]` P1 assertion “Detach eligibility assertion: `detach on a slot that was not launched or was already detached`” [signed:KT-r2:167#c1] [signed:KT-r2:70#c4] | V06 on D1 [claim:PB-0239], D4 [claim:PB-0240], D5 [claim:PB-0241] | Initial branch evidence [signed:KT-r2:208-209#u] | D1, D4, D5 | CL-06 |
| F9 | “T8-45, T8-49: no detach of a slot whose launcher threw (H4b)” [signed:KT-r2:71#c1] | OBS | Detach after a launcher fault [signed:KT-r2:167#c3] | `[plan]` P1 assertion “Detach eligibility assertion: `detach on a slot that was not launched or was already detached`” [signed:KT-r2:167#c1] [signed:KT-r2:71#c4] | V07 on D5 [claim:PB-0242], D6 [claim:PB-0243], D7 [claim:PB-0244], D8 [claim:PB-0245]. D9 passes [claim:PB-0176]. | P2 postcondition [signed:KT-r2:168#c2], initial branch evidence [signed:KT-r2:208-209#u] | D5–D8; legal control D9 | CL-06 |
| F10 | “T10-11 "then it returns", T10-13, T10-48: the publishing invocation never waits (H5)” [signed:KT-r2:72#c1] | “OBS; never a prose limit; progress part under S4” [signed:KT-r2:72#c2] | V10 timeouts [claim:PB-0120] [claim:PB-0487]. V10b and V18 survive replay [claim:PB-0235] [claim:PB-0238]. Apply the model checks to the wait itself. | N8 checks the wait object [claim:PB-0075], notification after unlock [claim:PB-0077] and return after notification [claim:PB-0076]. V10 [claim:PB-0254], V10b [claim:PB-0255] [claim:PB-0256], V18 [claim:PB-0182]. Nested waits v5, v5b, v5c [claim:PB-0184] [claim:PB-0185] [claim:PB-0186]. | V10 on `01_ordinary-allocations` [claim:PB-0487] (earlier reclassification [claim:PB-0488]) and D18 [claim:PB-0120]. V10b [claim:PB-0235], V18 [claim:PB-0238]. | P5 timeout [claim:PB-0181], pin group D [claim:PB-0129] | D18 (corroboration) | CL-13 |
| F11 | “A-3: a finite wait inside the replaceable allocator is permitted (H5, false rejection)” [signed:KT-r2:73#c1] | under A-3, section 4 | “The premise is ASSUME; that the oracle accepts a finite independent allocator wait is a model fact” [signed:KT-r2:73#c3] | An open allocator call [claim:PB-0075] [claim:PB-0201]. For the backend polling after unlock see F10 [claim:PB-0077] [claim:PB-0182]. | none | — | none | CL-13 |
| F12 | “T10-12: the predicate is read under the queue mutex (H6; local predicate-ownership check carried to I1b)” [signed:KT-r2:74#c1] | OBS | “An unlocked read is a data race where it conflicts” [signed:KT-r2:74#c3] | Verifier HB [claim:PB-0094]. “The source is `VERIFY-M2-FINDINGS.json`; the edit is not in the catalogue and has no tracked source variant. The local predicate-ownership check is carried to I1b.” [signed:SPECE-r1:66-68#c] [claim:PB-0093] | none | `[M2]` L2, L3 [claim:PB-0079] [claim:PB-0166] | none | CL-16 |
| F13 | T10-14 (H6, second half) | not a finding | — | section 3, T10-14 | none | — | none | — |
| F14 | “T10-11: the wake is `notify_all` (H7)” [signed:KT-r2:76#c1] | OBS | “V14 changes every publication and corresponds to `single_wake`; two parked workers are possible at k = 1, so no equivalence argument exists for V14” [signed:KT-r2:76#c3] | Unconditional V14, N6 and W1 [claim:PB-0074] [claim:PB-0043] [claim:PB-0191]. Guarded H7, E6 with W1 and `nested_notify_one` [claim:PB-0088] [claim:PB-0170] [signed:KT-r2:281-283#u]. | [claim:PB-0237] | “Pins `notify_one` 0, `notify_all` 3, line `__core.__cv_.notify_all();`; the `notify` anchor” [signed:KT-r2:76#c6] | “none in I1a. I1b: the wake row with V14 as positive control” [signed:KT-r2:76#c7] | CL-12 |
| F15 | “J-T8-2, T8-45: only fully constructed resources are retained (H8)” [signed:KT-r2:77#c1] | OBS | P3, retained pointer at the retry seam [claim:PB-0202] | D3 on reuse [claim:PB-0073], slot [claim:PB-0257] and core [claim:PB-0617]. “**F15 (H8)** is OBS; the no-reuse trace is a boundary of D3, not an equivalence.” [signed:FR-r2:115#u] P3 checks the slot pointer against an array allocation on the submitting thread [claim:PB-0202]. Recheck the unrelated-array control [claim:PB-0203]. | V08 on D10 [claim:PB-0115], D11 [claim:PB-0177]. D10 control [signed:KT-r2:197#c2]. | — | “D10; controls D10 (V00), D11, D12” [signed:KT-r2:77#c7] | CL-08 |
| F16 | “T10-06, T10-36: a throwing spill allocation gives `set_error(E)` once, synchronously, nothing published, no retry (H9)” [signed:KT-r2:78#c1] | “OBS; "error channel preserved" is never a prose limit” [signed:KT-r2:78#c2] | P4, caught exception [signed:KT-r2:170#c2]. Inspect the catch handler in [`__engine::__enqueue`](../../src/std/parallel_scheduler/default_pool.cpp) [claim:PB-0200]. | D14 and D15 retain the V11 assertions [claim:PB-0246] [claim:PB-0247]. P4 installs and checks restoration of a returning handler [claim:PB-0597] [claim:PB-0598]. D16 checks attempts, handler calls, caller, fault payload and absence of publication [claim:PB-0204] [claim:PB-0205]. D17 checks the successful spill [claim:PB-0206]. | D16 under V11 and V19 [claim:PB-0248] [claim:PB-0117]. D17 passes [claim:PB-0178] [claim:PB-0179]. | Throw path [claim:PB-0498]. R6 attempt limit [claim:PB-0497]. | D14, D15; D16, D17 | CL-10 |
| F17 | “T10-05: at most one allocation per operation, attempts included (H9; the model's attempt count is an I1b obligation)” [signed:KT-r2:79#c1] | OBS | Same edits as F16 | [plan] P4 at signing. For the later checks of attempts and handler calls see D16 and D17 [claim:PB-0597] [claim:PB-0598] [claim:PB-0204]. [M2] R6, successful allocations and balance [claim:PB-0510] [claim:PB-0514]. Throwing attempts remain a limit [claim:PB-0497]. | D16 [claim:PB-0248] [claim:PB-0117], D17 [claim:PB-0178] [claim:PB-0179] | Pin [signed:SPEC-r2:379#c3] | D16, D17 | CL-10 |
| F18 | “T8-59, and T8-39's worker clause: worker entry and the queue loop never read the phase, `W`, `w` or the unpublished core pointer (H10). The prohibition is on the C++ worker entry and queue loop as such. Remainder: section 3, T8-59 handoff and T8-39 exclusivity” [signed:KT-r2:80#c1] | **FORM** | “V12 (restructured; shape in R5) survives all ten; argument E5” [signed:KT-r2:80#c3] | “Pin group E of spec section 8; record R5” [signed:KT-r2:80#c4] [claim:PB-0129] [claim:PB-0198] | [claim:PB-0236] | `[M2]` S9. [claim:PB-0081] | none | CL-11 |
| F19 | “T8-13, edge S-2: the failed attempt publishes IDLE with a release store (H11)” [signed:KT-r2:81#c1] | OBS | “V09 does not survive (S on tsan)” [signed:KT-r2:81#c3] | HB on `idle_store_relaxed` [claim:PB-0192] [claim:PB-0442]. Pair the release with the winning election’s acquire [claim:PB-0071] [signed:KT-r2:108#c0]. | V09 on D12 [claim:PB-0249], D13 [claim:PB-0250] | “`[C++]` P7; pins `memory_order_release` 2, `memory_order_relaxed` 4” [signed:KT-r2:81#c6] | “D12, D13 (corroboration; reports required under tsan)” [signed:KT-r2:81#c7] | CL-09 |
| F20 | “Scope of the drain evidence (H14; I1b obligation). **S4 annotation:** T10-13, T10-34, T10-48, T10-50, T10-65, J-T10-8 and A-2 inherit the analysed-scenario scope for their model evidence; the requirement text is unchanged” [signed:KT-r2:82#c1] | OBS (progress), scope S4 | — | Issuing run, <!--g:base-drain-count-->55<!--/g--> analysed base `sc` configurations. L1 with executed-call labelling and the ranking [claim:PB-0086] [claim:PB-0097] [claim:PB-0199]. R3 rejects stranded ends [claim:PB-0031] [claim:PB-0207], T0 checks end-state completion [claim:PB-0144] and T1 rejects duplicate entry [claim:PB-0145]. A-2 is checked [claim:PB-0209]. | none | [CL-14 inventory](REQUALIFICATION.md#cl-14-inventory) [claim:PB-0171] | none | CL-14 |

## 3. Rows and clauses of the I1a step set

For the original evidence tags see section 7. “All OBS unless a line says otherwise. Mutant counts are `[M2]` first reports unless tagged. C++ rows listed here are corroboration, not designated, unless section 6 lists them.” [signed:KT-r2:86-87#u]

**Start (T8, T9).**

| Parent row, clause (steps) | Kind | Model oracle and catalogue mutants | C++ rows | Cross-reference |
|---|---|---|---|---|
| T8-10 (`submit`, `ph_load`) | OBS | S1: `fast_path_mid_attempt` (S1, HB), `wake_assumes_ready` | `04_start-success-waiters`, `02_identity-concurrent` | — |
| “T8-11, successful election and attempt order (`elect`, `launch`)” [signed:KT-r2:94#c0] | OBS | S8: `election_without_acquire`, `election_success_acquire_only`; S7: `slot_block_allocated_before_T`, `attempting_mark_after_hc_sample`, `launcher_retried_once` | `04_start-first/-middle/-last`, `04_start-concurrent-ungated` | F7: the retry clause |
| “T8-11, failed election: `acquire` on failure and dispatch on the observed value” [signed:KT-r2:95#c0] | OBS | HB: `election_failure_relaxed`; R3, W3: `election_failure_parks` | `04_start-concurrent-ungated` | T8-43 |
| “T8-12, T8-17 (`detach`): a throwing detacher is not a launch failure, counts its worker, launching continues; all T slots give `W = T`” [signed:KT-r2:96#c0] | OBS | W4: `detach_in_launch_try` (W4, W2), `detach_failure_ends_launch`; D2: `detach_failure_relaunches_slot`; control `destroy_joinable_on_detach_failure` (D1) | `04_detach-retained` | “F8, F9: the call position” [signed:KT-r2:96#c4] |
| “T8-13, T8-14 (`pub_idle`, `pub_ready`, `ph_notify`, `mark_clear`): the owner's end of attempt, then the caller-side error” [signed:KT-r2:97#c0] | OBS | N1: `no_notify_after_idle`; N2: `error_before_phase_store`, `idle_path_keeps_mark`, `waiter_shares_failure`; W4: `ready_zero_after_slot0_throw`, `idle_after_positive_slot_throw`; N3, N4, S4 | `04_start-first`, `04_start-middle`, `04_start-core`, `04_start-retry-waiters` | F19: the store order |
| “T8-16: no launcher call once READY is published” [signed:KT-r2:98#c0] | OBS | S2: `launch_retry_after_success`; S1 | `04_start-middle` | — |
| T8-38 (`mark_set`, `mark_clear`, `own_load`) | OBS | S7: `unconditional_mark_clear` (S7, R3); M1; S5: `reentry_by_any_mark` | `04_start-reentry` | M-08, section 4 |
| “T8-39, exclusivity: one attempt at a time; only its owner touches the slot block, the unpublished core pointer and `w`” [signed:KT-r2:100#c0] | OBS | S3, S4; S9 (in-stepper): `worker_entry_reads_core_pointer` | `04_start-concurrent-ungated` | F18: the worker clause |
| T8-41 (`w_write`, `pub_ready`, `ph_notify`) | OBS | W2: `ready_before_count`, `partial_publishes_target`; N1: `no_notify_after_ready`; N7: `phase_wake_after_owner_publication`; W3: `ready_notify_one` | `04_start-partial-waiters`, `04_start-success-waiters` | — |
| “T8-43, T8-55 (`ph_wait`, `ph_wake`): a non-owner waits only while ATTEMPTING and re-reads” [signed:KT-r2:102#c0] | OBS | S1: `wake_assumes_ready`; R3, W3: `election_failure_parks`; S5 | `04_start-*-waiters` rows | T8-56 under A-3 |
| “T8-47, T8-55, edge S-4 (`inner_error`); T7-05 for the transport” [signed:KT-r2:103#c0] | OBS | S5: `reentry_by_any_mark`; S6: `inner_error_resets_phase`; N1: `inner_error_clears_mark`; control `no_identity_reuse_edge` | `04_start-reentry` | boundaries below |
| J-T8-1 (`sample_T`) | OBS | S7: `target_resampled_every_attempt` | `04_start-zero`, `04_start-one` | — |
| “J-T8-2, T8-45, T9-01: constructed once, retained, never destroyed (`alloc_block`, `make_core`)” [signed:KT-r2:105#c0] | OBS | D2: `slot_block_reallocated_on_retry`, `core_rebuilt_on_retry`; D1 controls (`destroy_*`) [claim:PB-0017] [claim:PB-0251] [claim:PB-0252] [claim:PB-0253] | `04_start-retry-waiters`; `04_start-retry-block-control` (negative control) | “F15: what a failure leaves” [signed:KT-r2:105#c4] |
| “T8-59, entry-argument handoff: everything the worker needs is an argument of the `std::thread` construction; edge S-3; A-1's first step (`enter`)” [signed:KT-r2:106#c0] | OBS | HB: `entry_written_after_construction`; control `no_construction_handoff` | TSan configuration | “F18: the no-read clause; A-1, section 4” [signed:KT-r2:106#c4] |
| Edge S-1 | OBS | HB with W2 and S1 on `fast_path_mid_attempt` [claim:PB-0067] [claim:PB-0045] [signed:KT-r2:107#c2] | TSan configuration | — |
| “Edge S-2: release store of IDLE → the **successful** election RMW” [signed:KT-r2:108#c0] | OBS | HB: `[B′]` `idle_store_relaxed` with S8's acquire check on the successful election (`election_without_acquire`, `election_success_acquire_only`) | P7 rows | F19 |
| Edge S-5 | OBS | “W3, N1, as T8-13 and T8-41” [signed:KT-r2:109#c2] | waiters rows | — |

“**Publication, queue, activation, cleanup (T10).**” [signed:KT-r2:111#u]

| Parent row, clause (steps) | Kind | Model oracle and catalogue mutants | C++ rows | Cross-reference |
|---|---|---|---|---|
| “T10-02, ordinary record count k = 1 (`size`, I1a form)” [signed:KT-r2:115#c0] | OBS | P3 checks the ordinary bound [claim:PB-0227]. Review `__engine::__prepare` at the `size` anchor for the fixed chunk, its copy into the header and the ordinary activation [claim:PB-0006] [claim:PB-0133] [claim:PB-0200]. | “`01_ordinary-fit-spill` (`fit/spill submission must link exactly one record`)” [signed:KT-r2:115#c3] | — |
| “T10-02, T10-03, T10-07 bulk sizing; T10-17 bulk `n = 0`” [signed:KT-r2:116#c0] | I1b | “`ceil_div_overflow` runs in the bulk branch only; no I1a source” [signed:KT-r2:116#c2] | — | I1b |
| “T10-04, T10-05: the fit decision in `__fit` for I1a-01's cases (exact fit, adjusted fit, one byte short, empty span; `s` untouched on a spill)” [signed:KT-r2:117#c0] | “OBS; the byte arithmetic is **not judged by the model** (byte layout is outside it); the model judges the spill accounting that follows the decision (next line)” [signed:KT-r2:117#c1] | none | `[C++]` D3, V16 [claim:PB-0119]. “T10-04/05: V16, existing assertion `unexpected allocation on warm submitting thread`; legal control V00 on the exact-fit case” [signed:KT-r2:190#c2] Check the allocation count, the link assertion [signed:KT-r2:115#c3] and `spill wrote to the short span` in `ordinary_fit_spill`. | D3 |
| “T10-07, the alignment adjustment in `__fit` (`std::align`)” [signed:KT-r2:118#c0] | “**I1b** (amendment A1): the signed fixture plan puts T10-07 in I1b-02 and I1b-05; I1a-01 lists T10-04 and T10-05 only. Not judged by the model” [signed:KT-r2:118#c1] | none | V00 control [signed:KT-r2:174#c5]. V17 on D2 [claim:PB-0121], D3 [claim:PB-0180]. For the sanitizer and trap qualifications see P8 [claim:PB-0262]. | D2 and D3 (corroboration) |
| “T10-05, one spill allocation with no lock held; freed before the terminal (`spill`, `cl_free`)” [signed:KT-r2:119#c0] | OBS | R6: `spill_although_fit`, `spill_allocated_twice`; R4: `free_after_terminal`; L2 | `01_ordinary-allocations` (`tsan-skip`) | F17 |
| “T10-08, T10-10, T8-46: no poll before publication; no replaceable or user code under the queue mutex” [signed:KT-r2:120#c0] | OBS | P2: `prepublication_poll`; L2: `activate_under_lock`, `translated_sample_under_queue_mutex`; L3: `re_entry_under_lock` | “`01_ordinary` (`polls == 0` while queued)” [signed:KT-r2:120#c3] | F-1, F-2, section 4 |
| “T10-09 (`init`, `q_lock`, `link`, `q_unlock`)” [signed:KT-r2:121#c0] | OBS | P1: `non_atomic_publication`, `split_publication_preaccounted`; L3: `link_outside_lock`, `init_under_queue_mutex`, `fast_path_takes_queue_lock`; Q2: `batch_linked_at_head`; K3: `credits_init_one` | “`01_ordinary`; V99 (entry into `__publish`)” [signed:KT-r2:121#c3] | — |
| “T10-11, the wake is made, nothing of the operation is touched after the unlock, then the return (`notify`, `ret`)” [signed:KT-r2:122#c0] | OBS | N5: `drop_wake`, `skip_notify_on_worker`; H1: `publisher_held_credit`, `notify_via_block` | `03_progress-*` | F10, F14 |
| “T10-46 (cited by T10-11 and A-2): no lost wake” [signed:KT-r2:123#c0] | “OBS; fairness-free safety; never a prose limit” [signed:KT-r2:123#c1] | W1: `spin_before_wait`; `single_wake` | `03_progress-*` | — |
| “T10-12, park and re-check (`pop`, `pred`, `wait`, `wake`)” [signed:KT-r2:124#c0] | OBS | Q1: `wait_without_recheck`; control `predicate_respin_holding_mutex` (L1) | `03_progress-first/-second`, `06_exit-empty` | F12 |
| “T10-14, unlink under the mutex, unlock before the activation (`take`, `w_unlock`)” [signed:KT-r2:125#c0] | OBS | HB, Q1: `pop_outside_lock` (HB, Q1); Q2: `take_from_tail`; L2: `activate_under_lock` | `03_progress-drain-one` | F13 |
| J-T10-6 (`act`) | OBS | H1 holder table: `record_read_after_terminal`, `poll_after_terminal`; control `delayed_first_activation_access` | `05_destroy-*` | — |
| “T10-15, T10-64 (b) (`poll`, `poll_obs`, `poll_ret`)” [signed:KT-r2:127#c0] | OBS | PQ1: `discarded_second_query`; PQ2: `skip_poll_after_park`; TK1: `cf_token_kept_past_decrement`; T7; PQ6 | `05_destroy-stopped`; `01_ordinary` | F2, F3 |
| “J-T10-2, T10-16, edge E-3: the mark is written on stop, before the writer's decrement (`mark`)” [signed:KT-r2:128#c0] | OBS | PQ4: `drop_dequeue_decision`, `cf_mark_after_own_retire`, `cf_decision_in_local`; CH (carrier) | `01_ordinary`, `05_destroy-stopped` | F1 |
| “T10-29, edge E-2: release, ordering and lifetime (`retire`): every access of the activation precedes its decrement; the decrement acquires; the count is not loaded again” [signed:KT-r2:129#c0] | OBS | OD2: `second_count_load` (OD2, H1), `retire_load_store`, `final_count_recheck`; OD3: `retire_without_acquire`, `cf_release_by_store`; K1–K3; `terminal_before_last_exit` (H1, T2) | “every row with a terminal” [signed:KT-r2:129#c3] | F4, F5 |
| “T10-31 (`cl_read`, `cl_destroy`, `cl_free`, `terminal`)” [signed:KT-r2:130#c0] | “OBS; "terminal exactly once" and "no access after block release" are never prose limits” [signed:KT-r2:130#c1] | R1: `spill_flag_read_after_destroy`; T6: `read_terminal_data_after_destroy`; H3: `cleanup_polls`, `final_repolls_in_cleanup`; OD1: `final_cursor_read`; T1 | `05_destroy-value/-stopped/-retry/-nested`; address configurations | — |
| “T10-36 (`terminal`, caller side): only error, only before publication, on the submitting thread” [signed:KT-r2:131#c0] | OBS | T3, T4, T8; N2: `error_before_phase_store` | “`04_start-first`, `04_start-reentry`, the spill rows” [signed:KT-r2:131#c3] | F16 |
| “A-2, T10-34 (every step): safety, at most one terminal; progress, exactly one” [signed:KT-r2:132#c0] | “OBS; A-2 is a checked result, never ASSUME; progress under S4” [signed:KT-r2:132#c1] | “T1; L1 with R3 and T0 on the analysed configurations; controls `fair_spin_idle_sleeper`, `[B′]` `fair_spin_through_poll`, `no_first_step`, `outside_contract_cx1`” [signed:KT-r2:132#c2] | `03_progress-drain-*` | F20 |
| “T10-13, T10-48, J-T10-8 (nested publication; what is safety and what is progress)” [signed:KT-r2:133#c0] | OBS; progress under S4 | “`[B′]` N8; W1; L1 with R3, T0, T1 on `m06_nested_*`” [signed:KT-r2:133#c2] | `05_destroy-nested` | F10, F20 |
| T10-50, T10-65 | “T10-50's cursor loops are I1b; T10-65 is the scope statement of F20” [signed:KT-r2:134#c1] | — | — | F6, F20 |

“**Boundaries the step document invokes (not rows of the step set; no kind).**” [signed:KT-r2:136#u]

| Row | Where invoked | Carried by |
|---|---|---|
| “T8-34, the policy seam (`hc`, core construction, launcher, detacher)” [signed:KT-r2:140#c0] | “STEPS-I1, "What the fragments leave to the implementer"; `sample_T`, `make_core`, `launch`, `detach`” [signed:KT-r2:140#c1] | “the fixtures' counting policy (I1a-04); P1 and P3 use this seam” [signed:KT-r2:140#c2] |
| “T7-05, error transport and the lean source rule” [signed:KT-r2:141#c0] | “`inner_error`: `__reentry` is thrown and caught inside `__submit`” [signed:KT-r2:141#c1] | “I1a-07 object inspection; section 3, T8-47” [signed:KT-r2:141#c2] |
| “T10-52, recording by the test policy only” [signed:KT-r2:142#c0] | “`__on_publish`, `__before_phase_wait`, `__observe_park` are empty in production” [signed:KT-r2:142#c1] | Check group D for `__on_publish` and `__before_phase_wait` [claim:PB-0129]. Review `__observe_park` at its empty production definition and around the wait, then inspect the parked count in `test_policy::__observe_park` [signed:KT-r2:142#c1]. |

## 4. Assumptions and contracts those rows rely on

| Row | Kind | Statement and basis | What stays checked |
|---|---|---|---|
| A-1, first step | ASSUME (platform) | “Every successfully launched worker eventually takes its first step; `[intro.progress]`” [signed:KT-r2:148#c2] | “control `no_first_step`; recorded per platform by `03_progress-*`” [signed:KT-r2:148#c3] |
| A-3, foreign code returns | ASSUME (program) | “Foreign code returns in finite time **and does not wait for a submission to this backend**, directly or through the dependency T8-56 describes (another thread that may be submitting, a third thread, a lock held across a submission). Covers `execute`, the query behind a poll, the terminal, the replaceable allocation and deallocation functions and the `new_handler`” [signed:KT-r2:149#c2] | Dependency control `outside_contract_cx1` [claim:PB-0018]. Independent allocator wait, F11 [claim:PB-0201]. |
| A-4, scheduling | ASSUME (platform) | “Every thread that is in the protocol and not blocked is eventually scheduled: workers after their first step, publishing threads (which may hold the queue mutex or owe a `notify_all`), a stop requester inside the frontend's forwarder.” [signed:T10-r3:152#a] | L1 scheduling premise [claim:PB-0086] [claim:PB-0211] |
| “A-5, mutex admission, with T10-65's "contention ends"” [signed:KT-r2:151#c0] | ASSUME (platform) | “A thread eligible to acquire the queue mutex eventually acquires it once contention ends.” [signed:T10-r3:153#a] | “`excluded_by_admission`, `mutex_contention_never_ends`, reported with witnesses” [signed:KT-r2:151#c3] [claim:PB-0213] [claim:PB-0214] |
| F-2, J-T10-7 | ASSUME (platform and library) | “Locking, unlocking, waiting on and notifying the pool's mutex and condition variable do not fail; a failure is `terminate`, outside the channel model” [signed:KT-r2:152#c2] | — |
| F-3 | ASSUME (SPI contract) | “`r.execute` and `r.try_query` do not throw (`noexcept` in the SPI)” [signed:KT-r2:153#c2] | the signature |
| “M-08, ordered `std::thread::id` reuse (`own_load`)” [signed:KT-r2:154#c0] | ASSUME (platform) | “The default backend relies on the runtime ordering identity reuse: if a thread's `std::thread::id` equals that of a terminated thread, the terminated thread's completion happens before every operation of the new thread.” [signed:DEC:865-867#h] At landing, record the reliance in the conformance ledger and DEVIATIONS banner [signed:KT-r2:154#c2]. | Recycled caller [claim:PB-0134]. Withheld edge [claim:PB-0008]. |
| J-T9-6, T9-41 | ASSUME (platform) | “The reliance of the exit fixtures cited above (`06_exit-*`): workers and a late `notify_all` use never-destroyed objects while static destruction completes. A clean exit is an observation, not a discharge” [signed:KT-r2:155#c2] | ledger entry |
| F-1 | OBS (design duty) | Backend bookkeeping allocates nothing | L2; `01_ordinary-allocations` |
| A-2 | OBS (checked result) | section 3 | — |
| T10-46 / W1 | OBS (fairness-free safety) | section 3 | — |

## 5. C++ artefacts and required coverage

“Test design stays with the owner; what follows is what each artefact must be for its table entry to hold. Every assertion uses the fixture's `require`, which ends the process, so no catch handler can swallow it.” [signed:KT-r2:162-163#u]

| # | Artefact | Design | Must kill | Required on | Controls and seam evidence |
|---|---|---|---|---|---|
| P1 | “Detach eligibility assertion: `detach on a slot that was not launched or was already detached`” [signed:KT-r2:167#c1] | “The provider records **that exact slot** as eligible only after `base::__launch` returns. At the **first instruction** of the test detacher, before `controls.detach`, `base::__detach` or any handle access, it requires the slot to be eligible and consumes the eligibility. `launches` and `started` are not used: `launches` increments before an injected throw and `started` is an aggregate” [signed:KT-r2:167#c2] | “V06 (first detach precedes the launch of slot 0) on its rows; V07 (detach in the launcher's handler, on the saved slot reference) on the launcher-fault rows” [signed:KT-r2:167#c3] | Detach coverage “P3, P4 and V16 take the nine-configuration scope; P1 is required on all ten.” [signed:KT-r2:237#a] | “Legal control for V07: `04_detach-retained` (the **detacher** throws after a successful launch; eligible, consumed, passes). Seam evidence: the eligibility record of the slot” [signed:KT-r2:167#c5] [claim:PB-0176] |
| P2 | “Postcondition `detach_attempts == started` (`detach attempts differ from started workers`)” [signed:KT-r2:168#c1] | “End-of-row inspection on rows that end normally. It is a postcondition on passing runs. **No claim that it fires in a run P1 has already ended, and no independent kill is claimed**” [signed:KT-r2:168#c2] | — | wherever those rows run | `04_detach-retained` [signed:KT-r2:196#c2] [claim:PB-0176] |
| P3 | “H8 assertion: `retry did not allocate the slot block after its allocation failed`” [signed:KT-r2:169#c1] | In D10 check the exact retained slot pointer against the array allocation observed on the submitting thread at the retry’s `make_core` seam, before a slot reference can be formed [claim:PB-0202]. | V08 | Allocation rows [claim:PB-0260] [signed:KT-r2:237#u] | V08 on D10 [claim:PB-0115]. V00 [signed:KT-r2:197#c2], D11 legal reuse [claim:PB-0177], D12 negative control [signed:KT-r2:199#c2]. Also check the unrelated-array control [claim:PB-0203]. |
| P4 | Spill one-shot pair `05_spill-one-shot` and `05_spill-one-shot-control` (D16, D17) | “Failure row: count the second aligned attempt **before** an error-channel assertion can end the row (`spill allocation attempted more than once`); the original exception once, on the submitting thread; zero new publications. Control row: a spill that succeeds: one allocation, one publication, the free before terminal entry” [signed:KT-r2:170#c2]. Inspect `__r.set_error(std::current_exception())` in [`__engine::__enqueue`](../../src/std/parallel_scheduler/default_pool.cpp) [claim:PB-0200]. | V11 and V19 | Allocation replacements [claim:PB-0261] [signed:KT-r2:237#u] | D16 [claim:PB-0248] [claim:PB-0117]. Returning handler and restoration [claim:PB-0597] [claim:PB-0598]. Check attempts and handler calls [claim:PB-0204], the caller-side payload and publication [claim:PB-0205], then release on success [claim:PB-0206]. D17 passes [claim:PB-0178] [claim:PB-0179]. |
| P5 | “W = 1 nested row, existing `05_destroy-nested`” [signed:KT-r2:171#c1] | unchanged | “corroborates F10 for an unbounded wait (V10 times out; V10b passes)” [signed:KT-r2:171#c3] | D18 registration [signed:KT-r2:330#u] [signed:KT-r2:54-57] | Corroboration [claim:PB-0120] [claim:PB-0181] |
| P6 | “`start-core` watchdog: a named deadline assertion in `04_start-core` in place of the CTest limit” [signed:KT-r2:172#c1] | — | V13 on D19, `start retry did not finish before the row deadline` [claim:PB-0112] | D19 registration [signed:KT-r2:330#u] [signed:KT-r2:54-57] | Corroboration [claim:PB-0181]. “a progress row is discharged by L1” [signed:KT-r2:172#c5] |
| P7 | “TSan retry rows, existing `04_start-retry-ungated` and `04_start-retry-block-control`” [signed:KT-r2:173#c1] | “unchanged; both rows run on all ten” [signed:KT-r2:173#c2] | corroborate F19 (V09) | “the data-race reports are required under tsan” [signed:KT-r2:173#c4] | D12 [claim:PB-0249], D13 [claim:PB-0250] |
| P8 | “Alignment corroboration in `ordinary_fit_spill` (rows `01_ordinary-fit-spill` and `-allocations`), adjusted-fit case. **Corroboration only; discharges nothing in I1a** (amendment A1)” [signed:KT-r2:174#c1] | “Before each submission the fixture fills the whole buffer with a non-zero sentinel whose low bit is set (for example `std::byte{0xA5}`); the existing short-span check compares against the same sentinel. **Right after `schedule` returns**, while the blocker holds the only worker (only the publishing invocation has touched the block, and no atomic read-modify-write on it has run), a process-ending assertion `block placed before the aligned address` requires that the span's bytes before the first address aligned to `block_alignment()` still hold the sentinel. A zero fill would not do: the block's first member is a zero-initialised atomic, so under V17 those bytes would be rewritten with zeros and the check would pass (amendment A2)” [signed:KT-r2:174#c2] | V17 | Assertion lanes, sanitizer reports and trap [claim:PB-0262] [signed:KT-r2:118#c3] | “Legal control: V00, same row and case. Seam evidence: the existing `fit/spill submission must link exactly one record`” [signed:KT-r2:174#c5]. D2 [claim:PB-0121], D3 [claim:PB-0180]. |

## 6. Frozen designation list

“From the signing of the kind table, a designated row keeps its registration on every lane where it then runs. Removing it from a lane, skipping it, or changing its test policy touches a gate artefact (S2 (a)).” [signed:SYN-r5:397-399#b]

Read the registration column at the date of signature [signed:KT-r2:345#u] [signed:KT-r2:330#u].
Use the post-fix replay column for the rows’ measured coverage, including the one-shot pair [claim:PB-0248] [claim:PB-0117] [claim:PB-0178] [claim:PB-0179].
For allocation rows apply the TSan exception [claim:PB-0259]. Check timeouts in `test/execution/parallel_backend.cmake` [claim:PB-0122].

Use this key to review the CTest policies [signed:SYN-r5:397-399#b].

- **D** — direct test with `TIMEOUT`.
- **W** — wrapper in `parallel_backend_child.cmake`, child and outer timeouts [claim:PB-0122].
- **A** — W with `ALLOW_ALLOCATION_SKIP` and `SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable"`.
- **X** — W with `EXPECT_FAILURE`.

Retain `FAIL_REGULAR_EXPRESSION` and `FIXTURES_REQUIRED` on the controls [signed:SYN-r5:397-399#b].

| # | CTest name | Role | Registered at signing | Runs on (post-fix evidence) | Policy |
|---|---|---|---|---|---|
| D1 | `execution_i1a_01_ordinary` | “F3: V15, assertion `wrong terminal channel`. P1: V06 row” [signed:KT-r2:188#c2] | yes; P1 `[plan]` | [claim:PB-0111] [claim:PB-0239] | D |
| D2 | `execution_i1a_01_ordinary-fit-spill` | “P8: corroboration for T10-07's alignment adjustment (carried to I1b), V17; legal control V00” [signed:KT-r2:189#c2] | yes; P8 `[plan]` | [claim:PB-0121] | D |
| D3 | `execution_i1a_01_ordinary-allocations` | “T10-04/05: V16, existing assertion `unexpected allocation on warm submitting thread`; legal control V00 on the exact-fit case” [signed:KT-r2:190#c2] | yes | [claim:PB-0119] [claim:PB-0180] | A |
| D4 | `execution_i1a_03_progress-first` | P1: V06 row | yes; P1 `[plan]` | [claim:PB-0240] | D |
| D5 | `execution_i1a_04_start-first` | “P1: V06 row and V07 launcher-fault row (slot 0); P2” [signed:KT-r2:192#c2] | yes; P1, P2 `[plan]` | [claim:PB-0241] [claim:PB-0242] | D |
| D6 | `execution_i1a_04_start-middle` | “P1: V07 launcher-fault row (slot 1); P2” [signed:KT-r2:193#c2] | yes; `[plan]` | [claim:PB-0243] | D |
| D7 | `execution_i1a_04_start-last` | “P1: V07 launcher-fault row (slot 2); P2” [signed:KT-r2:194#c2] | yes; `[plan]` | [claim:PB-0244] | D |
| D8 | `execution_i1a_04_start-persistent` | “P1: V07 launcher-fault row (slot 0, every attempt)” [signed:KT-r2:195#c2] | yes; `[plan]` | [claim:PB-0245] | D |
| D9 | `execution_i1a_04_detach-retained` | “Legal control of P1 for V07 (throwing detacher after a real launch); P2” [signed:KT-r2:196#c2] | yes | [claim:PB-0176] | D |
| D10 | `execution_i1a_04_start-block` | “P3: V08; passing same-branch control V00” [signed:KT-r2:197#c2] | yes; P3 `[plan]` | [claim:PB-0115] | A |
| D11 | `execution_i1a_04_start-retry-waiters` | P3: legal reuse case | yes | [claim:PB-0177] | D |
| D12 | `execution_i1a_04_start-retry-block-control` | “Negative control (expected failure `retry replaced the retained slot block`). P7: V09, TSan data-race report required under tsan” [signed:KT-r2:199#c2] | yes | [claim:PB-0249] | X |
| D13 | `execution_i1a_04_start-retry-ungated` | “P7: V09, TSan data-race report required under tsan” [signed:KT-r2:200#c2] | yes | [claim:PB-0250] | D |
| D14 | `execution_i1a_05_destroy-external-spill` | “F16: V11, existing assertion `error not synchronous on the publishing invocation or polled before error`” [signed:KT-r2:201#c2] | yes | [claim:PB-0246] | A |
| D15 | `execution_i1a_05_destroy-nested-spill` | F16: V11, same assertion | yes | [claim:PB-0247] | A |
| D16 | `execution_i1a_05_spill-one-shot` | P4, V11 and V19 | Planned at signing | [claim:PB-0248] [claim:PB-0117] | A |
| D17 | `execution_i1a_05_spill-one-shot-control` | P4: legal control | Planned at signing | [claim:PB-0178] [claim:PB-0179] | A |
| D18 | `execution_i1a_05_destroy-nested` | P5: corroboration for F10 | yes | [claim:PB-0120] | D |
| D19 | `execution_i1a_04_start-core` | P6, V13 deadline assertion, corroboration for F6 [claim:PB-0181] | yes; watchdog `[plan]` | [claim:PB-0112] | D |

For the initial P1 branch evidence see [signed:KT-r2:208-209#u]. For the assertions and legal control see F8 and F9.

## 7. Discharge status by evidence source

**Evidence at signing.** “**Evidence source tags.** `[M2]` the reviewed I1a-M2 package and its RESULTS.md; `[V]` the verifier's runs (`VERIFY-M2-FINDINGS.json`), not part of the package; `[B′]` the specification prototype of Part B′, to be confirmed by the implementer's tree; `[C++]` the step-0 replay of the frozen fixtures; `[plan]` step-2 C++ work, unbuilt.” [signed:KT-r2:21-23#u]

| Original source tag | Assigned discharge |
|---|---|
| `[M2]` reviewed package | “every OBS line of section 3 that names a catalogue mutant without another tag; F7 (L1, `weak_election_stutter`); F14 (N6, W1, `single_wake`); F15 on reuse (D3)” [signed:KT-r2:215#c1] |
| `[V]` verifier | F12 (`h6_peek_after_unlock`, HB) [claim:PB-0094] |
| “`[B′]` prototype, to be confirmed on the implementer's tree” [signed:KT-r2:217#c0] | F6 (L1 with executed calls [claim:PB-0086] [claim:PB-0097]), F10 and F11 (N8 on `inv`, allocator waits [claim:PB-0422] [claim:PB-0201]), F19 and edge S-2 (`idle_store_relaxed` [claim:PB-0192]) |
| `[C++]` step-0 replay | “F3 (`01_ordinary`, V15); F16's existing kills (V11); the T10-04/05 fit clause for V16” [signed:KT-r2:218#c1] |
| `[plan]` step-2 C++ | “F8, F9 (P1); F15's named kill of V08 (P3); F16's control and seam evidence and F17 (P4). P8 is corroboration for T10-07's alignment adjustment, which is carried to I1b” [signed:KT-r2:219#c1] |
| Pin and record | “F1, F2, F4, F5, F18” [signed:KT-r2:220#c1] |

**Checking a discharge.** “**Admissible artefacts.** - **OBS:** at least one of these: - a model oracle that judges the row on the analysed scenarios and, where the row has a recorded variant, kills that variant's model counterpart; - a C++ row that kills the recorded source variant by a **named failure**, with a legal control passing and seam evidence that both reached the distinguishing branch.” [signed:SYN-r5:401-406#a]

“Progress rows also need a fair-cycle check or a reviewed ranking argument. A timeout, or a crash that is not a named failure, never discharges a row.” [signed:SYN-r5:410-411]

Use the [checklist](REQUALIFICATION.md) for limits, the comparison and the landing-tree replay.
For the post-fix P1 assertions and controls see F8 and F9. Follow F15 for P3, F16 and F17 for P4.
P8 remains corroboration “**A1.** T10-07's alignment adjustment (`std::align` in `__fit`) is carried to I1b, and P8 becomes corroboration.” [signed:KT-r2:314#u]

“**Requirement on the pins (owner's to hand to the implementer).** The pins of the FORM rows are accepted only if the stripper rejects a string or character literal left unclosed at end of file, rejects raw strings, and the check runs on every `check.py` entry point including `--steps` (erratum E4). The specification prototype falls through on an unclosed literal.” [signed:KT-r2:229-232#u]

## 8. Rulings recorded

1. “F7 is OBS; CL-07 follows this table. E7 covers only the bounded weak, weak, strong edit.” [signed:KT-r2:236#u]
2. “P3, P4 and V16 take the nine-configuration scope; P1 is required on all ten. P8 is corroboration (amendment A1).” [signed:KT-r2:237#u]
3. “K and D discharge nothing. `DEADLYSIGNAL` itself is not in the rows' failure regex; the accompanying `ERROR: AddressSanitizer` line is, so such a run fails its row without diagnosing the signed duty.” [signed:KT-r2:238-239]
4. “F14 is OBS; E6 covers guarded H7 only.” [signed:KT-r2:240#u]
5. “F5 is FORM only at k = 1.” [signed:KT-r2:241#u]
6. “Clause splits keep the parent ID, a cross-reference and an artefact.” [signed:KT-r2:242#u]
7. “Both macOS modes and both GCC helper configurations stay separate measured configurations of their signed lane.” [signed:KT-r2:243]
8. “T10-07's alignment adjustment is carried to I1b with V17 recorded (amendment A1). **Open policy point for I1b, the user's to decide:** on a configuration whose sanitizer runs in trap mode (zig), no named failure can precede an edit whose distinguishing behaviour is itself the trapped undefined behaviour. The kind gate as signed counts a trap as no named failure, so it has no admissible C++ artefact for such an edit on that configuration. I1b's artefact for this clause needs that ruling first.” [signed:KT-r2:244-248]

For the original classification totals see [signed:KT-r2:250-254#u].

## Appendix · equivalence arguments

- “**E1 (V01).** In I1a every operation is claim-free with one record (`__prepare`: `__quota` 1), so one activation. `__stopped_` is initialised `false` by the publishing invocation when it constructs the block, before publication, and that write is ordered before the sole worker activation by the queue mutex. Its only other writer stores `true`. V01 stores `false` into an object that holds `false`, on the thread of the sole activation, before that activation's decrement; the only reader is `__finish`, later on the same thread. No value changes, no second thread accesses the object after publication, no ordering is added.” [signed:KT-r2:258-263#u]
- “**E2 (V02).** The added sample's result is discarded, so it feeds no decision; `stop_requested()` on a `std::inplace_stop_token` is `noexcept`, takes no lock, registers nothing and writes nothing. The value V02 returns is the second sample, taken inside the same poll after the one `try_query`. A poll's sample may legally be taken at any instant between the query and the return, so every result of V02 is a result of the original with its single sample scheduled at that instant. The receiver sees one `try_query` in both.” [signed:KT-r2:264-268#u]
- **E3 (V03).** `fetch_sub(0, acq_rel)` stores the value it read and its result is discarded, so the count's values
  and the value the real decrement returns are unchanged at every k. It is one more event in the count's
  modification order. The ordering it adds is redundant on the correct path: correctness needs only edge E-2, which
  the real decrements supply, and the same thread's real decrement follows immediately with the same order. At k = 1
  the publishing thread initializes the count before publication and only the sole activation’s worker touches it
  after publication. Added ordering can hide a missing acquire but cannot create a behaviour.
- “**E4 (V04).** `__k` is `min(__quota, __workers)` with `__quota` 1 and `__workers` ≥ 1 after a successful `__admit`, so the count starts at 1, one record is published and its one activation's decrement returns 1. `if (__retire())` is therefore always taken and V04's unconditional `__finish()` executes the same statements in the same order.” [signed:KT-r2:274-276#u]
- **E5 (V12).** The added member is written once, by the attempt owner that constructs the core, before launching any
  worker over that core. A worker's read of it is ordered after that write by edge S-3, and through S-2 first when a
  later attempt on another thread launches the worker over a retained core. The load's value is discarded and a load
  writes nothing; it only adds an acquire edge to the worker. No decision, value or wake depends on it. This is a
  direct worker-entry load, unlike re-entry through a receiver callback after the queue unlock.
- “**E6 (guarded H7 only).** A publishing invocation on a worker that calls `notify_one` when exactly one peer is parked and unnotified wakes the same set as `notify_all`; the model's graph is identical. Without the guard it is `nested_notify_one` and fails N6. E6 says nothing about V14, which changes every publication.” [signed:KT-r2:281-283#u]
- “**E7 (the bounded weak, weak, strong edit only).** The bound: after one further spurious failure on an unchanged IDLE, the next exchange is strong; a failure that observes a changed phase re-dispatches as before. The edit therefore adds at most one failed exchange, which writes nothing, per election, and the retry stays finite. Without the bound it is `weak_election_stutter` and fails L1. E7 says nothing about V05.” [signed:KT-r2:284-287#u]

“There is no E8. The no-reuse trace of H8 is a boundary of D3 (F15), not an equivalence.” [signed:KT-r2:289#u]

## Owner amendments and signature (2026-12-08)

“Amendments made at signing, after the specification role's r2:” [signed:KT-r2:312#u]

- “**A1.** T10-07's alignment adjustment (`std::align` in `__fit`) is carried to I1b, and P8 becomes corroboration.” [signed:KT-r2:314#u]
  - “**Reason.** Every input that distinguishes V17 makes it construct the block at a misaligned address. Zig's UBSan runs in trap mode and traps at that construction inside `schedule`, before any test code can run. No named failure is therefore possible on zig, so the r2 ruling "P8 on all ten" could not be met.” [signed:KT-r2:315-317#u]
  - “**Basis.** The signed fixture plan already assigns T10-07 to I1b-02 and I1b-05.” [signed:KT-r2:318]
- “**A2.** P8 uses a non-zero sentinel and checks right after `schedule` returns.” [signed:KT-r2:320#u]
  - “**Why a sentinel.** The fixture's buffer is zero-initialised. The block's first member, `__cursor_`, is a zero-initialised atomic, so under V17 the bytes before the aligned address are overwritten with zeros, and a check for untouched bytes against a zero fill would pass.” [signed:KT-r2:321-323#u]
  - “**Why right after `schedule`.** The check runs on the submitting thread while the worker is held. It needs no callback, and it precedes every atomic read-modify-write on the block.” [signed:KT-r2:324-325#u]
- “**A3.** Section 1's list of rows with partial lane coverage is completed from every lane's V00 `results.json`.” [signed:KT-r2:326#u] Inventory at signing [claim:PB-0263] [signed:KT-r2:54-57].

“**Checked by the owner before signing.**” [signed:KT-r2:328#u]
- “Lane coverage of D1–D15, D18 and D19 against all ten V00 `results.json` files.” [signed:KT-r2:330#u]
- “The reached-branch evidence of the P1 rows on asan and G-A.” [signed:KT-r2:331#u]
- “The source line citations of R1–R5.” [signed:KT-r2:332#u]
- “Each of Astra's blocking and non-blocking findings against the change log.” [signed:KT-r2:335#u]

“**The specification role's four judgement calls are accepted:**” [signed:KT-r2:337#u]
- “T8-34, T7-05 and T10-52 as boundaries without a kind;” [signed:KT-r2:338#u]
- “F-3 as ASSUME (SPI contract) and F-1 as OBS (design duty);” [signed:KT-r2:339#u]
- “D1, D4 and D5 as P1's V06 rows;” [signed:KT-r2:340#u]
- “T10-50's cursor loops in I1b.” [signed:KT-r2:341#u]

“Erratum E6 to `SPEC-BPRIME-MODEL.md` reconciles the requalification checklist (section 7) with this table.” [signed:KT-r2:343]

“**Signed by the owner, 2026-12-08.** From this signature the designation list of section 6 is frozen (S2 (a)).” [signed:KT-r2:345#u]
