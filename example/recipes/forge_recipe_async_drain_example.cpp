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

// Demonstrates: publish the batch count after all queued updates complete
// Key APIs: forge::recipes::run_with_async_drain, std::execution::spawn
// Requires: forge::recipes, FORGE_ENABLE_FORGE_RUNTIME and C++23
// See also: recipes/README.md

#include <forge/recipes/execution/async_drain.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>

#include "../example_support.hpp"

#include <array>
#include <execution>
#include <tuple>

namespace ex = std::execution;

int main() {
    forge::static_thread_pool pool{1};
    auto worker = pool.get_scheduler();
    int total = 0;

    auto submitted = forge::recipes::run_with_async_drain(
        [&](auto token) -> forge::task<int> {
            co_await ex::schedule(worker);
            int batches = 0;
            for (int items : std::array{12, 8}) {
                ex::spawn(ex::schedule(worker) | ex::then([&total, items]() noexcept {
                    total += items;
                }), token);
                ++batches;
            }
            co_return batches;
        });

    forge_example::require(submitted && std::get<0>(*submitted) == 2);
    forge_example::require(total == 20);
}
