# I1a-L step 1 · kind table (revision 2, for the owner's signature)

Specification role, 2026-12-08. Revision after Astra's review (`REVIEW-KIND-TABLE-ASTRA.md`) and the owner's rulings;
r1 is `KIND-TABLE.r1.md`. Basis: the step-0 table of `variants/OUTCOMES.md` (V16 and V17 from the extension run), the kind gate
S5 and the limits rule of `SYNTHESIS-I1A-REPLAN.md` rev 5, `VERIFY-M2-FINDINGS.json`,
`SPEC-BPRIME-MODEL.md` with errata E1–E5, `I1A_SOURCE_STEPS` (42 steps) and the signed tables. Nothing was built or
run for this table.

**Reading rules.**
- **Configurations.** Ten measured configurations of the signed lane set, kept as separate columns and separate
  registration snapshots: llvm, zig, gcc-exec, tsan, asan; `G-A` and `G-U` (the GCC 16 helper, address and undefined);
  msvc; `mac23` and `mac26` (the macOS host, C++23 and C++26). "All ten" means all of them.
- **Cells.** `-` survived; otherwise the classes of the lane table. **Named failures are A (assertion) and S
  (sanitizer violation report) only.** K (a sanitizer-runtime CHECK), D (a deadly signal the runtime caught), C, T and
  P mean "did not survive" for the kind rule and discharge nothing.
- **Nine-configuration scope.** A row that needs the allocation replacements is registered and skipped under TSan
  (ten such rows, marked `tsan-skip`). An artefact on such a row is required on the nine configurations where the row
  runs. This is distinct from the detach obligation (P1), which is required on all ten.
- **Clause splits.** Where a finding concerns one clause of a signed row, the clause is tagged on its own line under
  the parent row's ID, with a cross-reference; the remainder of the row keeps its line in section 3.
- **Evidence source tags.** `[M2]` the reviewed I1a-M2 package and its RESULTS.md; `[V]` the verifier's runs
  (`VERIFY-M2-FINDINGS.json`), not part of the package; `[B′]` the specification prototype of Part B′, to be confirmed
  by the implementer's tree; `[C++]` the step-0 replay of the frozen fixtures; `[plan]` step-2 C++ work, unbuilt.
- Kill counts are full-tier "failing / run" with the first-report category. C++ row names omit `execution_i1a_`.

## 1. Recorded variants

| Variant (finding) | llvm | zig | gcc-exec | tsan | asan | G-A | G-U | msvc | mac23 | mac26 | Role |
|---|---|---|---|---|---|---|---|---|---|---|---|
| V01 (H1) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V02 (H12a) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V03 (H13a) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V04 (H13b) | - | - | - | - | - | - | - | - | - | - | form analogue at k = 1 |
| V05 (H3) | - | - | - | - | - | - | - | - | - | - | unbounded weak retry |
| V06 (H4a) | C1 | - | C1 | K5 | D51 | D51 | - | - | - | - | detach before launch |
| V07 (H4b) | - | - | - | K3 | K1 D26 | K1 D26 | - | - | - | - | detach after a failed launch |
| V08 (H8) | C1 | C1 | C1 | - (row skipped) | D1 | D1 | C1 | C1 | C1 | C1 | unallocated block retained |
| V09 (H11) | - | - | - | **S2** | - | - | - | - | - | - | relaxed IDLE store |
| V10 (H5) | T8 | T8 | T8 | T7 | T8 | T8 | T8 | T8 | T8 | T8 | unbounded publisher wait (step-0 child timeout reclassification) |
| V10b (H5) | - | - | - | - | - | - | - | - | - | - | bounded publisher wait (5 ms) |
| V11 (H9) | **A2** | **A2** | **A2** | - (rows skipped) | **A2** | **A2** | **A2** | **A2** | **A2** | **A2** | spill retried after a throw |
| V12 (H10) | - | - | - | - | - | - | - | - | - | - | restructured: phase load at worker entry |
| V13 (H2) | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | spin with a retained block and a null core |
| V14 (H7) | - | - | - | - | - | - | - | - | - | - | `notify_one` on every publication |
| V16 (fit) | **A1** | **A1** | **A1** | - (row skipped) | **A1** | **A1** | **A1** | **A1** | **A1** | **A1** | `__space <= __bytes`: an exact fit spills |
| V17 (alignment) | - | P2 | - | - | **S2** | - | **S2** | - | - | - | `std::align` dropped: unaligned block in the adjusted-fit case (T10-07, carried to I1b; corroboration in I1a, amendment A1) |
| V15 | **A40** | **A40** | **A40** | **A31** | **A40** | **A40** | **A40** | **A40** | **A39** | **A39** | **control**: a null-token poll returns stop; rows fail by `wrong terminal channel` |
| V18 (F10) | - | - | - | - | - | - | - | - | - | - | step-5 pre-fix: bounded polling between the publishing unlock and notify. N8 kills the model counterpart |
| V19 (F16, F17) | - | - | - | - | - | - | - | - | - | - | step-5 pre-fix: aligned-allocation retry with a returning `new_handler`. Post-fix: P4's named assertion on D16 on the nine configurations where it runs (`variants/OUTCOMES.md`) |
| V99 | C46 | C46 | C46 | C37 | C46 | C46 | C46 | C46 | C45 | C45 | **publication canary**: aborts on entry to `__publish`, before the lock and the link; its survivors are the rows that never enter it |

Step-0 survivors on all ten: V01, V02, V03, V04, V05, V10b, V12, V14. The Step 5 pre-fix rows for V18 and V19
come from the owner’s replay (review records, the step-5 pre-fix lane summary), not step 0. Named failures: V09 (S2, tsan), V11 (A2, nine), V16 (A1,
nine), V17 (S2 on asan and G-U only), V15. For V01–V15, V10b, V12 and V99, G-U emits no named sanitizer report; it
still records crashes, timeouts and fixture assertions.

Rows that run: every I1a row runs on all ten, except `04_start-real-limit` and its restore control (Linux
configurations only), `06_exit-affinity-hc` (msvc only), the ten `tsan-skip` rows, the sanitizer control rows
(`control_*`, each on its own sanitizer configurations: `control_ubsan-trap` on zig, `control_ubsan` on asan and G-U)
and `remove_control_proofs` (zig, tsan, asan, G-A, G-U). Checked against every lane's V00 `results.json` (amendment A3).

## 2. Confirmed findings

