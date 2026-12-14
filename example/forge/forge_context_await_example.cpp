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

// Demonstrates: forge context await
// Key APIs: forge::io::io_task, forge::io::as_sender
// Requires: epoll backend ; C++23
// See also: docs/forge-io.md

#include <forge/io/context_await.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <execution>
#include <iostream>
#include <span>
#include <system_error>
#include <tuple>
#include <utility>

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L \
    && defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L \
    && defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)

namespace cio = forge::io;

class unique_fd {
public:
    unique_fd() noexcept = default;
    explicit unique_fd(int fd) noexcept : fd_(fd) {}
    ~unique_fd() noexcept { reset(); }

    unique_fd(unique_fd&& other) noexcept
        : fd_(std::exchange(other.fd_, -1))
    {}

    auto operator=(unique_fd&& other) noexcept -> unique_fd& {
        if (this != &other) {
            reset(std::exchange(other.fd_, -1));
        }
        return *this;
    }

    unique_fd(const unique_fd&) = delete;
    auto operator=(const unique_fd&) -> unique_fd& = delete;

    [[nodiscard]] auto get() const noexcept -> int { return fd_; }

    auto reset(int next = -1) noexcept -> void {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = next;
    }

private:
    int fd_ = -1;
};

auto write_then_read(
    forge::io::context& context,
    int read_fd,
    int write_fd,
    std::span<const std::byte> outbound,
    std::span<std::byte> inbound) -> cio::io_task<forge::io::io_result<std::size_t>> {
    auto [write_error, written] =
        co_await cio::async_write_some(context, write_fd, outbound);
    if (write_error) {
        co_return forge::io::io_result<std::size_t>::failure(
            write_error,
            written);
    }

    auto [ready_error] = co_await cio::readable(context, read_fd);
    if (ready_error) {
        co_return forge::io::io_result<std::size_t>::failure(ready_error, 0);
    }

    const auto read_count = ::read(read_fd, inbound.data(), inbound.size());
    if (read_count < 0) {
        co_return forge::io::io_result<std::size_t>::failure(
            std::error_code{errno, std::generic_category()},
            0);
    }

    co_return forge::io::io_result<std::size_t>::success(
        static_cast<std::size_t>(read_count));
}

#endif

int main() {
#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L \
    && defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
    int fds[2]{-1, -1};
    forge_example::require(::pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0);
    unique_fd read_fd{fds[0]};
    unique_fd write_fd{fds[1]};

    forge::io::context context;
    std::array<char, 5> outbound{'h', 'e', 'l', 'l', 'o'};
    std::array<std::byte, 5> inbound{};

    auto result = std::this_thread::sync_wait(
        cio::as_sender(write_then_read(
            context,
            read_fd.get(),
            write_fd.get(),
            std::as_bytes(std::span{outbound}),
            std::span{inbound})));
    forge_example::require(result.has_value());

    auto [io] = std::move(*result);
    auto [error, count] = io;
    forge_example::require(!error);
    forge_example::require(count == outbound.size());

    const auto expected = std::as_bytes(std::span{outbound});
    for (std::size_t i = 0; i < count; ++i) {
        forge_example::require(inbound[i] == expected[i]);
    }

    std::cout << "context await bytes: " << count << '\n';
#else
    std::cout << "context await unavailable\n";
    return 77;
#endif
}
