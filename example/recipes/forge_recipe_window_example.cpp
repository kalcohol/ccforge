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

// Demonstrates: refill a sliding window as each page is published in order
// Key APIs: forge::recipes::run_with_async_drain, std::execution::spawn_future
// Requires: forge::recipes, Forge runtime and senders
// See also: recipes/README.md

#include <forge/channel.hpp>
#include <forge/recipes/execution/async_drain.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <execution>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace {
namespace ex = std::execution;
using forge_example::require;

auto render(forge::static_thread_pool& pool, std::string_view text,
            forge::bounded_channel<int>* approval) -> forge::task<std::string> {
    if (approval) co_await approval->async_recv();
    co_await ex::schedule(pool.get_scheduler());
    if (text.empty()) throw std::invalid_argument("empty page");
    co_return std::string{text};
}

struct book {
    std::vector<std::string> pages;
    std::size_t submitted = 0;
};

bool print_pages(forge::static_thread_pool& pool, std::span<const std::string_view> pages,
                 std::size_t max_page_bytes, book& output) {
    output = {};
    forge::bounded_channel<int> approval{1};
    auto result = forge::recipes::run_with_async_drain(
        [&](auto token) -> forge::task<bool> {
            auto submit = [&](std::size_t index) {
                const bool delayed = index == 1 && pages.size() >= 3;
                return ex::spawn_future(render(pool, pages[index], delayed ? &approval : nullptr), token);
            };

            std::array<std::optional<decltype(submit(0))>, 2> pending;
            for (std::size_t head = 0; head < pages.size(); ++head) {
                // A finished but unpublished page still occupies its slot.
                while (output.submitted < pages.size() && output.submitted - head < pending.size()) {
                    const auto index = output.submitted;
                    pending[index % pending.size()].emplace(submit(index));
                    ++output.submitted;
                    // Simulate late approval for page two. Page three has
                    // started as soon as page one left the window.
                    if (index == 2) {
                        require(output.pages.size() == 1);
                        require(approval.try_send(1));
                    }
                }

                auto& front = pending[head % pending.size()];
                auto page = co_await ex::stopped_as_optional(std::move(*front));
                front.reset();
                if (!page || page->size() > max_page_bytes) co_return false;
                output.pages.push_back(std::move(*page));
            }
            co_return true;
        });
    return result && std::get<0>(*result);
}
} // namespace

int main() {
    forge::static_thread_pool pool{2};
    book empty;
    require(print_pages(pool, {}, 0, empty));
    require(empty.submitted == 0);

    const std::string_view pages[]{"a", "b", "c", "d", "e"};
    book complete;
    require(print_pages(pool, pages, 5, complete));
    require(complete.submitted == 5);
    require(complete.pages == std::vector<std::string>{"a", "b", "c", "d", "e"});

    // Stop before page two gets approval. Dropping its future requests
    // cancellation. The owner waits for every child before returning.
    book refused;
    const std::string_view oversized[]{"too long", "b", "c"};
    require(!print_pages(pool, oversized, 4, refused));
    require(refused.submitted == 2 && refused.pages.empty());

    const std::string_view invalid[]{"a", "", "c", "d"};
    book partial;
    try {
        (void)print_pages(pool, invalid, 4, partial);
        require(false, "expected a rendering error");
    } catch (const std::invalid_argument&) {
        require(partial.submitted == 3 && partial.pages == std::vector<std::string>{"a"});
    }
}
