# Default parallel-backend protocol model

The signed I1-M round-2 model covers the three-phase bootstrap, FIFO queue,
ordinary activation and bulk join. I1a supplies only the identity and start,
queue and ordinary-operation source. It does not ship a provider and has no
bulk implementation. The full model still explores bulk and the frontend's
translated-token handoff. Neither is qualified against C++ by the I1a lock.

## Source step set and fragment corrections

`model.PLANNED` retains the signed step identities and anchors, with the two
I1a corrections below. `I1A_SOURCE_STEPS` exposes every planned reference
through `model.STEPS` and `step_table()` except the five in
`I1B_SOURCE_STEPS`: `rdcur`, `claim`, `exec`, `cancel`, `cancel_cas`.
The unchanged engine uses those two views for tier preflight and
`--check-source`, respectively. The five deferred entries have descriptive
text in those views and keep their real bulk anchors in `PLANNED`. No C++
placeholder is needed. The checker self-test keeps both views in sync and
requires 51 resolved I1a anchors across 40 actions. The step set is part of
the checker digest. I1b must extend it when the bulk source exists and
requalify the full model.

| I1a scope | Checked step IDs |
|---|---|
| Admission and start | `submit`, `ph_load`, `elect`, `own_load`, `inner_error`, `ph_wait`, `ph_wake`, `mark_set`, `sample_T`, `alloc_block`, `make_core`, `launch`, `detach`, `w_write`, `pub_ready`, `pub_idle`, `ph_notify`, `mark_clear`, `enter` |
| Queue | `q_lock`, `link`, `q_unlock`, `notify`, `pop`, `pred`, `wait`, `wake`, `take`, `w_unlock` |
| Ordinary operation | `size`, `spill`, `init`, `act`, `poll`, `mark`, `retire`, `cl_read`, `cl_destroy`, `cl_free`, `terminal` |

- `launch` now anchors the call with `__worker_main` as the fourth argument.
  T8-34 gives the launcher policy the worker entry explicitly.
- The first `size` anchor now sets `__chunk` to 1. This is the fixed unused
  field for T10-09's ordinary operation. The one-record aggregate determines
  size and alignment at compile time. The second `size` anchor is unchanged.

## Model boundary

Bootstrap covers election, the owner mark, phase waiters, failures and
retention, and the worker's first step. Queue and retirement cover publication,
wake, removal, poll, credit, cleanup and exactly one terminal. The bulk
model also covers the cursor and cancellation, and abstracts the
[frontend stop adapter](../proxy_stop_adapter/README.md) at terminal entry.
The model does not cover identity allocation in the real C++ runtime,
process exit, the platform's thread-identity reuse, or actual progress in a
thread library. Those require platform evidence and source assessment.

The bounded scenarios explore sequentially consistent transitions,
happens-before relations, or stale coherent reads as selected by the tier.
The model assumes thread entry and scheduling, returning foreign calls and
mutex admission when contention ends. It checks dequeue and drain within
the finite-call scope of T10-65. `sensitivity.txt` declares the exact
configuration failures. Each killed mutant must have at least one failure in
a whole tier, and every actual record is compared with the signed expected
results. A full comparison includes 6,099 configurations, 1,659 of them
declared failing controls or mutants.

The source check is lexical. Read the code between anchors to assess the
T8 startup ordering, publication and dequeue mutex boundaries, the one-poll
ordinary channel decision and the T10 terminal lifetime rules. The
runtime and platform fixture commands are in [Testing](../../docs/testing.md).

## Running and lock qualification

```sh
python3 -B formal/parallel_backend/check.py --steps
python3 -B formal/parallel_backend/check.py --check-source
python3 -B formal/parallel_backend/check.py --tier quick
python3 -B formal/parallel_backend/check.py --tier full --jobs 8
```

**Candidate 1 lock is provisional.** A whole non-updating full comparison and
its resource record precede generation. The provisional lock allows
`--check-source` and the docs audit in this round. The specification role's
accepted update must carry this source step-set mechanism, the fragment
corrections and the M-01–M-08 and mutation re-probe dispositions. Repeat the
whole comparison and record resources and fidelity before issuing the final
lock. Only that final lock may land.

The lock fingerprints the bytes of
[`default_pool.cpp`](../../src/std/parallel_scheduler/default_pool.cpp) (CRLF
normalized to LF), the checker and the expected data including
`sensitivity.txt`. Every byte edit needs a written fidelity assessment and
lock refresh. Use quick only for a comment-only or model-neutral edit when
the checker and expected-data digests equal those of the last full
qualification. Any other edit requires a full qualification. Always run a
passing comparison with a written assessment before refreshing. Leave
`formal/engine/` unchanged.
