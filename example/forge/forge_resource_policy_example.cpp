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

// Demonstrates: forge resource policy
// Key APIs: forge::resource_policy
// Requires: FORGE_ENABLE_FORGE_RUNTIME + FORGE_ENABLE_FORGE_RESOURCE_POLICY ; C++23
// See also: docs/forge-utilities.md

#include <forge/channel.hpp>
#include <forge/resource_policy.hpp>
#include <forge/start_detached.hpp>
#include <forge/static_thread_pool.hpp>
#include <execution>
#include <array>
#include "../example_support.hpp"
#include <memory_resource>
#include <tuple>

int main() {
    std::array<std::byte, 1024 * 1024> storage{};
    std::pmr::monotonic_buffer_resource upstream{
        storage.data(),
        storage.size(),
        std::pmr::null_memory_resource()};
    std::pmr::synchronized_pool_resource arena{
        std::pmr::pool_options{},
        &upstream};
    forge::resource_policy policy{.memory = &arena};
    forge_example::require(policy.memory == &arena);

    forge::static_thread_pool pool{forge::static_thread_pool_options{
        // The single worker is safe here because the matching send runs on the
        // caller thread; add worker budget before adding another blocking task.
        .thread_count = 1,
        .queue_capacity = 8,
        .memory = policy.memory,
    }};
    forge::bounded_channel<int> channel{forge::bounded_channel_options{
        .capacity = 2,
        .memory = policy.memory,
    }};

    forge::start_detached(
        std::execution::schedule(pool.get_scheduler())
        | std::execution::then([&] noexcept {
            auto command = std::this_thread::sync_wait(channel.async_recv());
            forge_example::require(command.has_value());
            forge_example::require(std::get<0>(*command) == 21);
        }));

    forge_example::require(std::this_thread::sync_wait(channel.async_send(21)).has_value());
    channel.close();
    pool.shutdown();
    pool.wait();
}
