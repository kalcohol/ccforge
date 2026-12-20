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

// Demonstrates: dispatch a finite burst of binary records from a local stream
// Key APIs: forge::recipes::read_frame16, forge::recipes::read_ahead, forge::recipes::run_bounded_unordered
// Requires: forge::recipes, Forge runtime, senders and epoll or kqueue
// See also: recipes/README.md

#include <forge/async_scope.hpp>
#include <forge/io/context_await.hpp>
#include <forge/io/memory_stream.hpp>
#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/recipes/io/frame16.hpp>
#include <forge/recipes/io/read_ahead.hpp>
#include <forge/scope_exit.hpp>
#include <forge/static_thread_pool.hpp>
#include "../forge_socket_pair.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <execution>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <system_error>
#include <tuple>

namespace {
namespace io = forge::io;
namespace recipes = forge::recipes;
using forge_example::require;

// The peer sends a finite batch without waiting for any responses.
forge::task<void> transmit(io::context& context, int fd, std::span<const std::byte> bytes) {
    forge::scope_exit finish{[fd] noexcept { require(::shutdown(fd, SHUT_WR) == 0); }};
    while (!bytes.empty()) {
        auto n = co_await context.async_write_some(fd, bytes);
        require(n > 0);
        bytes = bytes.subspan(n);
    }
}

// Only the external caller may block here. Limit each read to exercise
// records that span multiple reads even when the entire batch is ready.
struct socket_reader {
    io::context& context;
    int fd;

    auto read_some(io::mutable_buffer out) -> io::io_result<std::size_t> {
        std::span bytes{out.data(), std::min<std::size_t>(out.size(), 7)};
        auto done = std::this_thread::sync_wait(io::as_sender(io::async_read_some(context, fd, bytes)));
        if (!done) throw std::system_error(std::make_error_code(std::errc::operation_canceled));
        return std::get<0>(*done);
    }
};

auto count_zeros(forge::static_thread_pool& pool, std::string record) -> forge::task<std::size_t> {
    co_await std::execution::schedule(pool.get_scheduler());
    co_return std::ranges::count(record, '\0');
}

void scan(forge::static_thread_pool& pool, std::span<const std::byte> wire,
          std::span<const std::size_t> expected) {
    auto [writer, reader] = forge_example::local_stream_pair();
    io::context context;
    forge::async_scope peer;
    require(peer.spawn(transmit(context, writer.get(), wire)));

    socket_reader source{context, reader.get()};
    std::array<std::byte, 7> window;
    recipes::read_ahead input{source, io::mutable_buffer{std::span{window}}};
    std::array<char, 16> payload;
    auto next = [&]() -> std::optional<forge::task<std::size_t>> {
        auto frame = recipes::read_frame16(input, {payload.data(), payload.size()});
        auto [error, prefix, size] = frame;
        if (error) throw std::system_error(error);
        if (frame.eof()) {
            if (prefix == 0) return std::nullopt;
            throw std::system_error(std::make_error_code(std::errc::bad_message));
        }
        // Copy just this record. Both scratch buffers can be reused immediately.
        return count_zeros(pool, std::string{payload.data(), size});
    };

    std::size_t completed = 0;
    auto pending = recipes::run_bounded_unordered<std::size_t>(
        2, next, [&](recipes::task_completion<std::size_t> item) {
            if (item.error) std::rethrow_exception(item.error);
            require(!item.stopped() && item.index < expected.size());
            require(*item.value == expected[item.index]);
            ++completed;
            return true;
        });
    peer.wait();
    peer.rethrow_if_error();
    require(pending.empty() && completed == expected.size());
}
} // namespace

int main() {
    using namespace std::string_view_literals;
    forge::static_thread_pool pool{2};
    io::memory_write_stream wire;
    for (auto payload : {"A\0B"sv, ""sv, "\0abcdefghij\0"sv, "\0\0\0"sv}) {
        require(recipes::write_frame16(wire, {payload.data(), payload.size()}));
    }
    constexpr std::array<std::size_t, 4> zeros{1, 0, 2, 3};
    scan(pool, wire.bytes(), zeros);
    scan(pool, {}, {});

    // Abandon this stream on a malformed record. Never treat an unread
    // payload or a partial length as the start of another record.
    auto reject = [&](std::span<const std::byte> bytes, std::errc reason) {
        try {
            scan(pool, bytes, zeros);
            require(false, "expected a framing error");
        } catch (const std::system_error& error) {
            require(error.code() == reason);
        }
    };
    reject(wire.bytes().first(1), std::errc::bad_message);
    reject(wire.bytes().first(wire.bytes().size() - 1), std::errc::bad_message);
    constexpr std::array oversized{std::byte{0}, std::byte{17}, std::byte{1}};
    reject(oversized, std::errc::message_size);
}
