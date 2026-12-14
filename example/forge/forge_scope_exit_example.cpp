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

// Demonstrates: undoing a tentative append on early return
// Key APIs: forge::scope_exit, release
// Requires: C++23 with Forge extensions
// See also: docs/forge-utilities.md#scope-exit

#include <forge/scope_exit.hpp>

#include "../example_support.hpp"

#include <charconv>
#include <iostream>
#include <string_view>
#include <system_error>
#include <vector>

bool append_number(std::vector<int>& values, std::string_view text) {
    if (text.empty()) return false;
    values.emplace_back();
    forge::scope_exit rollback{[&]() noexcept { values.pop_back(); }};
    const char* end = text.data() + text.size();
    auto [last, error] = std::from_chars(text.data(), end, values.back());
    if (error != std::errc{} || last != end) return false;
    rollback.release();
    return true;
}

int main() {
    std::vector<int> values;
    forge_example::require(append_number(values, "42"));
    forge_example::require(!append_number(values, "7x"));
    forge_example::require(values.size() == 1 && values.front() == 42);
    std::cout << "Accepted " << values.front() << '\n';
}
