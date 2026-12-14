// Standalone consumer of the shipped provider. See MEASUREMENT_PROTOCOL.txt.
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <execution>
#include <initializer_list>
#include <iostream>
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

namespace ex = std::execution;
using scheduler = ex::parallel_scheduler;
using timer = std::chrono::steady_clock;
using ns = std::chrono::nanoseconds;

void check(bool ok) {
    if (!ok) throw std::runtime_error("parallel_scheduler benchmark check failed");
}

template<class F>
ns time_call(F run) {
    const auto begin = timer::now();
    run();
    return std::chrono::duration_cast<ns>(timer::now() - begin);
}

struct sample {
    std::string_view kernel;
    std::size_t depth, items, iterations;
    ns elapsed;
};

// One producer reuses a slot only after acquiring the receiver's final unlock.
// Notify under the lock so even the last completion cannot race queue teardown.
struct completions {
    struct result {
        std::size_t slot, sequence;
        bool ok;
    };

    std::mutex mutex;
    std::condition_variable cv;
    std::vector<result> ready;

    explicit completions(std::size_t depth) { ready.reserve(depth); }

    void put(result value) noexcept {
        std::lock_guard lock(mutex);
        ready.push_back(value);
        cv.notify_one();
    }

    result take() {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return !ready.empty(); });
        const auto value = ready.back();
        ready.pop_back();
        return value;
    }
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    completions* queue;
    std::size_t slot, sequence;

    void set_value() && noexcept { queue->put({slot, sequence, true}); }
    void set_error(std::exception_ptr) && noexcept { queue->put({slot, sequence, false}); }
    void set_stopped() && noexcept { queue->put({slot, sequence, false}); }
};

struct request {
    std::size_t sequence;
    ex::connect_result_t<decltype(ex::schedule(std::declval<scheduler>())), receiver> op;

    request(scheduler sch, receiver r) : sequence(r.sequence), op(ex::connect(ex::schedule(sch), r)) {}
};

