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

// Demonstrates: updating shared progress and taking a consistent snapshot
// Key APIs: forge::synchronized, with_lock
// Requires: C++23 with Forge extensions
// See also: docs/forge-utilities.md#synchronized

#include <forge/synchronized.hpp>

#include <iostream>
#include <thread>
#include <utility>

struct totals {
    int batches = 0;
    int items = 0;
};

int main() {
    forge::synchronized<totals> progress;
    auto record = [&](int items) {
        progress.with_lock([items](totals& state) {
            ++state.batches;
            state.items += items;
        });
    };

    std::thread worker(record, 12);
    record(8);
    worker.join();

    // Copy related fields together, then do the IO after releasing the lock.
    const auto snapshot = std::as_const(progress).with_lock(
        [](const totals& state) { return state; });
    std::cout << snapshot.batches << " batches, " << snapshot.items << " items\n";
    return snapshot.batches == 2 && snapshot.items == 20 ? 0 : 1;
}
