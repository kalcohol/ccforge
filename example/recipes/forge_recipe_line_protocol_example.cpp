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

// Demonstrates: handle one complete command over fragmented input
// Key APIs: forge::recipes::read_line, forge::recipes::write_line
// Requires: forge::recipes and C++23
// See also: recipes/README.md

#include <forge/recipes/io/line_protocol.hpp>
#include <forge/io/memory_stream.hpp>

#include "../example_support.hpp"

#include <string_view>

int main() {
    using step = forge::io::scripted_read_step;
    forge::io::scripted_read_stream input{step::bytes("PI"), step::bytes("NG\n")};
    forge::io::memory_write_stream output;

    auto command = forge::recipes::read_line(input, 32);
    forge_example::require(command.has_value());
    auto reply = forge::recipes::write_line(
        output, forge::io::get<1>(command) == "PING" ? "PONG" : "ERR");
    forge_example::require(reply.has_value());

    auto bytes = output.bytes();
    std::string_view response{reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    forge_example::require(response == "PONG\n");
}
