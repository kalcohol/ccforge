// MIT License
//
// Copyright (c) 2026 CC Forge Project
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

// Demonstrates: keep bytes prefetched past the end of a command
// Key APIs: forge::recipes::read_ahead, forge::io::read_until, forge::io::read_exactly
// Requires: forge::recipes and C++23
// See also: recipes/README.md

#include <forge/recipes/io/read_ahead.hpp>
#include <forge/io/memory_stream.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <string>
#include <string_view>

int main() {
    forge::io::memory_read_stream source{"DATA\nbody"};
    std::array<std::byte, 64> window;
    forge::recipes::read_ahead input{source, forge::io::mutable_buffer{window.data(), window.size()}};

    std::string command;
    auto header = forge::io::read_until(input, command, '\n', 16);
    forge_example::require(header.has_value() && command == "DATA\n");

    // The body is already in the window. Keep using the same reader.
    forge_example::require(input.buffered() == 4);
    std::array<char, 4> body;
    auto result = forge::io::read_exactly(input, {body.data(), body.size()});
    forge_example::require(result.has_value());
    forge_example::require(std::string_view{body.data(), body.size()} == "body");
}
