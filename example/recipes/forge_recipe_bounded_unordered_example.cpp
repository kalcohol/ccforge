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

// Demonstrates: process ready results while an earlier request is pending
// Key APIs: forge::recipes::run_bounded_unordered, forge::recipes::task_completion
// Requires: forge::recipes, Forge runtime and senders
// See also: recipes/README.md

#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>

#include "../example_support.hpp"

#include <cstddef>
#include <execution>
#include <optional>
#include <vector>

namespace {

auto wait_for_reply(forge::bounded_channel<int>& replies) -> forge::task<int> {
    co_return co_await replies.async_recv();
}

auto compute(forge::static_thread_pool& pool, int input) -> forge::task<int> {
    co_await std::execution::schedule(pool.get_scheduler());
    co_return input * input;
}

} // namespace

int main() {
    forge::static_thread_pool pool{1};
    forge::bounded_channel<int> replies{0};
    std::vector<std::size_t> order;
    auto next = [&, index = 0]() mutable -> std::optional<forge::task<int>> {
        switch (index++) {
        case 0: return wait_for_reply(replies);
        case 1: return compute(pool, 2);
        case 2: return compute(pool, 3);
        default: return std::nullopt;
        }
    };

    // The first request stays pending until we have consumed both squares.
    // Consuming the first square frees a slot for the second one.
    int sum = 0;
    auto remaining = forge::recipes::run_bounded_unordered<int>(
        2, next, [&](forge::recipes::task_completion<int> item) {
            forge_example::require(item.value.has_value());
            order.push_back(item.index);
            sum += *item.value;
            if (item.index == 2) forge_example::require(replies.try_send(10));
            return true;
        });

    forge_example::require(remaining.empty());
    forge_example::require(order == std::vector<std::size_t>{1, 2, 0});
    forge_example::require(sum == 23);
}
