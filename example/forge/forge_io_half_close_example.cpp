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

// Demonstrates: frame a request by EOF and still receive the reply
// Key APIs: forge::io::context, forge::task, forge::unique_resource
// Requires: FORGE_ENABLE_FORGE_RUNTIME + epoll or kqueue backend ; C++23
// See also: docs/forge-io.md

#include <forge/io.hpp>
#include <forge/task.hpp>
#include <forge/unique_resource.hpp>

#include "../example_support.hpp"

#include <array>
#include <execution>
#include <fcntl.h>
#include <iostream>
#include <span>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using forge_example::require;

forge::task<void> send_and_finish(forge::io::context& io, int fd, std::string_view text) {
    auto bytes = std::as_bytes(std::span{text});
    while (!bytes.empty()) {
        const auto sent = co_await io.async_write_some(fd, bytes);
        require(sent > 0);
        bytes = bytes.subspan(sent);
    }
    // End this direction only after the last write completes. The fd stays open.
    require(::shutdown(fd, SHUT_WR) == 0);
}

forge::task<void> expect_message(forge::io::context& io, int fd, std::string_view expected) {
    // A small buffer forces multiple reads. Even after the last expected byte,
    // issue a nonempty read to observe the peer's end of stream.
    std::array<char, 2> chunk;
    for (;;) {
        const auto n = co_await io.async_read_some(fd, std::as_writable_bytes(std::span{chunk}));
        if (n == 0) break;
        require(expected.starts_with(std::string_view{chunk.data(), n}));
        expected.remove_prefix(n);
    }
    require(expected.empty());
}

forge::task<void> client(forge::io::context& io, int fd) {
    co_await send_and_finish(io, fd, "PING");
    co_await expect_message(io, fd, "PONG");
}

forge::task<void> server(forge::io::context& io, int fd) {
    co_await expect_message(io, fd, "PING");
    co_await send_and_finish(io, fd, "PONG");
}

} // namespace

int main() {
    int sockets[2];
#if defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
    require(::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    // Set both flags before starting the poller.
    for (int fd : sockets) {
        const int flags = ::fcntl(fd, F_GETFL);
        require(flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0);
        require(::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0);
    }
#else
    require(::socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sockets) == 0);
#endif
    auto close_fd = [](int fd) noexcept { (void)::close(fd); };
    forge::unique_resource request_end{sockets[0], close_fd};
    forge::unique_resource reply_end{sockets[1], close_fd};

    // Keep both descriptors alive until the context has drained.
    forge::io::context io;
    auto done = std::this_thread::sync_wait(std::execution::when_all(
        client(io, request_end.get()), server(io, reply_end.get())));
    require(done.has_value());
    std::cout << "Received PONG after sending PING and closing the write side.\n";
}
