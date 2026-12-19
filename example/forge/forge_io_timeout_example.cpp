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

// Demonstrates: bound a pending pipe read and drain both callbacks
// Key APIs: forge::io::async_read_some, forge::io::with_timeout
// Requires: Forge runtime, senders and the Linux epoll backend
// See also: docs/forge-io.md

#include <forge/io/combinators.hpp>
#include <forge/io/context_await.hpp>
#include <forge/unique_resource.hpp>
#include "../example_support.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <fcntl.h>
#include <latch>
#include <optional>
#include <stop_token>
#include <system_error>
#include <unistd.h>
#include <utility>

namespace {
namespace io = forge::io;
using namespace std::chrono_literals;
using forge_example::require;

using read_result = io::io_result<std::size_t>;
using outcome = io::io_result<io::when_any_result<read_result, io::io_result<>>>;

struct report {
    std::latch done{1};
    std::optional<outcome> result;
    std::exception_ptr error;
};

struct receiver {
    using receiver_concept = std::execution::receiver_tag;
    report& out;

    void set_value(outcome value) && noexcept {
        out.result.emplace(std::move(value));
        out.done.count_down();
    }
    void set_error(std::exception_ptr error) && noexcept {
        out.error = std::move(error);
        out.done.count_down();
    }
    void set_stopped() && noexcept { out.done.count_down(); }
};

enum class event { data, eof, idle, cancel, at_deadline };

void check(event peer) {
    int fds[2];
    require(::pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0);
    auto close_fd = [](int fd) noexcept { (void)::close(fd); };
    forge::unique_resource reader{fds[0], close_fd};
    forge::unique_resource writer{fds[1], close_fd};
    std::array<std::byte, 4> bytes{};

    // This one-shot session owns both contexts and runs on an external thread.
    io::context source;
    forge::timer_context timers;
    std::inplace_stop_source stop;
    io::io_env env;
    env.stop_token = stop.get_token();
    report out;
    const bool immediate = peer == event::idle || peer == event::at_deadline;
    auto request = io::with_timeout(
        io::async_read_some(source, reader.get(), bytes), immediate ? 0ms : 1h, timers, env);
    auto operation = std::execution::connect(std::move(request), receiver{out});
    std::execution::start(operation);

    // Start with an empty pipe and a live writer, then drive just one event.
    if (peer == event::data || peer == event::at_deadline)
        require(::write(writer.get(), "OK", 2) == 2);
    if (peer == event::eof) writer.reset();
    if (peer == event::cancel) stop.request_stop();
    out.done.wait();

    // A terminal signal can precede callback return. Keep the operation,
    // descriptors and buffer alive until both sources have drained.
    source.close();
    source.wait();
    timers.wait();
    if (out.error) std::rethrow_exception(out.error);
    if (peer == event::cancel) {
        require(!out.result);
        return;
    }

    require(out.result);
    const auto& payload = io::get<1>(*out.result);
    if (peer == event::idle) {
        require(out.result->error() == std::errc::timed_out);
        require(payload.winner == 1 && !payload.first);
        return;
    }
    if (peer == event::eof) {
        require(out.result->eof() && payload.first && payload.first->eof());
        return;
    }

    // Even if the timer won, a concurrent read may have consumed the bytes.
    if (payload.winner == 1) {
        require(peer == event::at_deadline && out.result->error() == std::errc::timed_out);
    } else {
        require(out.result->has_value() && payload.first);
    }
    if (payload.first)
        require(payload.first->has_value() && io::get<1>(*payload.first) == 2);
    else
        require(::read(reader.get(), bytes.data(), bytes.size()) == 2);
    require(bytes[0] == std::byte{'O'} && bytes[1] == std::byte{'K'});
}
} // namespace

int main() {
    check(event::idle);
    check(event::cancel);
    check(event::data);
    check(event::eof);
    check(event::at_deadline);
}
