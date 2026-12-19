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

// Demonstrates: read length-prefixed binary records from a single buffered stream
// Key APIs: forge::recipes::read_frame16, forge::recipes::write_frame16, forge::recipes::read_ahead
// Requires: forge::recipes and C++23
// See also: recipes/README.md

#include <forge/recipes/io/frame16.hpp>
#include <forge/recipes/io/read_ahead.hpp>
#include <forge/io/memory_stream.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <string_view>

int main() {
    namespace io = forge::io;
    namespace recipes = forge::recipes;
    using forge_example::require;

    io::memory_write_stream wire;
    constexpr std::string_view message{"A\0B", 3};
    require(recipes::write_frame16(wire, {message.data(), message.size()}));
    require(recipes::write_frame16(wire, {})); // A valid empty record.

    io::memory_read_stream source{io::const_buffer{wire.bytes()}};
    std::array<std::byte, 32> window;
    recipes::read_ahead input{source, io::mutable_buffer{window.data(), window.size()}};
    std::array<char, 8> payload;
    auto first = recipes::read_frame16(input, {payload.data(), payload.size()});
    require(first && std::string_view{payload.data(), io::get<2>(first)} == message);
    require(input.buffered() == 2);

    auto empty = recipes::read_frame16(input, {});
    require(empty && io::get<2>(empty) == 0);
    auto end = recipes::read_frame16(input, {});
    require(end.eof() && io::get<1>(end) == 0);
}
