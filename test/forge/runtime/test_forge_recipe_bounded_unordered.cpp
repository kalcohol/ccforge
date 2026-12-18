#include <forge/recipes/execution/bounded_unordered.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <execution>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

using forge::recipes::run_bounded_unordered;
using forge::recipes::task_completion;

forge::task<int> receive(forge::bounded_channel<int>& gate) {
    co_return co_await gate.async_recv();
}

forge::task<int> number(int n) {
    if (n < 0) throw std::runtime_error{"negative"};
    co_return n;
}

TEST(ForgeRecipeUnordered, CreditsIncludeCompletedButUnconsumedResults) {
    forge::bounded_channel<int> gate{0};
    int pulled = 0;
    std::vector<std::size_t> seen;
    auto remaining = run_bounded_unordered<int>(
        2,
        [&]() -> std::optional<forge::task<int>> {
            if (pulled == 4) return std::nullopt;
            int id = pulled++;
            if (!id) return receive(gate);
            return number(id == 2 ? -1 : id);
        },
        [&](task_completion<int> item) {
            seen.push_back(item.index);
            EXPECT_LE(pulled, static_cast<int>(seen.size()) + 1);
            EXPECT_FALSE(item.stopped());
            if (item.index == 2) {
                EXPECT_FALSE(item.value);
                EXPECT_TRUE(item.error);
            } else {
                EXPECT_EQ(item.value, item.index == 0 ? 42 : static_cast<int>(item.index));
            }
            if (item.index == 3) EXPECT_TRUE(gate.try_send(42));
            return true;
        });
    EXPECT_TRUE(remaining.empty());
    EXPECT_EQ(seen, (std::vector<std::size_t>{1, 2, 3, 0}));
}

TEST(ForgeRecipeUnordered, ConsumerExitReturnsPendingErrorsAndStopsBlockedWork) {
    forge::bounded_channel<int> gate{0};
    int pulled = 0;
    int visits = 0;
    auto remaining = run_bounded_unordered<int>(
        5,
        [&]() -> std::optional<forge::task<int>> {
            if (++pulled == 1) return receive(gate);
            if (pulled == 2) return number(7);
            return number(pulled == 4 ? 9 : -1);
        },
        [&](task_completion<int> item) {
            EXPECT_EQ(item.value, 7);
            ++visits;
            return false;
        });
    EXPECT_EQ(visits, 1);
    EXPECT_EQ(pulled, 5);
    ASSERT_EQ(remaining.size(), 4u);
    EXPECT_TRUE(remaining[0].error);
    EXPECT_EQ(remaining[1].index, 3u);
    EXPECT_EQ(remaining[1].value, 9);
    EXPECT_TRUE(remaining[2].error);
    EXPECT_TRUE(remaining[3].stopped());
    EXPECT_EQ(remaining[3].index, 0u);
    EXPECT_FALSE(gate.try_send(123));
}

TEST(ForgeRecipeUnordered, RejectsZeroAndHandlesEmptyOrStoppedInput) {
    int pulls = 0;
    auto next = [&]() -> std::optional<forge::task<int>> {
        ++pulls;
        return std::nullopt;
    };
    auto sink = [](task_completion<int>) { return false; };
    EXPECT_THROW((void)run_bounded_unordered<int>(0, next, sink), std::invalid_argument);
    EXPECT_EQ(pulls, 0);
    EXPECT_TRUE(run_bounded_unordered<int>(2, next, sink).empty());
    EXPECT_EQ(pulls, 1);

    forge::bounded_channel<int> closed{0};
    closed.close();
    int stops = 0;
    auto once = [n = 1, &closed]() mutable -> std::optional<forge::task<int>> {
        if (!n--) return std::nullopt;
        return receive(closed);
    };
    auto rest = run_bounded_unordered<int>(1, std::move(once), [&](task_completion<int> item) {
        if (item.stopped()) ++stops;
        return true;
    });
    EXPECT_EQ(stops, 1);
    EXPECT_TRUE(rest.empty());
}

TEST(ForgeRecipeUnordered, CallbackExceptionsStopAndJoinAlreadyStartedWork) {
    for (bool fail_input : {true, false}) {
        forge::bounded_channel<int> gate{0};
        auto next = [&, n = 0]() mutable -> std::optional<forge::task<int>> {
            if (n++ == 0) return receive(gate);
            if (fail_input) throw std::runtime_error{"next"};
            return number(1);
        };
        auto sink = [](task_completion<int>) -> bool { throw std::runtime_error{"sink"}; };
        EXPECT_THROW((void)run_bounded_unordered<int>(2, std::move(next), sink), std::runtime_error);
        EXPECT_FALSE(gate.try_send(42));
    }
}

auto compute(forge::static_thread_pool& pool, int n) -> forge::task<std::unique_ptr<int>> {
    co_await std::execution::schedule(pool.get_scheduler());
    co_return std::make_unique<int>(n);
}

TEST(ForgeRecipeUnordered, MultipleWorkersReturnMoveOnlyValuesToTheCallingThread) {
    forge::static_thread_pool pool{3};
    const auto caller = std::this_thread::get_id();
    std::vector<int> values;
    int issued = 0;
    auto remaining = run_bounded_unordered<std::unique_ptr<int>>(
        4,
        [&]() -> std::optional<forge::task<std::unique_ptr<int>>> {
            if (issued == 256) return std::nullopt;
            return compute(pool, issued++);
        },
        [&](task_completion<std::unique_ptr<int>> item) {
            EXPECT_EQ(caller, std::this_thread::get_id());
            EXPECT_LE(issued, static_cast<int>(values.size()) + 4);
            if (item.value) values.push_back(**item.value);
            return true;
        });
    EXPECT_TRUE(remaining.empty());
    std::sort(values.begin(), values.end());
    ASSERT_EQ(values.size(), 256u);
    for (int i = 0; i < 256; ++i) EXPECT_EQ(values[i], i);
}

} // namespace
