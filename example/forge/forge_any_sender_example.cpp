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

// Demonstrates: forge any sender
// Key APIs: forge::any_sender_of
// Requires: FORGE_ENABLE_FORGE_RUNTIME ; C++23
// See also: docs/forge-utilities.md

#include <forge/any_sender.hpp>
#include "../example_support.hpp"
#include <iostream>

int main() {
    using cs_int = std::execution::completion_signatures<
        std::execution::set_value_t(int),
        std::execution::set_error_t(std::exception_ptr),
        std::execution::set_stopped_t()>;

    auto concrete = std::execution::just(21)
        | std::execution::then([](int v) { return v * 2; });
    forge::any_sender_of<cs_int> erased = std::move(concrete);

    auto result = erased.sync_wait();
    if (!result) {
        return 1;
    }
    forge_example::require(std::get<0>(*result) == 42);

    std::cout << "any_sender value=" << std::get<0>(*result) << '\n';
    return 0;
}
