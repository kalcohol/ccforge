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

// Demonstrates: Report high readings through a borrowed callback
// Key APIs: std::function_ref
// Requires: C++23 and injected or complete native std::function_ref
// See also: docs/backports/function-ref.md

#include <functional>
#include <span>

#include "../example_support.hpp"

// Invoke the callback synchronously. It belongs to the caller.
void report_high(std::span<const int> readings, int limit,
                 std::function_ref<void(int)> report) {
    for (int reading : readings) {
        if (reading > limit) report(reading);
    }
}

int main() {
    const int readings[]{18, 26, 25, 29};
    int alerts = 0;
    int last = 0;
    report_high(readings, 25, [&](int reading) {
        ++alerts;
        last = reading;
    });

    forge_example::require(alerts == 2 && last == 29);
}
