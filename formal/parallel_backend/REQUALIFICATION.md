# I1a-L requalification checklist

1. **When.** Recheck on any raw-byte change to `default_pool.cpp`, including comments or line endings, on
   any change under `formal/parallel_backend/`, and on any change under `formal/engine/` (every model
   requalifies). The raw-byte trigger is independent of `source.lock`: its source digest normalizes CRLF
   to LF, so a line-ending-only change can trigger review without changing the digest. S2 also triggers on
   gate artefacts outside the model tree: the designated C++ fixtures, their registrations, skip lists and
   test policies, and tracked variants (patch edits or rebases and their recorded outcomes). For **each**
   trigger above, apply the fix-pass restrictions, have the owner replay the affected variants on
   the affected signed configurations, and have the confirming reviewer recheck the change and the evidence.
   This also applies to changes to the kind table, pins, records (including FORM and qualification records),
   README claims and model.
2. **Anchors and pins.** `check.py --check-source`: 55 anchors and `source_pins` (61 counts, 13 lines). A pin that
   fails is either the edit's defect or a changed form. A pin value changes only together with its FORM record,
   a replay of its paired variant, and a recheck by the reviewer (a pin is a gate artefact, S2 (a)).
3. **Kind table.** For a confirmed finding, use the signed survival-and-equivalence test: FORM only if its
   source variant survives every lane and a written equivalence argument exists; otherwise OBS. If source
   shape excludes the edit, use the smallest restructuring and record and pin that shape. This test does
   not reclassify a platform or program assumption. The signed
   [kind table](KIND-TABLE.md) holds the kinds and the frozen designation list D1–D19 (its section 6); the
   [FORM records](FORM-RECORDS.md) hold the equivalence arguments.
4. **Variant replay.** After the affected-configuration replay for a trigger, the owner rebases and replays
   **every** tracked variant (V01–V19 and V10b, with V99 as the publication canary) on the **landing tree**
   on the ten signed configurations: llvm, zig, gcc-exec, tsan, asan; gcc-address and
   gcc-undefined (`scripts/verify-i1a-gcc-sanitizers.sh`); msvc (the Windows host); macos-cxx23 and macos-cxx26 (the macOS host).
   Compare with the recorded [outcome tables](variants/OUTCOMES.md). A designated kill not reproduced on the
   landing tree or an open round-3 gate-artefact finding blocks. Name every skip. [`variants/`](variants/README.md)
   holds the patches, `manifest.json`, `OUTCOMES.md` and the runbook,
   and no `.py` file. The replay tool is `scripts/replay-parallel-backend-variants.py`, with its self-test
   `scripts/test_replay_parallel_backend_variants.py`; outside this package, neither enters the checker digest.
5. **Model.** Run quick and targeted checks first. For changed expectations, run the expected-updating full tier,
   inspect the record changes, then run the whole non-updating full comparison. Every base configuration must pass,
   every catalogue mutant must be killed, and every control must behave as declared. Name and account for any
   changed base records. Record wall time, jobs and peak memory. Limits: 3,000,000 states per configuration, three
   hours at 12 jobs. Replay every saved witness of the full run that issued the lock (command below).
6. **Limits.** Re-read the named source and apply S5's limits rule. An edit that changes no behaviour on any analysed
   scenario is a limit only if another admissible artefact covers the row. For FORM, require the pin and record.
   For OBS, require a C++ row that kills the source analogue by a named failure, or written equivalence for the
   source analogue together with the covering invariant and failing combined control that M-07 requires. Otherwise
   it is a finding, and an open finding after recheck counts as a row without an admissible artefact. Narrowing a
   claim, retagging OBS as FORM or ASSUME, or introducing a new kind of artefact does not close a finding.
7. **Fidelity assessment and lock.** Written assessment of the statements between the anchors; refresh as
   `formal/README.md` describes (quick only for comment-only edits). Never refresh without a passing run.
   The whole non-updating full comparison with `--refresh-lock --assessment TEXT` issues the lock only on a match.
   Verify the recorded lock with `--check-source`. Only the lock accepted under S2 lands.
8. **I1b** replaces this lock: its first candidate triggers the FORM re-evaluation at k ≥ 2 and a full requalification.

