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

// Demonstrates: Adjust brightness while clamping both ends of the channel range
// Key APIs: std::saturating_cast, std::saturating_add, std::saturating_sub
// Requires: C++23 and injected or complete native saturating arithmetic
// See also: docs/backports/saturation-arithmetic.md

#include <limits>
#include <numeric>

#include "../example_support.hpp"

int main() {
    using channel = unsigned char;
    constexpr auto white = (std::numeric_limits<channel>::max)();
    const auto dark = std::saturating_cast<channel>(-5);
    const auto bright = std::saturating_sub(white, channel{3});

    forge_example::require(dark == 0);
    forge_example::require(std::saturating_sub(dark, channel{10}) == 0);
    forge_example::require(std::saturating_add(bright, channel{10}) == white);
    forge_example::require(std::saturating_add(dark, channel{10}) == 10);
}
