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

// Demonstrates: retry an idempotent cache read within a caller's time budget
// Key APIs: forge::task, forge::timer_context::schedule_at, forge::io::io_result
// Requires: Forge runtime and senders
// See also: docs/forge-cookbook.md

#include <forge/io/result.hpp>
#include <forge/task.hpp>
#include <forge/timer_context.hpp>
#include "../example_support.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <execution>
#include <span>
#include <stop_token>
#include <string_view>
#include <system_error>
#include <tuple>

namespace {
using namespace std::chrono_literals;
using clock_type = std::chrono::steady_clock;
using result = forge::io::io_result<std::size_t>;
using enum std::errc;

// Only a prefix of this immutable page is resident. The first few attempts
// may find the page busy. A short read leaves the rest for the caller.
struct cached_page {
    std::string_view resident;
    unsigned busy;
    unsigned attempts = 0;

    auto try_read_at(std::size_t offset, std::span<char> dst) -> result {
        ++attempts;
        if (dst.empty()) return result::success(0);
        const auto retry = std::make_error_code(resource_unavailable_try_again);
        if (attempts <= busy || offset >= resident.size()) return result::failure(retry, 0);
        const auto n = resident.copy(dst.data(), dst.size(), offset);
        if (n < dst.size()) return result::failure(retry, n);
        return result::success(n);
    }
};

// The page, buffer and timer must outlive the operation. The deadline
// controls new attempts. It cannot interrupt a synchronous read in progress.
auto read_at(cached_page& page, std::size_t offset, std::span<char> dst,
             auto& timer, clock_type::time_point deadline, unsigned attempts,
             clock_type::duration pause) -> forge::task<result> {
    if (!attempts || pause < 0ms)
        co_return result::failure(std::make_error_code(invalid_argument), 0);

    auto token = co_await std::execution::read_env(std::get_stop_token);
    for (;;) {
        if (token.stop_requested()) co_await std::execution::just_stopped();
        if (timer.now() >= deadline)
            co_return result::failure(std::make_error_code(timed_out), 0);

        auto answer = page.try_read_at(offset, dst);
        --attempts;
        if (answer.error() != resource_unavailable_try_again ||
            forge::io::get<1>(answer) != 0 || attempts == 0)
            co_return answer;

        const auto now = timer.now();
        if (now >= deadline)
            co_return result::failure(std::make_error_code(timed_out), 0);
        co_await timer.schedule_at(pause >= deadline - now ? deadline : now + pause);
    }
}

struct service_timer {
    forge::timer_context timers;
    auto now() const { return clock_type::now(); }
    auto schedule_at(clock_type::time_point when) { return timers.schedule_at(when); }
};

// Advance logical time only when the wait is started.
struct test_timer {
    clock_type::time_point current{};
    auto now() const { return current; }
    auto schedule_at(clock_type::time_point when) {
        return std::execution::just() | std::execution::then([this, when] { current = when; });
    }
};
} // namespace

int main() {
    using forge_example::require;
    std::array<char, 2> bytes{};
    service_timer service;
    cached_page page{"abcd", 1};
    auto ready = std::this_thread::sync_wait(read_at(page, 2, bytes, service, service.now() + 1min, 3, 1ms));
    require(ready && std::get<0>(*ready) && page.attempts == 2);
    require(std::string_view{bytes.data(), bytes.size()} == "cd");

    test_timer timer;
    cached_page busy{"abcd", 5};
    const auto deadline = timer.now() + 7ms;
    auto late = std::this_thread::sync_wait(read_at(busy, 2, bytes, timer, deadline, 4, 5ms));
    require(late && std::get<0>(*late).error() == timed_out);
    require(busy.attempts == 2 && timer.now() == deadline);

    cached_page last_try{"abcd", 1};
    auto limited = std::this_thread::sync_wait(
        read_at(last_try, 2, bytes, timer, timer.now() + 1s, 1, 5ms));
    require(limited && std::get<0>(*limited).error() == resource_unavailable_try_again);
    require(last_try.attempts == 1 && timer.now() == deadline);

    cached_page partial{"abc", 0};
    auto short_read = std::this_thread::sync_wait(
        read_at(partial, 2, bytes, timer, timer.now() + 1s, 3, 5ms));
    require(short_read && std::get<0>(*short_read).error() == resource_unavailable_try_again);
    require(forge::io::get<1>(std::get<0>(*short_read)) == 1);
    require(bytes[0] == 'c' && partial.attempts == 1);

    service.timers.shutdown();
    cached_page waiting{"abcd", 1};
    auto stopped = std::this_thread::sync_wait(
        read_at(waiting, 2, bytes, service, service.now() + 1min, 3, 5ms));
    require(!stopped && waiting.attempts == 1);
}
