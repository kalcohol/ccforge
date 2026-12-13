# FORM review records

## I1b FORM reassessment

S8 reopens R1–R5 at k ≥ 2. The line numbers here refer to the [I1b variant input](variants/input/default_pool.orig.cpp).
V00 passes [the source pins](source_pins.py). The paired patches reproduce the pin changes below
[claim:PB-0127] [claim:PB-0128] [claim:PB-0129]. F1, F2, F4 and F18 remain **candidates** pending the
[ten-configuration replay](REQUALIFICATION.md#4-rebase-and-replay-the-variants). Loss of survival on a lane
requires OBS. F5 already moves to OBS.

### R1 · F1 · V01 [claim:PB-0194]

T10-16/17 and J-T10-2 forbid writing the mark on a negative dequeue poll. The only callers of
`__set_stopped` (80) are `__run_claim_free` (84–93) on stop and `__cancel` (103–107) on winning
cancellation. V01 adds a false store after a negative claim-free poll.
Dispatch in `__activate` (151–156, inputs at 416–422) restricts that path to ordinary and
zero-count operations with one record (379–381). Initialization to
false (65, 184) precedes publication. E-1 orders initialization before the worker’s reads.
The sole activation stores false and later reads it in `__finish` (192)
on the same thread.
A false store in the bulk loop could race the canceller.
Recheck mark accesses, dispatch, quota and completion paths.
Pin `__stopped_` 3→4.

### R2 · F2 · V02 [claim:PB-0195]

T10-15 requires one sample of an engaged token. Both callers (86, 116) use `__poll` (75–78).
V02 adds a discarded `stop_requested()` before the conditional return. The proxy sees the same
poll boundaries and a single query. Even with concurrent stop or retirement, the retained sample
falls inside that poll and alone determines the result. Conversely, the discarded sample can
immediately precede the original. It registers no callback and its result has no consumer.
Recheck callers, sample visibility and token type or lifetime. The `try_query` count stays at 1.
The other affected pins are `stop_requested` 1→2 and `(void)` 0→1.

### R3 · F4 · V03 [claim:PB-0196]

T10-29 requires a single count update per activation. After initialization (397),
`__activate` (157) calls `__retire` (139–145) for one `fetch_sub(1, acq_rel)`.
V03 adds a discarded acq_rel `fetch_sub(0)`. A peer can decrement in between but cannot finish while
this credit remains. Erasing the zero updates preserves the real modification order, reported values,
final holder and E-2/E-3 handoff through the real decrements. Inserting them immediately before their
respective decrements reproduces the original observations. The test policy reports only the
real decrement's old value. The assignment to `__old` and comparison with 1 remain pinned.
Recheck count accesses, ordering, reports and any dependency on the extra synchronization.
Pins `fetch_sub` 1→2, `__credits_` 3→4, `(void)` 0→1.

### R4 · F5 · V04 [claim:PB-0197]

T10-29 gives cleanup exclusively to the activation whose own decrement returned 1. The worker
(233) calls `__activate` (157–160), which branches on the result of `__retire` (139–145).
V04 discards the result and always enters cleanup. At k = 2 even one worker serving both records first gets 2.
The [OBS row](KIND-TABLE.md#i1b-evidence-kinds) checks this branch. Recheck credit accounting,
saved results and cleanup entry. The token and line
pins for `if (__retire<_Policy>())` fall from 1 to 0 and `(void)` rises from 0 to 1.

### R5 · F18 · V12 [claim:PB-0198]

T8-59 and T8-39 exclude worker-entry and queue-loop reads of phase, worker counts and unpublished
core pointer. `__attempt` (330) passes `__worker_main` to the launcher (261–264). Entry (294) passes
core and slot to `__run`. The core (217–236) holds only mutex, condition and queue. Production
observers are empty. Nested submissions are separate invocations.
V12 introduces the missing path by adding a core member, setting its phase pointer after core
creation (327) and discarding an acquire-load before entering the loop.
S-3 publishes the pointer, preceded by S-2 on retained-core retry. Inserting or erasing the
read changes neither queue nor activation decisions at any batch size.
Recheck core members, entry, launch, observer access, publication and engine lifetime. Group E detects
`->load(` 0→1, `memory_order_acquire` 7→8, `std::atomic<` 4→5, `static_cast<void>` 0→1,
`__phase_` 19→21 and loss of the one-line entry. The core member lines and thread construction
remain pinned. Added members still need inspection. S9 covers modeled worker steps only.

## I1a-L FORM review records

The remaining records are historical. Their lines refer to `variants/input/default_pool.orig.cpp` at `c1e1073b`.
“A record does not claim the form is unobservable in general. It claims that on the I1a slice's inputs the paired patch changes no behaviour, names the rule the patch breaks, and names the pin that fails on it.” [signed:FR-r2:8-9#u]

For the [replay outcomes](variants/OUTCOMES.md), follow V01 and V02 for R1 and R2 [claim:PB-0230] [claim:PB-0231],
V03 and V04 for R3 and R4 [claim:PB-0232] [claim:PB-0233], and V12 for R5 [claim:PB-0236].

“**Requirement on the pins (owner's to hand to the implementer).** The pins of the FORM rows are accepted only if the stripper rejects a string or character literal left unclosed at end of file, rejects raw strings, and the check runs on every `check.py` entry point including `--steps` (erratum E4). The specification prototype falls through on an unclosed literal.” [signed:KT-r2:229-232#u]

## R1 · F1 · T10-16, J-T10-2: no write of the stopped mark on "no stop"

- “**Signed requirement.** T10-16: "Stop → the activation writes the stopped mark. No stop → nothing is written." J-T10-2: the mark "has exactly two writers", each writing it before its own credit release.” [signed:FR-r2:13-14#u]
- “**Enforcing expression and caller.** `__header::__run_claim_free` (72–76): `if (__poll()) { __set_stopped(); }`; `__set_stopped` (69) is the only write of `__stopped_`. Caller: `__header::__activate` (83).” [signed:FR-r2:15-16#u]
- “**Why the inputs mask the edit.** Argument E1: one record and one activation per operation (`__quota` 1). The publishing invocation initialises the object to `false` when it constructs the block, before publication; the queue mutex orders that before the sole worker activation. The object therefore holds `false` when V01 stores `false`; the writer is the sole activation before its decrement, and the only reader, `__finish` (105), runs later on the same thread.” [signed:FR-r2:17-21#u]
- “**Paired patch and its violation.** V01: `const bool __s = __poll(); if (__s) { __set_stopped(); } else { __stopped_ = __s; }`. The `else` branch is a third writer and writes on "no stop".” [signed:FR-r2:22-23#a]
- “**Recheck trigger.** Any new read or write of `__stopped_`; any change to `__run_claim_free`, `__set_stopped` or `__finish`; the first operation with more than one activation that reaches this path.” [signed:FR-r2:24-25#u]
- “**Covering pins.** `__stopped_` 3 (V01: 3 → 4).” [signed:FR-r2:26#u]

## R2 · F2 · T10-15: one `stop_requested()` per poll

- “**Signed requirement.** T10 notation: "A poll is one evaluation of `r.try_query<inplace_stop_token>(get_stop_token)` followed, if it yields a token, by `stop_requested()`"; T10-16: "No second poll and no second decision anywhere."” [signed:FR-r2:30-31#u]
- “**Enforcing expression and caller.** `__header::__poll` (64–67): one `try_query` (65), then `return __tok && __tok->stop_requested();` (66). Caller: `__run_claim_free` (73).” [signed:FR-r2:32-33#u]
- “**Why the inputs mask the edit.** Argument E2: the added sample's result is discarded and feeds no decision, and `stop_requested()` on a `std::inplace_stop_token` has no side effect and takes no lock. The returned value is the second sample, taken inside the same poll; a poll's sample may legally fall at any instant between the query and the return, so each result of V02 is a result of the original with its one sample at that instant. The receiver sees one `try_query` either way.” [signed:FR-r2:34-38#u]
- “**Paired patch and its violation.** V02 inserts `if (__tok) { (void)__tok->stop_requested(); }` before the return: two samples in one poll, the first discarded.” [signed:FR-r2:39-40#a]
- “**Recheck trigger.** Any change to `__poll`; a queried token type other than `std::inplace_stop_token`; any token or query result kept beyond the poll expression.” [signed:FR-r2:41-42#u]
- “**Covering pins.** `try_query` 1, `stop_requested` 1 (V02: 1 → 2), `(void)` 0 (V02: 0 → 1).” [signed:FR-r2:43#u]

## R3 · F4 · T10-29: one read-modify-write on the credit count

- “**Signed requirement.** T10-29: the activation "releases its credit with **one** atomic read-modify-write on the credit count, `fetch_sub(1, acq_rel)` … The count is never loaded again by anyone."” [signed:FR-r2:47-48#u]
- “**Enforcing expression and caller.** `__header::__retire` (78): `return __credits_.fetch_sub(1, std::memory_order_acq_rel) == 1;`. Caller: `__activate` (84). The only other access is the initialising store in `__prepare` (302).” [signed:FR-r2:49-51#u]
- **Why the inputs mask the edit.** Argument E3: a decrement by zero stores the value it read and its result is
  discarded, so the count's values and the real decrement's result are unchanged, at every k. It is one more event in
  the count's modification order. Its ordering is redundant on the correct path: correctness needs only edge E-2,
  which the real decrements supply, and the same thread's real decrement follows at once with the same order; at
  k = 1 the publishing thread initializes the count before publication, and only the sole activation's worker
  touches it after publication.
- “**Paired patch and its violation.** V03 puts `(void)__credits_.fetch_sub(0, std::memory_order_acq_rel);` before the real decrement: a second read-modify-write, and a second read of the count.” [signed:FR-r2:57-58#a]
- “**Recheck trigger.** Any change to `__retire`; any new access to `__credits_`. The edit adds an acquire and a release, so a recheck also asks whether a correct order elsewhere now depends on it.” [signed:FR-r2:59-60#u]
- “**Covering pins.** `fetch_sub` 1 (V03: 1 → 2), `__credits_` 3 (3 → 4), `fetch_sub(1, std::memory_order_acq_rel) == 1` 1, `(void)` 0 (0 → 1).” [signed:FR-r2:61-62#u]

## R4 · F5 · T10-29: the returned value is the only finality test (k = 1 only)

- “**Signed requirement.** T10-29: "The value it returns is the only finality test: the activation is final **iff the result is 1**."” [signed:FR-r2:66-67#u]
- “**Enforcing expression and caller.** `__header::__activate` (82–87): `if (__retire()) { __finish(); }`. Caller: `__core::__run` (144), `__rec->__hdr_->__activate();`.” [signed:FR-r2:68-69#u]
- “**Why the inputs mask the edit.** Argument E4: `__k` is `min(__quota, __workers)` with `__quota` 1 (285–287) and at least one worker after a successful `__admit`, so one credit, one record, one activation, and its decrement always returns 1. The branch is always taken.” [signed:FR-r2:70-72#u]
- “**Paired patch and its violation.** V04: `(void)__retire(); __finish();`. Finality is decided by the kind of operation and the result of the decrement is discarded.” [signed:FR-r2:73-74#a]
- “**Recheck trigger.** Any source in which `__k` can exceed 1: I1b's first candidate. From then the row is OBS and V04 is the positive control of its C++ row (S8); the model analogue `final_by_last_claim` already fails at k = 2. Also any change to `__activate` or `__retire`.” [signed:FR-r2:75-77#u]
- “**Covering pins.** `if (__retire())` 1 (V04: 1 → 0), line `if (__retire()) {` 1 (1 → 0), `(void)` 0 (0 → 1).” [signed:FR-r2:78#u]

## R5 · F18 · T8-59 and T8-39's worker clause: worker entry reads only its arguments

- “**Signed requirement.** T8-59: "Worker entry and the queue loop never read the phase, `W`, `w` or the unpublished core pointer." T8-39: only the attempt owner "reads or writes the slot block, the unpublished core pointer and `w`".” [signed:FR-r2:82-83#u]
- **Enforcing expression and caller.** `__engine::__worker_main` (203):
  `static void __worker_main(__pool_type& __core, std::size_t __slot) noexcept { __core.__run(__slot); }`, entered
  through `::new (__where.__storage_) std::thread(__entry, std::ref(__pool), __index);` (172) from `__attempt` (239).
  `struct __core` (129–147) has three members, the mutex, the condition variable and the queue, and no path to the
  engine. `__run` (134–146) uses those members and makes two calls out: the static park observer
  `_Policy::__observe_park(__index, …)` (138, 140) and the record's activation `__rec->__hdr_->__activate()` (144).
  Neither is a direct read of engine start state by worker entry or the queue loop. The park observer is empty
  in production. An activation may call a receiver which re-enters the backend after the queue unlock. That is a
  separate publishing invocation, not a worker-entry read.
- “**Shape of the patch (the source excludes the edit as written).** V12 is the smallest restructuring that expresses it: a member `const std::atomic<__phase_t>* __entry_phase_ = nullptr;` on `__core`, set by `__core_->__entry_phase_ = &__phase_;` directly after `__make_core` returns, and a multi-line `__worker_main` that executes `static_cast<void>(__core.__entry_phase_->load(std::memory_order_acquire));` before `__core.__run(__slot)`.” [signed:FR-r2:91-94#u]
- **Why the inputs mask the edit.** Argument E5: the attempt owner installs the pointer once, before launching
  a worker over that core. The worker reads it after edge S-3 (with S-2 first when a new owner launches over the
  retained core). The loaded value is discarded and a load writes nothing.
- “**Paired patch and its violation.** V12, as above: a worker-entry read of the phase, through an access path from the core to engine state that the signed row excludes.” [signed:FR-r2:97-99#a] “The model sees this read only inside the steps `step_worker` executes (S9; checklist CL-11).” [signed:FR-r2:97-99#c]
- “**Recheck trigger.** Any access path from worker entry or `__core` to engine state: a new member of `__core`, a changed signature or body of `__worker_main` or `__run`, a changed `std::thread` construction, a new use of `__phase_`, `__workers_`, `__core_` or `__slots_`; any change to what the park observer or the record activation can reach; any change to how the core is published to workers or to the engine's lifetime.” [signed:FR-r2:100-103#u]
- “**Covering pins.** Group E: `.load(` 2, `->load(` 0 (V12: 0 → 1), `memory_order_acquire` 3 (3 → 4), `std::atomic<` 4 (4 → 5), `static_cast<void>` 0 (0 → 1), `__phase_` 19 (19 → 21), `__phase_.` 7, `__worker_main` 2, `__engine` 1, `__run(` 2, `std::thread(` 1; lines: the one-line `__worker_main` (V12: 1 → 0), `[[noreturn]] void __run(std::size_t __index) noexcept {`, the `std::thread` construction, `struct __core {`, `std::mutex __mtx_;`, `std::condition_variable __cv_;`, `__queue __queue_;`. Group E pins the current members by line; a member added elsewhere in `__core` is caught only by the tokens it uses, so the recheck trigger, not the pin, is the guard.” [signed:FR-r2:104-109#u]

## Not recorded here

- “**F7 (H3, V05)** is OBS by the owner's ruling.” [signed:FR-r2:113#a]
- “**F14 (H7)** is OBS; its guarded edit is a limit under the equivalent-edit route, argument E6 of the kind table.” [signed:FR-r2:114#u]
- “**F15 (H8)** is OBS; the no-reuse trace is a boundary of D3, not an equivalence.” [signed:FR-r2:115#u]
- “The model's S9 is evidence for R5 only within the steps `step_worker` executes; the signed prohibition applies to the C++ worker entry and queue loop as such.” [signed:FR-r2:116-117#u]
