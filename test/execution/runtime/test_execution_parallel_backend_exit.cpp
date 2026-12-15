#include "test_execution_parallel_backend_fixture.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <climits>
#include <sched.h>
#include <vector>
#endif

namespace parallel_backend_test {
namespace {

unsigned two() noexcept { return 2; }

void one_worker(std::size_t slot, std::size_t) {
    if (slot == 1) {
        throw 17;
    }
}

void observed(std::string_view phase) noexcept {
    std::fprintf(stderr, "I1a exit evidence: %.*s\n", static_cast<int>(phase.size()), phase.data());
    std::fflush(stderr);
}

void synchronize() noexcept {
    result out;
    job work{out};
    submit(work);
    out.wait_for(channel::value);
    require(out.worker && out.polls == 1, "teardown operation must complete on a worker");
}

constinit bool teardown_state_live = false;
struct teardown_state {
    result out;
    job work{out};

    teardown_state() noexcept { teardown_state_live = true; }
    ~teardown_state() { teardown_state_live = false; }
};

constinit bool destruction_child = false;
constinit bool destruction_cold = false;
constinit bool destruction_measure = false;

void teardown() noexcept {
    const auto before = inspect();
    require(before.current_phase == (destruction_cold ? phase::idle : phase::ready) &&
            before.identities == (destruction_cold ? 0u : 1u), "wrong start state in the exit handler");

    // Neither half of the operation may be destroyed by exit or by return
    // from this handler. Placement also leaves the cold slot allocation observable.
    alignas(teardown_state) static unsigned char storage[sizeof(teardown_state)];
    auto& state = *::new (storage) teardown_state;
    if (destruction_measure) {
        allocation::probe alloc;
        submit(state.work);
        require(destruction_cold ? alloc.saw_slot_block(slot_zero_address(0)) : alloc.calls() == 0,
                "handler did not observe the expected cold/warm allocation path");
    } else {
        submit(state.work);
    }
    state.out.wait_for(channel::value);
    require(state.out.worker && state.out.polls == 1, "teardown operation must complete on a worker");
    const auto after = inspect();
    require(after.current_phase == phase::ready && after.started == 2 && after.launches == 2,
            "handler workload did not reach READY with exactly two launches");
    observed("handler acquired terminal before return");
}

struct destruction_handler {
    ~destruction_handler() {
        if (destruction_child) {
            teardown();
        }
    }
};

void destruction_case(bool cold, bool use_atexit, bool measure) {
    configure({.hc = two});
    destruction_cold = cold;
    destruction_measure = measure;
    if (!cold) {
        synchronize();
    }
    // Runs after either handler kind. Check a lifetime flag, not a possibly
    // dead receiver or result.
    require(std::atexit(+[] {
        require(teardown_state_live, "synchronized exit state was destroyed inside the handler");
        observed("handler state remains alive");
    }) == 0, "could not register exit state lifetime check");
    if (use_atexit) {
        require(std::atexit(teardown) == 0, "could not register atexit test handler");
    } else {
        static destruction_handler handler;
        destruction_child = true;
    }
}

// These children deliberately terminate with in-flight work. Hold both the
// receiver and the gate until process termination; there is no destructor
// or stack unwinding which could release either at the initiation point.
struct storage {
    result running, queued, foreign;
    gate hold;
    job first{running}, second{queued}, third{foreign};
};

constinit storage* pending = nullptr;
constinit std::atomic<bool> handler_live{false};
constinit std::atomic<bool> foreign_reported{false};
constinit backend* expected_identity = nullptr;
constinit bool foreign_query = false;

void establish_pending(bool enqueue) {
    configure({.hc = two, .launch = one_worker});
    result failed;
    job first{failed};
    submit(first);
    require(failed.get() == channel::error && inspect().workers == 1, "could not force one started worker");
    pending = new storage;
    pending->first.poll_gate = &pending->hold;
    submit(pending->first);
    pending->hold.wait();
    require(pending->running.get() == channel::pending && pending->running.polls == 1, "item is not held running");
    if (enqueue) {
        submit(pending->second);
        require(inspect().publications == 2 && pending->queued.get() == channel::pending && pending->queued.polls == 0,
                "item is not held queued behind the running item");
    }
}

void foreign_exit_handler() noexcept {
    handler_live.store(true, std::memory_order_release);
    await([] { return foreign_reported.load(std::memory_order_acquire); });
    if (foreign_query) {
        observed("foreign identity checked inside live handler");
    } else {
        require(inspect().publications == 2 && pending->foreign.get() == channel::pending && pending->foreign.polls == 0,
                "foreign submission was not queued inside the handler");
        observed("foreign publication acknowledged inside live handler");
    }
}

void foreign_exit(bool identity) {
    foreign_query = identity;
    if (identity) {
        expected_identity = query().get();
    } else {
        establish_pending(false);
    }
    require(std::atexit(foreign_exit_handler) == 0, "could not register foreign-thread exit handler");
    std::thread([] {
        await([] { return handler_live.load(std::memory_order_acquire); });
        if (foreign_query) {
            auto handle = query();
            require(handle && handle.get() == expected_identity && handle.use_count() == 0,
                    "foreign exit-thread identity changed");
        } else {
            submit(pending->third);
        }
        foreign_reported.store(true, std::memory_order_release);
    }).detach();
}

#if defined(__linux__)
unsigned allowed_cpus() {
    std::vector<cpu_set_t> mask(1);
    for (;;) {
        const auto bytes = mask.size() * sizeof(cpu_set_t);
        if (sched_getaffinity(0, bytes, mask.data()) == 0) return CPU_COUNT_S(bytes, mask.data());
        if (errno != EINVAL || mask.size() > INT_MAX / CPU_SETSIZE / 2) return 0;
        mask.resize(2 * mask.size());
    }
}
#endif

std::size_t measure_hc() {
    const auto hc = std::thread::hardware_concurrency();
    result out;
    job work{out};
    submit(work);
    out.wait_for(channel::value);
    const auto state = inspect();
    require(state.samples == 1 && state.workers == state.sampled_count && state.workers >= 2 &&
            state.launches == state.workers && state.started == state.workers,
            "worker launches did not match the single production sample");
    const auto fallback = hc < 2 ? 2 : hc;
#if defined(__linux__)
    // Quota discovery may lower the target, but cannot invalidate the mask.
    const auto allowed = allowed_cpus();
    require(allowed ? state.workers <= (allowed < 2 ? 2 : allowed) : state.workers == fallback,
            "worker count violates the affinity limit or hardware fallback");
#else
    require(state.workers == fallback, "production target is not max(2, hardware_concurrency)");
#endif
    std::printf("I1a-06 hardware_concurrency=%u, W=%zu\n", hc, state.workers);
    return state.workers;
}

void affinity_hc() {
#ifdef _WIN32
    DWORD_PTR process_mask = 0, system_mask = 0;
    require(GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) != 0 && process_mask,
            "could not read process affinity");
    const DWORD_PTR one_cpu = process_mask & (~process_mask + 1);
    require(SetProcessAffinityMask(GetCurrentProcess(), one_cpu) != 0, "could not set one-CPU process affinity");
    measure_hc();
    require(SetProcessAffinityMask(GetCurrentProcess(), process_mask) != 0, "could not restore process affinity");
#elif defined(__linux__)
    // Run explicitly under taskset after checking that discovery is available.
    const auto allowed = allowed_cpus();
    require(allowed >= 1 && allowed <= 2, "expected taskset with one or two CPUs");
    require(measure_hc() == 2, "restricted affinity did not select the worker floor");
#else
    measure_hc();
#endif
}

} // namespace

