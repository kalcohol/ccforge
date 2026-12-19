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

// Demonstrates: publish staged rows only after a bounded import succeeds
// Key APIs: forge::recipes::bounded_pipeline, forge::scope_exit, std::this_thread::sync_wait
// Requires: forge::recipes, Forge runtime and senders
// See also: docs/forge-cookbook.md

#include <forge/recipes/execution/bounded_pipeline.hpp>
#include <forge/scope_exit.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/strand.hpp>

#include "../example_support.hpp"

#include <algorithm>
#include <cstddef>
#include <execution>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
namespace ex = std::execution;
using forge_example::require;

struct table {
    std::vector<int> published;
    std::vector<int> staging;
    int attempts = 0;
    int releases = 0;
};

// Run on an external thread. Only the owner can start another import.
bool import_rows(table& rows, forge::strand& serial, std::span<const int> input,
                 std::size_t row_limit) {
    forge::scope_exit release{[&]() noexcept {
        rows.staging.clear();
        ++rows.releases;
    }};
    // Group rows into borrowed spans. The queue bounds batches in flight,
    // not the staging vector. The row limit here is a publication policy.
    auto copy = forge::recipes::bounded_pipeline(
        serial, 1,
        [input]() mutable -> std::optional<std::span<const int>> {
            if (input.empty()) return std::nullopt;
            constexpr std::size_t batch_size = 2;
            auto batch = input.first(std::min(batch_size, input.size()));
            input = input.subspan(batch.size());
            return batch;
        },
        [&](std::span<const int> batch) {
            for (int row : batch) {
                if (row < 0) throw std::invalid_argument("negative row");
                rows.staging.push_back(row);
            }
        });
    if (!std::this_thread::sync_wait(std::move(copy))) return false;

    // Both ends have finished using staging. Commit can still fail.
    auto commit = ex::schedule(serial.get_scheduler()) | ex::then([&] {
        ++rows.attempts;
        if (rows.staging.size() > row_limit) throw std::length_error("quota exceeded");
        rows.published.swap(rows.staging);
    });
    return std::this_thread::sync_wait(std::move(commit)).has_value();
}
} // namespace

int main() {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    table rows;
    const int initial[]{1, 2, 3};
    require(import_rows(rows, serial, initial, 3));
    require(rows.staging.empty() && rows.releases == 1 && rows.attempts == 1);

    const int invalid[]{3, -1, 4, 5, 6, 7, 8};
    try {
        import_rows(rows, serial, invalid, 4);
        require(false);
    } catch (const std::invalid_argument&) {}
    require(rows.staging.empty() && rows.releases == 2 && rows.attempts == 1);

    const int replacement[]{7};
    try {
        import_rows(rows, serial, replacement, 0);
        require(false);
    } catch (const std::length_error&) {}
    require(rows.staging.empty() && rows.releases == 3 && rows.attempts == 2);
    require(rows.published == std::vector<int>{1, 2, 3});

    require(import_rows(rows, serial, replacement, 1));
    require(rows.published == std::vector<int>{7});
    serial.shutdown();
    require(!import_rows(rows, serial, initial, 3));
    require(rows.staging.empty() && rows.releases == 5 && rows.attempts == 3);
    require(rows.published == std::vector<int>{7});
}