| # | Parent row, clause (finding) | Kind | Basis | Admissible artefact | Recorded variant | Corroboration | Designated rows (section 6) | CL |
|---|---|---|---|---|---|---|---|---|
| F1 | T10-16, J-T10-2: "no stop → nothing is written" (H1). Remainder: section 3, J-T10-2 | **FORM** | V01 survives all ten; argument E1 | Pin `__stopped_` 3; record R1 | V01: 10/10 survive | `[M2]` PQ4 judges the write of `true` | none | CL-01 |
| F2 | T10-15, poll definition: one `stop_requested()` per poll (H12a). Remainder: section 3, T10-15 | **FORM** | V02 survives all ten; argument E2 | Pins `try_query` 1, `stop_requested` 1; record R2 | V02: 10/10 survive | `[M2]` PQ1 kills a second *query* (`discarded_second_query` 88/146) | none | CL-02 |
| F3 | T10-15: no token means no stop (H12b; the model's local check is an I1b obligation) | OBS | A wrong result changes the terminal channel | `[C++]` `01_ordinary`: under V00 its blocker's query returns `nullopt`, is polled once and delivers value; under V15 the row fails by assertion `wrong terminal channel` on all ten | V15: A on 10/10 | `[M2]` CH (channel oracle). No catalogue mutant makes the no-token edit, so CH is not the discharge | D1 | CL-03 |
| F4 | T10-29: exactly one read-modify-write on the count (H13a). Remainder: section 3, T10-29 | **FORM** | V03 survives all ten; argument E3 (every k) | Pins `fetch_sub` 1, `__credits_` 3, `fetch_sub(1, std::memory_order_acq_rel) == 1` 1; record R3 | V03: 10/10 survive | `[M2]` OD2, OD3 | none | CL-04 |
| F5 | T10-29: "the value it returns is the only finality test" (H13b). Remainder: section 3, T10-29 | **FORM, only at k = 1** | V04 survives all ten; argument E4 | Pin `if (__retire())` 1 and line `if (__retire()) {`; record R4 | V04: 10/10 survive | `[M2]` `final_by_last_claim` (k = 2 analogue) 31/146, H1 | none. At the first k ≥ 2 source every FORM tag is re-evaluated and this clause needs the non-final-retirement C++ row with V04 as positive control (S8) | CL-05 |
| F6 | T10-34 progress, T10-65: the start retry terminates (H2) | OBS (progress), scope S4 | V13 does not survive (step 0: T on all ten, step 3: named deadline assertion on D19 on all ten). An unclassified timeout discharges nothing | [Step 5] L1 labels the split `alloc_block` on entry, once, not at resumption or on a retained hit. The reached-edge self-test also checks the immediate and retained branches of `sample_T`, `alloc_block` and `make_core`. L1 kills `retained_block_recheck` 5/154. The mutant permits a call-free recheck on any retained block; V13 is that loop with the core still null. Witness `retained_block_recheck.m04_core_transient.sc`: 16-step prefix and closed walk `[t0:alloc_block]`. L1 also kills `retained_target_recheck` 6/154 and `retained_core_recheck` 4/154. The recurring proxy-poll control passes with its scope tag and no FAIR set. L1 discharges progress, with the start-retry ranking argument and finite-end checks (F20) | V13: step-3 A on D19 on 10/10 | P6 named corroboration: `start retry did not finish before the row deadline` | D19 (corroboration) | CL-14, CL-15 |
| F7 | T8-11: after a spurious weak failure, elect again with a strong exchange (H3) | OBS (progress), scope S4 | V05 survives all ten, but permits unbounded spurious retry; survival supplies no input-based equivalence | `[M2]` L1 kills `weak_election_stutter` (V05's counterpart) 2/146: `m06_fair_weak_start.sc`, `m04_weak_retry_t1.sc`. **Limit:** L1 does not judge the prescribed kind of the immediate next exchange. The verifier's bounded edit (weak, weak, strong) is a limit by the equivalent-edit route: argument E7, covering invariant L1, failing combined control `weak_election_stutter` (the edit without its bound) | V05: 10/10 survive | Pins `compare_exchange_weak` 0, `compare_exchange_strong` 2 (regression locks) | none | CL-07 (changes from FORM to this OBS limit) |
| F8 | T8-17, T8-49: the detacher is called only after this slot's launcher returned (H4a) | OBS | V06 does not survive (C, K, D on five configurations); undefined behaviour in production | **None today.** `[plan]` P1 must kill V06 by its named assertion on all ten, including those that show C, D or K today | V06: C llvm, gcc-exec; K tsan; D asan, G-A; **survives zig, G-U, msvc, mac23, mac26** | the crashes | D1, D4, D5 | CL-06 |
| F9 | T8-45, T8-49: no detach of a slot whose launcher threw (H4b) | OBS | V07 does not survive (K, D on three configurations); a launcher failure is an I1a input | **None today.** `[plan]` P1 must kill V07 by its named assertion on all ten | V07: K tsan; K, D asan, G-A; **survives llvm, zig, gcc-exec, G-U, msvc, mac23, mac26** | the crashes; P2's postcondition | D5–D8; legal control D9 | CL-06 |
| F10 | T10-11 "then it returns", T10-13, T10-48: the publishing invocation never waits (H5) | OBS; never a prose limit; progress part under S4 | V10 does not survive (unnamed timeouts). V10b and V18 survive all ten but each waits, so those survivals establish no equivalence | [Step 5] N8 (c) records the publishing unlock and requires the publisher’s next backend action to issue its actual notification. It kills the bounded V18 counterpart `publisher_polls_before_notify` on 142/154 configurations. Witness: `publisher_polls_before_notify.m06_nested_term_w1.sc`. [B′] N8 (b) checks return after notify and kills `publisher_polls_until_taken` (V10) and `publisher_polls_until_deadline` (V10b), 142/154 each; (a) checks wait objects and kills `publisher_waits_terminal_or_deadline` 142/154, `nested_wait_child_terminal` 7/154, `…_queued` 5/154, `…_ret_kept` 7/154. [M2] `nested_handoff_wait` 5/146. In B′, N8 (b) reports `nested_publisher_helps` before H2; its eleven H2 first reports are M2 history | V10: D18 times out on all ten (unnamed); its `01_ordinary-allocations` child timed out, not crashed, on all nine applicable configurations in step 0, step 3 and the post-fix replay (tsan skips it). V10b: 10/10 survive. V18: every C++ run row passes on all ten in the owner’s step-5 pre-fix and post-fix replays (review records, the step-5 pre-fix lane summary; `variants/OUTCOMES.md`) | P5 (timeout only); pin group D | D18 (corroboration) | CL-13 |
| F11 | A-3: a finite wait inside the replaceable allocator is permitted (H5, false rejection) | under A-3, section 4 | The premise is ASSUME; that the oracle accepts a finite independent allocator wait is a model fact | [Step 5] All four `m06_*spill_gate*` scenarios pass in SC and SC-HB with N8 (a), (b) and the new unlock-to-notify clause (c) active. The wait is inside the open allocator call, before notification is due, unlike V18’s post-unlock backend polling killed by (c) (F10) | none | — | none | CL-13 (iv) |
| F12 | T10-12: the predicate is read under the queue mutex (H6; local predicate-ownership check carried to I1b) | OBS | An unlocked read is a data race where it conflicts | `[V]` HB kills the verifier's `h6_peek_after_unlock` (a discarded predicate read after the unlock, the unlink left protected) in 21/146, including `m01_two_ord_w2.sc_hb`. The edit is not in the catalogue and has no tracked source variant. Where the read does not race it is not judged: carried to I1b | none | `[M2]` L2, L3 | none | CL-16 |
| F13 | T10-14 (H6, second half) | not a finding | — | section 3, T10-14 | none | — | none | — |
| F14 | T10-11: the wake is `notify_all` (H7) | OBS | V14 changes every publication and corresponds to `single_wake`; two parked workers are possible at k = 1, so no equivalence argument exists for V14 | `[M2]` N6 and W1 kill `single_wake` 76/146 (41 at k = 1; these are model kills, no C++ row fails). **Limit:** H7's own edit, a worker-publisher's `notify_one` with exactly one parked peer, by the equivalent-edit route: argument E6, covering invariant W1 (T10-46, T10-62), failing combined control `nested_notify_one` (1/146, N6, `m06_nested_term_w3.sc`) | V14: 10/10 survive | Pins `notify_one` 0, `notify_all` 3, line `__core.__cv_.notify_all();`; the `notify` anchor | none in I1a. I1b: the wake row with V14 as positive control | CL-12 |
| F15 | J-T8-2, T8-45: only fully constructed resources are retained (H8) | OBS | V08 gives a named P3 failure on nine configurations in step 3. The fix pass strengthens the same seam and adds an unrelated-array negative control | [M2] D3 kills `unallocated_slot_block_retained` 2/146 (`m04_block_transient.sc`, `.sc_hb`) where a later attempt reuses the pointer, and `core_pointer_before_construction` 2/146. On the no-reuse trace the retained state differs and D3 does not report it; this is a boundary, not an equivalence. [C++] Strengthened P3 checks the engine’s retained slot pointer against array allocations observed on the submitting thread during the retry at `make_core`, before a slot reference can be formed. V00 passes on D10; an unrelated array allocation does not satisfy the assertion in the negative control. D11 and D12 are unchanged | V08: named P3 assertion on D10 on the nine configurations where it runs, in step 3 and in the post-fix replay (`variants/OUTCOMES.md`); D10 skipped under tsan | — | D10; controls D10 (V00), D11, D12 | CL-08 |
| F16 | T10-06, T10-36: a throwing spill allocation gives `set_error(E)` once, synchronously, nothing published, no retry (H9) | OBS; "error channel preserved" is never a prose limit | V11 killed by assertion. V19 passes every C++ run row on all ten before the P4 change | [C++] D14 and D15 separately kill V11 with `error not synchronous on the publishing invocation or polled before error` on all nine where they run (step 3). P4 installs a scoped, finite, nonallocating returning `new_handler` in both D16 and D17. With the handler, D16 requires one attempt, the original exception once on the caller thread, nothing published and zero handler calls. D17 is the passing control with the handler installed. The model does not judge throwing attempts | V11: D14–D16 named kills, nine in step 3. V19: D16 fires `spill allocation attempted more than once` on the nine where it runs and D17 passes, in the post-fix replay (`variants/OUTCOMES.md`) | — | D14, D15; D16, D17 | CL-10 |
| F17 | T10-05: at most one allocation per operation, attempts included (H9; the model's attempt count is an I1b obligation) | OBS | Same edits as F16 | [C++] P4 counts attempts in D16 and D17 with the returning handler installed (F16). [M2] R6 judges successful allocations only | V11 and V19, as F16 | pin `operator new` 1 | D16, D17 | CL-10 |
| F18 | T8-59, and T8-39's worker clause: worker entry and the queue loop never read the phase, `W`, `w` or the unpublished core pointer (H10). The prohibition is on the C++ worker entry and queue loop as such. Remainder: section 3, T8-59 handoff and T8-39 exclusivity | **FORM** | V12 (restructured; shape in R5) survives all ten; argument E5 | Pin group E of spec section 8; record R5 | V12: 10/10 survive | `[M2]` S9. **Evidence scope of S9:** the steps the model's `step_worker` executes; there it kills `worker_entry_reads_core_pointer` and `worker_waits_ready_at_entry` 142/146 each. A read outside those steps is not seen by the model | none | CL-11 |
| F19 | T8-13, edge S-2: the failed attempt publishes IDLE with a release store (H11) | OBS | V09 does not survive (S on tsan) | `[B′]` HB kills `idle_store_relaxed` in 8/154, each `HB: unordered access to boot.T`, on the five cross-thread retry scenarios. The pair of the edge is the successful election's acquire, section 3, S-2 | V09: **S2 on tsan**; survives the other nine | `[C++]` P7; pins `memory_order_release` 2, `memory_order_relaxed` 4 | D12, D13 (corroboration; reports required under tsan) | CL-09 |
| F20 | Scope of the drain evidence (H14; I1b obligation). **S4 annotation:** T10-13, T10-34, T10-48, T10-50, T10-65, J-T10-8 and A-2 inherit the analysed-scenario scope for their model evidence; the requirement text is unchanged | OBS (progress), scope S4 | — | [M2], [B′] L1 on the 54 analysed base `sc` configurations, paired with R3 (rejects blocked or stranded ends) and T0 (exactly one terminal at an end). T1 independently rejects a second terminal at entry. A fair-cycle check alone cannot reject a finite stranded end. A-2 is a checked result there | none | three cyclic unclassified `weak_election_stutter` records, recorded | none | CL-14 |

## 3. Signed rows and clauses of the I1a step set

All OBS unless a line says otherwise. Mutant counts are `[M2]` first reports unless tagged. C++ rows listed here are
corroboration, not designated, unless section 6 lists them.

**Start (T8, T9).**

| Parent row, clause (steps) | Kind | Model oracle and catalogue mutants | C++ rows | Cross-reference |
|---|---|---|---|---|
| T8-10 (`submit`, `ph_load`) | OBS | S1: `fast_path_mid_attempt` 16 (S1 11, HB 5), `wake_assumes_ready` 13 | `04_start-success-waiters`, `02_identity-concurrent` | — |
| T8-11, successful election and attempt order (`elect`, `launch`) | OBS | S8: `election_without_acquire` 59, `election_success_acquire_only` 59; S7: `slot_block_allocated_before_T` 59, `attempting_mark_after_hc_sample` 59, `launcher_retried_once` 33 | `04_start-first/-middle/-last`, `04_start-concurrent-ungated` | F7: the retry clause |
| T8-11, failed election: `acquire` on failure and dispatch on the observed value | OBS | HB: `election_failure_relaxed` 7; R3, W3: `election_failure_parks` 19 | `04_start-concurrent-ungated` | T8-43 |
| T8-12, T8-17 (`detach`): a throwing detacher is not a launch failure, counts its worker, launching continues; all T slots give `W = T` | OBS | W4: `detach_in_launch_try` 6 (W4 4, W2 2), `detach_failure_ends_launch` 4; D2: `detach_failure_relaunches_slot` 6; control `destroy_joinable_on_detach_failure` (D1) | `04_detach-retained` | F8, F9: the call position |
| T8-13, T8-14 (`pub_idle`, `pub_ready`, `ph_notify`, `mark_clear`): the owner's end of attempt, then the caller-side error | OBS | N1: `no_notify_after_idle` 26; N2: `error_before_phase_store` 37, `idle_path_keeps_mark` 26, `waiter_shares_failure` 13; W4: `ready_zero_after_slot0_throw` 22, `idle_after_positive_slot_throw` 11; N3, N4, S4 | `04_start-first`, `04_start-middle`, `04_start-core`, `04_start-retry-waiters` | F19: the store order |
| T8-16: no launcher call once READY is published | OBS | S2: `launch_retry_after_success` 9; S1 | `04_start-middle` | — |
| T8-38 (`mark_set`, `mark_clear`, `own_load`) | OBS | S7: `unconditional_mark_clear` 12 (S7 9, R3 3); M1; S5: `reentry_by_any_mark` 26 | `04_start-reentry` | M-08, section 4 |
| T8-39, exclusivity: one attempt at a time; only its owner touches the slot block, the unpublished core pointer and `w` | OBS | S3, S4; S9 (in-stepper): `worker_entry_reads_core_pointer` 142 | `04_start-concurrent-ungated` | F18: the worker clause |
| T8-41 (`w_write`, `pub_ready`, `ph_notify`) | OBS | W2: `ready_before_count` 55, `partial_publishes_target` 11; N1: `no_notify_after_ready` 55; N7: `phase_wake_after_owner_publication` 44; W3: `ready_notify_one` 1 | `04_start-partial-waiters`, `04_start-success-waiters` | — |
| T8-43, T8-55 (`ph_wait`, `ph_wake`): a non-owner waits only while ATTEMPTING and re-reads | OBS | S1: `wake_assumes_ready` 13; R3, W3: `election_failure_parks` 19; S5 | the three `04_start-*-waiters` rows | T8-56 under A-3 |
| T8-47, T8-55, edge S-4 (`inner_error`); T7-05 for the transport | OBS | S5: `reentry_by_any_mark` 26; S6: `inner_error_resets_phase` 11; N1: `inner_error_clears_mark` 11; control `no_identity_reuse_edge` | `04_start-reentry` | boundaries below |
| J-T8-1 (`sample_T`) | OBS | S7: `target_resampled_every_attempt` 24 | `04_start-zero`, `04_start-one` | — |
| J-T8-2, T8-45, T9-01: constructed once, retained, never destroyed (`alloc_block`, `make_core`) | OBS | D2: `slot_block_reallocated_on_retry` 22, `core_rebuilt_on_retry` 20; D1 controls (`destroy_*`) | `04_start-retry-waiters`; `04_start-retry-block-control` (negative control) | F15: what a failure leaves |
| T8-59, entry-argument handoff: everything the worker needs is an argument of the `std::thread` construction; edge S-3; A-1's first step (`enter`) | OBS | HB: `entry_written_after_construction` 27; control `no_construction_handoff` | TSan configuration | F18: the no-read clause; A-1, section 4 |
| Edge S-1 | OBS | HB with W2, S1: `fast_path_mid_attempt` (HB 5) | TSan configuration | — |
| Edge S-2: release store of IDLE → the **successful** election RMW | OBS | HB: `[B′]` `idle_store_relaxed` 8 with S8's acquire check on the successful election (`election_without_acquire` 59, `election_success_acquire_only` 59) | P7 rows | F19 |
| Edge S-5 | OBS | W3, N1, as T8-13 and T8-41 | waiters rows | — |

**Publication, queue, activation, cleanup (T10).**

| Parent row, clause (steps) | Kind | Model oracle and catalogue mutants | C++ rows | Cross-reference |
|---|---|---|---|---|
| T10-02, ordinary record count k = 1 (`size`, I1a form) | OBS | P3 checks the bound on `k`; an ordinary operation has `k = 1`, bound 1. `__engine::__prepare` copies the fixed `const std::size_t __chunk = 1;` (the first `size` anchor) into the header, and ordinary activation does not use it | `01_ordinary-fit-spill` (`fit/spill submission must link exactly one record`) | — |
| T10-02, T10-03, T10-07 bulk sizing; T10-17 bulk `n = 0` | I1b | `ceil_div_overflow` runs in the bulk branch only; no I1a source | — | I1b |
| T10-04, T10-05: the fit decision in `__fit` for I1a-01's cases (exact fit, adjusted fit, one byte short, empty span; `s` untouched on a spill) | OBS; the byte arithmetic is **not judged by the model** (byte layout is outside it); the model judges the spill accounting that follows the decision (next line) | none | `[C++]` V16 dies by assertion `unexpected allocation on warm submitting thread` in `01_ordinary-allocations` on the nine configurations where it runs. Legal control: V00 on the same row and case (exact fit: no allocation, one linked record). Seam evidence: the probe's allocation count and the existing `fit/spill submission must link exactly one record`. Fixture cases of `ordinary_fit_spill`: exact fit, adjusted fit (`subspan(1)`), one byte short, empty span; `spill wrote to the short span` | D3 |
| T10-07, the alignment adjustment in `__fit` (`std::align`) | **I1b** (amendment A1): the signed fixture plan puts T10-07 in I1b-02 and I1b-05; I1a-01 lists T10-04 and T10-05 only. Not judged by the model | none | I1a corroboration only. The adjusted-fit case passes under V00. V17: UBSan reports the misaligned construction in `01_ordinary-fit-spill` and `-allocations` on asan and G-U (S2); zig traps there (P2), because its UBSan runs in trap mode and traps at the misaligned construction inside `schedule`, before any test code can run; V17 survives the other seven, where `[plan]` P8 is to kill it. Open point for I1b: section 8, item 8 | D2 (corroboration) |
| T10-05, one spill allocation with no lock held; freed before the terminal (`spill`, `cl_free`) | OBS | R6: `spill_although_fit` 130, `spill_allocated_twice` 4; R4: `free_after_terminal` 4; L2 | `01_ordinary-allocations` (`tsan-skip`) | F17 |
| T10-08, T10-10, T8-46: no poll before publication; no replaceable or user code under the queue mutex | OBS | P2: `prepublication_poll` 35; L2: `activate_under_lock` 134, `translated_sample_under_queue_mutex` 4; L3: `re_entry_under_lock` 8 | `01_ordinary` (`polls == 0` while queued) | F-1, F-2, section 4 |
| T10-09 (`init`, `q_lock`, `link`, `q_unlock`) | OBS | P1: `non_atomic_publication` 35, `split_publication_preaccounted` 35; L3: `link_outside_lock` 134, `init_under_queue_mutex` 134, `fast_path_takes_queue_lock` 111; Q2: `batch_linked_at_head` 17; K3: `credits_init_one` 35 | `01_ordinary`; V99 (entry into `__publish`) | — |
| T10-11, the wake is made, nothing of the operation is touched after the unlock, then the return (`notify`, `ret`) | OBS | N5: `drop_wake` 134, `skip_notify_on_worker` 11; H1: `publisher_held_credit` 134, `notify_via_block` 134 | `03_progress-*` | F10, F14 |
| T10-46 (cited by T10-11 and A-2): no lost wake | OBS; fairness-free safety; never a prose limit | W1: `spin_before_wait` 130; `single_wake` | `03_progress-*` | — |
| T10-12, park and re-check (`pop`, `pred`, `wait`, `wake`) | OBS | Q1: `wait_without_recheck` 132; control `predicate_respin_holding_mutex` (L1) | `03_progress-first/-second`, `06_exit-empty` | F12 |
| T10-14, unlink under the mutex, unlock before the activation (`take`, `w_unlock`) | OBS | HB, Q1: `pop_outside_lock` 77 (HB 40, Q1 37); Q2: `take_from_tail` 52; L2: `activate_under_lock` 134 | `03_progress-drain-one` | F13 |
| J-T10-6 (`act`) | OBS | H1 holder table: `record_read_after_terminal` 134, `poll_after_terminal` 35; control `delayed_first_activation_access` | `05_destroy-*` | — |
| T10-15, T10-64 (b) (`poll`, `poll_obs`, `poll_ret`) | OBS | PQ1: `discarded_second_query` 88; PQ2: `skip_poll_after_park` 88; TK1: `cf_token_kept_past_decrement` 11; T7; PQ6 | `05_destroy-stopped`; `01_ordinary` | F2, F3 |
| J-T10-2, T10-16, edge E-3: the mark is written on stop, before the writer's decrement (`mark`) | OBS | PQ4: `drop_dequeue_decision` 9, `cf_mark_after_own_retire` 9, `cf_decision_in_local` 9; CH (carrier) | `01_ordinary`, `05_destroy-stopped` | F1 |
| T10-29, edge E-2: release, ordering and lifetime (`retire`): every access of the activation precedes its decrement; the decrement acquires; the count is not loaded again | OBS | OD2: `second_count_load` 134 (OD2 99, H1 35), `retire_load_store` 134, `final_count_recheck` 134; OD3: `retire_without_acquire` 134, `cf_release_by_store` 88; K1–K3; `terminal_before_last_exit` 46 (H1 31, T2 15) | every row with a terminal | F4, F5 |
| T10-31 (`cl_read`, `cl_destroy`, `cl_free`, `terminal`) | OBS; "terminal exactly once" and "no access after block release" are never prose limits | R1: `spill_flag_read_after_destroy` 134; T6: `read_terminal_data_after_destroy` 134; H3: `cleanup_polls` 134, `final_repolls_in_cleanup` 134; OD1: `final_cursor_read` 134; T1 | `05_destroy-value/-stopped/-retry/-nested`; address configurations | — |
| T10-36 (`terminal`, caller side): only error, only before publication, on the submitting thread | OBS | T3, T4, T8; N2: `error_before_phase_store` 37 | `04_start-first`, `04_start-reentry`, the spill rows | F16 |
| A-2, T10-34 (every step): safety, at most one terminal; progress, exactly one | OBS; A-2 is a checked result, never ASSUME; progress under S4 | T1; L1 with R3 and T0 on the analysed configurations; controls `fair_spin_idle_sleeper`, `[B′]` `fair_spin_through_poll`, `no_first_step`, `outside_contract_cx1` | `03_progress-drain-*` | F20 |
| T10-13, T10-48, J-T10-8 (nested publication; what is safety and what is progress) | OBS; progress under S4 | `[B′]` N8; W1; L1 with R3, T0, T1 on `m06_nested_*` | `05_destroy-nested` | F10, F20 |
| T10-50, T10-65 | T10-50's cursor loops are I1b; T10-65 is the scope statement of F20 | — | — | F6, F20 |

**Boundaries the step document invokes (not rows of the step set; no kind).**

| Row | Where invoked | Carried by |
|---|---|---|
| T8-34, the policy seam (`hc`, core construction, launcher, detacher) | STEPS-I1, "What the fragments leave to the implementer"; `sample_T`, `make_core`, `launch`, `detach` | the fixtures' counting policy (I1a-04); P1 and P3 use this seam |
| T7-05, error transport and the lean source rule | `inner_error`: `__reentry` is thrown and caught inside `__submit` | I1a-07 object inspection; section 3, T8-47 |
| T10-52, recording by the test policy only | `__on_publish`, `__before_phase_wait`, `__observe_park` are empty in production | Group D pins `__on_publish` and `__before_phase_wait`, not `__observe_park`. The latter is reviewed at its empty production definition and its two call sites bracketing the condition-variable wait (`default_pool.cpp` lines 138, 140, 182). The test policy records the parked count (`test_execution_parallel_backend_provider.cpp`, `test_policy::__observe_park`) |

## 4. Assumptions and contracts those rows rely on

| Row | Kind | Statement and basis | What stays checked |
|---|---|---|---|
| A-1, first step | ASSUME (platform) | Every successfully launched worker eventually takes its first step; `[intro.progress]` | control `no_first_step`; recorded per platform by `03_progress-*` |
| A-3, foreign code returns | ASSUME (program) | Foreign code returns in finite time **and does not wait for a submission to this backend**, directly or through the dependency T8-56 describes (another thread that may be submitting, a third thread, a lock held across a submission). Covers `execute`, the query behind a poll, the terminal, the replaceable allocation and deallocation functions and the `new_handler` | control `outside_contract_cx1`. A finite, independent allocator wait is permitted: F11's four passing scenarios |
| A-4, scheduling | ASSUME (platform) | signed | justice premise of L1 |
| A-5, mutex admission, with T10-65's "contention ends" | ASSUME (platform) | signed; wording reconciled by spec section 6 | `excluded_by_admission`, `mutex_contention_never_ends`, reported with witnesses |
| F-2, J-T10-7 | ASSUME (platform and library) | Locking, unlocking, waiting on and notifying the pool's mutex and condition variable do not fail; a failure is `terminate`, outside the channel model | — |
| F-3 | ASSUME (SPI contract) | `r.execute` and `r.try_query` do not throw (`noexcept` in the SPI) | the signature |
| M-08, ordered `std::thread::id` reuse (`own_load`) | ASSUME (platform) | DECISIONS-T0, "I1-M round 2 review". No fixture can carry it: it is recorded in the conformance ledger and the DEVIATIONS banner in the I1a landing | control `no_identity_reuse_edge` (S5) |
| J-T9-6, T9-41 | ASSUME (platform) | The reliance of the exit fixtures cited above (`06_exit-*`): workers and a late `notify_all` use never-destroyed objects while static destruction completes. A clean exit is an observation, not a discharge | ledger entry |
| F-1 | OBS (design duty) | Backend bookkeeping allocates nothing | L2; `01_ordinary-allocations` |
| A-2 | OBS (checked result) | section 3 | — |
| T10-46 / W1 | OBS (fairness-free safety) | section 3 | — |

## 5. C++ artefacts planned in step 2

Test design stays with the owner; what follows is what each artefact must be for its table entry to hold. Every
assertion uses the fixture's `require`, which ends the process, so no catch handler can swallow it.

| # | Artefact | Design | Must kill | Required on | Controls and seam evidence |
|---|---|---|---|---|---|
| P1 | Detach eligibility assertion: `detach on a slot that was not launched or was already detached` | The provider records **that exact slot** as eligible only after `base::__launch` returns. At the **first instruction** of the test detacher, before `controls.detach`, `base::__detach` or any handle access, it requires the slot to be eligible and consumes the eligibility. `launches` and `started` are not used: `launches` increments before an injected throw and `started` is an aggregate | V06 (first detach precedes the launch of slot 0) on its rows; V07 (detach in the launcher's handler, on the saved slot reference) on the launcher-fault rows | **all ten**, including the configurations that show C, D or K today | Legal control for V07: `04_detach-retained` (the **detacher** throws after a successful launch; eligible, consumed, passes). Seam evidence: the eligibility record of the slot |
| P2 | Postcondition `detach_attempts == started` (`detach attempts differ from started workers`) | End-of-row inspection on rows that end normally. It is a postcondition on passing runs. **No claim that it fires in a run P1 has already ended, and no independent kill is claimed** | — | wherever those rows run | `04_detach-retained` (3 = 3) |
| P3 | H8 assertion: `retry did not allocate the slot block after its allocation failed` | In D10, before the engine can form `__slots_[__private]`, the retry’s `make_core` seam requires that the exact slot pointer retained by the engine lies inside an array allocation observed on the submitting thread during that retry | V08 | the nine configurations where the row runs (`tsan-skip`) | V00 passes on D10. The unrelated-array negative control confirms an allocation alone cannot satisfy the predicate. D11 legal reuse and D12 (CTest requires its child to fail after discarding a valid block) are unchanged |
| P4 | Spill one-shot pair `05_spill-one-shot` and `05_spill-one-shot-control` (D16, D17) | Scope a finite, nonallocating `new_handler` that returns in both rows. D16 requires one attempt, the original exception once on the caller thread, nothing published, and zero handler calls. A second aligned attempt fails with `spill allocation attempted more than once` | V11 and V19. In the post-fix replay V19 fires D16’s named assertion on all nine | the nine configurations with allocation replacements | D17 passes with the handler installed: one allocation, one publication, free before terminal entry. Attempt count, exception identity, caller thread, publications and handler count are checked in the failure case |
| P5 | W = 1 nested row, existing `05_destroy-nested` | unchanged | corroborates F10 for an unbounded wait (V10 times out; V10b passes) | all ten | discharges nothing |
| P6 | `start-core` watchdog: a named deadline assertion in `04_start-core` in place of the CTest limit | — | Named corroboration of F6: V13 fires `start retry did not finish before the row deadline` on D19 in step 3 | all ten | L1 discharges progress |
| P7 | TSan retry rows, existing `04_start-retry-ungated` and `04_start-retry-block-control` | unchanged; both rows run on all ten | corroborate F19 (V09) | the data-race reports are required under tsan | — |
| P8 | Alignment corroboration in `ordinary_fit_spill` (rows `01_ordinary-fit-spill` and `-allocations`), adjusted-fit case. **Corroboration only; discharges nothing in I1a** (amendment A1) | Before each submission the fixture fills the whole buffer with a non-zero sentinel whose low bit is set (for example `std::byte{0xA5}`); the existing short-span check compares against the same sentinel. **Right after `schedule` returns**, while the blocker holds the only worker (only the publishing invocation has touched the block, and no atomic read-modify-write on it has run), a process-ending assertion `block placed before the aligned address` requires that the span's bytes before the first address aligned to `block_alignment()` still hold the sentinel. A zero fill would not do: the block's first member is a zero-initialised atomic, so under V17 those bytes would be rewritten with zeros and the check would pass (amendment A2) | V17 | the seven configurations where V17 runs silently today: llvm, gcc-exec, tsan, G-A, msvc, mac23, mac26. On asan and G-U the UBSan report precedes it; on zig the trap does | Legal control: V00, same row and case. Seam evidence: the existing `fit/spill submission must link exactly one record` |

## 6. Frozen designation list

One list. From the signing of this table each entry keeps its registration on every configuration where it runs;
removing, skipping or changing the policy of one touches a gate artefact (S2 (a)). Test policies, from
`test/execution/parallel_backend.cmake`: **D** direct test, `TIMEOUT` 30 s (31 under TSan); **W** child wrapper
(`parallel_backend_child.cmake`), child 30 s, outer 35 s (31 and 36 under TSan); **A** as W with
`ALLOW_ALLOCATION_SKIP` and `SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable"`; **X** as
W with `EXPECT_FAILURE`. Every entry also has the sanitizer `FAIL_REGULAR_EXPRESSION` and `FIXTURES_REQUIRED` on the
controls. "9" = all but tsan.

| # | CTest name | Role | Registered today | Runs on | Policy |
|---|---|---|---|---|---|
| D1 | `execution_i1a_01_ordinary` | F3: V15, assertion `wrong terminal channel`. P1: V06 row | yes; P1 `[plan]` | 10 | D |
| D2 | `execution_i1a_01_ordinary-fit-spill` | P8: corroboration for T10-07's alignment adjustment (carried to I1b), V17; legal control V00 | yes; P8 `[plan]` | 10 | D |
| D3 | `execution_i1a_01_ordinary-allocations` | T10-04/05: V16, existing assertion `unexpected allocation on warm submitting thread`; legal control V00 on the exact-fit case | yes | 9 | A |
| D4 | `execution_i1a_03_progress-first` | P1: V06 row | yes; P1 `[plan]` | 10 | D |
| D5 | `execution_i1a_04_start-first` | P1: V06 row and V07 launcher-fault row (slot 0); P2 | yes; P1, P2 `[plan]` | 10 | D |
| D6 | `execution_i1a_04_start-middle` | P1: V07 launcher-fault row (slot 1); P2 | yes; `[plan]` | 10 | D |
| D7 | `execution_i1a_04_start-last` | P1: V07 launcher-fault row (slot 2); P2 | yes; `[plan]` | 10 | D |
| D8 | `execution_i1a_04_start-persistent` | P1: V07 launcher-fault row (slot 0, every attempt) | yes; `[plan]` | 10 | D |
| D9 | `execution_i1a_04_detach-retained` | Legal control of P1 for V07 (throwing detacher after a real launch); P2 | yes | 10 | D |
| D10 | `execution_i1a_04_start-block` | P3: V08; passing same-branch control V00 | yes; P3 `[plan]` | 9 | A |
| D11 | `execution_i1a_04_start-retry-waiters` | P3: legal reuse case | yes | 10 | D |
| D12 | `execution_i1a_04_start-retry-block-control` | Negative control (expected failure `retry replaced the retained slot block`). P7: V09, TSan data-race report required under tsan | yes | 10 | X |
| D13 | `execution_i1a_04_start-retry-ungated` | P7: V09, TSan data-race report required under tsan | yes | 10 | D |
| D14 | `execution_i1a_05_destroy-external-spill` | F16: V11, existing assertion `error not synchronous on the publishing invocation or polled before error` | yes | 9 | A |
| D15 | `execution_i1a_05_destroy-nested-spill` | F16: V11, same assertion | yes | 9 | A |
| D16 | `execution_i1a_05_spill-one-shot` | P4: V11 | **no: step-2 work** | 9 | A |
| D17 | `execution_i1a_05_spill-one-shot-control` | P4: legal control | **no: step-2 work** | 9 | A |
| D18 | `execution_i1a_05_destroy-nested` | P5: corroboration for F10 | yes | 10 | D |
| D19 | `execution_i1a_04_start-core` | P6: V13 fires the named deadline assertion on all ten (named corroboration for F6, not the progress discharge) | yes; watchdog `[plan]` | 10 | D |

Reached-branch evidence for the P1 rows today: under V06, D1, D4 and D5 end in D on asan and G-A; under V07, D5 to D8
end in D there and D9 passes.

## 7. Discharge status by evidence source

| Evidence source | Rows it discharges |
|---|---|
| `[M2]` reviewed package | every OBS line of section 3 that names a catalogue mutant without another tag; F7 (L1, `weak_election_stutter`); F14 (N6, W1, `single_wake`); F15 on reuse (D3) |
| `[V]` verifier | F12 (`h6_peek_after_unlock`, HB 21/146) |
| `[B′]` prototype, to be confirmed on the implementer's tree | F6 (L1 with executed-call labelling), F10 and F11 (N8 on `inv`, the four allocator-wait scenarios), F19 and edge S-2 (`idle_store_relaxed`) |
| `[C++]` step-0 replay | F3 (`01_ordinary`, V15); F16's existing kills (V11); the T10-04/05 fit clause for V16 |
| `[plan]` step-2 C++ | F8, F9 (P1); F15's named kill of V08 (P3); F16's control and seam evidence and F17 (P4). P8 is corroboration for T10-07's alignment adjustment, which is carried to I1b |
| Pin and record | F1, F2, F4, F5, F18 |

**Rows without an admissible artefact.** None lacks both an existing and a planned one. F8 and F9 have none today:
a missing named kill of V06 or V07 on any of the ten after the recheck is option 1. Under TSan nothing kills V08, V11
or V16; the nine-configuration scope accepts that. T10-07's alignment adjustment is carried to I1b and not discharged
in I1a (section 3; amendment A1). Later acceptance gates remain: the implementer's comparison, the ranking argument,
the four passing allocator-wait scenarios, the named kills and controls of P1 to P4, P8's corroborating kills, and the
landing-tree replay.

**Requirement on the pins (owner's to hand to the implementer).** The pins of the FORM rows are accepted only if the
stripper rejects a string or character literal left unclosed at end of file, rejects raw strings, and the check runs
on every `check.py` entry point including `--steps` (erratum E4). The specification prototype falls through on an
unclosed literal.

## 8. Rulings recorded

1. F7 is OBS; CL-07 follows this table. E7 covers only the bounded weak, weak, strong edit.
2. P3, P4 and V16 take the nine-configuration scope; P1 is required on all ten. P8 is corroboration (amendment A1).
3. K and D discharge nothing. `DEADLYSIGNAL` itself is not in the rows' failure regex; the accompanying
   `ERROR: AddressSanitizer` line is, so such a run fails its row without diagnosing the signed duty.
4. F14 is OBS; E6 covers guarded H7 only.
5. F5 is FORM only at k = 1.
6. Clause splits keep the parent ID, a cross-reference and an artefact.
7. Both macOS modes and both GCC helper configurations stay separate measured configurations of their signed lane.
8. T10-07's alignment adjustment is carried to I1b with V17 recorded (amendment A1). **Open policy point for I1b,
   the user's to decide:** on a configuration whose sanitizer runs in trap mode (zig), no named failure can precede an
   edit whose distinguishing behaviour is itself the trapped undefined behaviour. The kind gate as signed counts a
   trap as no named failure, so it has no admissible C++ artefact for such an edit on that configuration. I1b's
   artefact for this clause needs that ruling first.

**Counts.** Section 2: FORM 5 (F1, F2, F4, F5, F18), OBS 13 (F3, F6–F10, F12, F14–F17, F19, F20); F11 sits under A-3
and F13 is not a finding. Section 3: OBS 34 (17 start, 17 publication and later); two lines are I1b or scope
references and three are boundaries, without a kind. Section 4: ASSUME 8, OBS 3 (already counted in section 3 for A-2
and T10-46; F-1 adds one). **Totals: OBS 48, FORM 5, ASSUME 8.** Amendment A1 adds one I1b line (T10-07's alignment
adjustment), so section 3 has three I1b or scope lines; the totals do not change.

## Appendix · equivalence arguments

- **E1 (V01).** In I1a every operation is claim-free with one record (`__prepare`: `__quota` 1), so one activation.
  `__stopped_` is initialised `false` by the publishing invocation when it constructs the block, before publication,
  and that write is ordered before the sole worker activation by the queue mutex. Its only other writer stores
  `true`. V01 stores `false` into an object that holds `false`, on the thread of the sole activation, before that
  activation's decrement; the only reader is `__finish`, later on the same thread. No value changes, no second thread
  accesses the object after publication, no ordering is added.
- **E2 (V02).** The added sample's result is discarded, so it feeds no decision; `stop_requested()` on a
  `std::inplace_stop_token` is `noexcept`, takes no lock, registers nothing and writes nothing. The value V02 returns
  is the second sample, taken inside the same poll after the one `try_query`. A poll's sample may legally be taken at
  any instant between the query and the return, so every result of V02 is a result of the original with its single
  sample scheduled at that instant. The receiver sees one `try_query` in both.
- **E3 (V03).** `fetch_sub(0, acq_rel)` stores the value it read and its result is discarded, so the count's values
  and the value the real decrement returns are unchanged at every k. It is one more event in the count's
  modification order. The ordering it adds is redundant on the correct path: correctness needs only edge E-2, which
  the real decrements supply, and the same thread's real decrement follows immediately with the same order. At k = 1
  the publishing thread initializes the count before publication and only the sole activation’s worker touches it
  after publication. Added ordering can hide a missing acquire but cannot create a behaviour.
- **E4 (V04).** `__k` is `min(__quota, __workers)` with `__quota` 1 and `__workers` ≥ 1 after a successful `__admit`,
  so the count starts at 1, one record is published and its one activation's decrement returns 1. `if (__retire())`
  is therefore always taken and V04's unconditional `__finish()` executes the same statements in the same order.
- **E5 (V12).** The added member is written once, by the attempt owner that constructs the core, before launching any
  worker over that core. A worker's read of it is ordered after that write by edge S-3, and through S-2 first when a
  later attempt on another thread launches the worker over a retained core. The load's value is discarded and a load
  writes nothing; it only adds an acquire edge to the worker. No decision, value or wake depends on it. This is a
  direct worker-entry load, unlike re-entry through a receiver callback after the queue unlock.
- **E6 (guarded H7 only).** A publishing invocation on a worker that calls `notify_one` when exactly one peer is
  parked and unnotified wakes the same set as `notify_all`; the model's graph is identical. Without the guard it is
  `nested_notify_one` and fails N6. E6 says nothing about V14, which changes every publication.
- **E7 (the bounded weak, weak, strong edit only).** The bound: after one further spurious failure on an unchanged
  IDLE, the next exchange is strong; a failure that observes a changed phase re-dispatches as before. The edit
  therefore adds at most one failed exchange, which writes nothing, per election, and the retry stays finite. Without
  the bound it is `weak_election_stutter` and fails L1. E7 says nothing about V05.

There is no E8. The no-reuse trace of H8 is a boundary of D3 (F15), not an equivalence.

## Change log (r1 → r2), by Astra's findings

| Finding | Change |
|---|---|
| Blocking: F8, F9, P1, P2 | P1 redesigned on per-slot eligibility recorded after `base::__launch` returns and consumed at the detacher's first instruction; process-ending; required on all ten. V06 rows (D1, D4, D5) and V07 launcher-fault rows (D5–D8) designated separately; `04_detach-retained` is V07's legal control. P2 is a postcondition with no kill claimed |
| Blocking: F15, P3 | P3 moved to the retry's `make_core` seam with a slot-array probe armed for the second submission, before the slot reference is formed; V00 on the same row is the passing control; `04_start-retry-waiters` is the legal reuse case; `04_start-retry-block-control` is a negative control |
| Blocking: F3, F12 | F3 discharged by `01_ordinary` with V15 on all ten, CH as corroboration. F12 cites the verifier's `h6_peek_after_unlock` (HB 21/146); `pop_outside_lock` moved to the T10-14 line; the local check is carried to I1b |
| Blocking: sizing | The line is split: ordinary k = 1 under P3 with the fixed `__chunk` anchor; bulk sizing to I1b; the `__fit` clause is OBS outside the model, with V16 (existing assertion, nine) and V17 (P8, all ten) |
| Blocking: section 3, F18, F20 | Added T8-12, T8-14, T8-16, T8-55, T9-01, T8-39 exclusivity, T8-59 handoff, E-2, E-3, T10-08, T10-10, T8-46; boundaries T8-34, T7-05, T10-52; T10-17 marked I1b; `step_worker` is F18's evidence scope; S4 annotations on T10-13/34/48/50/65, J-T10-8, A-2; L1 paired with R3, T0, T1 |
| Blocking: assumptions, F11 | Added F-2/J-T10-7, A-3 in full with T8-56, M-08's ledger and DEVIATIONS destination, J-T9-6/T9-41; F-1, F-3, A-2 and W1 labelled; the finite allocator wait is F11's passing control |
| Blocking: F15/E8 | E8 removed; the no-reuse trace is D3's boundary; D3 discharges on reuse; P3 is the named kill for V08 and CL-08 |
| Blocking: designation list | Section 6: one frozen list of 19 entries with name, role, registration, configurations and policy; P4's two rows marked step-2 work; P7's rows run on all ten with the report required under tsan; F17 points to D16 and D17 |
| Non-blocking: labels and totals | F6 (V13 with a null core, the 16-step witness), F7 (the two killing configurations), F10 (N8 (b) before H2 in B′), S-2 and the failed-election line, T10-36 (T8 added), the four first-report totals, V99's role |
| Non-blocking: R1–R5 | E1, E2, E3 tightened here; R5 corrected in `FORM-RECORDS.md` |
| Non-blocking: stripper | Recorded in section 7 as a requirement on the pins |
| Open points 1–7 | Section 8; the fallback FORM record for F7 is removed from `FORM-RECORDS.md` |
| Owner ruling 3 | V16, V17 and P8 added (sections 1, 3, 5, 6) |
| Owner ruling 5 | Evidence source tags throughout; section 7 |

## Owner amendments and signature (2026-12-08)

Amendments made at signing, after the specification role's r2:

- **A1.** T10-07's alignment adjustment (`std::align` in `__fit`) is carried to I1b, and P8 becomes corroboration.
  - **Reason.** Every input that distinguishes V17 makes it construct the block at a misaligned address. Zig's UBSan
    runs in trap mode and traps at that construction inside `schedule`, before any test code can run. No named
    failure is therefore possible on zig, so the r2 ruling "P8 on all ten" could not be met.
  - **Basis.** The signed fixture plan already assigns T10-07 to I1b-02 and I1b-05.
  - **Open point.** Section 8, item 8 records the policy point for I1b.
- **A2.** P8 uses a non-zero sentinel and checks right after `schedule` returns.
  - **Why a sentinel.** The fixture's buffer is zero-initialised. The block's first member, `__cursor_`, is a
    zero-initialised atomic, so under V17 the bytes before the aligned address are overwritten with zeros, and a check
    for untouched bytes against a zero fill would pass.
  - **Why right after `schedule`.** The check runs on the submitting thread while the worker is held. It needs no
    callback, and it precedes every atomic read-modify-write on the block.
- **A3.** Section 1's list of rows with partial lane coverage is completed from every lane's V00 `results.json`.

**Checked by the owner before signing.**
- Section 1 against the step-0 table of `variants/OUTCOMES.md`, cell for cell.
- Lane coverage of D1–D15, D18 and D19 against all ten V00 `results.json` files.
- The reached-branch evidence of the P1 rows on asan and G-A.
- The source line citations of R1–R5.
- That V16 and V17 pass the model's 55 I1a anchors and the 61 counts and 13 lines of the prototype pins, so they
  change no pin.
- Each of Astra's blocking and non-blocking findings against the change log.

**The specification role's four judgement calls are accepted:**
- T8-34, T7-05 and T10-52 as boundaries without a kind;
- F-3 as ASSUME (SPI contract) and F-1 as OBS (design duty);
- D1, D4 and D5 as P1's V06 rows;
- T10-50's cursor loops in I1b.

Erratum E6 to `SPEC-BPRIME-MODEL.md` reconciles the requalification checklist (section 7) with this table.

**Signed by the owner, 2026-12-08.** From this signature the designation list of section 6 is frozen (S2 (a)).
