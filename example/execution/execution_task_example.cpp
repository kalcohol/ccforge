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

// Demonstrates: Await a line subtotal and return the order total as a sender
// Key APIs: std::execution::task, co_await, std::this_thread::sync_wait
// Requires: C++23 and the task backport with coroutines or complete native task support
// See also: docs/backports/execution.md

#include <coroutine>
#include <execution>
#include <tuple>

#include "../example_support.hpp"

namespace ex = std::execution;

ex::task<int> order_total(int quantity, int unit_price, int shipping) {
    const int subtotal = co_await (ex::just(quantity, unit_price)
        | ex::then([](int count, int price) { return count * price; }));
    co_return subtotal + shipping;
}

int main() {
    auto result = std::this_thread::sync_wait(order_total(3, 12, 5));
    forge_example::require(result);
    forge_example::require(std::get<0>(*result) == 41);
}
