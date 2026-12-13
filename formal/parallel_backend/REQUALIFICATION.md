# I1b requalification checklist

## 1. Identify the affected work

“Any byte change of `default_pool.cpp` (the lock digest fails), any change under `formal/parallel_backend/`, any change under `formal/engine/` (every model requalifies).” [signed:SPEC-r2:349-350] “Step 1 erratum: delete "(the lock digest fails)". The source digest is computed after CRLF is converted to LF, so a change that only converts line endings leaves the digest unchanged, and such a change still triggers the step.” [signed:ODS:121-122]

“Three additions: (a) A gate artefact is the kind table, a pin, a record, a README claim, a model change, a tracked source variant (its patch, including a re-base, and its recorded replay outcome), or a designated row with its registration, skip lists and test policy. A round-3 fix that touches one follows the fix-pass restrictions; the owner replays the affected variants, and Astra rechecks it. Other small fixes stay owner-verified, as clause 1 says.” [signed:SYN-r5:372#a]

## 2. Inspect the source

“`check.py --check-source`: 55 anchors and `source_pins` (61 counts, 13 lines). A pin that fails is either the edit's defect or a changed form. A pin value changes only together with its FORM record, a replay of its paired variant, and a recheck by the reviewer (a pin is a gate artefact, S2 (a)).” [signed:SPEC-r2:351-353] “The pin check runs on every invocation of `check.py`, `--steps` included.” [signed:SPECE-r1:29]

[Current source checks](FIDELITY-I1A-L.md#i1b-source-checks)

[Current replay map](variants/README.md#i1b-source-map)

## 3. Review the kind of each affected row

[Kind table](KIND-TABLE.md) [FORM records](FORM-RECORDS.md)

“For every row the edit touches, re-determine the kind by the signed rule (FORM only if its source variant survives every lane and a written equivalence argument exists; otherwise OBS).” [signed:SPEC-r2:354-355]

“**Kind of a confirmed-finding row:** FORM only if its source variant survives every lane and a written equivalence argument exists; otherwise OBS. A variant that the source's shape excludes is written with the smallest restructuring that expresses it. Its record names the shape, and its pin covers it.” [signed:SYN-r5:388-390]

“**ASSUME:** platform or program reliance only. Never A-2, and never a safety invariant.” [signed:SYN-r5:418]

“The kind table is signed: `KIND-TABLE.md`, with the owner's amendments A1–A3. Under section 7's last sentence, the table wins where the checklist differs.” [signed:SPECE-r1:44-45]

## 4. Rebase and replay the variants

“Re-base every tracked variant (V01–V15, V10b, V12; V99 as the publication canary) on the edited source and replay on the signed lanes: llvm, zig, gcc-exec, asan, tsan; the GCC 16 sanitizer helper; [redacted:host-msvc]; [redacted:host-macos]. Compare with the recorded outcome table; a designated kill that is lost blocks. Name every skip.” [signed:SPEC-r2:356-358] “Step 4 erratum: read "V01–V19" for "V01–V15". V16 to V19 joined the tracked variants after the specification was accepted.” [signed:ODS:124-125]

“Both macOS modes and both GCC helper configurations stay separate measured configurations of their signed lane.” [signed:KT-r2:243] “Ten measured configurations of the signed lane set, kept as separate columns and separate registration snapshots: llvm, zig, gcc-exec, tsan, asan; `G-A` and `G-U` (the GCC 16 helper, address and undefined); msvc; `mac23` and `mac26` ([redacted:host-macos], C++23 and C++26). "All ten" means all of them.” [signed:KT-r2:10-12]

**Final replay.** “(b) An open round-3 finding on a gate artefact blocks, like an engine-fidelity finding, and so does a designated kill that the final replay on the landing tree does not reproduce.” [signed:SYN-r5:372#b] “**Material:** a row without an admissible artefact (S:434), a missing kill, a weakened signed procedure, or a false registered claim [C34]. Material findings keep their signed consequences (S:372, S:432-437).” [signed:PLAN-r4:40-41#a]

[Manifest](variants/manifest.json) [claim:PB-0123] [Runbook](variants/README.md) · [Outcomes](variants/OUTCOMES.md)

[Replay tool](../../scripts/replay-parallel-backend-variants.py) [claim:PB-0124] · [Self-test](../../scripts/test_replay_parallel_backend_variants.py)

“`formal/parallel_backend/variants/` holds the patches, `manifest.json`, `OUTCOMES.md` and `README.md`. It holds no `.py` file. - The tool and its self-test live under `scripts/`.” [signed:SPECE-r1:87-89]

## 5. Compare the model and replay its witnesses

“Quick tier; a whole non-updating full comparison with no base record change; every catalogue mutant killed; `replay_witness.py` on the journal; record wall time, jobs and peak memory. Limits: 3,000,000 states per configuration, three hours at 12 jobs.” [signed:SPEC-r2:360-362] “The baseline is the base rows of `expected/results.tsv` at the assigned git base.” [signed:ODS:20]

[Repository-root setup (H, Q)](README.md#witness-replay)

```bash
PYTHONPATH="$PWD/formal" python3 -B -c '
import runpy, sys
from parallel_backend import model, tiers
sys.argv.pop(0)
runpy.run_path(sys.argv[0], run_name="__main__")
' "$H" "$Q/full-refresh/results.jsonl"
```

## 6. Classify limits and unresolved findings

“For each entry below re-read the named source and confirm the covering artefact still covers it.” [signed:SPEC-r2:363]

“**Limits rule (verbatim):** "A model edit that changes no behaviour on any analysed scenario is a limit, recorded in the requalification checklist, when the row it concerns has another artefact that covers it. For a FORM row, that is a pin and record. For an OBS row, it is either a C++ row that kills the edit's source analogue by a named failure, or, when a written argument shows the source analogue equivalent, the covering invariant and failing combined control that M-07 requires of a survivor. Otherwise it is a finding. A finding still open after the recheck counts as a row without an admissible artefact."” [signed:SYN-r5:423-428#a]

“**The fix pass.** Narrowing a claim, re-tagging a row from OBS to FORM or ASSUME, or introducing a new kind of artefact is not a fix; the item stays open.” [signed:SYN-r5:439-440]

**After recheck.** “**Editorial:** any other finding. Only an open material finding counts under S:427-428. An editorial finding still open after the recheck is fixed alongside code round 3, under S2.” [signed:PLAN-r4:43-44]

## 7. Assess source fidelity, issue the lock and verify it

[Fidelity assessment](FIDELITY-I1A-L.md) [Lock procedure](../README.md)

“Written assessment of the statements between the anchors; refresh as `formal/README.md` describes (quick only for comment-only edits). Never refresh without a passing run.” [signed:SPEC-r2:364-365]

**Qualification.** “Run the full model tier and issue the lock with that assessment (AR:`formal/parallel_backend/REQUALIFICATION.md`:42-45); regenerate the index row from the run [C24]; replay the ten configurations (D:1508).” [signed:PLAN-r4:74-76] “The whole non-updating full comparison with `--refresh-lock --assessment TEXT` issues the lock only on a match. Verify the recorded lock with `--check-source`.” [signed:REQ-AR:44-45#c]

“Only the lock issued under the revised gate lands.” [signed:SYN-r5:372#e]

## 8. Revisit the slice at I1b

“**I1b** replaces this lock: its first candidate triggers the FORM re-evaluation at k ≥ 2 and a full requalification.” [signed:SPEC-r2:366]

[I1b assessment](FIDELITY-I1A-L.md)

[FORM reassessment](FORM-RECORDS.md#i1b-form-reassessment)

[I1b kinds](KIND-TABLE.md#i1b-evidence-kinds)

[Variant procedure](variants/README.md)

[Trace comparison](../../test/execution/parallel_backend_trace.py)

## Residual checks by source location

“Kinds and the names of C++ rows follow the signed kind table; where this skeleton and the table differ, the table wins.” [signed:SPEC-r2:389]

| Entry | Not judged by the model | Rows | Covering artefact | Re-read in the source; recheck trigger |
|---|---|---|---|---|
| CL-01 | “A mark write of `false` after a negative query (H1, V01)” [signed:SPEC-r2:370#c1] | T10-16 | “FORM: pin `__stopped_` 3, record” [signed:SPEC-r2:370#c3] | “`__run_claim_free`, `__set_stopped`; any new write of `__stopped_`” [signed:SPEC-r2:370#c4] |
| CL-02 | “Samples per query (H12, V02)” [signed:SPEC-r2:371#c1] | T10-15/16 | “FORM: pins `try_query` 1, `stop_requested` 1, record” [signed:SPEC-r2:371#c3] | `__poll` |
| CL-03 | “Local result of a query with no token” [signed:SPEC-r2:372#c1] | T10-15 | “`[C++]` `01_ordinary`: under V00 its blocker's query returns `nullopt`, is polled once and delivers value; under V15 the row fails by assertion `wrong terminal channel` on all ten” [signed:KT-r2:65#c4] [claim:PB-0111] “CH corroborates. The model's local no-token check is carried to I1b.” [signed:SPECE-r1:48-49#c] | `__poll`'s `__tok &&` |
| CL-04 | “A read-modify-write that leaves the count unchanged (H13a, V03)” [signed:SPEC-r2:373#c1] | T10-29 | “FORM: pins `fetch_sub` 1, `__credits_` 3, `fetch_sub(1, std::memory_order_acq_rel) == 1`, record” [signed:SPEC-r2:373#c3] | `__retire`, `__prepare` |
| CL-05 | “Finality taken from the kind, not the returned value (H13b, V04)” [signed:SPEC-r2:374#c1] | T10-29 | “FORM at k = 1: line `if (__retire()) {`, record; I1b: C++ row with V04” [signed:SPEC-r2:374#c3] | “`__activate`; any k ≥ 2 source” [signed:SPEC-r2:374#c4] |
| CL-06 | “Detach before the slot is constructed, or of the slot whose launcher threw (H4, V06, V07)” [signed:SPEC-r2:375#c1] | T8-17/49, J-T8-2 | “OBS: P1. Detach eligibility is recorded per slot after `base::__launch` returns and consumed at the test detacher's first instruction. It is a named, process-ending assertion on all ten (D1, D4–D8). - Legal control: `04_detach-retained` (D9). - P2, `detach_attempts == started`, is a postcondition only. - The I1b model guard.” [signed:SPECE-r1:50-54] | `__attempt`'s launch loop |
| CL-07 | “A second weak election after a spurious failure (H3, V05)” [signed:SPEC-r2:376#c1] | T8-11 | “The kind changes from FORM to OBS (table F7). L1 kills `weak_election_stutter`. A limit covers only the bounded weak, weak, strong edit: argument E7, covering invariant L1, failing combined control `weak_election_stutter`. Pins `compare_exchange_weak` 0 and `compare_exchange_strong` 2 are regression locks.” [signed:SPECE-r1:55-57] | `__admit` |
| CL-08 | “A pointer retained by a failed attempt that nothing reuses (H8, V08)” [signed:SPEC-r2:377#c1] | J-T8-2, T8-13/45 | “**F15 (H8)** is OBS; the no-reuse trace is a boundary of D3, not an equivalence.” [signed:FR-r2:115#u] [claim:PB-0073] [claim:PB-0257] [claim:PB-0617] P3 [claim:PB-0202] [claim:PB-0115] “- Passing control: V00 on the same row. - Legal reuse case: D11. - Negative control: D12.” [signed:SPECE-r1:58-63#c] [claim:PB-0177] “Negative control (expected failure `retry replaced the retained slot block`). P7: V09, TSan data-race report required under tsan” [signed:KT-r2:199#c2] Unrelated array [claim:PB-0203] | “the three `if (… == nullptr/0)` of `__attempt`” [signed:SPEC-r2:377#c4] |
| CL-09 | “Order of a phase store with no later cross-thread acquirer (H11, V09)” [signed:SPEC-r2:378#c1] | T8-13/41 | “OBS: HB on `idle_store_relaxed`; TSan retry rows corroborate; pins `memory_order_release` 2, `memory_order_relaxed` 4” [signed:SPEC-r2:378#c3] | `__publish_idle`, `__publish_ready` |
| CL-10 | “A spill attempt that throws and is retried (H9, V11)” [signed:SPEC-r2:379#c1] V19 [claim:PB-0117] [claim:PB-0497] | T10-06; T10-05 | “OBS: C++ one-shot pair; pin `operator new` 1; carried: High 9 (T10-05), I1b” [signed:SPEC-r2:379#c3] “Add: the C++ pair is `05_spill-one-shot` and `05_spill-one-shot-control` (D16, D17). The existing A2 kills of V11 by D14 and D15 stay distinct from that pair.” [signed:SPECE-r1:64-65] V11 [claim:PB-0246] [claim:PB-0247] [claim:PB-0248] Handler [claim:PB-0597] [claim:PB-0598] [claim:PB-0204] D16 [claim:PB-0205] D17 [claim:PB-0206] [claim:PB-0178] [claim:PB-0179] | `__prepare`, `__submit`'s handler |
| CL-11 | “A phase or start-state read on a worker thread outside `step_worker` (H10, V12)” [signed:SPEC-r2:380#c1] | T8-59, T8-39 | “By the kind table (FORM if V12 survives every lane): pin group E, record” [signed:SPEC-r2:380#c3] | “`__worker_main`, `__core`'s members; any path from worker entry to engine state” [signed:SPEC-r2:380#c4] |
| CL-12 | Guarded H7 [claim:PB-0088] | T10-11 | “F14 is OBS; E6 covers guarded H7 only.” [signed:KT-r2:240#u] “**E6 (guarded H7 only).** A publishing invocation on a worker that calls `notify_one` when exactly one peer is parked and unnotified wakes the same set as `notify_all`; the model's graph is identical. Without the guard it is `nested_notify_one` and fails N6. E6 says nothing about V14, which changes every publication.” [signed:KT-r2:281-283#u] [claim:PB-0088] [claim:PB-0170] “V14 changes every publication and corresponds to `single_wake`; two parked workers are possible at k = 1, so no equivalence argument exists for V14” [signed:KT-r2:76#c3] N6/W1 [claim:PB-0074] [claim:PB-0043] [claim:PB-0191] [signed:KT-r2:76#c4] “Pins `notify_one` 0, `notify_all` 3, line `__core.__cv_.notify_all();`; the `notify` anchor” [signed:KT-r2:76#c6] | `__publish` |
| CL-13 | Handler, held, dependencies [claim:PB-0089] | T10-11/13/48, A-3 | “OBS row discharged by N8 on V10, V10b, v5, v5b; residuals: pin group D, the handler's shape, W = 1 nested C++ row (corroboration)” [signed:SPEC-r2:382#c3] Wait/notify/return [claim:PB-0075] [claim:PB-0077] [claim:PB-0076]. V10/V10b [claim:PB-0254] [claim:PB-0255] [claim:PB-0256]. v5/v5b/v5c [claim:PB-0184] [claim:PB-0185] [claim:PB-0186]. V18 [claim:PB-0182]. [claim:PB-0129] [signed:KT-r2:171#c1] [signed:KT-r2:171#c3] [claim:PB-0201] [claim:PB-0200] | `__submit`, `__publish`, `__prepare`, `__admit` |
| CL-14 | Unclassified cycles [claim:PB-0090] [claim:PB-0171] | T10-34/65, M-06 | “Scope (S4); carried: High 14, O-M2-DRAIN-INVENTORY, I1b” [signed:SPEC-r2:383#c3] [Inventory](#cl-14-inventory) | — |
| CL-15 | “A call-free branch of a `FOREIGN` action other than the three of `RETAINED_CALLS`” [signed:SPEC-r2:384#c1] | T10-65 | “None exists in the base model; a new one must join `RETAINED_CALLS` with its evidence and a killed mutant. Start retry: the ranking argument” [signed:SPEC-r2:384#c3] [Ranking](RANKING-START-RETRY.md) [claim:PB-0199] [claim:PB-0091] [claim:PB-0097] [claim:PB-0434] [Self-test](self_tests.py) [claim:PB-0265] [claim:PB-0092] “a progress row is discharged by L1” [signed:KT-r2:172#c5] D19 corroboration [claim:PB-0181] [claim:PB-0112] | “`__attempt` (no loop around the three tests)” [signed:SPEC-r2:384#c4] |
| CL-16 | “Protected queue accesses outside the mutex are seen by HB, not by L2 (H6)” [signed:SPEC-r2:385#c1] | T10-12 | [claim:PB-0094] [claim:PB-0093] “The source is `VERIFY-M2-FINDINGS.json`; the edit is not in the catalogue and has no tracked source variant. The local predicate-ownership check is carried to I1b.” [signed:SPECE-r1:66-68#c] | `__core::__run` |
| CL-17 | “O-M2-BULK-EXIT, O-M2-BATCH-ORDER, O-M2-PATCHES, O-M2-FRONTEND-TIMING, O-M-D, O-M-E” [signed:SPEC-r2:386#c1] | — | [I1b disposition](KIND-TABLE.md#i1b-model-obligations) | — |
| CL-18 | “Call order and branch position: V06, V08 and V15 change no pin” [signed:SPEC-r2:387#c1] “In the "Not judged" cell, read "V06, V08, V15, V16 and V17 change no pin".” [signed:SPECE-r1:69] | — | “C++ rows, model order checks, fidelity assessment” [signed:SPEC-r2:387#c3] | — |
| CL-19 | “**Not judged by the model:** the byte layout of the fit decision and the alignment adjustment in `__fit` (V16, V17).” [signed:SPECE-r1:71-72] | T10-04, T10-05; T10-07 | D3/V16 [claim:PB-0119] “P8: corroboration for T10-07's alignment adjustment (carried to I1b), V17; legal control V00” [signed:KT-r2:189#c2] [claim:PB-0181] [claim:PB-0121] [claim:PB-0180] “**I1b** (amendment A1): the signed fixture plan puts T10-07 in I1b-02 and I1b-05; I1a-01 lists T10-04 and T10-05 only.” [signed:KT-r2:118#a] “**A1.** T10-07's alignment adjustment (`std::align` in `__fit`) is carried to I1b, and P8 becomes corroboration.” [signed:KT-r2:314#u] | “**Re-read; recheck trigger:** `__fit`; `__prepare`'s call to it; `__op_block`'s layout.” [signed:SPECE-r1:78] |

[CL-19 alignment](KIND-TABLE.md#bulk-obs-coverage)

## CL-14 inventory

[Journal inventory](drain_inventory.py)

<!-- gen:begin cyclic-unanalysed -->
The full comparison has 54 passing cyclic records outside drain analysis.

| Mutant | `sc` | `sc_hb` | `sc_stale` | `sc_stale_hb` | Total |
|---|---|---|---|---|---|
| `retained_target_recheck` | 4 | 9 | 1 | 4 | 18 |
| `retained_block_recheck` | 4 | 8 | 1 | 4 | 17 |
| `retained_core_recheck` | 4 | 7 | 1 | 4 | 16 |
| `weak_election_stutter` | 1 | 1 | 0 | 1 | 3 |
<!-- gen:end cyclic-unanalysed -->
