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

// Demonstrates: Check a single-pass running total using a replayable array
// Key APIs: std::views::as_input, std::ranges::input_range
// Requires: C++23 and injected or complete native std::views::as_input
// See also: docs/backports/as-input.md

#include <ranges>

#include "../example_support.hpp"

int peak_balance(std::ranges::input_range auto&& transactions) {
    int balance = 0;
    int peak = 0;
    for (int change : transactions) {
        balance += change;
        if (balance > peak) peak = balance;
    }
    return peak;
}

int main() {
    const int changes[]{10, -4, 7, -2};
    auto input = changes | std::views::as_input;
    static_assert(std::ranges::input_range<decltype(input)>);
    static_assert(!std::ranges::forward_range<decltype(input)>);
    forge_example::require(peak_balance(input) == 13);
}
