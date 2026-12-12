// Standalone benchmark. Timing and PMR accounting use separate runs.
#include <forge/io/coro.hpp>
#include <forge/static_thread_pool.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <execution>
#include <iomanip>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

namespace io = forge::io;
namespace ex = std::execution;
using scheduler = forge::static_thread_pool::scheduler;
using resource = std::pmr::memory_resource;
using pool_type = std::pmr::synchronized_pool_resource;
using timer = std::chrono::steady_clock;

void check(bool condition) {
    if (!condition) throw std::runtime_error("io_task benchmark invariant failed");
}

// The frame resource sees one request at a time. The pool's upstream
// resource can see multiple blocks, including its own bookkeeping.
struct audit_resource final : resource {
    explicit audit_resource(resource* upstream, bool frame = false)
        : upstream(upstream), frame(frame) {}

    std::size_t allocations = 0, releases = 0, remote = 0;
    std::uint64_t total = 0;
    std::size_t live = 0, peak = 0;

private:
    resource* upstream;
    bool frame;
    std::mutex mutex;
    std::thread::id creator;
    void* active = nullptr;
    std::size_t active_alignment = 0;

    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* p = upstream->allocate(bytes, alignment);
        std::lock_guard lock(mutex);
        if (frame) {
            check(!active);
            active = p;
            active_alignment = alignment;
            creator = std::this_thread::get_id();
        }
        ++allocations;
        total += bytes;
        live += bytes;
        peak = std::max(peak, live);
        return p;
    }

    void do_deallocate(void* p, std::size_t bytes, std::size_t alignment) override {
        {
            std::lock_guard lock(mutex);
            check(bytes <= live);
            if (frame) {
                check(active == p && bytes == live && alignment == active_alignment);
                active = nullptr;
                remote += creator != std::this_thread::get_id();
            }
            ++releases;
            live -= bytes;
        }
        upstream->deallocate(p, bytes, alignment);
    }

    bool do_is_equal(const resource& other) const noexcept override { return this == &other; }
};

io::io_task<std::size_t> request(std::allocator_arg_t, resource*, std::size_t seed,
                                 scheduler executor, bool hop, std::thread::id* ran_on) {
    if (hop) co_await io::await_sender(ex::schedule(executor));
    if (ran_on) *ran_on = std::this_thread::get_id();
    co_return seed + 1;
}

// Make the frame escape the factory, as in test_forge_coro_task_alloc.cpp.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
io::io_task<std::size_t> make_request(resource* memory, std::size_t seed, scheduler executor,
                                      bool hop, std::thread::id* ran_on) {
    return request(std::allocator_arg, memory, seed, executor, hop, ran_on);
}

std::size_t consume(io::io_task<std::size_t> task) {
    auto value = std::this_thread::sync_wait(io::as_sender(std::move(task)));
    check(value.has_value());
    return std::get<0>(*value);
}

struct workload {
    scheduler executor;
    bool hop;
    bool handoff;

    void run(resource* memory, std::size_t seed, std::thread::id* ran_on = nullptr) const {
        auto task = make_request(memory, seed, executor, hop, ran_on);
        if (handoff) {
            // Consume on the worker. This task never schedules back to the
            // same one-thread pool from inside the nested wait.
            auto value = std::this_thread::sync_wait(
                ex::schedule(executor) | ex::then([&task] { return consume(std::move(task)); }));
            check(value && std::get<0>(*value) == seed + 1);
        } else {
            check(consume(std::move(task)) == seed + 1);
        }
    }
};

resource* select_resource(std::optional<pool_type>& pool, bool pooled, resource* upstream) {
    if (pooled) return &pool.emplace(upstream);
    return upstream;
}

std::int64_t nanos(timer::duration d) {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();
}

