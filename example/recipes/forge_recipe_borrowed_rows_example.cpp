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

// Demonstrates: saving a borrowed row before the reader reuses its buffer
// Key APIs: forge::recipes::run_bounded_unordered, forge::task, forge::bounded_channel
// Requires: forge::recipes, Forge runtime and senders
// See also: recipes/README.md

#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>

#include "../example_support.hpp"

#include <algorithm>
#include <cstddef>
#include <execution>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace {
using forge_example::require;
using gate = forge::bounded_channel<int>;

// A view of the current row is valid only until the next read.
struct cursor {
    std::istringstream input{"alpha beta\n\nomega"};
    std::string buffer;

    auto read() -> std::optional<std::string_view> {
        if (std::getline(input, buffer)) return std::string_view{buffer};
        require(input.eof());
        return std::nullopt;
    }
};

auto count_letters(forge::static_thread_pool& pool, std::string row, gate* wait)
    -> forge::task<std::size_t> {
    if (wait) co_await wait->async_recv();
    co_await std::execution::schedule(pool.get_scheduler());
    co_return static_cast<std::size_t>(std::count(row.begin(), row.end(), 'a'));
}

void process(forge::static_thread_pool& pool, bool finish_early) {
    cursor rows;
    gate release{1};
    std::size_t admitted = 0;
    auto next = [&]() -> std::optional<forge::task<std::size_t>> {
        auto view = rows.read();
        if (!view) return std::nullopt;
        // The task can start later. Copy here and pass the owner by value.
        return count_letters(pool, std::string{*view}, admitted++ == 0 ? &release : nullptr);
    };

    std::size_t received = 0;
    auto rest = forge::recipes::run_bounded_unordered<std::size_t>(
        2, next, [&](forge::recipes::task_completion<std::size_t> item) {
            require(item.value.has_value());
            ++received;
            if (item.index == 1) {
                require(received == 1 && *item.value == 0); // The empty row is data.
                if (finish_early) return false;
            } else if (item.index == 2) {
                require(received == 2 && *item.value == 1);
                require(release.try_send(1));
            } else {
                require(item.index == 0 && received == 3 && *item.value == 3);
            }
            return true;
        });
    if (finish_early) {
        require(admitted == 2 && received == 1);
        require(rest.size() == 1 && rest.front().index == 0 && rest.front().stopped());
    } else {
        require(admitted == 3 && received == 3 && rest.empty());
    }
}
} // namespace

int main() {
    forge::static_thread_pool pool{1};
    process(pool, false);
    process(pool, true);
}
