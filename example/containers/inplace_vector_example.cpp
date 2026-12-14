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

// Demonstrates: Fill a batch up to its fixed capacity and handle a rejected item
// Key APIs: std::inplace_vector, try_push_back
// Requires: C++23 and injected or complete native std::inplace_vector
// See also: docs/backports/inplace-vector.md

#include <inplace_vector>

#include "../example_support.hpp"

int main() {
    std::inplace_vector<int, 2> batch;
    const int readings[]{19, 21, 25};
    int rejected = 0;
    for (int reading : readings) {
        if (auto slot = batch.try_push_back(reading)) {
            // Apply the calibration directly to the newly inserted reading.
            *slot += 1;
        } else {
            ++rejected;
        }
    }

    forge_example::require(batch.size() == 2 && rejected == 1);
    forge_example::require(batch[0] == 20 && batch[1] == 22);
}
