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

// Demonstrates: Parse a field once when filtering and consuming a single-pass view
// Key APIs: std::views::cache_latest, std::views::transform, std::views::filter
// Requires: C++23 and injected or complete native std::views::cache_latest
// See also: docs/backports/cache-latest.md

#include <charconv>
#include <optional>
#include <ranges>
#include <string_view>
#include <system_error>

#include "../example_support.hpp"

std::optional<int> parse_reading(std::string_view field) {
    int value{};
    const auto end = field.data() + field.size();
    auto [next, ec] = std::from_chars(field.data(), end, value);
    if (ec != std::errc{} || next != end) return std::nullopt;
    return value;
}

int main() {
    const std::string_view fields[]{"12", "unknown", "8", "3x"};
    auto valid = fields | std::views::transform(parse_reading)
                        | std::views::cache_latest
                        | std::views::filter([](const auto& n) { return n.has_value(); });

    int total = 0;
    for (const auto& n : valid) total += *n;
    forge_example::require(total == 20);
}
