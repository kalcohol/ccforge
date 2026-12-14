# Ranking argument for the I1a-L start retry

Consider the start path of `src/std/parallel_scheduler/default_pool.cpp` in the
[source assessment](FIDELITY-I1A-L.md#start-wait-and-retry) [claim:PB-0001] [claim:PB-0200]. We show that an
infinite suffix cannot consist solely of backend start work. The progress premises are

- **A-1.** “Every successfully launched worker eventually takes its first step.” [signed:T10-r3:151#a]
- **A-3.** “**Foreign code returns** in finite time and without waiting for a submission to the default backend: the body reached through `execute`, the environment query behind a poll, the receiver's terminal; and the replaceable allocation and deallocation functions and the `new_handler` that the backend reaches (slot block, core and `std::thread` state in T8; the spill in T10-05; its release in T10-31 step 4).” [signed:T10-r3:155]
- **A-4.** “Every thread that is in the protocol and not blocked is eventually scheduled: workers after their first step, publishing threads (which may hold the queue mutex or owe a `notify_all`), a stop requester inside the frontend's forwarder.” [signed:T10-r3:152#a]
- **A-5.** “A thread eligible to acquire the queue mutex eventually acquires it once contention ends.” [signed:T10-r3:153#a]

The owner can publish the phase before a launched worker takes its first step,
and startup takes no queue mutex. Thus the rank needs A-3 and A-4. Assume the
platform provides the required atomic wait and notification semantics. In the
model, phase comparison and parking are indivisible, and a notified waiter
repeats the comparison [claim:PB-0602] [claim:PB-0603].

## Rank and edge accounting

Consider a suffix with no new submission or executed foreign call. It has only finitely many already-entered invocations. Each can win at most one election: `__admit` returns the result of `__attempt` on success, and an exception from the attempt goes directly to the submission's handler. One winning election buys at most one phase store and one notify. Thus there is a finite budget of phase modifications and notify calls from the invocations already entered. For each waiter there are also finitely many opportunities to consume a notification, or to advance the phase modification it has observed. These budgets decrease even if another thread takes the edge. They do not rely on a particular contender winning a race.

Use the lexicographic rank `(G, L)`. For the suffix, `G` is a fixed initial allowance for all phase modifications, notifications, and per-invocation wake consumptions and observation advances, minus any spent since the start of the suffix. Each invocation can use the finitely many notifications at most once per notification, and observation advances are bounded by the already existing and still possible modifications. `L` is the sum of the remaining local ranks for active invocations. On an unparked admission path rank the remaining dispatch tests in order. An owner has a straight-line prefix, a slot loop ranked by the remaining slots `T - __private` with substeps ordered launch, detach, increment, and a straight-line publication or error tail. Order the blocks as prefix, loop, tail and exit, so a throw into the tail decreases even though it skips slots. On a wait-to-reload back edge the local dispatch rank may reset only by consuming a notification or observing a phase modification newer than the ATTEMPTING value previously observed. Spurious CAS failure is not a source edge, and the model's one weak-to-strong continuation consumes its local weak-election step without permitting another weak failure on that continuation.

| Source edge | Model step and progress accounting |
|---|---|
| Enter the virtual and call `__admit`, then acquire-load the phase | Scripted `submit` enters this rank, `ph_load` dispatches to `elect`, `own_load`, or the exit to `size` on READY. The dispatch tests decrease local rank. A new submission is a foreign boundary, not an internal retry. |
| Strong CAS on IDLE | `elect` success installs ATTEMPTING and grows `attempts`; one invocation spends one election. Failure can only observe ATTEMPTING or READY in this source and dispatches directly on the returned value. In the model a spurious weak failure proceeds to a strong `elect`, consuming the weak-continuation step. |
| Read the caller's identity, install the owner, initialize private count | The identity reads are local inputs to `own_load`, `mark_set` and `mark_clear`, not policy calls or retry loops. `mark_set` starts the attempt's straight-line prefix. The private count starts at zero at the winning `elect` in the model. |
| Sample T if not yet sampled | `sample_T` either calls the policy and grows `pol`, or reads retained T and advances to the slot-block test. |
| Allocate the block if not retained | `alloc_block` either calls the allocator and grows `pol`, or reads the retained pointer and advances to the core test. A throw skips the rest of the prefix and the entire launch loop. |
| Construct the core if not retained | `make_core` either calls the constructor and grows `pol`, or reads the retained pointer and advances to launching. A throw takes the same zero-worker tail. |
| Launch, then try to detach, then increment private count | `launch` and `detach` grow `pol`. The model advances its count when the launch returns; both source detach outcomes reach the increment. A launcher throw reaches the error tail with precisely the already-launched count. A detach throw is swallowed, not a loop edge back to the same slot. The end-of-loop branch advances to the READY tail. |
| Start-time foreign call is held or re-enters | The hooks at `alloc_block` or `launch` mark the open foreign call with `inv_call` and resume at the same action. A split `alloc_block` adds one entry to `pol` on entry, before the hook yields. Its resumption closes the open call without another `pol` entry. `launch` keeps its name-based classification and records its policy result on resumption. A-3 guarantees an entered call's return or throw, not the opening of an arbitrary harness gate. |
| Publish after a failure or successful launch sequence | Zero private workers select `pub_idle`; otherwise `w_write` and `pub_ready`. The store consumes one phase modification. `ph_notify` consumes the owner's notify budget even if there are no waiters. `mark_clear` always advances, whether it clears or loses to a newer owner. A successful owner exits to `size`. On failure `__attempt` rethrows and `__enqueue` completes the error and returns. The model exits at the caller-side `terminal`. Neither edge rejoins the same invocation's election. |
| Compare the owner while seeing ATTEMPTING | `own_load` dispatches to `inner_error` on a match, lowering the remaining work to the error exit with no phase modification. Otherwise it advances to `ph_wait`. Production's `__before_phase_wait()` is empty; a test policy can delay it only as a foreign call, not as backend-only work. |
| Compare and wait for a phase change | `ph_wait` either observes a different phase and proceeds to a new `ph_load`, or parks for another owner's store and notify. A-4 lets the non-blocked owner run, and A-3 gives its policy calls back. The bounded owner path reaches its store and notify. A parked thread consumes a notification in `ph_wake` before repeating the comparison. |
| Re-entry by a waiter or by a later submission | After wake, the waiter compares again and loads the resulting phase before dispatch. READY exits; IDLE permits an election; ATTEMPTING requires another owner's progress. There is no retry of the failed invocation. The next submission is a new boundary and must acquire-load and, if applicable, win its own election. Growth in `attempts` accompanies that success, not repetition of the previous attempt's retained tests. |

## Cycles with an exit

An available exit does not prove it is taken. In the source, a false loop at a retained check has no back edge in the first place. In the model the recheck mutants have a self-loop **and** the normal continuation. Repeating a call-free self-loop schedules its own thread (A-4), and another thread need not be able to do anything. L1 must therefore judge the loop and cannot infer progress from the available continuation.

The genuine apparent cycle is admission after a phase wait. Checking a different value and reloading cannot move the observer back to an older phase modification. If a waiter wakes late and sees ATTEMPTING again, the intervening failed publication and new election, or the consumption of a notification sent by an earlier owner, has spent one of the finite higher-order budgets. Atomic wait can remain parked through a transient IDLE; it is not required to observe every intermediate value. In a suffix with no more modifications or notifications, a recheck on READY returns, a strong election on stable IDLE wins, and persistent ATTEMPTING leaves a live owner whose finite path reaches a store and notify under A-3 and A-4. It cannot be a suffix with a parked waiter and no responsible owner progress. This argument does not require admission fairness among submitters.

A call to `sample_T`, `alloc_block` or `make_core` grows `pol` on entry, even when
entry and resumption are split [claim:PB-0097] [claim:PB-0265]. Neither a resumption nor a retained hit
enters a call [claim:PB-0265] [claim:PB-0092]. Resetting `pol` for a new attempt grows `attempts` [claim:PB-0434].
Returning to the same keyed state therefore rules out a call entry on the cycle.
The recurring edges of these actions are call-free.

## Limits and C++ corroboration

The argument is about the base start path, not continuous foreign work, a policy that never returns or that depends on a submission, platform violations of atomic wait or thread identity semantics, or scheduling outside the premises. It establishes neither successful creation under perpetual resource failures nor progress in the queue or in the bulk body. Fair-cycle evidence and queue-mutex contention elsewhere retain the README scope.

For P6, compare D19 (`execution_i1a_04_start-core`) with the
[post-fix V13 replay](variants/OUTCOMES.md) [claim:PB-0112]. The watchdog is
corroboration “`start-core` watchdog: a named deadline assertion in `04_start-core` in place of the CTest limit” [signed:KT-r2:172#c1] [claim:PB-0181]. For the progress duty,
“a progress row is discharged by L1” [signed:KT-r2:172#c5] [signed:SYN-r5:373#a].
