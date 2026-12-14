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

// Demonstrates: forge io pipeline
// Key APIs: forge::io::context
// Requires: FORGE_ENABLE_FORGE_RUNTIME + epoll backend ; C++23
// See also: docs/forge-io.md

#include <forge/channel.hpp>
#include <forge/io.hpp>
#include <forge/runtime_context.hpp>
#include <forge/strand.hpp>
#include <execution>
#include "../example_support.hpp"
#include <fcntl.h>
#include <tuple>
#include <unistd.h>
#include <utility>

class unique_fd {
public:
    unique_fd() noexcept = default;
    explicit unique_fd(int fd) noexcept : fd_(fd) {}
    ~unique_fd() noexcept { reset(); }

    unique_fd(unique_fd&& other) noexcept : fd_(std::exchange(other.fd_, -1)) {}
    auto operator=(unique_fd&& other) noexcept -> unique_fd& {
        if (this != &other) {
            reset(std::exchange(other.fd_, -1));
        }
        return *this;
    }

    unique_fd(const unique_fd&) = delete;
    auto operator=(const unique_fd&) -> unique_fd& = delete;

    [[nodiscard]] int get() const noexcept { return fd_; }

    void reset(int next = -1) noexcept {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        fd_ = next;
    }

private:
    int fd_ = -1;
};

int main() {
    int fds[2]{-1, -1};
    forge_example::require(::pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0);
    unique_fd read_fd{fds[0]};
    unique_fd write_fd{fds[1]};

    forge::io::context io;
    forge::runtime_context runtime{forge::runtime_context_options{
        .thread_count = 2,
        .queue_capacity = 16,
    }};
    forge::strand protocol{runtime.get_scheduler()};
    forge::bounded_channel<char> messages{1};

    const char out = 'm';
    forge_example::require(::write(write_fd.get(), &out, 1) == 1);

    auto processed = std::this_thread::sync_wait(
        std::execution::continues_on(
            io.readable(read_fd.get()),
            protocol.get_scheduler())
        | std::execution::then([&] noexcept {
            char value = 0;
            if (::read(read_fd.get(), &value, 1) == 1) {
                (void)messages.try_send(value);
            }
        }));
    forge_example::require(processed.has_value());

    auto message = std::this_thread::sync_wait(messages.async_recv());
    forge_example::require(message.has_value());
    forge_example::require(std::get<0>(*message) == out);

    messages.close();
    protocol.wait();
    runtime.wait();
}
