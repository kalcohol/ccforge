// MIT License
//
// Copyright (c) 2026 CC Forge Project
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#define FORGE_EXECUTION_BACKPORT_ACTIVE 1
#define FORGE_HAS_STD_PARALLEL_SCHEDULER 1

// NOTE: This is a Forge backport of a focused P2300 sender/receiver subset.
// It is intentionally correctness-first and leaves large conformance gaps
// documented below instead of papering over them.
//
// IMPLEMENTATION STATUS (Forge C++26 execution backport - Phase 1-4 subset):
//
// IMPLEMENTED:
//   Sender factories : just, just_error, just_stopped, read_env
//   Value adaptors   : then, upon_error, upon_stopped
//   Sender adaptors  : let_value, let_error, let_stopped, write_env
//   Scheduler ops    : starts_on, schedule_from, continues_on, on, affine,
//                      bulk, bulk_chunked, bulk_unchunked (serial subset)
//   Forge extensions : forge::transfer_just, forge::bulk*
//   Combinators      : into_variant, when_all, when_all_with_variant,
//                      associate, spawn, spawn_future
//   Consumers        : sync_wait, sync_wait_with_variant (via this_thread)
//   Stopped utils    : stopped_as_optional, stopped_as_error, unstoppable
//   Schedulers       : inline_scheduler, run_loop (mutex+cv), task_scheduler,
//                      parallel_scheduler (explicit provider choice)
//   Scheduler SPI    : parallel scheduler replacement proxy and backend types
//                      (no standard parallel scheduler feature macro)
//   Stop tokens      : inplace_stop_source/token/callback, never_stop_token,
//                      stoppable_token concepts
//   Coroutine bridge : as_awaitable, with_awaitable_senders (C++20 coroutines)
//   Coroutine task   : task and with_error (stage 1; see the note below)
//   Infra            : consteval get_completion_signatures<S, Env...>(),
//                      sender_in, dependent_sender, dependent_sender_error,
//                      completion_signatures_of_t,
//                      value_types_of_t, error_types_of_t, sends_stopped,
//                      private per-adaptor signature transforms, enable_sender,
//                      get_start_scheduler/get_delegation_scheduler,
//                      forwarding_query, get_forward_progress_guarantee,
//                      get_allocator/get_scheduler_allocator CPOs,
//                      get_completion_scheduler/get_completion_domain CPOs,
//                      get_await_completion_adaptor CPO,
//                      transform_sender/apply_sender domain dispatch,
//                      Member-based CPO customization
//   Verification     : execution subset covered by dedicated ThreadSanitizer
//                      and ASan+UBSan container configurations.
//
//   - sync_wait requires exactly one value completion signature in its
//     run_loop environment. Use sync_wait_with_variant for multiple signatures.
//     For a sender with no value signature, connect and start with a receiver.
//   - when_all accepts at most one value completion signature per child.
//     Use when_all_with_variant for children with multiple signatures.
//   - The bulk algorithms default to serial execution. The task and parallel
//     scheduler domains can dispatch bulk through their backend slots.
//   - get_parallel_scheduler requires one provider per final image. Link
//     forge::std_parallel_scheduler directly or supply the query yourself.
//   - Signature queries take zero or one environment type. Only a contextual
//     query transforms the sender. Static member lookup uses the exact
//     environment, then Self alone, before awaitable synthesis.
//   - connect checks the operation and advertised completions on an evaluated
//     call. Expression probes need not instantiate those checks.
//   - task coverage includes ten one-level await operands, nested awaits,
//     reverse-order child delivery and resumption across schedulers.
//     No task feature macro is defined. See "task, with_error".
//
// DEVIATIONS from current working draft [exec]:
// Entries below refer to docs/roadmap/execution-conformance-ledger.md.
//   - The parallel scheduler default uses a strong definition. Combining
//     it with a program definition can cause a duplicate definition or
//     hide a replacement in an archive. Choose one at the final link.
//   - Domain customization has limited sender decomposition. See "sender_tag,
//     receiver_tag, operation_state_tag, scheduler_tag, tag_of_t".
//   - The first set_value transform forwards the sender as in P3826R5
//     Appendix A. The named parameter in [exec.snd.transform]/3 is an
//     lvalue under a literal reading. See the drafting exception in R5.
//   - when_all_with_variant builds when_all(into_variant(...), ...) at
//     the factory. Domains see the composition without a separate outer
//     tag. A borrowed composition can require const-lvalue child connects.
//   - A terminal transform returning an xvalue materializes it before local
//     intermediates expire. This can affect Self and noexcept. See CC.1.
//   - Without constexpr exception support, dependent_sender detects a missing
//     no-environment query but cannot recognize a user customization throwing
//     dependent_sender_error. Some adaptor members still default their own
//     environment to env<>. See CC.1 and the read_env entry.
//   - The stronger reading of [exec.connect]/6.1 checks operation_state on
//     decltype of the member call, rejecting reference results. See CC.2.
//   - Same-scheduler recursion can return by value when answers differ in
//     cv-qualification or mix an initial lvalue with a value. See CC.1 R6.
//   - prop defers its callable Mandate to avoid recursive scheduler checks.
//     See "env, prop".
//   - Forwarding views query the underlying environment as a const lvalue.
//     State-dependent forwarding queries use a value-initialized stand-in
//     when available in constant evaluation and are otherwise filtered out.
//     See the "forwarding_query" row and the D3 forwarding-view operand entry.
//     The counting_scope stop wrapper takes the query tag by value and
//     forwards it as a non-const lvalue. See the counting_scope entry under
//     actual query classification.
//   - starts_on and continues_on can connect a const sender through a
//     mutable scheduler copy even when the draft rejects that connection.
//     See "Const hop connections" in the ledger.
//   - Per-channel attributes describe the sender as written. Dynamic
//     successors, category disagreement and a missing scheduler identity
//     can leave a query unanswered. See the D3 boundaries in the ledger.
//   - stopped_as_optional defers its creation Mandate to the actual environment.
//     See "stopped_as_optional, stopped_as_error".
//   - GET-AWAITER is emulated, the awaitable connect operation is movable, and
//     the sender bridge defers connect and uses symmetric transfer. A prepared
//     sender with multiple value signatures falls back to the original
//     expression. See the coroutine bridge entries.
//   - spawn_future allocates a consumer record at connect. See "Other Residuals".
//   - Owner-listed exception (2026-12-15, pending WG21) to [exec.sync.wait]/4
//     and [exec.sync.wait.var]/1: both waits take the dispatch domain from
//     COMPL-DOMAIN on the original sender. For a sender without a value
//     completion domain (std::execution::task, awaitables, plain senders)
//     the waits use indeterminate_domain<> and hence default dispatch. A
//     domain reported only through the untagged query still transforms the
//     sender at connect but does not customize either wait. Public queries
//     are unchanged. See the wait completion-domain entry in the ledger.
//   - sync_wait_with_variant returns the reference implementation's flat
//     optional as a drafting-error exception. See the [exec.sync.wait.var] entry.
//   - The default bulk lowering probes noexcept with the actual prvalue index,
//     not the named lvalue begin, as a drafting-error exception.
//     See the [exec.bulk]/4 entry (D1 J2).
//   - D-TS14 (R-TS14): task_scheduler bulk checks the category-correct child's
//     signatures in FWD-ENV and the callable for every value signature, not
//     the product's transform-first sender_in. An independent replacement can
//     thus reverse direct participation relative to the literal text while
//     still controlling public dispatch. Forge rejects a child that needs a
//     non-forwarding query, leaving the product without signatures or a
//     connection. stdexec can obtain that child's signatures in the
//     unforwarded environment and does not check the callable. Unlike
//     stdexec, Forge can decline a guarded task overload and let a fallback
//     supply public signatures. A child sending a move-only M& can pass R4
//     with work accepting M&, but the selected task sender has no signatures
//     or connection because it cannot decay-copy the datum. Termination is
//     scoped to well-founded child queries. See TS-14.1 in the ledger.
//   - task_scheduler bulk submits one item for a non-parallel policy, as a
//     TS-15 drafting-error exception (E2 J-T2-2). stdexec submits the real
//     shape, repeating work and passing out-of-range indices in its offset
//     unchunked loop. Its chunked zero is size_t(0); Forge uses the literal
//     int zero of [exec.par.scheduler]/11 and the unoffset /12 loop.
//   - The parallel scheduler bulk frontend owns decayed datums rather than
//     borrowing the child's values. It adds error and stopped for every
//     value-capable child and keeps a callable error over backend cancellation,
//     but not over a backend error. See the I2a ledger rows.
//   - The I1a default pool core (T10-65) relies on platform runtimes keeping its
//     never-destroyed synchronization objects usable through process exit
//     ([basic.start.term]/7 does not supply that ordering). It also relies
//     on a terminated thread's completion preceding every operation of a
//     later thread that reuses its identity. On each supported runtime a
//     launched worker must eventually enter, a runnable thread must
//     eventually be scheduled, and an eligible mutex acquirer must be
//     admitted when contention ends. See the I1a ledger for platform
//     evidence and the default provider's process-lifetime restrictions.
//   - co_yield with_error stages its payload with one extra move, rejects an
//     immovable payload, and routes a conversion failure after the frame is
//     destroyed to the exception_ptr channel or to terminate. See the F notes.
//   - ST-06: a reference start_scheduler_type for task is rejected, which
//     is stricter than the draft. See the G2 notes.
//   - ST-07.2: a task whose stop source and token have no reachable
//     disengaged representation reports stop_possible() for an upstream
//     token that cannot stop, and an issued translated token stays possible
//     after the upstream loses its last source. No request is fabricated.
//     See the G2 notes.
//   - ST-07: a reference stop_token_type for task is rejected, which is
//     stricter than the draft. See the G2 notes.
//
// Missing standard facilities are listed in the ledger's coverage matrix.