void measure(scheduler executor, std::string_view scenario, std::string_view strategy,
             std::size_t count) {
    const workload work{executor, scenario == "hop", scenario == "handoff"};
    const bool pooled = strategy == "pool";
    std::vector<std::int64_t> latency(count);
    std::int64_t elapsed;
    {
        std::optional<pool_type> pool;
        resource* memory = select_resource(pool, pooled, std::pmr::new_delete_resource());
        for (std::size_t i = 0; i < std::min<std::size_t>(1000, count); ++i) work.run(memory, i);

        const auto begin = timer::now();
        for (std::size_t i = 0; i < count; ++i) {
            const auto start = timer::now();
            work.run(memory, i);
            latency[i] = nanos(timer::now() - start);
        }
        elapsed = nanos(timer::now() - begin);
    }
    check(elapsed > 0);
    std::sort(latency.begin(), latency.end());
    const auto percentile = [&](std::size_t p) { return latency[(count * p - 1) / 100]; };

    // Exact ownership and upstream retention are measured on fresh resources.
    audit_resource upstream(std::pmr::new_delete_resource());
    std::optional<pool_type> pool;
    audit_resource frames(select_resource(pool, pooled, &upstream), true);
    const auto caller = std::this_thread::get_id();
    std::size_t remote_executions = 0;
    for (std::size_t i = 0; i < count; ++i) {
        std::thread::id ran_on;
        work.run(&frames, i, &ran_on);
        check(ran_on != std::thread::id{});
        remote_executions += ran_on != caller;
    }
    check(remote_executions == (work.handoff || work.hop ? count : 0));
    check(frames.allocations == count && frames.releases == count && !frames.live);
    if (!work.hop) check(frames.remote == (work.handoff ? count : 0));
    const auto retained = upstream.live;
    if (pool) pool->release();
    const auto after_release = upstream.live;
    pool.reset();
    check(!upstream.live && upstream.allocations == upstream.releases);

    std::cout << scenario << '\t' << strategy << '\t' << count << '\t' << elapsed << '\t'
              << std::setprecision(10) << count * 1e9 / elapsed << '\t' << percentile(50) << '\t'
              << percentile(99) << '\t' << remote_executions << '\t' << frames.allocations << '\t'
              << frames.releases << '\t' << frames.remote << '\t'
              << static_cast<double>(frames.remote) / frames.releases << '\t' << frames.total << '\t'
              << frames.peak << '\t' << upstream.peak << '\t' << retained << '\t' << after_release
              << '\n';
}

} // namespace

int main(int argc, char** argv) try {
    const std::string_view samples = argc > 1 ? argv[1] : "10000";
    const std::string_view scenario = argc > 2 ? argv[2] : "all";
    const std::string_view strategy = argc > 3 ? argv[3] : "both";
    std::size_t count = 0;
    const auto end = samples.data() + samples.size();
    const auto parsed = std::from_chars(samples.data(), end, count);
    if (argc > 4 || parsed.ec != std::errc{} || parsed.ptr != end || !count || count > 10000000 ||
        (scenario != "all" && scenario != "local" && scenario != "hop" && scenario != "handoff") ||
        (strategy != "both" && strategy != "direct" && strategy != "pool")) {
        std::cerr << "usage: measure_io_task [1..10000000] [all|local|hop|handoff] [both|direct|pool]\n";
        return 2;
    }
    forge::static_thread_pool workers{1};
    std::cout << "scenario\tresource\tsamples\telapsed_ns\tops_per_sec\tp50_ns\tp99_ns\t"
                 "remote_executions\tallocations\treleases\tremote_releases\tremote_release_ratio\t"
                 "frame_total_bytes\tframe_peak_bytes\tupstream_peak_bytes\tupstream_drain_bytes\t"
                 "upstream_after_release_bytes\n";
    for (std::string_view path : {"local", "hop", "handoff"}) {
        if (scenario != "all" && path != scenario) continue;
        for (std::string_view mode : {"direct", "pool"}) {
            if (strategy == "both" || mode == strategy) {
                measure(workers.get_scheduler(), path, mode, count);
            }
        }
    }
    workers.wait();
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
