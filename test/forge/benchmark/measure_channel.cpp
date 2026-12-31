// Standalone comparison of receive and scheduling policies on a bounded stream.
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>

namespace {

namespace ex = std::execution;
using channel = forge::bounded_channel<unsigned>;
using scheduler = forge::static_thread_pool::scheduler;
using timer = std::chrono::steady_clock;
enum class policy { always, probe, drain };

void check(bool condition) {
    if (!condition) throw std::runtime_error("channel measurement invariant failed");
}

struct counts {
    unsigned hits = 0;
    unsigned remote = 0;
    unsigned schedules = 0;
    unsigned longest = 0;
};

forge::task<unsigned> produce(channel& queue, scheduler worker, unsigned messages) {
    unsigned waits = 0;
    co_await ex::schedule(worker);
    for (unsigned i = 0; i < messages; ++i) {
        if (!queue.try_send(i)) {
            ++waits;
            co_await queue.async_send(i);
            co_await ex::schedule(worker);
        }
    }
    co_return waits;
}

forge::task<counts> consume(channel& queue, scheduler worker, std::thread::id target,
                            unsigned messages, unsigned limit, policy mode) {
    counts stats;
    unsigned consecutive = 0;
    for (unsigned i = 0; i < messages; ++i) {
        // Each group starts with a fresh asynchronous receive and a queue turn.
        std::optional<unsigned> ready;
        if (mode != policy::always && i % limit != 0) ready = queue.try_recv();

        unsigned value;
        if (ready) {
            ++stats.hits;
            value = *ready;
        } else {
            value = co_await queue.async_recv();
            if (std::this_thread::get_id() != target) ++stats.remote;
        }
        if (!ready || mode != policy::drain) {
            ++stats.schedules;
            consecutive = 0;
            co_await ex::schedule(worker);
        }
        check(value == i && std::this_thread::get_id() == target);
        stats.longest = std::max(stats.longest, ++consecutive);
    }
    co_return stats;
}

void run(scheduler source, scheduler sink, std::thread::id target, unsigned messages,
         unsigned capacity, unsigned limit, policy mode, std::string_view name, bool report) {
    channel queue{capacity};
    const auto start = timer::now();
    auto result = std::this_thread::sync_wait(ex::when_all(
        consume(queue, sink, target, messages, limit, mode),
        produce(queue, source, messages)));
    const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(timer::now() - start);
    check(result.has_value() && !queue.try_recv());
    const auto& [stats, waits] = *result;
    const auto probes = mode == policy::always ? 0u : messages - 1 - (messages - 1) / limit;
    check(stats.hits <= probes && stats.remote <= messages - stats.hits);
    check(stats.schedules == messages - (mode == policy::drain ? stats.hits : 0u));
    check(stats.longest > 0 && stats.longest <= (mode == policy::drain ? limit : 1u));
    if (report) {
        std::cout << name << '\t' << messages << '\t' << capacity << '\t' << limit << '\t'
                  << waits << '\t' << probes << '\t' << stats.hits << '\t' << stats.remote << '\t'
                  << stats.schedules << '\t' << stats.longest << '\t' << elapsed.count() << '\n';
    }
}

unsigned number(std::string_view text, unsigned low, unsigned high) {
    unsigned n = 0;
    const auto end = text.data() + text.size();
    const auto [p, ec] = std::from_chars(text.data(), end, n);
    if (ec != std::errc{} || p != end || n < low || n > high) {
        throw std::invalid_argument("argument out of range");
    }
    return n;
}

} // namespace

int main(int argc, char** argv) try {
    if (argc > 5) throw std::invalid_argument("too many arguments");
    const unsigned messages = argc > 1 ? number(argv[1], 1, 10000000) : 10000;
    const unsigned capacity = argc > 2 ? number(argv[2], 0, 1000000) : 2;
    const unsigned limit = argc > 3 ? number(argv[3], 1, 1000000) : 8;
    const unsigned first = argc > 4 ? number(argv[4], 0, 2) : 0;
    constexpr std::array modes{policy::always, policy::probe, policy::drain};
    constexpr std::array names{"always", "probe", "drain"};
    forge::static_thread_pool producer{1}, consumer{1};
    auto sink = consumer.get_scheduler();
    auto id = std::this_thread::sync_wait(ex::then(ex::schedule(sink), [] {
        return std::this_thread::get_id();
    }));
    check(id.has_value());

    std::cout << "mode\tmessages\tcapacity\tlimit\tasync_sends\tprobes\thits\tremote_receives"
                 "\tschedules\tlongest\telapsed_ns\n";
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const auto k = (first + i) % modes.size();
        for (bool report : {false, true}) {
            run(producer.get_scheduler(), sink, std::get<0>(*id),
                report ? messages : std::min(messages, 1000u), capacity, limit,
                modes[k], names[k], report);
        }
    }
} catch (const std::exception& error) {
    std::cerr << error.what() << "\nusage: measure_channel [messages [capacity [limit [first]]]]\n";
    return 1;
}
