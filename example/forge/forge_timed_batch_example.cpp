// MIT License
//
// Copyright (c) 2026 Forge Project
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

// Demonstrates: publish a batch on count, age or end of input
// Key APIs: forge::bounded_channel, forge::timer_context::schedule_at
// Requires: Forge runtime and senders
// See also: docs/forge-cookbook.md

#include <forge/channel.hpp>
#include <forge/timer_context.hpp>
#include "../example_support.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <execution>
#include <optional>
#include <stop_token>
#include <tuple>
#include <utility>

namespace {
using namespace std::chrono_literals;
using instant = std::chrono::steady_clock::time_point;
using forge_example::require;

struct event {
    enum { sample, end, elapsed, stopped } kind;
    int value = 0;
};

// The timer interrupts only the current receive, leaving the channel open.
struct wake_receiver {
    using receiver_concept = std::execution::receiver_tag;
    std::inplace_stop_source& wake;
    bool& expired;

    void set_value() && noexcept { expired = true; wake.request_stop(); }
    void set_stopped() && noexcept { wake.request_stop(); }
};

struct source {
    // Producers send samples followed by one end marker. Channel close without
    // a marker signals cancellation once the buffered samples are exhausted.
    forge::bounded_channel<event> input{4};
    forge::timer_context timers;

    auto now() const { return std::chrono::steady_clock::now(); }

    auto next(std::optional<instant> due) -> event {
        bool expired = false;
        auto item = [&] {
            if (!due) return std::this_thread::sync_wait(input.async_recv());

            std::inplace_stop_source wake;
            auto alarm = std::execution::connect(timers.schedule_at(*due), wake_receiver{wake, expired});
            std::execution::start(alarm);
            // The timer operation's destructor withdraws a pending alarm or
            // waits for its callback before we inspect expired.
            return std::this_thread::sync_wait(std::execution::write_env(
                input.async_recv(), std::execution::prop{std::get_stop_token, wake.get_token()}));
        }();
        if (item) return std::get<0>(*item);
        return {expired ? event::elapsed : event::stopped};
    }
};

struct batch {
    std::array<int, 3> samples{};
    std::size_t count = 0;
};

// Run on an external consumer thread. The sink must be quick and nonthrowing.
// A stopped input returns the unfinished batch to the caller, without publishing it.
auto consume(auto& src, auto emit) -> std::optional<batch> {
    batch pending;
    std::optional<instant> due;
    auto flush = [&] {
        emit(std::exchange(pending, batch{}));
        due.reset();
    };
    for (;;) {
        auto item = src.next(due);
        const auto now = src.now();
        if (item.kind == event::stopped) return pending;
        // A sample observed at the deadline belongs to the next batch.
        if (due && now >= *due) flush();
        if (item.kind == event::elapsed) continue;
        if (item.kind == event::end) {
            if (pending.count) flush();
            return std::nullopt;
        }
        if (!due) due = now + 5ms;
        pending.samples[pending.count++] = item.value;
        if (pending.count == pending.samples.size()) flush();
    }
}
} // namespace

int main() {
    source stream;
    require(stream.input.try_send({event::sample, 42}));
    // Only the timer can trigger the first flush. Leave the input open until then.
    int idle = 0;
    auto tail = consume(stream, [&](batch b) {
        require(b.count == 1 && b.samples[0] == 42);
        ++idle;
        require(stream.input.try_send({event::end}));
    });
    require(!tail && idle == 1);

    struct replay {
        bool stop = false;
        std::size_t i = 0;
        instant time{};
        auto now() const { return time; }
        auto next(std::optional<instant>) -> event {
            constexpr std::array at{0ms, 4ms, 5ms, 6ms, 7ms, 11ms, 12ms};
            require(i < at.size());
            time = instant{} + at[i];
            if (i == 6) return {stop ? event::stopped : event::end};
            return {event::sample, static_cast<int>(++i)};
        }
    } input;
    std::array<batch, 3> out{};
    std::size_t n = 0;
    require(!consume(input, [&](batch b) { require(n < out.size()); out[n++] = b; }));
    require(n == 3);
    require(out[0].count == 2 && out[0].samples == std::array{1, 2, 0});
    require(out[1].count == 3 && out[1].samples == std::array{3, 4, 5});
    require(out[2].count == 1 && out[2].samples[0] == 6);

    replay cancelled{true};
    n = 0;
    tail = consume(cancelled, [&](batch) { ++n; });
    require(n == 2 && tail && tail->count == 1 && tail->samples[0] == 6);
}
