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

// Demonstrates: flush a pending log record after a reply, error or stop
// Key APIs: forge::recipes::run_with_async_drain, forge::io::write_all
// Requires: forge::recipes, Forge runtime and senders
// See also: docs/forge-cookbook.md

#include <forge/channel.hpp>
#include <forge/io/memory_stream.hpp>
#include <forge/io/stream.hpp>
#include <forge/recipes/execution/async_drain.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <exception>
#include <execution>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <tuple>
#include <utility>

namespace {
namespace ex = std::execution;
namespace io = forge::io;
using forge_example::require;

constexpr std::array record{'s', 'e', 'n', 't'};

void run(forge::static_thread_pool::scheduler worker,
         std::optional<int> reply, std::size_t capacity) {
    forge::bounded_channel<int> replies{forge::bounded_channel_options{.capacity = 1}};
    if (reply) require(replies.try_send(*reply));
    replies.close(); // Receiving from an empty, closed channel delivers stopped.

    io::memory_write_stream log{capacity};
    std::array<char, record.size()> pending{};
    std::optional<int> value;
    std::exception_ptr body_error;
    try {
        auto result = forge::recipes::run_with_async_drain(
            [&](auto token) -> forge::task<int> {
                co_await ex::schedule(worker);
                // This child borrows the buffer and runs after the producer yields.
                ex::spawn(ex::schedule(worker) | ex::then([&pending]() noexcept {
                    pending = record;
                }), token);
                const int id = co_await replies.async_recv();
                if (id < 0) throw std::invalid_argument("request rejected");
                co_return id;
            });
        if (result) value = std::get<0>(*result);
    } catch (...) {
        body_error = std::current_exception();
    }

    // The owner waits outside the pool. The log records the attempt even if
    // the reply failed or never arrived, so every path starts the same flush.
    require(pending == record);
    int flushes = 0;
    auto flush = ex::schedule(worker) | ex::then([&] {
        ++flushes;
        return io::write_all(log, io::const_buffer{pending.data(), pending.size()});
    });
    auto result = std::this_thread::sync_wait(std::move(flush));
    require(result && flushes == 1);
    const auto& [error, written] = std::get<0>(*result);

    require(written == capacity && log.size() == written);
    require(std::memcmp(log.bytes().data(), record.data(), written) == 0);
    if (capacity < record.size()) require(error == std::errc::io_error);
    else require(!error);

    if (reply && *reply < 0) {
        require(body_error && !value);
        try {
            std::rethrow_exception(body_error);
        } catch (const std::invalid_argument& e) {
            std::cout << e.what();
        }
    } else {
        require(!body_error && value == reply);
        if (value) std::cout << "reply " << *value;
        else std::cout << "stopped";
    }
    std::cout << (error ? ", flush failed after " : ", flushed ") << written << " bytes\n";
}
} // namespace

int main() {
    forge::static_thread_pool pool{1};
    for (const auto capacity : {record.size(), record.size() / 2}) {
        run(pool.get_scheduler(), 42, capacity);
        run(pool.get_scheduler(), -1, capacity);
        run(pool.get_scheduler(), std::nullopt, capacity);
    }
}
