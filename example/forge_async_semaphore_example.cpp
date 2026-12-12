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

// Demonstrates: bounding total bytes being processed across independent jobs
// Key APIs: forge::async_semaphore::acquire, continues_on, when_all
// Requires: FORGE_ENABLE_FORGE_RUNTIME and C++23
// See also: docs/forge-utilities.md#async-semaphore

#include <forge/async_semaphore.hpp>
#include <forge/static_thread_pool.hpp>

#include "example_support.hpp"

#include <cstddef>
#include <execution>
#include <iostream>
#include <tuple>
#include <vector>

int main() {
    namespace ex = std::execution;
    forge::async_semaphore budget{8192};
    forge::static_thread_pool workers{2};

    auto process = [&](std::size_t bytes) {
        return budget.acquire(bytes)
             | ex::continues_on(workers.get_scheduler())
             | ex::then([](forge::async_semaphore::permit quota) {
                   // Allocate only after admission. The buffer goes away
                   // before the permit returns its bytes to the next job.
                   std::vector<std::byte> buffer(quota.weight());
                   return buffer.size();
               });
    };

    auto result = std::this_thread::sync_wait(
        ex::when_all(process(4096), process(6144), process(2048)));
    forge_example::require(result.has_value());
    auto [a, b, c] = *result;
    forge_example::require(a + b + c == 12288);
    std::cout << "Processed " << a + b + c << " bytes\n";
}
