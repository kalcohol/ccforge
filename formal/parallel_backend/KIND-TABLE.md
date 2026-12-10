# I1a-L step 1 · kind table (revision 2, for the owner's signature)

**Reading rules.**
- “**Cells.** `-` survived; otherwise the classes of the lane table. **Named failures are A (assertion) and S (sanitizer violation report) only.** K (a sanitizer-runtime CHECK), D (a deadly signal the runtime caught), C, T and P mean "did not survive" for the kind rule and discharge nothing.” [signed:KT-r2:13-15#u]
- **Nine-configuration scope.** A row that needs the allocation replacements is registered and skipped under TSan
  (ten such rows, marked `tsan-skip`). This is distinct from the detach obligation (P1), which is required on all ten.
- “**Clause splits.** Where a finding concerns one clause of a signed row, the clause is tagged on its own line under the parent row's ID, with a cross-reference; the remainder of the row keeps its line in section 3.” [signed:KT-r2:19-20]
- “**Evidence source tags.** `[M2]` the reviewed I1a-M2 package and its RESULTS.md; `[V]` the verifier's runs (`VERIFY-M2-FINDINGS.json`), not part of the package; `[B′]` the specification prototype of Part B′, to be confirmed by the implementer's tree; `[C++]` the step-0 replay of the frozen fixtures; `[plan]` step-2 C++ work, unbuilt.” [signed:KT-r2:21-23#u]
- “Kill counts are full-tier "failing / run" with the first-report category. C++ row names omit `execution_i1a_`.” [signed:KT-r2:24#u]

## 1. Recorded variants

| Variant (finding) | llvm | zig | gcc-exec | tsan | asan | G-A | G-U | msvc | mac23 | mac26 | Role |
|---|---|---|---|---|---|---|---|---|---|---|---|
| V01 (H1) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V02 (H12a) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V03 (H13a) | - | - | - | - | - | - | - | - | - | - | form analogue |
| V04 (H13b) | - | - | - | - | - | - | - | - | - | - | “form analogue at k = 1” [signed:KT-r2:33#c11] |
| V05 (H3) | - | - | - | - | - | - | - | - | - | - | unbounded weak retry |
| V06 (H4a) | C1 | - | C1 | K5 | D51 | D51 | - | - | - | - | detach before launch |
| V07 (H4b) | - | - | - | K3 | K1 D26 | K1 D26 | - | - | - | - | “detach after a failed launch” [signed:KT-r2:36#c11] |
| V08 (H8) | C1 | C1 | C1 | - (row skipped) | D1 | D1 | C1 | C1 | C1 | C1 | unallocated block retained |
| V09 (H11) | - | - | - | **S2** | - | - | - | - | - | - | relaxed IDLE store |
| V10 (H5) | T8 | T8 | T8 | T7 | T8 | T8 | T8 | T8 | T8 | T8 | unbounded publisher wait (step-0 child timeout reclassification) |
| V10b (H5) | - | - | - | - | - | - | - | - | - | - | bounded publisher wait |
| V11 (H9) | **A2** | **A2** | **A2** | - (rows skipped) | **A2** | **A2** | **A2** | **A2** | **A2** | **A2** | “spill retried after a throw” [signed:KT-r2:41#c11] |
| V12 (H10) | - | - | - | - | - | - | - | - | - | - | “restructured: phase load at worker entry” [signed:KT-r2:42#c11] |
| V13 (H2) | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | T1 | “spin with a retained block and a null core” [signed:KT-r2:43#c11] |
| V14 (H7) | - | - | - | - | - | - | - | - | - | - | `notify_one` on every publication |
| V16 (fit) | **A1** | **A1** | **A1** | - (row skipped) | **A1** | **A1** | **A1** | **A1** | **A1** | **A1** | “`__space <= __bytes`: an exact fit spills” [signed:KT-r2:45#c11] |
| V17 (alignment) | - | P2 | - | - | **S2** | - | **S2** | - | - | - | “`std::align` dropped: unaligned block in the adjusted-fit case (T10-07, carried to I1b; corroboration in I1a, amendment A1)” [signed:KT-r2:46#c11] |
| V15 | **A40** | **A40** | **A40** | **A31** | **A40** | **A40** | **A40** | **A40** | **A39** | **A39** | “**control**: a null-token poll returns stop; rows fail by `wrong terminal channel`” [signed:KT-r2:47#c11] |
| V18 (F10) | - | - | - | - | - | - | - | - | - | - | step-5 pre-fix: bounded polling between the publishing unlock and notify. N8 kills the model counterpart |
| V19 (F16, F17) | - | - | - | - | - | - | - | - | - | - | step-5 pre-fix: aligned-allocation retry with a returning `new_handler`. [claim:PB-0117] |
| V99 | C46 | C46 | C46 | C37 | C46 | C46 | C46 | C46 | C45 | C45 | “**publication canary**: aborts on entry to `__publish`, before the lock and the link; its survivors are the rows that never enter it” [signed:KT-r2:48#c11] |

## 2. Confirmed findings

| # | Parent row, clause (finding) | Kind | Basis | Artefact | Recorded variant | Corroboration | Designated rows (section 6) | CL |
|---|---|---|---|---|---|---|---|---|
| F1 | “T10-16, J-T10-2: "no stop → nothing is written" (H1). Remainder: section 3, J-T10-2” [signed:KT-r2:63#c1] | **FORM** | “V01 survives all ten; argument E1” [signed:KT-r2:63#c3] | “Pin `__stopped_` 3; record R1” [signed:KT-r2:63#c4] | [claim:PB-0110] | “`[M2]` PQ4 judges the write of `true`” [signed:KT-r2:63#c6] | none | CL-01 |
| F2 | “T10-15, poll definition: one `stop_requested()` per poll (H12a). Remainder: section 3, T10-15” [signed:KT-r2:64#c1] | **FORM** | “V02 survives all ten; argument E2” [signed:KT-r2:64#c3] | “Pins `try_query` 1, `stop_requested` 1; record R2” [signed:KT-r2:64#c4] | [claim:PB-0110] | `[M2]` PQ1 kills a second *query* | none | CL-02 |
| F3 | “T10-15: no token means no stop (H12b; the model's local check is an I1b obligation)” [signed:KT-r2:65#c1] | OBS | “A wrong result changes the terminal channel” [signed:KT-r2:65#c3] | “`[C++]` `01_ordinary`: under V00 its blocker's query returns `nullopt`, is polled once and delivers value; under V15 the row fails by assertion `wrong terminal channel` on all ten” [signed:KT-r2:65#c4] | [claim:PB-0111] | `[M2]` CH (channel oracle) | D1 | CL-03 |
| F4 | “T10-29: exactly one read-modify-write on the count (H13a). Remainder: section 3, T10-29” [signed:KT-r2:66#c1] | **FORM** | “V03 survives all ten; argument E3 (every k)” [signed:KT-r2:66#c3] | “Pins `fetch_sub` 1, `__credits_` 3, `fetch_sub(1, std::memory_order_acq_rel) == 1` 1; record R3” [signed:KT-r2:66#c4] | [claim:PB-0110] | `[M2]` OD2, OD3 | none | CL-04 |
| F5 | “T10-29: "the value it returns is the only finality test" (H13b). Remainder: section 3, T10-29” [signed:KT-r2:67#c1] | “**FORM, only at k = 1**” [signed:KT-r2:67#c2] | “V04 survives all ten; argument E4” [signed:KT-r2:67#c3] | “Pin `if (__retire())` 1 and line `if (__retire()) {`; record R4” [signed:KT-r2:67#c4] | [claim:PB-0110] | `[M2]` `final_by_last_claim` (k = 2 analogue), H1 | “none. At the first k ≥ 2 source every FORM tag is re-evaluated and this clause needs the non-final-retirement C++ row with V04 as positive control (S8)” [signed:KT-r2:67#c7] | CL-05 |
| F6 | “T10-34 progress, T10-65: the start retry terminates (H2)” [signed:KT-r2:68#c1] | OBS (progress), scope S4 | V13 does not survive (step 0: T on all ten, step 3: named deadline assertion on D19 on all ten). An unclassified timeout discharges nothing | [Step 5] L1 labels the split `alloc_block` on entry, once, not at resumption or on a retained hit. The reached-edge self-test also checks the immediate and retained branches of `sample_T`, `alloc_block` and `make_core`. [claim:PB-0187] The mutant permits a call-free recheck on any retained block; V13 is that loop with the core still null. Witness `retained_block_recheck.m04_core_transient.sc`: 16-step prefix and closed walk `[t0:alloc_block]`. [claim:PB-0188] [claim:PB-0189] The recurring proxy-poll control passes with its scope tag and no FAIR set. L1 discharges progress, with the start-retry ranking argument and finite-end checks (F20) | [claim:PB-0112] | P6 named corroboration: `start retry did not finish before the row deadline` | D19 (corroboration) | CL-14, CL-15 |
| F7 | “T8-11: after a spurious weak failure, elect again with a strong exchange (H3)” [signed:KT-r2:69#c1] | OBS (progress), scope S4 | “V05 survives all ten, but permits unbounded spurious retry; survival supplies no input-based equivalence” [signed:KT-r2:69#c3] | [claim:PB-0190] [claim:PB-0088] | [claim:PB-0110] | “Pins `compare_exchange_weak` 0, `compare_exchange_strong` 2 (regression locks)” [signed:KT-r2:69#c6] | none | “CL-07 (changes from FORM to this OBS limit)” [signed:KT-r2:69#c8] |
| F8 | “T8-17, T8-49: the detacher is called only after this slot's launcher returned (H4a)” [signed:KT-r2:70#c1] | OBS | V06 does not survive; undefined behaviour in production | “**None today.** `[plan]` P1 must kill V06 by its named assertion on all ten, including those that show C, D or K today” [signed:KT-r2:70#c4] | “V06: C llvm, gcc-exec; K tsan; D asan, G-A; **survives zig, G-U, msvc, mac23, mac26**” [signed:KT-r2:70#c5] | the crashes | D1, D4, D5 | CL-06 |
| F9 | “T8-45, T8-49: no detach of a slot whose launcher threw (H4b)” [signed:KT-r2:71#c1] | OBS | V07 does not survive; a launcher failure is an I1a input | “**None today.** `[plan]` P1 must kill V07 by its named assertion on all ten” [signed:KT-r2:71#c4] | “V07: K tsan; K, D asan, G-A; **survives llvm, zig, gcc-exec, G-U, msvc, mac23, mac26**” [signed:KT-r2:71#c5] | the crashes; P2's postcondition | D5–D8; legal control D9 | CL-06 |
| F10 | “T10-11 "then it returns", T10-13, T10-48: the publishing invocation never waits (H5)” [signed:KT-r2:72#c1] | “OBS; never a prose limit; progress part under S4” [signed:KT-r2:72#c2] | V10 does not survive (unnamed timeouts). V10b and V18 survive all ten but each waits, so those survivals establish no equivalence | [Step 5] N8 (c) records the publishing unlock and requires the publisher’s next backend action to issue its actual notification. [claim:PB-0182] Witness: `publisher_polls_before_notify.m06_nested_term_w1.sc`. [claim:PB-0183] [claim:PB-0184] [claim:PB-0185] [claim:PB-0186] In B′, N8 (b) reports `nested_publisher_helps` before H2; its eleven H2 first reports are M2 history | [claim:PB-0120] [claim:PB-0110] | P5 (timeout only); pin group D | D18 (corroboration) | CL-13 |
| F11 | “A-3: a finite wait inside the replaceable allocator is permitted (H5, false rejection)” [signed:KT-r2:73#c1] | under A-3, section 4 | “The premise is ASSUME; that the oracle accepts a finite independent allocator wait is a model fact” [signed:KT-r2:73#c3] | [claim:PB-0201] The wait is inside the open allocator call, before notification is due, unlike V18’s post-unlock backend polling killed by (c) (F10) | none | — | none | CL-13 (iv) |
| F12 | “T10-12: the predicate is read under the queue mutex (H6; local predicate-ownership check carried to I1b)” [signed:KT-r2:74#c1] | OBS | “An unlocked read is a data race where it conflicts” [signed:KT-r2:74#c3] | [claim:PB-0094] The edit is not in the catalogue and has no tracked source variant. Where the read does not race it is not judged: carried to I1b | none | `[M2]` L2, L3 | none | CL-16 |
| F13 | T10-14 (H6, second half) | not a finding | — | section 3, T10-14 | none | — | none | — |
| F14 | “T10-11: the wake is `notify_all` (H7)” [signed:KT-r2:76#c1] | OBS | “V14 changes every publication and corresponds to `single_wake`; two parked workers are possible at k = 1, so no equivalence argument exists for V14” [signed:KT-r2:76#c3] | [claim:PB-0191] [claim:PB-0088] | [claim:PB-0110] | “Pins `notify_one` 0, `notify_all` 3, line `__core.__cv_.notify_all();`; the `notify` anchor” [signed:KT-r2:76#c6] | “none in I1a. I1b: the wake row with V14 as positive control” [signed:KT-r2:76#c7] | CL-12 |
| F15 | “J-T8-2, T8-45: only fully constructed resources are retained (H8)” [signed:KT-r2:77#c1] | OBS | [claim:PB-0115] [claim:PB-0202] [claim:PB-0203] | [claim:PB-0193] On the no-reuse trace the retained state differs and D3 does not report it; this is a boundary, not an equivalence. [C++] Strengthened P3 checks the engine’s retained slot pointer against array allocations observed on the submitting thread during the retry at `make_core`, before a slot reference can be formed. V00 passes on D10; an unrelated array allocation does not satisfy the assertion in the negative control. D11 and D12 are unchanged | [claim:PB-0115] | — | “D10; controls D10 (V00), D11, D12” [signed:KT-r2:77#c7] | CL-08 |
| F16 | “T10-06, T10-36: a throwing spill allocation gives `set_error(E)` once, synchronously, nothing published, no retry (H9)” [signed:KT-r2:78#c1] | “OBS; "error channel preserved" is never a prose limit” [signed:KT-r2:78#c2] | V11 killed by assertion. V19 passes every C++ run row on all ten before the P4 change | [claim:PB-0116] P4 installs a scoped, finite, nonallocating returning `new_handler` in both D16 and D17. With the handler, D16 requires one attempt, the original exception once on the caller thread, nothing published and zero handler calls. D17 is the passing control with the handler installed. The model does not judge throwing attempts | [claim:PB-0116] [claim:PB-0117] [claim:PB-0204] [claim:PB-0205] [claim:PB-0206] | — | D14, D15; D16, D17 | CL-10 |
| F17 | “T10-05: at most one allocation per operation, attempts included (H9; the model's attempt count is an I1b obligation)” [signed:KT-r2:79#c1] | OBS | Same edits as F16 | [C++] P4 counts attempts in D16 and D17 with the returning handler installed (F16). [M2] R6 judges successful allocations only | V11 and V19, as F16 | pin `operator new` 1 | D16, D17 | CL-10 |
| F18 | “T8-59, and T8-39's worker clause: worker entry and the queue loop never read the phase, `W`, `w` or the unpublished core pointer (H10). The prohibition is on the C++ worker entry and queue loop as such. Remainder: section 3, T8-59 handoff and T8-39 exclusivity” [signed:KT-r2:80#c1] | **FORM** | “V12 (restructured; shape in R5) survives all ten; argument E5” [signed:KT-r2:80#c3] | “Pin group E of spec section 8; record R5” [signed:KT-r2:80#c4] | [claim:PB-0110] | `[M2]` S9. [claim:PB-0081] | none | CL-11 |
| F19 | “T8-13, edge S-2: the failed attempt publishes IDLE with a release store (H11)” [signed:KT-r2:81#c1] | OBS | “V09 does not survive (S on tsan)” [signed:KT-r2:81#c3] | [claim:PB-0192] The pair of the edge is the successful election's acquire, section 3, S-2 | “V09: **S2 on tsan**; survives the other nine” [signed:KT-r2:81#c5] | “`[C++]` P7; pins `memory_order_release` 2, `memory_order_relaxed` 4” [signed:KT-r2:81#c6] | “D12, D13 (corroboration; reports required under tsan)” [signed:KT-r2:81#c7] | CL-09 |
| F20 | “Scope of the drain evidence (H14; I1b obligation). **S4 annotation:** T10-13, T10-34, T10-48, T10-50, T10-65, J-T10-8 and A-2 inherit the analysed-scenario scope for their model evidence; the requirement text is unchanged” [signed:KT-r2:82#c1] | OBS (progress), scope S4 | — | [M2], [B′] L1 on the <!--g:base-drain-count-->54<!--/g--> analysed base `sc` configurations, paired with R3 (rejects blocked or stranded ends) and T0 (exactly one terminal at an end). T1 independently rejects a second terminal at entry. A fair-cycle check alone cannot reject a finite stranded end. A-2 is a checked result there | none | [claim:PB-0171] | none | CL-14 |

## 3. Rows and clauses of the I1a step set

“All OBS unless a line says otherwise. Mutant counts are `[M2]` first reports unless tagged. C++ rows listed here are corroboration, not designated, unless section 6 lists them.” [signed:KT-r2:86-87#u]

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
| “T8-43, T8-55 (`ph_wait`, `ph_wake`): a non-owner waits only while ATTEMPTING and re-reads” [signed:KT-r2:102#c0] | OBS | S1: `wake_assumes_ready`; R3, W3: `election_failure_parks`; S5 | the three `04_start-*-waiters` rows | T8-56 under A-3 |
| “T8-47, T8-55, edge S-4 (`inner_error`); T7-05 for the transport” [signed:KT-r2:103#c0] | OBS | S5: `reentry_by_any_mark`; S6: `inner_error_resets_phase`; N1: `inner_error_clears_mark`; control `no_identity_reuse_edge` | `04_start-reentry` | boundaries below |
| J-T8-1 (`sample_T`) | OBS | S7: `target_resampled_every_attempt` | `04_start-zero`, `04_start-one` | — |
| “J-T8-2, T8-45, T9-01: constructed once, retained, never destroyed (`alloc_block`, `make_core`)” [signed:KT-r2:105#c0] | OBS | D2: `slot_block_reallocated_on_retry`, `core_rebuilt_on_retry`; D1 controls (`destroy_*`) | `04_start-retry-waiters`; `04_start-retry-block-control` (negative control) | “F15: what a failure leaves” [signed:KT-r2:105#c4] |
| “T8-59, entry-argument handoff: everything the worker needs is an argument of the `std::thread` construction; edge S-3; A-1's first step (`enter`)” [signed:KT-r2:106#c0] | OBS | HB: `entry_written_after_construction`; control `no_construction_handoff` | TSan configuration | “F18: the no-read clause; A-1, section 4” [signed:KT-r2:106#c4] |
| Edge S-1 | OBS | “HB with W2, S1: `fast_path_mid_attempt` (HB 5)” [signed:KT-r2:107#c2] | TSan configuration | — |
| “Edge S-2: release store of IDLE → the **successful** election RMW” [signed:KT-r2:108#c0] | OBS | HB: `[B′]` `idle_store_relaxed` with S8's acquire check on the successful election (`election_without_acquire`, `election_success_acquire_only`) | P7 rows | F19 |
| Edge S-5 | OBS | “W3, N1, as T8-13 and T8-41” [signed:KT-r2:109#c2] | waiters rows | — |

“**Publication, queue, activation, cleanup (T10).**” [signed:KT-r2:111#u]

| Parent row, clause (steps) | Kind | Model oracle and catalogue mutants | C++ rows | Cross-reference |
|---|---|---|---|---|
| “T10-02, ordinary record count k = 1 (`size`, I1a form)” [signed:KT-r2:115#c0] | OBS | P3 checks the bound on `k`; an ordinary operation has `k = 1`, bound 1. `__engine::__prepare` copies the fixed `const std::size_t __chunk = 1;` (the first `size` anchor) into the header, and ordinary activation does not use it | “`01_ordinary-fit-spill` (`fit/spill submission must link exactly one record`)” [signed:KT-r2:115#c3] | — |
| “T10-02, T10-03, T10-07 bulk sizing; T10-17 bulk `n = 0`” [signed:KT-r2:116#c0] | I1b | “`ceil_div_overflow` runs in the bulk branch only; no I1a source” [signed:KT-r2:116#c2] | — | I1b |
| “T10-04, T10-05: the fit decision in `__fit` for I1a-01's cases (exact fit, adjusted fit, one byte short, empty span; `s` untouched on a spill)” [signed:KT-r2:117#c0] | “OBS; the byte arithmetic is **not judged by the model** (byte layout is outside it); the model judges the spill accounting that follows the decision (next line)” [signed:KT-r2:117#c1] | none | `[C++]` V16 dies by assertion `unexpected allocation on warm submitting thread` in `01_ordinary-allocations` [claim:PB-0119]. Legal control: V00 on the same row and case (exact fit: no allocation, one linked record). Seam evidence: the probe's allocation count and the existing `fit/spill submission must link exactly one record`. Fixture cases of `ordinary_fit_spill`: exact fit, adjusted fit (`subspan(1)`), one byte short, empty span; `spill wrote to the short span` | D3 |
| “T10-07, the alignment adjustment in `__fit` (`std::align`)” [signed:KT-r2:118#c0] | “**I1b** (amendment A1): the signed fixture plan puts T10-07 in I1b-02 and I1b-05; I1a-01 lists T10-04 and T10-05 only. Not judged by the model” [signed:KT-r2:118#c1] | none | “I1a corroboration only. The adjusted-fit case passes under V00. V17: UBSan reports the misaligned construction in `01_ordinary-fit-spill` and `-allocations` on asan and G-U (S2); zig traps there (P2), because its UBSan runs in trap mode and traps at the misaligned construction inside `schedule`, before any test code can run; V17 survives the other seven, where `[plan]` P8 is to kill it. Open point for I1b: section 8, item 8” [signed:KT-r2:118#c3] | D2 (corroboration) |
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
| “T10-29, edge E-2: release, ordering and lifetime (`retire`): every access of the activation precedes its decrement; the decrement acquires; the count is not loaded again” [signed:KT-r2:129#c0] | OBS | OD2: `second_count_load` (OD2 99, H1), `retire_load_store`, `final_count_recheck`; OD3: `retire_without_acquire`, `cf_release_by_store`; K1–K3; `terminal_before_last_exit` (H1, T2) | “every row with a terminal” [signed:KT-r2:129#c3] | F4, F5 |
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
| “T10-52, recording by the test policy only” [signed:KT-r2:142#c0] | “`__on_publish`, `__before_phase_wait`, `__observe_park` are empty in production” [signed:KT-r2:142#c1] | Group D pins `__on_publish` and `__before_phase_wait`, not `__observe_park`. The latter is reviewed at its empty production definition and its two call sites bracketing the condition-variable wait (`default_pool.cpp` lines 138, 140, 182). The test policy records the parked count (`test_execution_parallel_backend_provider.cpp`, `test_policy::__observe_park`) |

## 4. Assumptions and contracts those rows rely on

| Row | Kind | Statement and basis | What stays checked |
|---|---|---|---|
| A-1, first step | ASSUME (platform) | “Every successfully launched worker eventually takes its first step; `[intro.progress]`” [signed:KT-r2:148#c2] | “control `no_first_step`; recorded per platform by `03_progress-*`” [signed:KT-r2:148#c3] |
| A-3, foreign code returns | ASSUME (program) | “Foreign code returns in finite time **and does not wait for a submission to this backend**, directly or through the dependency T8-56 describes (another thread that may be submitting, a third thread, a lock held across a submission). Covers `execute`, the query behind a poll, the terminal, the replaceable allocation and deallocation functions and the `new_handler`” [signed:KT-r2:149#c2] | control `outside_contract_cx1`. A finite, independent allocator wait is permitted: F11's passing scenarios [claim:PB-0201] |
| A-4, scheduling | ASSUME (platform) | signed [claim:PB-0086] | justice premise of L1 |
| “A-5, mutex admission, with T10-65's "contention ends"” [signed:KT-r2:151#c0] | ASSUME (platform) | “signed; wording reconciled by spec section 6” [signed:KT-r2:151#c2] | “`excluded_by_admission`, `mutex_contention_never_ends`, reported with witnesses” [signed:KT-r2:151#c3] |
| F-2, J-T10-7 | ASSUME (platform and library) | “Locking, unlocking, waiting on and notifying the pool's mutex and condition variable do not fail; a failure is `terminate`, outside the channel model” [signed:KT-r2:152#c2] | — |
| F-3 | ASSUME (SPI contract) | “`r.execute` and `r.try_query` do not throw (`noexcept` in the SPI)” [signed:KT-r2:153#c2] | the signature |
| “M-08, ordered `std::thread::id` reuse (`own_load`)” [signed:KT-r2:154#c0] | ASSUME (platform) | “DECISIONS-T0, "I1-M round 2 review". No fixture can carry it: it is recorded in the conformance ledger and the DEVIATIONS banner in the I1a landing” [signed:KT-r2:154#c2] | control `no_identity_reuse_edge` (S5) |
| J-T9-6, T9-41 | ASSUME (platform) | “The reliance of the exit fixtures cited above (`06_exit-*`): workers and a late `notify_all` use never-destroyed objects while static destruction completes. A clean exit is an observation, not a discharge” [signed:KT-r2:155#c2] | ledger entry |
| F-1 | OBS (design duty) | Backend bookkeeping allocates nothing | L2; `01_ordinary-allocations` |
| A-2 | OBS (checked result) | section 3 | — |
| T10-46 / W1 | OBS (fairness-free safety) | section 3 | — |

## 5. C++ artefacts planned in step 2

“Test design stays with the owner; what follows is what each artefact must be for its table entry to hold. Every assertion uses the fixture's `require`, which ends the process, so no catch handler can swallow it.” [signed:KT-r2:162-163#u]

| # | Artefact | Design | Must kill | Required on | Controls and seam evidence |
|---|---|---|---|---|---|
| P1 | “Detach eligibility assertion: `detach on a slot that was not launched or was already detached`” [signed:KT-r2:167#c1] | “The provider records **that exact slot** as eligible only after `base::__launch` returns. At the **first instruction** of the test detacher, before `controls.detach`, `base::__detach` or any handle access, it requires the slot to be eligible and consumes the eligibility. `launches` and `started` are not used: `launches` increments before an injected throw and `started` is an aggregate” [signed:KT-r2:167#c2] | “V06 (first detach precedes the launch of slot 0) on its rows; V07 (detach in the launcher's handler, on the saved slot reference) on the launcher-fault rows” [signed:KT-r2:167#c3] | “**all ten**, including the configurations that show C, D or K today” [signed:KT-r2:167#c4] | “Legal control for V07: `04_detach-retained` (the **detacher** throws after a successful launch; eligible, consumed, passes). Seam evidence: the eligibility record of the slot” [signed:KT-r2:167#c5] |
| P2 | “Postcondition `detach_attempts == started` (`detach attempts differ from started workers`)” [signed:KT-r2:168#c1] | “End-of-row inspection on rows that end normally. It is a postcondition on passing runs. **No claim that it fires in a run P1 has already ended, and no independent kill is claimed**” [signed:KT-r2:168#c2] | — | wherever those rows run | `04_detach-retained` (3 = 3) |
| P3 | “H8 assertion: `retry did not allocate the slot block after its allocation failed`” [signed:KT-r2:169#c1] | In D10, before the engine can form `__slots_[__private]`, the retry’s `make_core` seam requires that the exact slot pointer retained by the engine lies inside an array allocation observed on the submitting thread during that retry | V08 | [claim:PB-0115] | V00 passes on D10. The unrelated-array negative control confirms an allocation alone cannot satisfy the predicate. D11 legal reuse and D12 (CTest requires its child to fail after discarding a valid block) are unchanged |
| P4 | Spill one-shot pair `05_spill-one-shot` and `05_spill-one-shot-control` (D16, D17) | Scope a finite, nonallocating `new_handler` that returns in both rows. D16 requires one attempt, the original exception once on the caller thread, nothing published, and zero handler calls. A second aligned attempt fails with `spill allocation attempted more than once` | V11 and V19. In the post-fix replay V19 fires D16’s named assertion on all nine | [claim:PB-0117] | D17 passes with the handler installed: one allocation, one publication, free before terminal entry. [claim:PB-0204] [claim:PB-0205] [claim:PB-0206] |
| P5 | “W = 1 nested row, existing `05_destroy-nested`” [signed:KT-r2:171#c1] | unchanged | “corroborates F10 for an unbounded wait (V10 times out; V10b passes)” [signed:KT-r2:171#c3] | all ten | discharges nothing |
| P6 | “`start-core` watchdog: a named deadline assertion in `04_start-core` in place of the CTest limit” [signed:KT-r2:172#c1] | — | Named corroboration of F6: V13 fires `start retry did not finish before the row deadline` on D19 in step 3 | all ten | L1 discharges progress |
| P7 | “TSan retry rows, existing `04_start-retry-ungated` and `04_start-retry-block-control`” [signed:KT-r2:173#c1] | “unchanged; both rows run on all ten” [signed:KT-r2:173#c2] | corroborate F19 (V09) | “the data-race reports are required under tsan” [signed:KT-r2:173#c4] | — |
| P8 | “Alignment corroboration in `ordinary_fit_spill` (rows `01_ordinary-fit-spill` and `-allocations`), adjusted-fit case. **Corroboration only; discharges nothing in I1a** (amendment A1)” [signed:KT-r2:174#c1] | “Before each submission the fixture fills the whole buffer with a non-zero sentinel whose low bit is set (for example `std::byte{0xA5}`); the existing short-span check compares against the same sentinel. **Right after `schedule` returns**, while the blocker holds the only worker (only the publishing invocation has touched the block, and no atomic read-modify-write on it has run), a process-ending assertion `block placed before the aligned address` requires that the span's bytes before the first address aligned to `block_alignment()` still hold the sentinel. A zero fill would not do: the block's first member is a zero-initialised atomic, so under V17 those bytes would be rewritten with zeros and the check would pass (amendment A2)” [signed:KT-r2:174#c2] | V17 | On asan and G-U the UBSan report precedes it; on zig the trap does [claim:PB-0121] | “Legal control: V00, same row and case. Seam evidence: the existing `fit/spill submission must link exactly one record`” [signed:KT-r2:174#c5] |

## 6. Frozen designation list

One list. Test policies, from
`test/execution/parallel_backend.cmake`: **D** direct test, `TIMEOUT`; **W** child wrapper
(`parallel_backend_child.cmake`), child, outer [claim:PB-0122]; **A** as W with
`ALLOW_ALLOCATION_SKIP` and `SKIP_REGULAR_EXPRESSION "I1a CTest skip: allocation replacements unavailable"`; **X** as
W with `EXPECT_FAILURE`. Every entry also has the sanitizer `FAIL_REGULAR_EXPRESSION` and `FIXTURES_REQUIRED` on the
controls. "9" = all but tsan.

| # | CTest name | Role | Registered today | Runs on | Policy |
|---|---|---|---|---|---|
| D1 | `execution_i1a_01_ordinary` | “F3: V15, assertion `wrong terminal channel`. P1: V06 row” [signed:KT-r2:188#c2] | yes; P1 `[plan]` | 10 | D |
| D2 | `execution_i1a_01_ordinary-fit-spill` | “P8: corroboration for T10-07's alignment adjustment (carried to I1b), V17; legal control V00” [signed:KT-r2:189#c2] | yes; P8 `[plan]` | 10 | D |
| D3 | `execution_i1a_01_ordinary-allocations` | “T10-04/05: V16, existing assertion `unexpected allocation on warm submitting thread`; legal control V00 on the exact-fit case” [signed:KT-r2:190#c2] | yes | 9 | A |
| D4 | `execution_i1a_03_progress-first` | P1: V06 row | yes; P1 `[plan]` | 10 | D |
| D5 | `execution_i1a_04_start-first` | “P1: V06 row and V07 launcher-fault row (slot 0); P2” [signed:KT-r2:192#c2] | yes; P1, P2 `[plan]` | 10 | D |
| D6 | `execution_i1a_04_start-middle` | “P1: V07 launcher-fault row (slot 1); P2” [signed:KT-r2:193#c2] | yes; `[plan]` | 10 | D |
| D7 | `execution_i1a_04_start-last` | “P1: V07 launcher-fault row (slot 2); P2” [signed:KT-r2:194#c2] | yes; `[plan]` | 10 | D |
| D8 | `execution_i1a_04_start-persistent` | “P1: V07 launcher-fault row (slot 0, every attempt)” [signed:KT-r2:195#c2] | yes; `[plan]` | 10 | D |
| D9 | `execution_i1a_04_detach-retained` | “Legal control of P1 for V07 (throwing detacher after a real launch); P2” [signed:KT-r2:196#c2] | yes | 10 | D |
| D10 | `execution_i1a_04_start-block` | “P3: V08; passing same-branch control V00” [signed:KT-r2:197#c2] | yes; P3 `[plan]` | 9 | A |
| D11 | `execution_i1a_04_start-retry-waiters` | P3: legal reuse case | yes | 10 | D |
| D12 | `execution_i1a_04_start-retry-block-control` | “Negative control (expected failure `retry replaced the retained slot block`). P7: V09, TSan data-race report required under tsan” [signed:KT-r2:199#c2] | yes | 10 | X |
| D13 | `execution_i1a_04_start-retry-ungated` | “P7: V09, TSan data-race report required under tsan” [signed:KT-r2:200#c2] | yes | 10 | D |
| D14 | `execution_i1a_05_destroy-external-spill` | “F16: V11, existing assertion `error not synchronous on the publishing invocation or polled before error`” [signed:KT-r2:201#c2] | yes | 9 | A |
| D15 | `execution_i1a_05_destroy-nested-spill` | F16: V11, same assertion | yes | 9 | A |
| D16 | `execution_i1a_05_spill-one-shot` | P4: V11 | **no: step-2 work** | 9 | A |
| D17 | `execution_i1a_05_spill-one-shot-control` | P4: legal control | **no: step-2 work** | 9 | A |
| D18 | `execution_i1a_05_destroy-nested` | P5: corroboration for F10 | yes | 10 | D |
| D19 | `execution_i1a_04_start-core` | P6: V13 fires the named deadline assertion on all ten (named corroboration for F6, not the progress discharge) | yes; watchdog `[plan]` | 10 | D |

“Reached-branch evidence for the P1 rows today: under V06, D1, D4 and D5 end in D on asan and G-A; under V07, D5 to D8 end in D there and D9 passes.” [signed:KT-r2:208-209#u]

## 7. Discharge status by evidence source

| Evidence source | Rows it discharges |
|---|---|
| `[M2]` reviewed package | “every OBS line of section 3 that names a catalogue mutant without another tag; F7 (L1, `weak_election_stutter`); F14 (N6, W1, `single_wake`); F15 on reuse (D3)” [signed:KT-r2:215#c1] |
| `[V]` verifier | F12 (`h6_peek_after_unlock`, HB) [claim:PB-0094] |
| “`[B′]` prototype, to be confirmed on the implementer's tree” [signed:KT-r2:217#c0] | F6 (L1 with executed-call labelling), F10 and F11 (N8 on `inv`, the allocator-wait scenarios) [claim:PB-0201], F19 and edge S-2 (`idle_store_relaxed`) |
| `[C++]` step-0 replay | “F3 (`01_ordinary`, V15); F16's existing kills (V11); the T10-04/05 fit clause for V16” [signed:KT-r2:218#c1] |
| `[plan]` step-2 C++ | “F8, F9 (P1); F15's named kill of V08 (P3); F16's control and seam evidence and F17 (P4). P8 is corroboration for T10-07's alignment adjustment, which is carried to I1b” [signed:KT-r2:219#c1] |
| Pin and record | “F1, F2, F4, F5, F18” [signed:KT-r2:220#c1] |

“For a FORM row, that is a pin and record. For an OBS row, it is either a C++ row that kills the edit's source analogue by a named failure, or, when a written argument shows the source analogue equivalent, the covering invariant and failing combined control that M-07 requires of a survivor. Otherwise it is a finding. A finding still open after the recheck counts as a row without an admissible artefact."” [signed:SYN-r5:424-428#b] None lacks both an existing and a planned one. F8 and F9 have none today:
a missing named kill of V06 or V07 on any of the ten after the recheck is option 1. Under TSan nothing kills V08, V11
or V16; the nine-configuration scope accepts that. T10-07's alignment adjustment is carried to I1b and not discharged
in I1a (section 3; amendment A1). Later acceptance gates remain: the implementer's comparison, the ranking argument,
the passing allocator-wait scenarios, the named kills and controls of P1 to P4, P8's corroborating kills, and the
landing-tree replay.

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

“**Counts.** Section 2: FORM 5 (F1, F2, F4, F5, F18), OBS 13 (F3, F6–F10, F12, F14–F17, F19, F20); F11 sits under A-3 and F13 is not a finding. Section 3: OBS 34 (17 start, 17 publication and later); two lines are I1b or scope references and three are boundaries, without a kind. Section 4: ASSUME 8, OBS 3 (already counted in section 3 for A-2 and T10-46; F-1 adds one). **Totals: OBS 48, FORM 5, ASSUME 8.** Amendment A1 adds one I1b line (T10-07's alignment adjustment), so section 3 has three I1b or scope lines; the totals do not change.” [signed:KT-r2:250-254#u]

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
- “**A3.** Section 1's list of rows with partial lane coverage is completed from every lane's V00 `results.json`.” [signed:KT-r2:326#u]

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
