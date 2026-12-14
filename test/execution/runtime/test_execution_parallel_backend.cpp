#include "test_execution_parallel_backend_fixture.hpp"

#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <system_error>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace parallel_backend_test {
namespace {

using namespace std::chrono_literals;

unsigned two() noexcept { return 2; }
unsigned three() noexcept { return 3; }

struct injected {
    std::size_t slot;
    std::size_t call;
};

void check_value(const result& out, std::thread::id external) noexcept {
    out.wait_for(channel::value);
    require(out.worker && out.agent != external && out.polls == 1, "value not on a worker after exactly one poll");
}

void check_error(const result& out, std::thread::id caller, bool worker = false) noexcept {
    require(out.get() == channel::error && out.agent == caller && out.worker == worker && out.polls == 0,
            "error not synchronous on the publishing invocation or polled before error");
}

template<class Error, class Predicate>
void check_exception(const result& out, Predicate match) {
    require(static_cast<bool>(out.error), "exception missing");
    try {
        std::rethrow_exception(out.error);
    } catch (const Error& error) {
        require(match(error), "wrong exception payload");
        return;
    } catch (...) {
        require(false, "wrong exception type");
    }
}

void check_injected(const result& out, std::size_t slot, std::size_t call) {
    check_exception<injected>(out, [=](const injected& error) { return error.slot == slot && error.call == call; });
}

void partial_one(std::size_t slot, std::size_t call) {
    if (slot == 1) {
        throw injected{slot, call};
    }
}

void start_one() {
    configure({.hc = two, .launch = partial_one});
    result failure;
    job first{failure};
    submit(first);
    check_error(failure, std::this_thread::get_id());
    check_injected(failure, 1, 1);
    const auto state = inspect();
    require(state.workers == 1 && state.publications == 0 && state.current_phase == phase::ready,
            "failure at slot 1 must retain the first worker without publishing");
}

void ordinary() {
    start_one();
    const auto caller = std::this_thread::get_id();
    result blocker_out, queued_out;
    job blocker{blocker_out}, queued{queued_out};
    gate park;
    blocker.poll_gate = &park;
    submit(blocker);
    park.wait();
    std::inplace_stop_source stop;
    queued.stop = &stop;
    submit(queued);
    require(inspect().publications == 2 && queued_out.get() == channel::pending && queued_out.polls == 0,
            "queued operation ran while the only worker was held");
    const auto before = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(3ms);
    require(std::chrono::steady_clock::now() - before >= 3ms && queued_out.get() == channel::pending,
            "recorded delay did not hold the queued operation");
    require(stop.request_stop(), "first stop request");
    park.release();
    check_value(blocker_out, caller); // nullopt
    queued_out.wait_for(channel::stopped);
    require(queued_out.worker && queued_out.agent != caller && queued_out.polls == 1,
            "stop was not decided in one worker dequeue poll");

    std::inplace_stop_source live;
    result unrequested;
    job value{unrequested};
    value.stop = &live;
    submit(value);
    check_value(unrequested, caller);
}

void ordinary_fit_spill(bool measure) {
    start_one();
    const auto caller = std::this_thread::get_id();
    const auto bytes = block_size();
    const auto allocations = allocation::aligned_calls.load();
    const auto frees = allocation::aligned_frees.load();
    constexpr auto sentinel = std::byte{0xA5};
    for (unsigned which = 0; which != 4; ++which) {
        result held, out;
        job blocker{held}, work{out};
        gate park;
        blocker.poll_gate = &park;
        blocker.bytes.fill(sentinel);
        submit(blocker);
        park.wait();
        const auto before = queued_records();
        require(before == 0, "fit/spill measurement requires an empty queue");
        require(bytes + block_alignment() < work.bytes.size(), "fixture must be able to supply an adjusted fit");
        work.present = true; // a present but non-requestable token
        const bool spills = which >= 2;
        const auto span = which == 0 ? work.fit().first(bytes) :
                          which == 1 ? work.fit().subspan(1) :
                          which == 2 ? work.fit().first(bytes - 1) : std::span<std::byte>{};
        work.bytes.fill(sentinel);
        std::optional<allocation::probe> alloc;
        if (measure) {
            alloc.emplace();
        }
        query()->schedule(work, span);
        if (which == 1) {
            // The only worker is still held. Check the prefix before the
            // adjusted block's first aligned address can be touched by a worker.
            void* aligned = span.data();
            auto space = span.size();
            require(std::align(block_alignment(), bytes, aligned, space) != nullptr,
                    "fixture must be able to supply an adjusted fit");
            for (const auto byte : span.first(span.size() - space)) {
                require(byte == sentinel, "block placed before the aligned address");
            }
        }
        if (alloc) {
            require(alloc->calls() == (spills ? 1u : 0u), "unexpected allocation on warm submitting thread");
            alloc.reset();
        }
        require(queued_records() == before + 1, "fit/spill submission must link exactly one record");
        park.release();
        check_value(held, caller);
        check_value(out, caller);
        if (measure) {
            const auto expected = spills ? which - 1 : 0;
            require(allocation::aligned_calls == allocations + expected && out.freed_at_entry == frees + expected,
                    "fit/spill count or spill deallocation before terminal");
        }
        if (spills) {
            for (const auto byte : work.bytes) {
                require(byte == sentinel, "spill wrote to the short span");
            }
        }
    }
}

void check_handles(const std::shared_ptr<backend>& first, const std::shared_ptr<backend>& second) {
    require(first && first.get() == second.get(), "identity differs");
    require(first.use_count() == 0 && second.use_count() == 0, "handle has an owner");
    require(first == second, "handle equality");
    require(!first.owner_before(second) && !second.owner_before(first), "owner observers differ");
}

void query_allocations(bool warm) {
    configure({.hc = two});
    const auto before = inspect();
    if (warm) {
        require(static_cast<bool>(query()), "warmup query");
    }
    std::shared_ptr<backend> first, second;
    {
        allocation::probe alloc{101};
        first = query();
        second = warm ? query() : first;
        require(alloc.calls() == 0 && alloc.remaining_fault() == 101, "query attempted to allocate");
    }
    check_handles(first, second);
    auto state = inspect();
    require(before.identities == 0 && state.identities == 1 && state.current_phase == phase::idle &&
            state.samples == 0 && state.started == 0 && state.cores == 0, "query changed bootstrap");
    namespace exec = std::execution;
    require(exec::get_parallel_scheduler() == exec::get_parallel_scheduler(), "scheduler identity equality");

    // Independent behavioral control: arm the counter on the first real
    // submission. Match its slot allocation to the first launcher, and
    // count worker creation independently of the library's own allocations.
    result out;
    job work{out};
    {
        allocation::probe alloc;
        first->schedule(work, work.fit());
        require(alloc.saw_slot_block(slot_zero_address(0)), "first submission did not observe its slot block allocation");
    }
    check_value(out, std::this_thread::get_id());
    state = inspect();
    require(state.started == 2 && state.launches == 2, "first submission did not start exactly two workers");
    auto ready = query();
    check_handles(first, ready);
    require(inspect().current_phase == phase::ready && inspect().cores == 1, "query changed READY");
}

template<std::size_t N>
void concurrent(bool retries = false) {
    std::array<std::shared_ptr<backend>, N> handles;
    std::array<job*, N> jobs{};
    std::array<result, N> results;
    std::array<std::thread, N> callers;
    std::array<std::thread::id, N> ids;
    std::atomic<std::size_t> entrants{0};
    std::atomic<bool> start{false};
    for (std::size_t i = 0; i != N; ++i) {
        jobs[i] = new job{results[i]};
        callers[i] = std::thread([&, i] {
            ids[i] = std::this_thread::get_id();
            ++entrants;
            start.wait(false);
            handles[i] = query();
            handles[i]->schedule(*jobs[i], jobs[i]->fit());
        });
    }
    await([&] { return entrants == N; });
    start.store(true);
    start.notify_all();
    for (auto& caller : callers) {
        caller.join();
    }
    std::size_t errors = 0;
    for (std::size_t i = 0; i != N; ++i) {
        check_handles(handles[i], handles.front());
        if (retries && results[i].get() == channel::error) {
            ++errors;
            check_error(results[i], ids[i]);
            check_injected(results[i], 0, 0);
        } else {
            check_value(results[i], ids[i]);
        }
        delete jobs[i];
    }
    const auto state = inspect();
    require(errors == (retries ? 1u : 0u) && state.identities == 1 && state.cores == 1 &&
            state.samples == 1 && state.launches == 2 + errors && state.workers == 2 &&
            state.publications == N - errors, "concurrent start or single retry");
}

void drain(std::size_t workers) {
    const auto initial = inspect().publications;
    constexpr std::size_t count = 64;
    std::array<result, count> results;
    std::array<std::unique_ptr<job>, count> jobs;
    for (std::size_t i = 0; i != jobs.size(); ++i) {
        jobs[i] = std::make_unique<job>(results[i]);
        submit(*jobs[i]);
    }
    for (const auto& out : results) {
        check_value(out, std::this_thread::get_id());
    }
    require(inspect().workers == workers && inspect().publications == jobs.size() + initial,
            "finite drain lost a publication or started more workers");
}

void progress(bool reverse) {
    configure({.hc = two});
    result outputs[2];
    job first{outputs[0]}, second{outputs[1]};
    gate holds[2];
    first.poll_gate = &holds[0];
    second.poll_gate = &holds[1];
    submit(first);
    holds[0].wait();
    submit(second);
    holds[1].wait();
    require(outputs[0].get() == channel::pending && outputs[1].get() == channel::pending,
            "two operations must have reached their held poll");
    const auto a = reverse ? 1 : 0;
    holds[a].release();
    check_value(outputs[a], std::this_thread::get_id());
    require(outputs[1 - a].get() == channel::pending, "non-released item completed");
    holds[1 - a].release();
    check_value(outputs[1 - a], std::this_thread::get_id());
    require(outputs[0].agent != outputs[1].agent, "held polls must be on different workers");
    drain(2);
}

std::size_t failing_slot = 0;
bool persistent = false;
bool sampled = false;

unsigned changes() noexcept {
    return std::exchange(sampled, true) ? 7 : 3;
}

void launch_fault(std::size_t slot, std::size_t call) {
    if (slot == failing_slot && (persistent || slot == call)) {
        throw injected{slot, call};
    }
}

void slot_failure(std::size_t slot, bool always) {
    failing_slot = slot;
    persistent = always;
    configure({.hc = changes, .launch = launch_fault});
    const auto caller = std::this_thread::get_id();
    result initial, next;
    job first{initial}, second{next};
    submit(first);
    check_error(initial, caller);
    check_injected(initial, slot, slot);
    auto state = inspect();
    require(state.launches == slot + 1 && state.started == slot && state.publications == 0 &&
            state.current_phase == (slot == 0 ? phase::idle : phase::ready) && state.workers == slot,
            "wrong state after launch failure");
    submit(second);
    if (slot == 0 && always) {
        check_error(next, caller);
        check_injected(next, 0, 1);
        state = inspect();
        require(state.current_phase == phase::idle && state.launches == 2 && state.publications == 0 &&
                state.workers == 0, "persistent zero-worker failure");
    } else {
        check_value(next, caller);
        state = inspect();
        require(state.workers == (slot == 0 ? 3 : slot) && state.publications == 1 &&
                state.launches == (slot == 0 ? 4 : slot + 1), "wrong surviving worker set after failure");
    }
    require(state.cores == 1 && state.core_attempts == 1 && state.samples == 1,
            "sizing or constructed core lost between attempts");
    if (!always) {
        require(state.detach_attempts == state.started, "detach attempts differ from started workers");
    }
}

void core_failure(std::size_t call) {
    if (call == 0) {
        throw allocation_fault(31);
    }
}

void bad_alloc(std::size_t, std::size_t call) {
    if (call == 0) {
        throw allocation_fault(23);
    }
}

void require_retry_slot_block(std::size_t) {
    require(allocation::probe::saw_slot_block(retained_slot_block()),
            "retry did not allocate the slot block after its allocation failed");
}

void failure_kind(std::string_view kind, bool unrelated_array_control = false) {
    const bool in_core = kind == "core";
    const bool in_block = kind == "block";
    configure({.hc = two, .make_core = in_core ? core_failure : nullptr,
               .launch = !in_core && !in_block ? bad_alloc : nullptr});
    result initial, next;
    job first{initial}, second{next};
    if (in_block) {
        // Construct the identity before arming the first submission's slot allocation.
        static_cast<void>(query());
        allocation::probe alloc{19};
        submit(first);
    } else {
        submit(first);
    }
    check_error(initial, std::this_thread::get_id());
    check_exception<allocation_fault>(initial, [=](const allocation_fault& error) {
        return error.payload == (in_block ? 19u : in_core ? 31u : 23u);
    });
    const auto failed = inspect();
    require(failed.current_phase == phase::idle && failed.publications == 0 && failed.started == 0 &&
            failed.core_attempts == (in_block ? 0u : 1u) && failed.cores == (!in_block && !in_core ? 1u : 0u) &&
            failed.launches == (!in_block && !in_core ? 1u : 0u), "fault reached wrong start operation");
    if (in_block) {
        // No worker was started. The retry's core seam runs after the
        // allocation decision, before the engine can form a slot reference.
        configure({.hc = two, .make_core = require_retry_slot_block});
        if (unrelated_array_control) {
            seed_slots_for_retry_control();
        }
        allocation::probe alloc{0, 0, allocation::probe_kind::slot_array};
        if (unrelated_array_control) {
            // Keep an observed but unrelated array live across the core seam.
            void* const unrelated = ::operator new[](1);
            require(alloc.saw_slot_block(unrelated), "retry control did not observe its unrelated array allocation");
            submit(second);
            ::operator delete[](unrelated);
        } else {
            submit(second);
        }
    } else {
        submit(second);
    }
    check_value(next, std::this_thread::get_id());
    const auto ready = inspect();
    require(ready.current_phase == phase::ready && ready.samples == 1 && ready.cores == 1 &&
            ready.core_attempts == (in_core ? 2u : 1u) && ready.workers == 2 && ready.publications == 1,
            "bad allocation retry did not recover");
}

// P6: 04_start-core ends by a named assertion at this deadline, before its CTest limit.
constexpr auto start_core_deadline = 20s;

void start_core() {
    std::mutex lock;
    std::condition_variable finished;
    bool done = false;
    std::thread watchdog([&] {
        std::unique_lock guard{lock};
        if (!finished.wait_for(guard, start_core_deadline, [&] { return done; })) {
            require(false, "start retry did not finish before the row deadline");
        }
    });
    failure_kind("core");
    {
        std::lock_guard guard{lock};
        done = true;
    }
    finished.notify_one();
    watchdog.join();
}

void detach_fault(std::size_t call) {
    if (call == 0) {
        throw injected{0, call};
    }
}

void detach() {
    configure({.hc = three, .detach = detach_fault});
    result out;
    job work{out};
    submit(work);
    check_value(out, std::this_thread::get_id());
    const auto state = inspect();
    require(state.current_phase == phase::ready && state.workers == 3 && state.launches == 3 &&
            state.started == 3 && state.publications == 1,
            "detach failure stopped launching or discarded a live worker");
    require(state.detach_attempts == state.started, "detach attempts differ from started workers");
}

std::error_code eagain() { return std::make_error_code(std::errc::resource_unavailable_try_again); }
const std::error_code custom{1573, std::system_category()};
bool use_eagain = false;

void system_fault(std::size_t, std::size_t) {
    throw std::system_error(use_eagain ? eagain() : custom);
}

void system_error(bool eagain_row) {
    use_eagain = eagain_row;
    configure({.hc = two, .launch = system_fault});
    result out;
    job work{out};
    submit(work);
    check_error(out, std::this_thread::get_id());
    check_exception<std::system_error>(out, [=](const std::system_error& error) {
        if (eagain_row) {
            return error.code() == std::errc::resource_unavailable_try_again;
        }
        return error.code().value() == custom.value() && &error.code().category() == &custom.category();
    });
    require(inspect().current_phase == phase::idle && inspect().publications == 0, "system error published work");
}

void sizing(bool zero) {
    configure({.hc = zero ? +[]() noexcept { return 0u; } : +[]() noexcept { return 1u; }});
    drain(2);
    require(inspect().samples == 1 && inspect().launches == 2, "sizing floor must be two");
}

constinit gate attempt_holds[2];
constinit std::atomic<unsigned> waiters{0};
constinit std::atomic<unsigned> late_waits{0};
constinit std::atomic<unsigned> retry_winner{0};
constinit thread_local unsigned waiter_bit = 0;
constinit thread_local bool late_caller = false;
constinit bool replace_block_on_retry = false;

void wait_record() noexcept {
    if (late_caller) {
        late_waits.fetch_add(1, std::memory_order_relaxed);
    } else {
        waiters.fetch_or(waiter_bit, std::memory_order_release);
    }
}

void retry_launch(std::size_t slot, std::size_t call) {
    require(slot != 0 || call <= 1, "more than one retry");
    if (call == 1) {
        retry_winner.store(waiter_bit, std::memory_order_relaxed);
    }
    if (call < 2) {
        attempt_holds[call].hold();
    }
    if (call == 0) {
        if (replace_block_on_retry) {
            discard_slots_for_retry_control();
        }
        throw injected{slot, call};
    }
}

enum class held_ending { retry, partial_failure, success };
constinit held_ending ending = held_ending::retry;

void live_worker_launch(std::size_t slot, std::size_t call) {
    if (slot == 1) {
        attempt_holds[0].hold();
        if (ending == held_ending::partial_failure) {
            throw injected{slot, call};
        }
    }
}

void held_attempt(held_ending finish, bool replace_slots = false) {
    ending = finish;
    replace_block_on_retry = replace_slots;
    const bool retrying = ending == held_ending::retry;
    const bool partial = ending == held_ending::partial_failure;
    configure({.hc = three, .launch = retrying ? retry_launch : live_worker_launch, .before_wait = wait_record});
    std::array<result, 4> results;
    job owner{results[0]}, first{results[1]}, second{results[2]}, late{results[3]};
    std::thread::id ids[4];
    auto call = [&](unsigned index, job& work) {
        ids[index] = std::this_thread::get_id();
        waiter_bit = index == 1 || index == 2 ? 1u << index : 0;
        late_caller = index == 3;
        submit(work);
    };
    std::thread a(call, 0, std::ref(owner));
    attempt_holds[0].wait();
    const auto before = query();
    const auto s = inspect();
    require(s.current_phase == phase::attempting && s.publications == 0 && s.started == (retrying ? 0u : 1u),
            "held attempt not in ATTEMPTING");
    check_handles(before, query()); // cannot wait for the held launcher
    std::thread b(call, 1, std::ref(first));
    std::thread c(call, 2, std::ref(second));
    await([] { return (waiters.load(std::memory_order_acquire) & 6) == 6; });
    require(inspect().publications == 0 && results[0].get() == channel::pending &&
            results[1].get() == channel::pending && results[2].get() == channel::pending,
            "held submitters completed or published before READY");
    attempt_holds[0].release();
    if (retrying) {
        attempt_holds[1].wait();
        const auto retry = inspect();
        const auto winner = retry_winner.load(std::memory_order_relaxed);
        require(retry.current_phase == phase::attempting && retry.cores == 1 && retry.core_attempts == 1 &&
                retry.samples == 1 && retry.publications == 0 && retry.launches == 2 &&
                (winner == 2 || winner == 4) && results[1].get() == channel::pending &&
                results[2].get() == channel::pending,
                "one of the identified waiters must win the retry and reuse the core");
        require(slot_zero_address(0) && slot_zero_address(0) == slot_zero_address(1),
                "retry replaced the retained slot block");
        attempt_holds[1].release();
    }
    a.join();
    if (finish == held_ending::success) {
        check_value(results[0], ids[0]);
    } else {
        check_error(results[0], ids[0]);
        check_injected(results[0], partial ? 1 : 0, partial ? 1 : 0);
    }
    await([] { return inspect().current_phase == phase::ready; });
    std::thread d(call, 3, std::ref(late));
    b.join();
    c.join();
    d.join();
    for (unsigned i = 1; i != results.size(); ++i) {
        check_value(results[i], ids[i]);
    }
    const auto ready = inspect();
    require(ready.workers == (partial ? 1u : 3u) && ready.started == ready.workers &&
            ready.launches == (partial ? 2u : retrying ? 4u : 3u) &&
            ready.cores == 1 && ready.publications == (finish == held_ending::success ? 4u : 3u) && late_waits == 0,
            "waiter or READY late-arrival outcome changed");
}

void reentry(std::size_t, std::size_t call) {
    if (call != 0) {
        return;
    }
    auto again = [] {
        result inner;
        job work{inner};
        submit(work);
        check_error(inner, std::this_thread::get_id());
        require(is_reentry(inner.error) && inspect().current_phase == phase::attempting && inspect().publications == 0,
                "re-entry touched the outer start state");
    };
    result first;
    job inner{first};
    inner.at_terminal = +[](result&) noexcept {
        result second;
        job work{second};
        submit(work);
        check_error(second, std::this_thread::get_id());
        require(is_reentry(second.error), "re-entry from an inner terminal did not fail independently");
    };
    submit(inner);
    check_error(first, std::this_thread::get_id());
    require(is_reentry(first.error), "wrong re-entry error");
    again();
}

void reentrant_start() {
    configure({.hc = two, .launch = reentry});
    drain(2);
    require(inspect().launches == 2, "re-entry launched a worker");
}

#ifdef __linux__
int real_limit(bool stub = false) {
    rlimit original{};
    unsigned sets = 0;
    const auto set_limit = [&](const rlimit& limit) {
        // The stub accepts the ineffective reduction and refuses restoration.
        return stub ? ++sets == 1 : setrlimit(RLIMIT_NPROC, &limit) == 0;
    };
    const auto unavailable = [](const char* reason) {
        std::printf("I1a-04 RLIMIT_NPROC not exercised: %s\n", reason);
        return 77;
    };
    if (!stub && getrlimit(RLIMIT_NPROC, &original) != 0) {
        return unavailable("could not read limit");
    }
    auto low = original;
    low.rlim_cur = 1;
    if (!set_limit(low)) {
        return unavailable("could not lower limit");
    }
    bool effective = false;
    if (!stub) {
        try {
            std::thread probe([] {});
            probe.join();
        } catch (const std::system_error& error) {
            effective = error.code() == std::errc::resource_unavailable_try_again;
        }
    }
    if (!effective) {
        return unavailable(set_limit(original) ? "lowered limit did not block thread creation" : "restore failed");
    }
    configure({.hc = three});
    result failed, next;
    job first{failed}, second{next};
    submit(first);
    if (!set_limit(original)) {
        return unavailable("restore failed");
    }
    check_error(failed, std::this_thread::get_id());
    check_exception<std::system_error>(failed, [](const std::system_error& error) {
        return error.code() == std::errc::resource_unavailable_try_again;
    });
    const auto state = inspect();
    const auto slot = state.started;
    require(slot < 3 && state.launches == slot + 1 && state.publications == 0 &&
            state.current_phase == (slot ? phase::ready : phase::idle) && state.workers == slot,
            "real limit wrong branch or publication");
    std::printf("I1a-04 real RLIMIT_NPROC failed slot %zu; restored limit\n", slot);
    submit(second);
    check_value(next, std::this_thread::get_id());
    require(inspect().launches == (slot == 0 ? 4 : slot + 1), "retry after real limit");
    return 0;
}
#endif

constinit result* nested_out = nullptr;
constinit bool nested_spill = false;

void resubmit(result&) noexcept {
    require(inspect().current_phase == phase::idle, "isolated error receiver must see IDLE before resubmission");
    auto* child = new job{*nested_out};
    child->destroy = true;
    submit(*child);
}

void worker_resubmit(result& parent) noexcept {
    require(parent.worker, "parent terminal not on the worker");
    auto* child = new job{*nested_out};
    child->destroy = true;
    if (nested_spill) {
        allocation::probe alloc{0, 51};
        query()->schedule(*child, {});
        check_error(*nested_out, std::this_thread::get_id(), true);
    } else {
        submit(*child);
        require(nested_out->get() == channel::pending, "only worker must not execute nested work inline");
    }
}

void self_destroy(std::string_view kind) {
    result out, nested;
    nested_out = &nested;
    if (kind == "retry") {
        configure({.hc = two, .launch = bad_alloc});
    } else {
        start_one();
    }
    const auto caller = std::this_thread::get_id();
    auto* work = new job{out};
    work->destroy = true;
    work->handle = query(); // last local handle released in the terminal
    std::inplace_stop_source stop;
    if (kind == "stopped") {
        stop.request_stop();
        work->stop = &stop;
    } else if (kind == "retry") {
        work->at_terminal = resubmit;
    } else if (kind == "nested" || kind == "nested-spill") {
        nested_spill = kind == "nested-spill";
        work->at_terminal = worker_resubmit;
    }
    if (kind == "external-spill") {
        const auto pubs = inspect().publications;
        allocation::probe alloc{0, 47};
        work->handle->schedule(*work, {});
        check_error(out, caller);
        check_exception<allocation_fault>(out, [](const allocation_fault& error) { return error.payload == 47; });
        require(inspect().publications == pubs, "failed external spill was published");
    } else {
        // Do not keep a copy of the alias across terminal entry in this row.
        work->handle->schedule(*work, work->fit());
        if (kind == "stopped") {
            out.wait_for(channel::stopped);
            require(out.worker && out.agent != caller && out.polls == 1, "stopped terminal on the wrong agent");
        } else if (kind == "retry") {
            check_error(out, caller);
            check_exception<allocation_fault>(out, [](const allocation_fault& error) { return error.payload == 23; });
            check_value(nested, caller);
            require(inspect().publications == 1 && inspect().cores == 1, "retry did not publish one child");
        } else {
            check_value(out, caller);
            if (kind == "nested") {
                check_value(nested, caller);
                require(nested.agent == out.agent && inspect().publications == 2, "saturated nested submission did not drain");
            } else if (nested_spill) {
                check_error(nested, out.agent, true);
                check_exception<allocation_fault>(nested, [](const allocation_fault& error) { return error.payload == 51; });
                require(inspect().publications == 1, "failed worker spill was published");
            }
        }
    }
}

void spill_one_shot(bool fail) {
    start_one();
    const auto caller = std::this_thread::get_id();
    const auto publications = inspect().publications;
    const auto frees = allocation::aligned_frees.load();
    constexpr unsigned fault = 57;
    result out;
    job work{out};
    const auto previous_handler = std::get_new_handler();
    std::size_t attempts;
    {
        // The one-shot probe scopes a returning handler around the submission.
        allocation::probe alloc{0, fail ? fault : 0u, allocation::probe_kind::spill_one_shot};
        query()->schedule(work, {});
        attempts = alloc.calls();
    }
    require(std::get_new_handler() == previous_handler, "spill probe did not restore the new-handler");
    require(attempts == 1, "expected one aligned spill allocation attempt");
    require(allocation::probe::new_handler_calls() == 0, "spill allocation called the new-handler");
    if (fail) {
        check_error(out, caller);
        check_exception<allocation_fault>(out, [](const allocation_fault& error) { return error.payload == fault; });
        require(inspect().publications == publications, "failed one-shot spill was published");
    } else {
        check_value(out, caller);
        require(inspect().publications == publications + 1, "successful one-shot spill did not publish once");
        require(out.freed_at_entry == frees + 1, "one-shot spill was not freed before terminal entry");
    }
}

} // namespace
} // namespace parallel_backend_test