ns throughput(scheduler sch, std::size_t depth, std::size_t count) {
    completions queue(depth);
    std::vector<std::optional<request>> slots(depth);
    std::size_t submitted = 0, completed = 0;
    bool ok = true;
    const auto submit = [&](std::size_t index) {
        auto& work = slots[index].emplace(sch, receiver{&queue, index, submitted});
        ++submitted;
        ex::start(work.op);
    };

    const auto begin = timer::now();
    try {
        for (std::size_t i = 0; i < depth; ++i) submit(i);
        while (completed < count) {
            const auto result = queue.take();
            ++completed;
            auto& slot = slots[result.slot];
            ok = ok && result.ok && slot && slot->sequence == result.sequence;
            slot.reset();
            if (submitted < count) submit(result.slot);
        }
    } catch (...) {
        // A throwing connect must leave every already-started operation alive.
        while (completed < submitted) {
            queue.take();
            ++completed;
        }
        throw;
    }
    const auto elapsed = std::chrono::duration_cast<ns>(timer::now() - begin);
    check(ok && submitted == count && completed == count);
    return elapsed;
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
// Fixed work per item. Every result is odd, distinct from the initial zero.
std::uint64_t mix(std::uint64_t x) noexcept {
    for (int i = 0; i < 32; ++i) {
        x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL + 1;
    }
    return x | 1;
}

void measure_bulk(std::vector<sample>& rows, scheduler sch, std::size_t n, bool reverse) {
    std::vector<std::uint64_t> output(n);
    const auto item = [&](std::size_t i) noexcept { output[i] += mix(i); };
    const auto range = [&](std::size_t first, std::size_t last) noexcept {
        for (auto i = first; i < last; ++i) item(i);
    };
    const auto measure = [&](std::string_view name, auto run) {
        for (bool warmup : {true, false}) {
            std::fill(output.begin(), output.end(), 0);
            const ns elapsed = time_call(run);
            for (std::size_t i = 0; i < n; ++i) check(output[i] == mix(i));
            if (!warmup) rows.push_back({name, 1, n, 1, elapsed});
        }
    };
    const auto serial = [&] { measure("serial", [&] { range(0, n); }); };
    const auto chunked = [&] {
        measure("bulk_chunked", [&] {
            check(std::this_thread::sync_wait(ex::bulk_chunked(ex::schedule(sch), ex::par, n, range)).has_value());
        });
    };
    const auto unchunked = [&] {
        measure("bulk_unchunked", [&] {
            check(std::this_thread::sync_wait(ex::bulk_unchunked(ex::schedule(sch), ex::par, n, item)).has_value());
        });
    };
    if (reverse) {
        unchunked();
        chunked();
        serial();
    } else {
        serial();
        chunked();
        unchunked();
    }
}
#endif

std::vector<sample> measure(std::size_t count, bool reverse) {
    std::vector<sample> rows;
    rows.reserve(count + 20);
    const auto begin = timer::now();
    const auto sch = ex::get_parallel_scheduler();
    const auto query = std::chrono::duration_cast<ns>(timer::now() - begin);
    const auto schedule = [&] { check(std::this_thread::sync_wait(ex::schedule(sch)).has_value()); };
    const auto first = time_call(schedule);
    rows.push_back({"query_first", 0, 0, 1, query});
    rows.push_back({"schedule_first", 1, 0, 1, first});

    const auto caller = std::this_thread::get_id();
    auto ran_on = std::this_thread::sync_wait(ex::then(ex::schedule(sch), [] {
        return std::this_thread::get_id();
    }));
    check(ran_on && std::get<0>(*ran_on) != caller);
    check(sch == ex::get_parallel_scheduler());

    constexpr std::size_t queries = 10000;
    rows.push_back({"query_warm", 0, 0, queries, time_call([&] {
        for (std::size_t i = 0; i < queries; ++i) check(ex::get_parallel_scheduler() == sch);
    })});
    const auto local = [] { check(std::this_thread::sync_wait(ex::just()).has_value()); };
    local();
    rows.push_back({"just_wait", 1, 0, count, time_call([&] {
        for (std::size_t i = 0; i < count; ++i) local();
    })});
    for (int i = 0; i < 32; ++i) schedule();
    for (std::size_t i = 0; i < count; ++i) {
        rows.push_back({"schedule_warm", 1, 0, 1, time_call(schedule)});
    }

    std::array<std::size_t, 3> depths{1, 8, 64};
    if (reverse) std::ranges::reverse(depths);
    for (auto depth : depths) {
        throughput(sch, depth, 64);
        rows.push_back({"throughput", depth, 0, count, throughput(sch, depth, count)});
    }
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    std::array<std::size_t, 3> sizes{64, 1024, 16384};
    if (reverse) std::ranges::reverse(sizes);
    for (auto n : sizes) measure_bulk(rows, sch, n, reverse);
#else
    std::cerr << "Skipping bulk measurements (native execution policies unavailable)\n";
#endif
    return rows;
}

} // namespace

int main(int argc, char** argv) try {
    const std::string_view jobs = argc > 1 ? argv[1] : "2048";
    const std::string_view order = argc > 2 ? argv[2] : "forward";
    std::size_t count = 0;
    const auto end = jobs.data() + jobs.size();
    const auto parsed = std::from_chars(jobs.data(), end, count);
    if (argc > 3 || parsed.ec != std::errc{} || parsed.ptr != end || count < 64 || count > 1000000 ||
        (order != "forward" && order != "reverse")) {
        std::cerr << "usage: measure_parallel_scheduler [64..1000000] [forward|reverse]\n";
        return 2;
    }
    const auto rows = measure(count, order == "reverse");
    const auto hc = std::thread::hardware_concurrency();
    std::cout << "kernel,depth,items,iterations,ns,order,hardware_concurrency,policies\n";
    for (const auto& row : rows) {
        std::cout << row.kernel << ',' << row.depth << ',' << row.items << ',' << row.iterations << ','
                  << row.elapsed.count() << ',' << order << ',' << hc << ','
                  << FORGE_NATIVE_EXECUTION_POLICY_OBJECTS << '\n';
    }
    std::cout.flush();
    return std::cout ? 0 : 1;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
