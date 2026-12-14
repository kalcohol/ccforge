#include <forge/recipes/execution/async_drain.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/task.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <execution>
#include <memory>
#include <tuple>

namespace {

namespace ex = std::execution;
using forge::recipes::run_with_async_drain;

struct producer_error {};
enum class outcome { value, error, stopped };

auto dispatch(ex::simple_counting_scope::token token,
              forge::static_thread_pool::scheduler worker,
              std::atomic<int>& finished, outcome how)
    -> forge::task<std::unique_ptr<int>> {
    co_await ex::schedule(worker);
    ex::spawn(ex::schedule(worker) | ex::then([&finished]() noexcept {
        ++finished;
    }), token);
    // The only worker is still running this producer. The child runs later.
    if (how == outcome::error) throw producer_error{};
    if (how == outcome::stopped) {
        forge::bounded_channel<int> input{1};
        input.close();
        (void)co_await input.async_recv();
    }
    co_return std::make_unique<int>(42);
}

TEST(ForgeRecipeAsyncDrain, PreservesEachOutcomeAfterChildCompletion) {
    std::atomic<int> finished{};
    forge::static_thread_pool pool{1};
    auto run = [&](outcome how) {
        return run_with_async_drain([&](auto token) {
            return dispatch(token, pool.get_scheduler(), finished, how);
        });
    };

    auto result = run(outcome::value);
    ASSERT_TRUE(result);
    ASSERT_TRUE(std::get<0>(*result));
    EXPECT_EQ(*std::get<0>(*result), 42);
    EXPECT_EQ(finished.load(), 1);
    EXPECT_THROW((void)run(outcome::error), producer_error);
    EXPECT_EQ(finished.load(), 2);
    EXPECT_FALSE(run(outcome::stopped));
    EXPECT_EQ(finished.load(), 3);
}

TEST(ForgeRecipeAsyncDrain, DrainsWorkSubmittedBeforeSetupThrows) {
    std::atomic<bool> finished{};
    forge::static_thread_pool pool{1};
    auto setup = [&](const auto& token) -> decltype(ex::just()) {
        ex::spawn(ex::schedule(pool.get_scheduler()) | ex::then([&]() noexcept {
            [[maybe_unused]] auto copy = token;
            finished = true;
        }), token);
        throw producer_error{};
    };

    EXPECT_THROW((void)run_with_async_drain(setup), producer_error);
    EXPECT_TRUE(finished.load());
}

} // namespace
