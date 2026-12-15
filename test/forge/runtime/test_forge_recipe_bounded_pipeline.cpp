#include <forge/recipes/execution/bounded_pipeline.hpp>
#include <forge/start_detached.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/strand.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <execution>
#include <memory>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using forge::recipes::bounded_pipeline;

TEST(ForgeRecipeBoundedPipeline, PreservesOrderAndMovesValuesWithOneWorker) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    std::vector<int> values;
    auto pipeline = bounded_pipeline(
        serial, 1,
        [i = 0]() mutable -> std::optional<std::unique_ptr<int>> {
            if (i == 6) return std::nullopt;
            return std::make_unique<int>(i++);
        },
        [&](std::unique_ptr<int> value) { values.push_back(*value); });

    auto result = std::this_thread::sync_wait(std::move(pipeline));
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 6u);
    EXPECT_EQ(values, (std::vector<int>{0, 1, 2, 3, 4, 5}));
}

TEST(ForgeRecipeBoundedPipeline, RunsEachSinkOnTheSuppliedStrand) {
    forge::static_thread_pool pool{2};
    std::atomic<int> markers{0};
    forge::strand serial{pool.get_scheduler()};
    auto result = std::this_thread::sync_wait(bounded_pipeline(
        serial, 0,
        [i = 0]() mutable -> std::optional<int> {
            if (i == 3) return std::nullopt;
            return i++;
        },
        [&](int) {
            const int before = markers.load();
            forge::start_detached(
                std::execution::schedule(serial.get_scheduler())
                | std::execution::then([&markers] noexcept { ++markers; }));
            // Only a wait inside this strand's own turn returns without
            // draining the marker. A spare worker can drain it otherwise.
            serial.wait();
            EXPECT_EQ(markers.load(), before);
        }));

    serial.wait();
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 3u);
    EXPECT_EQ(markers.load(), 3);
}

TEST(ForgeRecipeBoundedPipeline, EmptyRendezvousCompletesWithoutCallingSink) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    auto result = std::this_thread::sync_wait(bounded_pipeline(
        serial, 0, [] { return std::optional<int>{}; },
        [](int) { ADD_FAILURE(); }));
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 0u);
}

struct pipeline_error {};

TEST(ForgeRecipeBoundedPipeline, FailingSinkCancelsBackpressuredProducer) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    auto pipeline = bounded_pipeline(
        serial, 1, [] { return std::optional{1}; },
        [](int) { throw pipeline_error{}; });
    EXPECT_THROW((void)std::this_thread::sync_wait(std::move(pipeline)), pipeline_error);
}

TEST(ForgeRecipeBoundedPipeline, FailingProducerCancelsReceive) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    auto pipeline = bounded_pipeline(
        serial, 1, []() -> std::optional<int> { throw pipeline_error{}; },
        [](int) { ADD_FAILURE(); });
    EXPECT_THROW((void)std::this_thread::sync_wait(std::move(pipeline)), pipeline_error);
}

TEST(ForgeRecipeBoundedPipeline, ClosedStrandStopsBothTasks) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    serial.shutdown();
    auto result = std::this_thread::sync_wait(bounded_pipeline(
        serial, 0, [] { return std::optional{1}; },
        [](int) { ADD_FAILURE(); }));
    EXPECT_FALSE(result);
}

} // namespace
