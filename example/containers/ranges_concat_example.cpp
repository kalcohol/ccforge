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

// Demonstrates: Traverse split samples as one sequence and correct the first sample after the gap
// Key APIs: std::views::concat
// Requires: C++23 and injected or complete native std::views::concat
// See also: docs/backports/concat.md

#include <algorithm>
#include <ranges>

#include "../example_support.hpp"

int main() {
    int morning[]{12, 15};
    int evening[]{21, 18};
    auto samples = std::views::concat(morning, std::views::empty<int>, evening);

    // The view still refers to both arrays.
    samples[2] = 20;
    forge_example::require(evening[0] == 20);
    const int expected[]{12, 15, 20, 18};
    forge_example::require(std::ranges::equal(samples, expected));
}