The I1a-L restricted fix pass's **Step 5 `full-refresh`** is the non-updating full run that issued
[`source.lock`](source.lock), under `last_full_qualification`. From the repository root, set `H` to the
witness-replay helper from the review records and `Q` to the Step 5 model qualification bundle (the directory containing `full-refresh/`).
Replay that run's journal explicitly, using the current checkout's model:

```bash
PYTHONPATH="$PWD/formal" python3 -B -c '
import runpy, sys
from parallel_backend import model, tiers
sys.argv.pop(0)
runpy.run_path(sys.argv[0], run_name="__main__")
' "$H" "$Q/full-refresh/results.jsonl"
```

| Entry | Not judged by the model | Rows | Covering artefact | Re-read in the source; recheck trigger |
|---|---|---|---|---|
| CL-01 | A mark write of `false` after a negative query (H1, V01) | T10-16 | FORM: pin `__stopped_` 3, record | `__run_claim_free`, `__set_stopped`; any new write of `__stopped_` |
| CL-02 | Samples per query (H12, V02) | T10-15/16 | FORM: pins `try_query` 1, `stop_requested` 1, record | `__poll` |
| CL-03 | Local result of a query with no token | T10-15 | OBS: the C++ row `01_ordinary` kills V15 by the assertion `wrong terminal channel` on all ten configurations (kind table F3, D1); CH corroborates; the model's local no-token check is carried to I1b | `__poll`'s `__tok &&` |
| CL-04 | A read-modify-write that leaves the count unchanged (H13a, V03) | T10-29 | FORM: pins `fetch_sub` 1, `__credits_` 3, `fetch_sub(1, std::memory_order_acq_rel) == 1`, record | `__retire`, `__prepare` |
| CL-05 | Finality taken from the kind, not the returned value (H13b, V04) | T10-29 | FORM at k = 1: line `if (__retire()) {`, record; I1b: C++ row with V04 | `__activate`; any k ≥ 2 source |
| CL-06 | Detach before the slot is constructed, or of the slot whose launcher threw (H4, V06, V07) | T8-17/49, J-T8-2 | OBS: P1, detach eligibility recorded per slot after `base::__launch` returns and consumed at the test detacher's first instruction: a named, process-ending assertion on all ten configurations (D1, D4–D8); legal control `04_detach-retained` (D9); P2, `detach_attempts == started`, is a postcondition only; the I1b model guard | `__attempt`'s launch loop |
| CL-07 | A second weak election after a spurious failure (H3, V05) | T8-11 | OBS (kind table F7): L1 kills `weak_election_stutter`; a limit covers only the bounded weak, weak, strong edit (argument E7, covering invariant L1, failing combined control `weak_election_stutter`); pins `compare_exchange_weak` 0 and `compare_exchange_strong` 2 are regression locks | `__admit` |
| CL-08 | A pointer retained by a failed attempt that nothing reuses (H8, V08) | J-T8-2, T8-13/45 | OBS: the model invariant D3 kills `unallocated_slot_block_retained` and `core_pointer_before_construction` where a later attempt reuses the pointer; the no-reuse trace is that invariant's boundary, not an equivalence. P3's named assertion in the retry's `make_core` seam of D10 (`04_start-block`) requires the retained slot pointer to lie inside an array allocation observed on the submitting thread during that retry. An unrelated allocation is a negative control and does not satisfy the assertion. V00 passes on the same row; V08 fires the named assertion on the nine configurations where D10 runs, in step 3 and in the post-fix replay (`variants/OUTCOMES.md`). Legal reuse D11 and negative control D12 are unchanged | the three `if (… == nullptr/0)` of `__attempt` |
| CL-09 | Order of a phase store with no later cross-thread acquirer (H11, V09) | T8-13/41 | OBS: HB on `idle_store_relaxed`; TSan retry rows corroborate; pins `memory_order_release` 2, `memory_order_relaxed` 4 | `__publish_idle`, `__publish_ready` |
| CL-10 | A spill attempt that throws and is retried (H9, V11, V19) | T10-06; T10-05 | OBS: P4 in `05_spill-one-shot` and `05_spill-one-shot-control` (D16, D17). Both install a scoped, finite, nonallocating returning `new_handler`. D16 requires one attempt, the original exception once on the caller thread, nothing published and zero handler calls. D17 passes with the handler installed. V19 fires D16's `spill allocation attempted more than once` on the nine configurations where D16 runs in the post-fix replay (`variants/OUTCOMES.md`). The existing assertion kills of V11 by D14 and D15 stay distinct; pin `operator new` 1; carried: High 9 (T10-05), I1b | `__prepare`, `__submit`'s handler |
| CL-11 | A phase or start-state read on a worker thread outside `step_worker` (H10, V12) | T8-59, T8-39 | By the kind table (FORM if V12 survives every lane): pin group E, record | `__worker_main`, `__core`'s members; any path from worker entry to engine state |
| CL-12 | The guarded H7 edit only: a worker publisher substitutes `notify_one` when exactly one peer is parked and unnotified | T10-11 | OBS limit by equivalence E6: same wake set, covering invariant W1, failing combined control `nested_notify_one` (guard removed, N6). Unconditional V14 is a separate OBS edit, covered by N6 and W1 killing `single_wake` (F14), not by this equivalence. Pins `notify_one` 0, `notify_all` 3 and line `__core.__cv_.notify_all();` are regression locks | `__publish` |
| CL-13 | (i) Pre-notify polling is now judged, not a limit. Remaining boundaries: (ii) anything between caller-side `set_error` and return (no model step); (iii) `held` in the classifier is read from the wait's marker; (iv) what a foreign call waits for | T10-11/13/48, A-3 | OBS: N8 records the publishing unlock's notification debt and requires the publisher's next backend action to issue that notify. It kills V18's bounded counterpart `publisher_polls_before_notify` on 142/154 configurations (witness `publisher_polls_before_notify.m06_nested_term_w1.sc`). N8 (a) still judges wait objects and (b) requires return after notify, killing V10, V10b, v5 and v5b counterparts. All four legal allocator-wait scenarios pass (F11). Pin group D, the handler's shape and W = 1 nested C++ row are supporting evidence | `__submit`, `__publish`, `__prepare`, `__admit` |
| CL-14 | Fair cycles outside the analysed configurations; three cyclic unclassified `weak_election_stutter` records (H14) | T10-34/65, M-06 | Scope (S4); carried: High 14, O-M2-DRAIN-INVENTORY, I1b | — |
| CL-15 | A call-free branch of a `FOREIGN` action other than the three of `RETAINED_CALLS` | T10-65 | None exists in the base model; a new one must join `RETAINED_CALLS` with its evidence and a killed mutant. Those three record one call at entry, not on resumption or a retained hit. The reached-edge self-test checks the split allocator entry and resumption and each retained hit. See F6 and the [ranking argument](RANKING-START-RETRY.md). V13 fires D19's named deadline assertion on all ten configurations (P6, corroboration); L1 discharges progress | `__attempt` (no loop around the three tests) |
| CL-16 | Protected queue accesses outside the mutex are seen by HB, not by L2 (H6) | T10-12 | OBS: HB kills the verifier's `h6_peek_after_unlock` in 21/146 configurations (`VERIFY-M2-FINDINGS.json`; the edit is not in the catalogue and has no tracked source variant); the local predicate-ownership check is carried to I1b | `__core::__run` |
| CL-17 | O-M2-BULK-EXIT, O-M2-BATCH-ORDER, O-M2-PATCHES, O-M2-FRONTEND-TIMING, O-M-D, O-M-E | — | Carried to I1b | — |
| CL-18 | Call order and branch position: V06, V08, V15, V16 and V17 change no pin | — | C++ rows, model order checks, fidelity assessment | — |
| CL-19 | The byte layout of the fit decision and the alignment adjustment in `__fit` (V16, V17) | T10-04, T10-05; T10-07 | T10-04/05: the C++ row `01_ordinary-allocations` kills V16 by assertion on nine configurations (D3). T10-07's adjustment is carried to I1b; in I1a, V17 is corroborated by UBSan reports on asan and gcc-undefined and by P8 on the other seven configurations except zig, where the trap ends the rows first (kind table section 8, item 8) | `__fit`; `__prepare`'s call to it; `__op_block`'s layout |

Kinds and C++ row names were reconciled with the signed kind table on 2026-12-08 (errata E6 and E7 of the Part B′ specification). The signed table wins where they differ.
