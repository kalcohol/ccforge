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

// Demonstrates: broadcast chat messages with a bounded outbox per reader
// Key APIs: forge::bounded_channel, forge::async_scope, forge::recipes::write_frame16, forge::recipes::read_frame16
// Requires: forge::recipes, Forge runtime, senders and epoll or kqueue
// See also: recipes/README.md

#include <forge/async_scope.hpp>
#include <forge/channel.hpp>
#include <forge/io/context_await.hpp>
#include <forge/io/memory_stream.hpp>
#include <forge/recipes/io/frame16.hpp>
#include <forge/scope_exit.hpp>
#include <forge/task.hpp>
#include "../forge_socket_pair.hpp"

#include <array>
#include <cstddef>
#include <execution>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <tuple>
#include <utility>

namespace {
namespace io = forge::io;
using forge_example::require;

constexpr std::size_t max_text = 64;
constexpr std::array ack{std::byte{1}};

struct message {
    std::array<std::byte, 2 + max_text> wire{};
    std::size_t size{};
};

struct subscriber {
    forge::bounded_channel<message> outbox{2};
    std::size_t skipped{};
};

// The room owner encodes each post once. Each reader gets its own bounded
// copy. On overflow skip the new post for just that reader.
void broadcast(std::span<subscriber> room, std::string_view text) {
    message post;
    io::memory_write_stream output{io::mutable_buffer{std::span{post.wire}}};
    require(forge::recipes::write_frame16(output, {text.data(), text.size()}));
    post.size = output.size();
    for (auto& reader : room) {
        if (!reader.outbox.try_send(post)) ++reader.skipped;
    }
}

forge::task<void> deliver(io::context& context, int fd, subscriber& reader) {
    forge::scope_exit finish{[fd] noexcept { require(::shutdown(fd, SHUT_WR) == 0); }};
    // Allow one unacknowledged message in addition to the two queued ones.
    // In this room only closing a drained channel stops a receive.
    while (auto post = co_await std::execution::stopped_as_optional(reader.outbox.async_recv())) {
        auto bytes = std::span{post->wire}.first(post->size);
        while (!bytes.empty()) {
            auto sent = co_await context.async_write_some(fd, bytes);
            require(sent > 0);
            bytes = bytes.subspan(sent);
        }
        std::array<std::byte, 1> reply;
        auto received = co_await context.async_read_some(fd, reply);
        require(received == 1 && reply == ack);
    }
}

// Only the external driver blocks. Both local clients eventually acknowledge
// every delivered post, including those already queued at shutdown.
struct client {
    io::context& context;
    int fd;

    auto read_some(io::mutable_buffer out) -> io::io_result<std::size_t> {
        auto read = io::async_read_some(context, fd, std::span{out.data(), out.size()});
        return std::get<0>(std::this_thread::sync_wait(io::as_sender(std::move(read))).value());
    }

    auto next() -> std::optional<std::string> {
        std::array<char, max_text> text;
        auto frame = forge::recipes::read_frame16(*this, {text.data(), text.size()});
        auto [error, prefix, size] = frame;
        if (frame.eof()) {
            require(prefix == 0);
            return std::nullopt;
        }
        require(!error);
        return std::string{text.data(), size};
    }

    void acknowledge() {
        auto written = std::this_thread::sync_wait(context.async_write_some(fd, ack));
        require(written && std::get<0>(*written) == 1);
    }
};
} // namespace

int main() {
    auto [fast_writer, fast_reader] = forge_example::local_stream_pair();
    auto [slow_writer, slow_reader] = forge_example::local_stream_pair();
    std::array<subscriber, 2> room;
    io::context context;
    forge::async_scope writers;
    require(writers.spawn(deliver(context, fast_writer.get(), room[0])));
    require(writers.spawn(deliver(context, slow_writer.get(), room[1])));
    client fast{context, fast_reader.get()};
    client slow{context, slow_reader.get()};

    using namespace std::string_view_literals;
    constexpr std::array posts{"Ada: Lunch?"sv, "Jo: Yes!"sv, "Ada: Noon?"sv, "Jo: OK!"sv};
    for (std::size_t i = 0; i < posts.size(); ++i) {
        broadcast(room, posts[i]);
        require(fast.next() == posts[i]);
        fast.acknowledge();
        if (i == 0) require(slow.next() == posts[i]); // Withhold the first acknowledgement.
    }
    require(room[0].skipped == 0 && room[1].skipped == 1);

    // The second delivery frees a slot. The slow client can rejoin the
    // conversation even though it missed the fourth post.
    slow.acknowledge();
    require(slow.next() == posts[1]);
    constexpr auto last = "Ada: See you there!"sv;
    broadcast(room, last);
    writers.close();
    for (auto& reader : room) reader.outbox.close();

    // The fast client can finish while the other still owes a reply.
    require(fast.next() == last);
    fast.acknowledge();
    require(!fast.next());
    slow.acknowledge();
    for (auto expected : std::array{posts[2], last}) {
        require(slow.next() == expected);
        slow.acknowledge();
    }
    require(!slow.next());
    writers.wait();
    writers.rethrow_if_error();
}