int main(int argc, char** argv) {
    using namespace parallel_backend_test;
    require(argc == 2, "one row name required");
    require_sanitizer_controls();
    std::string_view row{argv[1]};
    if (row.starts_with("bulk-")) return bulk_case(row);
    if (row.starts_with("protocol-")) return protocol_case(row);
    const bool alloc_exit = row.starts_with("exit-") && row.ends_with("-allocations");
    const bool unrelated_array_control = row == "start-block-unrelated-array-control";
    const bool spill_one_shot_row = row == "spill-one-shot" || row == "spill-one-shot-control";
    constexpr bool allocation_replacement = FORGE_I1A_TEST_REPLACE_NEW;
    if (!allocation_replacement && (alloc_exit || row == "ordinary-allocations" || row == "identity-cold" ||
            row == "identity-warm" || row == "start-block" || unrelated_array_control || row == "destroy-external-spill" ||
            row == "destroy-nested-spill" || spill_one_shot_row)) {
        return allocation::skip();
    }
    if (row == "ordinary") ordinary();
    else if (row == "ordinary-fit-spill" || row == "ordinary-allocations") ordinary_fit_spill(row == "ordinary-allocations");
    else if (row == "identity-cold" || row == "identity-warm") query_allocations(row == "identity-warm");
    else if (row == "identity-exit-foreign") identity_during_exit();
    else if (row == "identity-concurrent" || row == "start-concurrent-ungated") {
        configure({.hc = two});
        concurrent<12>();
    } else if (row == "start-retry-ungated") {
        configure({.hc = two, .launch = launch_fault});
        concurrent<12>(true);
    } else if (row == "progress-first" || row == "progress-second") progress(row == "progress-second");
    else if (row == "progress-drain-one") { start_one(); drain(1); }
    else if (row == "progress-drain-ungated") { configure({.hc = two}); drain(2); }
    else if (row == "start-first" || row == "start-persistent") slot_failure(0, row == "start-persistent");
    else if (row == "start-middle") slot_failure(1, false);
    else if (row == "start-last") slot_failure(2, false);
    else if (row == "start-core") start_core();
    else if (row == "start-block" || row == "start-bad-alloc") failure_kind(row.substr(6));
    else if (unrelated_array_control) failure_kind("block", true);
    else if (row == "start-eagain" || row == "start-system-error") system_error(row == "start-eagain");
    else if (row == "start-zero" || row == "start-one") sizing(row == "start-zero");
    else if (row == "start-retry-waiters" || row == "start-retry-block-control") {
        held_attempt(held_ending::retry, row == "start-retry-block-control");
    } else if (row == "start-partial-waiters" || row == "start-success-waiters") {
        held_attempt(row == "start-partial-waiters" ? held_ending::partial_failure : held_ending::success);
    }
    else if (row == "start-reentry") reentrant_start();
#ifdef __linux__
    else if (row == "start-real-limit" || row == "start-real-limit-restore-control") {
        return real_limit(row == "start-real-limit-restore-control");
    }
#endif
    else if (row == "detach-retained") detach();
    else if (spill_one_shot_row) spill_one_shot(row == "spill-one-shot");
    else if (row.starts_with("destroy-")) self_destroy(row.substr(8));
    else {
        if (alloc_exit) row.remove_suffix(std::string_view{"-allocations"}.size());
        require(exit_case(row, alloc_exit), "unknown fixture row");
    }
}
