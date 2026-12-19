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

// Demonstrates: bound the number of unpublished results while preserving input order
// Key APIs: forge::recipes::run_bounded_unordered, forge::bounded_channel
// Requires: forge::recipes, Forge runtime and senders
// See also: docs/forge-cookbook.md

#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>

#include "../example_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <execution>
#include <optional>
#include <span>
#include <vector>

namespace {

using forge_example::require;
using cents = std::uint64_t;
using price_channel = forge::bounded_channel<std::uint32_t>;

struct line {
    std::uint32_t quantity;
    std::uint32_t unit_price;
};

auto subtotal(forge::static_thread_pool& pool, line input, price_channel* quote)
    -> forge::task<cents> {
    if (quote) {
        input.unit_price = co_await quote->async_recv();
    } else {
        co_await std::execution::schedule(pool.get_scheduler());
    }
    co_return cents{input.quantity} * input.unit_price;
}

struct invoice {
    std::vector<cents> published;
    std::size_t admitted = 0;
    bool quote_cancelled = false;
};

bool price_lines(forge::static_thread_pool& pool, std::span<const line> lines,
                 cents line_limit, invoice& bill) {
    constexpr std::size_t width = 3;
    while (!lines.empty()) {
        const auto batch = lines.first(std::min(width, lines.size()));
        price_channel quote{1};
        std::array<cents, width> totals{};
        std::size_t submitted = 0;
        std::size_t accepted = 0;

        // Stop replenishing at the batch boundary. Otherwise a slow first
        // result could leave an entire input's worth of later results waiting.
        auto next = [&]() -> std::optional<forge::task<cents>> {
            if (submitted == batch.size()) return std::nullopt;
            const auto index = submitted++;
            ++bill.admitted;
            const bool needs_quote = index == 0 && batch.size() > 1;
            return subtotal(pool, batch[index], needs_quote ? &quote : nullptr);
        };

        auto remaining = forge::recipes::run_bounded_unordered<cents>(
            batch.size(), next, [&](forge::recipes::task_completion<cents> item) {
                if (item.error) std::rethrow_exception(item.error);
                if (!item.value || *item.value > line_limit) return false;
                totals[item.index] = *item.value;
                ++accepted;

                // Simulate a late quote without relying on worker timing.
                if (item.index == 0) require(accepted == batch.size());
                if (accepted + 1 == batch.size())
                    require(quote.try_send(batch.front().unit_price));
                return true;
            });

        // A rejected line stops the rest of this batch. The recipe has
        // drained all admitted work, including any pending quote.
        for (const auto& item : remaining) {
            if (item.error) std::rethrow_exception(item.error);
            if (item.index == 0 && item.stopped()) bill.quote_cancelled = true;
        }
        if (accepted != batch.size()) return false;

        for (std::size_t i = 0; i < batch.size(); ++i)
            bill.published.push_back(totals[i]);
        lines = lines.subspan(batch.size());
    }
    return true;
}

} // namespace

int main() {
    forge::static_thread_pool pool{2};
    invoice bill;
    require(price_lines(pool, {}, 500, bill));
    require(bill.admitted == 0 && bill.published.empty());

    const line order[]{{2, 15}, {1, 25}, {3, 40}, {4, 20}, {1, 10}};
    require(price_lines(pool, order, 500, bill));
    require(bill.admitted == 5);
    require(bill.published == std::vector<cents>{30, 25, 120, 80, 10});

    // Reject the second batch while its first line is waiting for a quote.
    invoice limited;
    const line oversized[]{{2, 15}, {1, 25}, {3, 40}, {4, 20}, {9, 90}, {1, 10}, {2, 10}};
    require(!price_lines(pool, oversized, 500, limited));
    require(limited.quote_cancelled && limited.admitted == 6);
    require(limited.published == std::vector<cents>{30, 25, 120});
}
