#include <execution>
#include <forge/channel.hpp>
#include <forge/task.hpp>
#include <gtest/gtest.h>

#include <exception>
#include <memory>
#include <stop_token>
#include <utility>

namespace {

namespace ex = std::execution;

enum class path { value, error, closed, cancelled };
enum class completion { none, value, error, stopped };
struct pipeline_error {};
struct cleanup_error {};

struct pipeline {
    ex::run_loop loop;
    ex::simple_counting_scope children;
    std::inplace_stop_source stop;
    forge::bounded_channel<int> input{forge::bounded_channel_options{.capacity = 1}};
    int processed = 0;
    int joins = 0;
    int completions = 0;
    int processed_at_completion = 0;
    int joins_at_completion = 0;
    int cleanup_starts = 0;
    int cleanup_finishes = 0;
    int cleanup_at_completion = 0;
    std::exception_ptr cleanup_failure;
    bool resumed_after_stop = false;
    completion terminal = completion::none;
    std::unique_ptr<int> value;
    std::exception_ptr error;
};

using result = std::unique_ptr<int>;

forge::task<result> produce(pipeline& state, path how) {
    auto scheduler = state.loop.get_scheduler();
    // The loop only runs after both the future and the join have started.
    co_await ex::schedule(scheduler);
    const int item = co_await state.input.async_recv();
    auto token = state.children.get_token();
    if (how == path::cancelled) {
        // This runs while the next receive is pending, ahead of the child.
        ex::spawn(ex::schedule(scheduler) | ex::then([&state]() noexcept {
            state.stop.request_stop();
        }), token);
    }
    ex::spawn(ex::schedule(scheduler) | ex::then([&state, item]() noexcept {
        state.processed += item;
    }), token);

    if (how == path::error) throw pipeline_error{};
    if (how == path::closed || how == path::cancelled) {
        (void)co_await state.input.async_recv();
        state.resumed_after_stop = true;
    }
    co_return std::make_unique<int>(42);
}

struct observer {
    using receiver_concept = ex::receiver_tag;
    pipeline* state;

    auto get_env() const noexcept {
        return ex::env{
            ex::prop{ex::get_start_scheduler, state->loop.get_scheduler()},
            ex::prop{std::get_stop_token, state->stop.get_token()}};
    }

    void finish(completion kind) const noexcept {
        // Sample here, before run() could drain any remaining queued work.
        ++state->completions;
        state->processed_at_completion = state->processed;
        state->joins_at_completion = state->joins;
        state->cleanup_at_completion = state->cleanup_finishes;
        state->terminal = kind;
        state->loop.finish();
    }

    void set_value(result value) && noexcept {
        state->value = std::move(value);
        finish(completion::value);
    }

    void set_error(std::exception_ptr error) && noexcept {
        state->error = std::move(error);
        finish(completion::error);
    }

    void set_stopped() && noexcept { finish(completion::stopped); }
};

template<bool Cleanup = false>
void check_drain(path how, completion expected, bool fail_cleanup = false) {
    pipeline state;
    ASSERT_TRUE(state.input.try_send(7));
    if (how == path::closed) state.input.close();

    auto future = ex::spawn_future(produce(state, how), state.children.get_token());
    auto joined = state.children.join() | ex::then([&state]() noexcept {
        ++state.joins;
    });
    auto tail = [&] {
        if constexpr (Cleanup) {
            return std::move(joined) | ex::let_value([&] {
                ++state.cleanup_starts;
                EXPECT_EQ(state.processed, 7);
                EXPECT_EQ(state.completions, 0);
                return ex::schedule(state.loop.get_scheduler())
                    | ex::then([&] {
                        ++state.cleanup_finishes;
                        if (fail_cleanup) throw cleanup_error{};
                    })
                    | ex::upon_error([&](std::exception_ptr e) noexcept {
                        // Preserve the producer's completion independently.
                        state.cleanup_failure = std::move(e);
                    });
            });
        } else {
            return std::move(joined);
        }
    }();
    auto op = ex::connect(
        ex::when_all(std::move(future), ex::unstoppable(std::move(tail))), observer{&state});
    ex::start(op);
    EXPECT_EQ(state.completions, 0);
    state.loop.run();

    EXPECT_EQ(state.completions, 1);
    EXPECT_EQ(state.joins, 1);
    EXPECT_EQ(state.joins_at_completion, 1);
    EXPECT_EQ(state.processed_at_completion, 7);
    EXPECT_EQ(state.cleanup_starts, Cleanup ? 1 : 0);
    EXPECT_EQ(state.cleanup_finishes, Cleanup ? 1 : 0);
    EXPECT_EQ(state.cleanup_at_completion, Cleanup ? 1 : 0);
    if (fail_cleanup) {
        ASSERT_TRUE(state.cleanup_failure);
        EXPECT_THROW(std::rethrow_exception(state.cleanup_failure), cleanup_error);
    } else {
        EXPECT_FALSE(state.cleanup_failure);
    }
    EXPECT_EQ(state.terminal, expected);
    EXPECT_EQ(state.stop.stop_requested(), how == path::cancelled);
    EXPECT_FALSE(state.resumed_after_stop);
    EXPECT_FALSE(state.children.get_token().try_associate());
    if (expected == completion::value) {
        ASSERT_TRUE(state.value);
        EXPECT_EQ(*state.value, 42);
    } else {
        EXPECT_FALSE(state.value);
    }
    if (expected == completion::error) {
        ASSERT_TRUE(state.error);
        EXPECT_THROW(std::rethrow_exception(state.error), pipeline_error);
    } else {
        EXPECT_FALSE(state.error);
    }
}

TEST(ForgeAsyncDrain, DeliversMoveOnlyValueAfterChild) {
    check_drain(path::value, completion::value);
}

TEST(ForgeAsyncDrain, PreservesProducerExceptionAfterChild) {
    check_drain(path::error, completion::error);
}

TEST(ForgeAsyncDrain, DrainsOnClosedInput) {
    check_drain(path::closed, completion::stopped);
}

TEST(ForgeAsyncDrain, DrainsOnExternalStopWhileReceiveIsPending) {
    check_drain(path::cancelled, completion::stopped);
}

TEST(ForgeAsyncDrain, WaitsForExplicitCleanupAndKeepsBothOutcomes) {
    for (bool fail : {false, true}) {
        SCOPED_TRACE(fail);
        check_drain<true>(path::value, completion::value, fail);
        check_drain<true>(path::error, completion::error, fail);
        check_drain<true>(path::closed, completion::stopped, fail);
        check_drain<true>(path::cancelled, completion::stopped, fail);
    }
}

} // namespace
