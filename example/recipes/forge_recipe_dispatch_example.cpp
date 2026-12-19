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

// Demonstrates: lend each worker a buffer until its own result arrives
// Key APIs: forge::recipes::read_frame16, forge::recipes::run_bounded_unordered
// Requires: forge::recipes, Forge runtime and senders
// See also: recipes/README.md

#include <forge/io/memory_stream.hpp>
#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/recipes/io/frame16.hpp>
#include <forge/recipes/io/read_ahead.hpp>
#include <forge/static_thread_pool.hpp>
#include "../example_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
#include <execution>
#include <optional>
#include <span>
#include <stdexcept>
#include <system_error>

namespace {
namespace io = forge::io;
namespace recipes = forge::recipes;
using forge_example::require;

struct slot {
    std::array<unsigned char, 64> bytes;
    std::optional<std::size_t> owner;
};

// Each byte is one sample. Only the caller manages the slots.
auto count_alerts(forge::static_thread_pool& pool, std::span<const unsigned char> samples)
    -> forge::task<std::size_t> {
    co_await std::execution::schedule(pool.get_scheduler());
    co_return std::ranges::count_if(samples, [](unsigned char n) { return n >= 90; });
}

auto scan(forge::static_thread_pool& pool, std::span<const unsigned char> wire) {
    io::memory_read_stream source{io::const_buffer{wire.data(), wire.size()}, 3};
    std::array<std::byte, 16> window;
    recipes::read_ahead input{source, io::mutable_buffer{window.data(), window.size()}};
    std::array<slot, 2> slots{};
    std::size_t submitted = 0;

    // The prefetch window stays with the reader. Lend the payload buffer
    // to just one task, keyed by its submission index.
    auto next = [&]() -> std::optional<forge::task<std::size_t>> {
        auto free_slot = std::ranges::find_if(slots, [](const slot& s) { return !s.owner; });
        require(free_slot != slots.end());
        auto& bytes = free_slot->bytes;
        auto frame = recipes::read_frame16(input, {bytes.data(), bytes.size()});
        auto [error, prefix, size] = frame;
        if (error) throw std::system_error(error);
        if (frame.eof()) {
            if (prefix == 0) return std::nullopt;
            throw std::invalid_argument("truncated sample frame");
        }
        free_slot->owner = submitted++;
        return count_alerts(pool, {bytes.data(), size});
    };

    std::size_t alerts = 0;
    auto pending = recipes::run_bounded_unordered<std::size_t>(
        slots.size(), next, [&](recipes::task_completion<std::size_t> item) {
            // Completion order can differ from submission order.
            auto finished = std::ranges::find_if(slots, [&](const slot& s) {
                return s.owner == item.index;
            });
            require(finished != slots.end());
            finished->owner.reset();
            if (item.error) std::rethrow_exception(item.error);
            if (item.stopped()) throw std::runtime_error("worker stopped");
            alerts += *item.value;
            return true;
        });
    require(pending.empty());
    for (const auto& s : slots) require(!s.owner);
    return alerts;
}
} // namespace

int main() {
    forge::static_thread_pool pool{2};
    const unsigned char wire[]{0, 3, 0, 90, 91, 0, 0, 0, 2, 89, 99};
    require(scan(pool, wire) == 3);
    require(scan(pool, {}) == 0);

    // End the input in the final payload. Earlier work drains before we return.
    try {
        (void)scan(pool, std::span{wire}.first(sizeof(wire) - 1));
        require(false, "expected a truncated message");
    } catch (const std::invalid_argument&) {
        // An incomplete payload never reaches a worker.
    }
    require(scan(pool, wire) == 3);
}
