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

// Demonstrates: account for a partially sent stream across cancellation and timeout
// Key APIs: forge::io::async_write_some, forge::io::with_timeout, forge::io::context::cancel
// Requires: Forge runtime, senders and epoll or kqueue
// See also: docs/forge-io.md

#include <forge/io/combinators.hpp>
#include <forge/io/context_await.hpp>
#include <forge/unique_resource.hpp>
#include "../example_support.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <fcntl.h>
#include <latch>
#include <optional>
#include <span>
#include <sys/socket.h>
#include <system_error>
#include <tuple>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
namespace io = forge::io;
using namespace std::chrono_literals;
using forge_example::require;

using outcome = io::io_result<io::when_any_result<io::io_result<std::size_t>, io::io_result<>>>;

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

// Keep the peer idle. Start with a real short write, then use nonblocking
// sends to establish backpressure without assuming a particular queue size.
std::size_t fill(io::context& io, int fd, std::span<const std::byte> bytes) {
    auto [sent] = std::this_thread::sync_wait(io.async_write_some(fd, bytes)).value();
    require(sent > 0 && sent < bytes.size());
    while (sent < bytes.size()) {
        const auto n = ::send(fd, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        require(n > 0);
        sent += static_cast<std::size_t>(n);
    }
    require(sent < bytes.size());
    return sent;
}

enum class event { cancel, timeout, resume, race };

void check(event action) {
    int fds[2];
    require(::socketpair(AF_UNIX, SOCK_STREAM, 0, fds) == 0);
    auto close_fd = [](int fd) noexcept { (void)::close(fd); };
    forge::unique_resource writer{fds[0], close_fd};
    forge::unique_resource peer{fds[1], close_fd};
    for (int fd : fds) {
        const int flags = ::fcntl(fd, F_GETFL);
        require(flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
        require(::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0);
    }
    int capacity = 0;
    socklen_t len = sizeof(capacity);
    require(::getsockopt(writer.get(), SOL_SOCKET, SO_SNDBUF, &capacity, &len) == 0);
    require(capacity > 0);
    std::vector<std::byte> bytes(4u * static_cast<std::size_t>(capacity));
    for (std::size_t i = 0; i < bytes.size(); ++i)
        bytes[i] = static_cast<std::byte>((i ^ (i >> 8)) & 255);

    std::vector<std::byte> received(bytes.size());
    std::size_t seen = 0;
    auto read_to = [&](std::size_t accepted) {
        while (seen < accepted) {
            const auto n = ::recv(peer.get(), received.data() + seen, accepted - seen, 0);
            if (n < 0 && errno == EINTR) continue;
            require(n > 0);
            seen += static_cast<std::size_t>(n);
        }
    };

    io::context sink;
    forge::timer_context timers;
    auto sent = fill(sink, writer.get(), bytes);
    const bool immediate = action == event::timeout || action == event::race;
    auto request = io::with_timeout(
        io::async_write_some(sink, writer.get(), std::span{bytes}.subspan(sent)),
        immediate ? 0ms : 1h, timers);
    report out;
    auto op = std::execution::connect(std::move(request), receiver{out});
    std::execution::start(op);

    // Only a peer read can free space. Release it before a long deadline,
    // alongside an immediate deadline, or leave the writer parked.
    if (action == event::resume || action == event::race) read_to(sent);
    if (action == event::cancel) sink.cancel(writer.get());
    out.done.wait();
    sink.close();
    sink.wait();
    timers.wait();
    if (out.error) std::rethrow_exception(out.error);

    if (action == event::cancel) {
        require(!out.result);
    } else {
        require(out.result);
        const auto& detail = io::get<1>(*out.result);
        if (detail.winner == 1) {
            require(immediate && out.result->error() == std::errc::timed_out);
        } else {
            require(out.result->has_value() && detail.first);
        }
        // The timer can win after a write has already transferred bytes.
        if (detail.first) {
            require(action != event::timeout && detail.first->has_value());
            const auto n = io::get<1>(*detail.first);
            require(n > 0 && n <= bytes.size() - sent);
            sent += n;
        }
    }

    // This protocol ends after the accepted prefix. Confirm it byte for
    // byte, then check EOF to rule out any unaccounted write.
    require(::shutdown(writer.get(), SHUT_WR) == 0);
    read_to(sent);
    require(std::equal(received.begin(), received.begin() + seen, bytes.begin()));
    std::byte extra{};
    require(::recv(peer.get(), &extra, 1, 0) == 0);
}
} // namespace

int main() {
    check(event::cancel);
    check(event::timeout);
    check(event::resume);
    check(event::race);
}
