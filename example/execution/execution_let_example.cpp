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

// Demonstrates: execution let
// Key APIs: std::execution::just, std::execution::let_value
// Requires: SENDERS: injected backport or complete native ; C++23
// See also: docs/backports/execution.md

#include <execution>
#include "../example_support.hpp"

#include <iostream>
#include <tuple>

int main() {
    auto sender = std::execution::just(7)
        | std::execution::let_value([](int v) {
              return std::execution::just(v * 3);
          });

    auto result = std::this_thread::sync_wait(std::move(sender));
    forge_example::require(result);
    forge_example::require(std::get<0>(*result) == 21);
    std::cout << "let_value=" << std::get<0>(*result) << '\n';
    return 0;
}
