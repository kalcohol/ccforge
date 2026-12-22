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

// Demonstrates: release each timed read while a second session is still waiting
// Key APIs: forge::io::with_timeout, forge::io::context::async_read_some, forge::timer_context
// Requires: Forge runtime, senders and epoll or kqueue
// See also: docs/forge-io.md

#include <forge/io/combinators.hpp>
#include <forge/io/context_await.hpp>
#include "../forge_socket_pair.hpp"

#include <array>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <latch>
#include <optional>
#include <system_error>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <utility>

namespace {
namespace io = forge::io;
namespace ex = std::execution;
using namespace std::chrono_literals;
using forge_example::require;

using byte_buffer = std::array<std::byte, 1>;
using result = io::io_result<io::when_any_result<io::io_result<std::size_t>, io::io_result<>>>;

struct reading {
    byte_buffer bytes{};
    std::optional<result> outcome;
    std::latch ready{1};

    void check(std::byte expected) const {
        require(outcome && outcome->has_value());
        const auto& payload = io::get<1>(*outcome);
        require(payload.winner == 0 && payload.first && payload.first->has_value());
        require(io::get<1>(*payload.first) == 1 && bytes.front() == expected);
    }
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    reading& target;

    void set_value(result value) && noexcept {
        target.outcome.emplace(std::move(value));
        target.ready.count_down();
    }
    void set_stopped() && noexcept { target.ready.count_down(); }
    void set_error(std::exception_ptr) && noexcept { std::terminate(); }
};

void send_byte(int fd, std::byte value) {
    // Each local peer has at most one outstanding byte.
    ssize_t n;
    do {
        n = ::write(fd, &value, 1);
    } while (n < 0 && errno == EINTR);
    require(n == 1);
}

// Only the external owner and these two serial workers can complete a
// child in this example. A notification from inside the receiver does
// not by itself mean that both child callbacks have returned.
void pass_both_workers(io::context& source, forge::timer_context& timers,
                       int control, int peer) noexcept {
    byte_buffer byte{};
    send_byte(peer, std::byte{1});
    auto read = source.async_read_some(control, byte) | ex::then([](std::size_t n) {
        require(n == 1);
        return std::this_thread::get_id();
    });
    auto tick = timers.schedule_after(0ms) | ex::then([] {
        return std::this_thread::get_id();
    });
    // Each marker runs after any callback already executing on its worker.
    // Fail closed if a marker cannot complete on its intended worker.
    auto workers = std::this_thread::sync_wait(ex::when_all(std::move(read), std::move(tick)));
    require(workers && byte.front() == std::byte{1});
    const auto& [poller, timer] = *workers;
    require(poller != timer && poller != std::this_thread::get_id()
                            && timer != std::this_thread::get_id());
}
} // namespace

int main() {
    auto [active, writer] = forge_example::local_stream_pair();
    auto [idle, client] = forge_example::local_stream_pair();
    auto [control, peer] = forge_example::local_stream_pair();
    io::context source;
    forge::timer_context timers;

    auto connect_read = [&](int fd, reading& target, std::chrono::seconds timeout) {
        return ex::connect(io::with_timeout(io::async_read_some(source, fd, target.bytes),
                                            timeout, timers),
                           receiver{target});
    };

    reading slow;
    auto pending = connect_read(idle.get(), slow, 1h);
    ex::start(pending);

    // One-byte samples keep the focus on operation lifetime. Neither
    // progress on the idle session nor a writable active socket is needed.
    for (int i = 0; i != 16; ++i) {
        reading sample;
        auto op = connect_read(active.get(), sample, 1h);
        ex::start(op);
        const auto value = static_cast<std::byte>(i);
        send_byte(writer.get(), value);
        sample.ready.wait();
        pass_both_workers(source, timers, control.get(), peer.get());
        sample.check(value);
        require(!slow.ready.try_wait());
    }

    // With no input, let the deadline win. Retire this operation too.
    {
        reading sample;
        auto op = connect_read(active.get(), sample, 0s);
        ex::start(op);
        sample.ready.wait();
        pass_both_workers(source, timers, control.get(), peer.get());
        require(sample.outcome && sample.outcome->error() == std::errc::timed_out);
        require(!io::get<1>(*sample.outcome).first && !slow.ready.try_wait());
    }

    send_byte(client.get(), std::byte{42});
    slow.ready.wait();
    // Only the owner of both contexts drains them at final shutdown.
    source.close();
    source.wait();
    timers.wait();
    slow.check(std::byte{42});
}
