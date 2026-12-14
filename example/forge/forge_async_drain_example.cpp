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

// Demonstrates: draining a pipeline on one worker before publishing its result
// Key APIs: forge::task, std::execution::spawn_future, when_all, unstoppable
// Requires: FORGE_ENABLE_FORGE_RUNTIME and C++23
// See also: docs/forge-utilities.md#async-drain

#include <execution>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>

#include "../example_support.hpp"

#include <iostream>
#include <tuple>
#include <utility>

namespace ex = std::execution;

forge::task<int> dispatch(forge::bounded_channel<int>& input,
                          forge::static_thread_pool::scheduler worker,
                          ex::simple_counting_scope::token token, int& total) {
    co_await ex::schedule(worker);
    int submitted = 0;
    for (;;) {
        const int items = co_await input.async_recv();
        if (items == 0) co_return submitted;
        ex::spawn(ex::schedule(worker) | ex::then([&total, items]() noexcept {
            total += items;
        }), token);
        ++submitted;
    }
}

int main() {
    forge::static_thread_pool pool{1};
    forge::bounded_channel<int> input{forge::bounded_channel_options{.capacity = 3}};
    forge_example::require(input.try_send(12));
    forge_example::require(input.try_send(8));
    forge_example::require(input.try_send(0));
    input.close();

    int total = 0;
    ex::simple_counting_scope scope;
    try {
        // The producer holds the scope open while it submits children. Joining
        // it from inside that same producer would wait for itself.
        auto token = scope.get_token();
        auto result = ex::spawn_future(dispatch(input, pool.get_scheduler(), token, total), token);
        auto pipeline = ex::when_all(std::move(result), ex::unstoppable(scope.join()));
        auto submitted = std::this_thread::sync_wait(std::move(pipeline));
        forge_example::require(submitted && std::get<0>(*submitted) == 2);
    } catch (...) {
        // Connecting the consumer can throw after the producer has started.
        // Only the owner thread waits. The worker remains free to make progress.
        (void)std::this_thread::sync_wait(scope.join());
        throw;
    }
    forge_example::require(total == 20);
    std::cout << "Processed " << total << " items\n";
}
