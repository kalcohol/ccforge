# Requalifying the default parallel scheduler backend

Use this guide when changing the [pool](../../src/std/parallel_scheduler/default_pool.cpp),
the model, the shared engine or the evidence used to accept the backend.
A successful model run tells you how the model behaved. The source review
establishes which decisions in the implementation it represents. The variant
replays test whether the C++ checks still distinguish the relevant edits.

The [appendix](REQUALIFICATION-APPENDIX.md) preserves the original requirements,
their corrections and the source checklist. Earlier counts and decisions there
refer to the implementation at the time. Use the [source map](variants/README.md#i1b-source-map)
and [kind table](KIND-TABLE.md#i1b-evidence-kinds) for the current implementation.
The kind table governs disagreements about evidence, including the
[reassessment for bulk work](FORM-RECORDS.md#i1b-form-reassessment).

## 1. Identify the affected work

Start from the last qualified commit in an isolated checkout. Run the commands
from the repository root. Stop on a failed command unless the expected digest
difference in step 2 accounts for it. Keep the commit ID and a fresh output
directory for this comparison. Check the baseline before editing.

```bash
BASE=$(git rev-parse --verify HEAD)
mkdir -p build/formal
Q=$(mktemp -d build/formal/parallel-backend.XXXXXXXX)
python3 -B formal/parallel_backend/check.py --check-source
```

If the baseline fails, resolve that discrepancy before relying on it. Compare the
proposed tree with `$BASE`. Include byte changes to the pool, even a line-ending
conversion that leaves the normalized digest intact. Review changes under
`formal/parallel_backend/`, including documentation, tests of the model and
variant inputs. A shared change under `formal/engine/` requires full qualification
of the other models as well.

Include changes to pins, classifications, records, README claims, patches and
recorded outcomes. A change to a designated test, its registration, skips or
policy can change what a passing replay demonstrates. Identify the affected
rows before running it. Use the full procedure below unless a pool comment edit
meets the [quick procedure](#comment-only-edits).

## 2. Inspect the source

Run the source check again on the candidate and inspect the resolved steps.

```bash
python3 -B formal/parallel_backend/check.py --check-source
python3 -B formal/parallel_backend/check.py --steps
```

The old lock may now report a digest change. Account for the difference
against the baseline. An unresolved source fragment, a failed [pin](source_pins.py)
or an unexpected fingerprint needs investigation before proceeding. Read the
statements between the anchors using the [source assessment](FIDELITY-I1A-L.md#i1b-source-checks).
Trace the changed path through success, failure, retry and completion as applicable.
For a change in source form, update the pin and its FORM record together,
replay the paired variant and obtain independent review of that decision.

### Comment-only edits

This route is available only when the proposed edit changes comments in
`src/std/parallel_scheduler/default_pool.cpp` alone. The baseline must already
be qualified. The model, engine, expected data, pins and test policies stay
unchanged. Keep checked-out submodules clean, including untracked files.
The only expected discrepancy at this point is the pool digest.

Before refreshing the lock, run the checker's self-test and compare with the
saved commit. Keep its full ID and the output from both comparison passes
so a reviewer can repeat the proof on the finished tree.

```bash
python3 -B scripts/check-parallel-backend-comments.py --self-test
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE" --sync-variants
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE"
python3 -B scripts/replay-parallel-backend-variants.py prepare
```

The checker must prove equality of the token streams after removing comments.
It compares source spelling conservatively, including spacing between tokens,
literal contents and preprocessing directives. It rejects raw strings,
continued lines and location-sensitive spellings such as `__builtin_COLUMN`,
`source_location` and `assert`. It does not expand macros. Use the full
procedure if a macro could observe a changed location, the checker cannot
establish equality, a patch location is ambiguous or the effect is uncertain.

Synchronization updates the pristine mirror, patch line offsets and hashes in
the manifest. The verification pass must reproduce those changes. A hunk may
move, but its context must match with zero fuzz.

If the checker reports missing context, repair just the named patches against
the edited pool. Repeat both checker commands with `--rebased ID` for each
repair, then run `prepare`. For example, if only V03 lost context, use

```bash
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE" --rebased V03 --sync-variants
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE" --rebased V03
python3 -B scripts/replay-parallel-backend-variants.py prepare
```

The repaired patch must apply exactly and reproduce the original variant's
code spelling. Keep the printed replay list. Follow
[step 4](#4-rebase-and-replay-the-variants) with that list (`--variants V03`
in this example) on the platforms listed there. Verify V00 and compare the
affected results before returning here. The other variants need no replay.
Do not refresh the lock if the proof or a required replay fails.

For a successful mechanical comparison, record why the changed comments leave
the model and its source mapping intact. Put that assessment in `ASSESSMENT`.
The runner writes the lock only after a matching, unfiltered quick comparison.

```bash
python3 -B formal/parallel_backend/check.py --tier quick --jobs 12 \
    --out "$Q/quick" --refresh-lock --assessment "${ASSESSMENT:?Set the comment assessment}"
python3 -B formal/parallel_backend/check.py --check-source
```

Check that `last_full_qualification` is unchanged. This route waives the
remaining variant replays and keeps the previous full journal and extract. Finish
with the [evidence checks](#8-verify-the-evidence-and-review-the-result).

## 3. Review the kind of each affected row

Find the requirement in the [kind table](KIND-TABLE.md) and identify the
source decision that would violate it. If the implementation cannot express
the variant directly, use the smallest restructuring that exposes the decision.
Record that shape and pin it. Reconsider the classification after replay.

| Kind | Evidence needed for acceptance |
|---|---|
| FORM | The source variant survives the complete lane set. Explain why the change is equivalent and point to the pin and [FORM record](FORM-RECORDS.md) that preserve the source shape. |
| OBS | Identify the observable check and the input that distinguishes a bad decision. For a designated C++ row, verify its baseline and the specific diagnostic on the paired variant. |
| ASSUME | Identify a platform or program obligation. Safety invariants and eventual dequeue (A-2) remain checks. |

The bulk implementation can run competing activations. In particular, use
the [current retirement and wake tests](KIND-TABLE.md#i1b-evidence-kinds)
for V04 and V14. Arguments about a single activation do not establish those
results.

## 4. Rebase and replay the variants

Use the [variant runbook](variants/README.md#replay) and
[manifest](variants/manifest.json). For a full qualification, bring V00 and
its mirror into byte agreement with the proposed pool, rebase V01 through
V19 and V10b, and include the V99 publication canary. Check that the diffs
still express the intended changes. Record the SHA-256 values of V00 and the
complete patched files in the manifest. Verify them before the first build.

```bash
cmp src/std/parallel_scheduler/default_pool.cpp formal/parallel_backend/variants/input/default_pool.orig.cpp
python3 -B scripts/test_replay_parallel_backend_variants.py
python3 -B scripts/replay-parallel-backend-variants.py prepare
```

Run the commands in the runbook serially per source tree. Preserve separate
registration snapshots and outcomes for `llvm`, `zig`, `gcc-exec`, `tsan`,
`asan`, `G-A`, `G-U`, `msvc`, `mac23` and `mac26`. For a targeted rebase use
`--variants` with the affected IDs in place of `--all` and keep the V00 control.
Use fresh output directories for a new comparison. Keep the source tree
idle while the tool temporarily installs and restores patched files.

Compare the results with the [designation list](KIND-TABLE.md#6-frozen-designation-list),
[bulk additions](variants/README.md#i1b-designated-additions) and
[recorded outcomes](variants/OUTCOMES.md#worker-policy-replay). Require a passing
V00 on the designated row and the specified failure on its paired edit.
Record the reason for each skip. A crash, timeout or unrelated failure cannot
stand in for a required assertion. Run the
[trace comparison](../../test/execution/parallel_backend_trace.py) on the
unmodified verbose V00 log as the runbook describes. A lost designated
result on the tree to be merged blocks acceptance.

## 5. Compare the model and replay its witnesses

Start with the quick tier. For the full comparison, write a fidelity assessment
covering the changed code between anchors and the limits of the model. Set
`ASSESSMENT` to that text and `H` to the qualification helper as explained in
[witness replay](README.md#witness-replay). Use the [exploration bounds](README.md#bounds-and-source-coverage)
and the [wall-time limit](REQUALIFICATION-APPENDIX.md#5-compare-the-model-and-replay-its-witnesses).
Keep wall time, jobs and peak worker memory from the run summary.

```bash
python3 -B formal/parallel_backend/check.py --tier quick --jobs 12 --out "$Q/quick"
git show "$BASE:formal/parallel_backend/expected/results.tsv" | grep '^base\.' > "$Q/base.tsv"
grep '^base\.' formal/parallel_backend/expected/results.tsv > "$Q/candidate.tsv"
cmp "$Q/base.tsv" "$Q/candidate.tsv"
python3 -B formal/parallel_backend/check.py --tier full --jobs 12 \
    --out "$Q/full-refresh" --refresh-lock --assessment "${ASSESSMENT:?Set the fidelity assessment}"
```

The full command compares without updating expectations. It issues a candidate
lock only on a match. Require unchanged base rows, complete exploration, the
declared outcomes and a killing input for each catalogue entry. Investigate
differences before continuing. A filtered run or a rewrite of the expected
results cannot establish the comparison.

Run the [witness replay command](README.md#witness-replay) with the same
`Q`, then check the [drain selection](KIND-TABLE.md#i1b-model-obligations)
against that journal.

```bash
JOURNAL="$Q/full-refresh/results.jsonl"
python3 -B formal/parallel_backend/drain_inventory.py "$JOURNAL"
```

Require the saved choices to replay and the inventory to account for the
complete run. A cyclic pass outside the selected whole-graph analysis blocks
acceptance. The [CL-14 inventory](#cl-14-inventory) reports this result for
the last full comparison.

## 6. Classify limits and unresolved findings

### Residual checks by source location

Follow the [CL-01 through CL-19 checklist](REQUALIFICATION-APPENDIX.md#residual-checks-by-source-location).
Reread the named source at each entry and confirm that its evidence still
covers what the model leaves unexamined. Record the justification and the
source change that would invalidate it.

When a model edit has no effect on the analysed inputs, document it as a
limit only with independent coverage. FORM needs its pin and record. OBS
needs a C++ test that detects the corresponding source change by the required
diagnostic. If that source change is demonstrably equivalent, supply the
written argument, a checked invariant and a combined control that fails.
Otherwise keep the item open as a finding.

## 7. Verify the lock and regenerate the full evidence

On the full route, check the candidate lock, authenticate the issuing journal
and rebuild the [run extract](../evidence/parallel_backend/run-extract.json).
The journal and summary must come from the same run as the lock.

```bash
python3 -B formal/parallel_backend/check.py --check-source
python3 -I -B scripts/evidence-generate.py extract --root . \
    --journal "$JOURNAL" --summary "$Q/full-refresh/summary.md" \
    --out formal/evidence/parallel_backend/run-extract.json
```

## 8. Verify the evidence and review the result

Review the [claim registry](../evidence/parallel_backend/claims.json) against
the revised tree. Check the pointers into both `default_pool.cpp` and
`variants/manifest.json`. The comment checker does not edit the registry.
If the manifest changed, verify the variant list against PB-0123 and
check that its line range still covers the list. For the current range,
compute the digest below and update that pointer by hand.

```bash
sed -n '5,28p' formal/parallel_backend/variants/manifest.json | sha256sum | cut -c1-16
```

Regenerate the evidence from the lock and the extract. This updates the
source digest in the assessment, while the [index](../README.md) continues
to use the most recent full qualification.

```bash
python3 -I -B scripts/evidence-generate.py write --root . --strict
python3 -B formal/parallel_backend/check.py --check-source
bash scripts/audit-docs-and-examples.sh
```

For the comment route, repeat the read-only proof on the final tree using
the original qualified commit. Include the same `--rebased ID` arguments
for manual repairs. A reviewer can run this command after checkout of the
candidate commit, with the original commit available locally.

```bash
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE"
```

The checker reads the baseline pool, lock and variants from Git. It verifies
that the refreshed quick lock matches the edited pool and retains the last
full qualification. In the source assessment and claim registry, it permits
only the generated source digest and PB-0123 manifest digest to change.
Use `--sync-variants` only before refresh. The proof complements the source
and evidence checks above.

Inspect the final diff and have an independent reviewer check the affected
rows, the assessment and the replay results. A narrower claim, a change of
kind or a new form of evidence cannot close a finding during a correction.
A missing proof, lost required failure, weakened procedure or false registered
assertion remains material. Resolve material findings before accepting the
lock and track editorial corrections through review. If the evidence changes
during review, repeat the affected checks on the final tree.

## CL-14 inventory

[Journal inventory](drain_inventory.py)

<!-- gen:begin cyclic-unanalysed -->
The full comparison has 0 passing cyclic records outside drain analysis.

| Mutant | `sc` | `sc_hb` | `sc_stale` | `sc_stale_hb` | Total |
|---|---|---|---|---|---|
|  | 0 | 0 | 0 | 0 | 0 |
|  | 0 | 0 | 0 | 0 | 0 |
|  | 0 | 0 | 0 | 0 | 0 |
|  | 0 | 0 | 0 | 0 | 0 |
<!-- gen:end cyclic-unanalysed -->
