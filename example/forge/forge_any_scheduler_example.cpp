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

// Demonstrates: forge any scheduler
// Key APIs: forge::any_scheduler
// Requires: FORGE_ENABLE_FORGE_RUNTIME ; C++23
// See also: docs/forge-utilities.md

#include <forge/any_scheduler.hpp>
#include <forge/static_thread_pool.hpp>
#include "../example_support.hpp"
#include <tuple>

int main() {
    forge::static_thread_pool pool{2};
    forge::any_scheduler scheduler{pool.get_scheduler()};

    auto result = std::this_thread::sync_wait(
        std::execution::schedule(scheduler)
        | std::execution::then([] { return 7; }));

    forge_example::require(result.has_value());
    forge_example::require(std::get<0>(*result) == 7);
}