// Language version guard.
#if __cplusplus < 202002L
#error "Forge <execution> backport requires C++20 or newer"
#endif

#if __has_include(<version>)
#include <version>
#endif

#include <atomic>
#include <concepts>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "execution/detail.hpp"
#include "execution/stop_token.hpp"
#include "execution/env.hpp"
#include "execution/concepts.hpp"
#include "execution/just.hpp"
#include "execution/then.hpp"
#include "execution/sync_wait.hpp"
#include "execution/inline_scheduler.hpp"
#include "execution/parallel_scheduler.hpp"
#include "execution/run_loop.hpp"
#include "execution/read_env.hpp"
#include "execution/write_env.hpp"
#include "execution/unstoppable.hpp"
#include "execution/upon.hpp"
#include "execution/let.hpp"
#include "execution/stopped_as.hpp"

#include "execution/on.hpp"
#include "execution/into_variant.hpp"
#include "execution/schedule_from.hpp"
#include "execution/continues_on.hpp"
#include "execution/affine.hpp"
#include "execution/task_scheduler.hpp"
#include "execution/bulk.hpp"
#include "execution/when_all.hpp"
#include "execution/awaitable.hpp"
#include "execution/task.hpp"
#include "execution/counting_scope.hpp"
#include "execution/associate.hpp"
#include "execution/spawn.hpp"
#include "execution/spawn_future.hpp"
#include "execution/sender_adaptor_closure.hpp"

namespace std::execution {
using spawn_t = __forge_spawn::__spawn_t;
using associate_t = __forge_associate::__associate_t;
} // namespace std::execution
