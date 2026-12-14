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

// Demonstrates: Submit two batches to the default parallel scheduler and combine their totals
// Key APIs: std::execution::get_parallel_scheduler, schedule, when_all, std::this_thread::sync_wait
// Requires: C++23 and the optional forge::std_parallel_scheduler default provider
// See also: docs/backports/execution.md

#include <array>
#include <execution>
#include <numeric>
#include <tuple>

#include "../example_support.hpp"

namespace ex = std::execution;

int main() {
    auto sum_batch = [scheduler = ex::get_parallel_scheduler()](std::array<int, 3> batch) {
        return ex::schedule(scheduler) | ex::then([batch] {
            return std::accumulate(batch.begin(), batch.end(), 0);
        });
    };

    auto totals = std::this_thread::sync_wait(
        ex::when_all(sum_batch({2, 5, 7}), sum_batch({3, 4, 8})));
    forge_example::require(totals);
    const auto [first, second] = *totals;
    forge_example::require(first == 14 && second == 15);
}