void identity_during_exit() { foreign_exit(true); }

bool exit_case(std::string_view which, bool measure_allocations) {
    if (which == "exit-atexit-warm" || which == "exit-atexit-cold") {
        destruction_case(which == "exit-atexit-cold", true, measure_allocations);
    } else if (which == "exit-destructor-warm" || which == "exit-destructor-cold") {
        destruction_case(which == "exit-destructor-cold", false, measure_allocations);
    } else if (which == "exit-empty") {
        configure({.hc = two});
        synchronize();
        await([] { return idle_and_parked(2); });
        observed("queue empty with both workers parked before returning from main");
    } else if (which == "exit-foreign") {
        foreign_exit(false);
    } else if (which == "exit-return-queued") {
        establish_pending(true);
        observed("queued at return initiation");
    } else if (which == "exit-running") {
        establish_pending(false);
        observed("running at exit initiation");
        std::exit(0);
    } else if (which == "exit-quick") {
#if defined(FORGE_I1A_TEST_HAS_QUICK_EXIT)
        establish_pending(true);
        observed("queued at quick_exit initiation");
        std::quick_exit(0);
#else
        observed("quick_exit unavailable");
        std::exit(77);
#endif
    } else if (which == "exit-immediate") {
        establish_pending(true);
        observed("queued at _Exit initiation");
        std::_Exit(0);
    } else if (which == "exit-native-hc") {
        measure_hc();
    } else if (which == "exit-affinity-hc") {
        affinity_hc();
    } else {
        return false;
    }
    return true;
}

} // namespace parallel_backend_test
