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

// Demonstrates: read fixed-size samples in batches and process them on a worker
// Key APIs: forge::io::io_task, forge::io::await_sender, forge::io::context
// Requires: Forge runtime, senders and the Linux epoll backend
// See also: docs/forge-io.md

#include <forge/io/context.hpp>
#include <forge/io/coro.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/unique_resource.hpp>
#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <execution>
#include <fcntl.h>
#include <memory>
#include <memory_resource>
#include <span>
#include <tuple>
#include <unistd.h>

namespace {
namespace io = forge::io;
using forge_example::require;

struct batch {
    std::uint64_t sum = 0;
    std::size_t samples = 0;
    bool eof = false;
    bool truncated = false;
};

// One frame owns space for three two-byte, big-endian samples. Fill it
// across short reads and process a final short batch only at EOF.
auto read_batch(std::allocator_arg_t, std::pmr::memory_resource*,
                io::context& source, int fd, forge::static_thread_pool& cpu)
    -> io::io_task<batch> {
    std::array<unsigned char, 6> bytes{};
    std::span<std::byte> tail = std::as_writable_bytes(std::span{bytes});
    while (!tail.empty()) {
        auto [n] = co_await io::await_sender(source.async_read_some(fd, tail));
        if (!n) break;
        tail = tail.subspan(n);
    }

    const auto count = bytes.size() - tail.size();
    batch out;
    out.eof = !tail.empty();
    out.truncated = count % 2 != 0;
    out.samples = count / 2;
    if (out.samples) {
        co_await io::await_sender(std::execution::schedule(cpu.get_scheduler()));
        for (std::size_t i = 0; i < out.samples; ++i)
            out.sum += bytes[2 * i] * 256u + bytes[2 * i + 1];
    }
    co_return out;
}

void check(std::span<const unsigned char> wire, std::size_t samples,
           std::uint64_t sum, bool truncated, std::pmr::memory_resource* frames) {
    int fds[2];
    require(::pipe2(fds, O_NONBLOCK | O_CLOEXEC) == 0);
    auto close_fd = [](int fd) noexcept { (void)::close(fd); };
    forge::unique_resource reader{fds[0], close_fd};
    {
        // The example input fits in a single pipe write. Closing signals EOF.
        forge::unique_resource writer{fds[1], close_fd};
        if (!wire.empty())
            require(::write(writer.get(), wire.data(), wire.size()) == static_cast<ssize_t>(wire.size()));
    }

    io::context source;
    forge::static_thread_pool cpu{1};
    std::size_t seen = 0;
    std::uint64_t total = 0;
    for (;;) {
        auto result = std::this_thread::sync_wait(io::as_sender(
            read_batch(std::allocator_arg, frames, source, reader.get(), cpu)));
        require(result);
        const auto& [part] = *result;
        seen += part.samples;
        total += part.sum;
        if (part.eof) {
            require(part.truncated == truncated);
            break;
        }
    }
    require(seen == samples && total == sum);
}
} // namespace

int main() {
    // The resource outlives every operation and both sets of worker threads.
    // Frame allocation and deallocation need not happen on the same thread.
    std::pmr::synchronized_pool_resource frames;
    const unsigned char data[]{0, 1, 0, 2, 1, 0, 0, 4, 0, 5};
    check(data, 5, 268, false, &frames);
    check(std::span{data}.first(6), 3, 259, false, &frames);
    check(std::span{data}.first(9), 4, 263, true, &frames);
    check({}, 0, 0, false, &frames);
}
