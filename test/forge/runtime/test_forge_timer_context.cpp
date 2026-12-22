#include <forge/execution_extensions.hpp>
#include <gtest/gtest.h>
#include <forge/async_scope.hpp>
#include <forge/timer_context.hpp>
#include "forge_counting_resource.hpp"
#include "operation_destroy.hpp"
#include "../../stop_completion_probe.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <execution>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <semaphore>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

struct timer_state {
    std::mutex mtx;
    std::condition_variable cv;
    bool value = false;
    bool stopped = false;
    bool error = false;

    bool done() const noexcept {
        return value || stopped || error;
    }
};

struct timer_receiver {
    using receiver_concept = std::execution::receiver_tag;

    timer_state* state;

    void set_value() && noexcept {
        {
            std::lock_guard lk{state->mtx};
            state->value = true;
            state->cv.notify_all();
        }
    }

    void set_error(std::exception_ptr) && noexcept {
        {
            std::lock_guard lk{state->mtx};
            state->error = true;
            state->cv.notify_all();
        }
    }

    void set_stopped() && noexcept {
        {
            std::lock_guard lk{state->mtx};
            state->stopped = true;
            state->cv.notify_all();
        }
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }
};

// Keep async_scope's start reference until the timer receiver has returned.
// The final operation teardown must then run on the thread calling spawn().
template<class S>
struct finish_before_start_returns {
    using sender_concept = std::execution::sender_tag;
    S sender;
    template<class Self, class... Envs>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures_of_t<S, Envs...> { return {}; }
    template<class R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;
        struct receiver {
            using receiver_concept = std::execution::receiver_tag;
            R downstream;
            std::binary_semaphore* finished;
            void set_value() && noexcept {
                auto* signal = finished;
                std::execution::set_value(std::move(downstream));
                signal->release();
            }
            void set_stopped() && noexcept {
                auto* signal = finished;
                std::execution::set_stopped(std::move(downstream));
                signal->release();
            }
            auto get_env() const noexcept {
                return std::execution::get_env(downstream);
            }
        };
        std::binary_semaphore finished{0};
        std::execution::connect_result_t<S, receiver> inner;
        op(S s, R r)
            : inner(std::execution::connect(std::move(s), receiver{std::move(r), &finished})) {}
        void start() & noexcept {
            std::execution::start(inner);
            finished.acquire();
        }
    };
    template<class R> auto connect(R r) && -> op<R> {
        return op<R>{std::move(sender), std::move(r)};
    }
};

struct pre_stopped_timer_receiver : timer_receiver {
    std::inplace_stop_source* source;

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(
                std::get_stop_token_t{}, source->get_token())};
    }
};

struct stopped_timer_receiver : timer_receiver {
    std::inplace_stop_source* source;

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(
                std::get_stop_token_t{}, source->get_token())};
    }
};

struct noncopyable_timer_env {
    std::inplace_stop_token token;
    explicit noncopyable_timer_env(std::inplace_stop_token t) : token(t) {}
    noncopyable_timer_env(const noncopyable_timer_env&) = delete;
    auto query(std::get_stop_token_t) const noexcept { return token; }
};

struct borrowed_timer_receiver : timer_receiver {
    const noncopyable_timer_env* env;
    auto get_env() const noexcept -> const noncopyable_timer_env& { return *env; }
};

TEST(TimerContextTest, NoncopyableBorrowedEnvironmentPreservesCancellation) {
    for (bool stop_before_start : {false, true}) {
        forge::timer_context timer;
        std::inplace_stop_source source;
        noncopyable_timer_env env{source.get_token()};
        timer_state state;
        auto receiver = borrowed_timer_receiver{{&state}, &env};
        auto op = std::execution::connect(timer.schedule_after(1h), std::move(receiver));
        if (stop_before_start) source.request_stop();
        std::execution::start(op);
        if (!stop_before_start) source.request_stop();
        timer.wait();
        EXPECT_TRUE(state.stopped);
        EXPECT_FALSE(state.value);
        EXPECT_FALSE(state.error);
    }
}

struct self_destroying_timer_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::inplace_stop_source* source = nullptr;
    forge_test::destroy_context_base* context = nullptr;

    void set_value() && noexcept { context->destroy(); }
    void set_error(std::exception_ptr) && noexcept { context->destroy(); }
    void set_stopped() && noexcept { context->destroy(); }

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(
                std::get_stop_token_t{}, source->get_token())};
    }
};

bool wait_done(timer_state& state) {
    std::unique_lock lk{state.mtx};
    return state.cv.wait_for(lk, 2s, [&] { return state.done(); });
}

bool wait_done_for(timer_state& state, std::chrono::milliseconds duration) {
    std::unique_lock lk{state.mtx};
    return state.cv.wait_for(lk, duration, [&] { return state.done(); });
}

} // namespace

TEST(TimerContextTest, AbandonRacesConcurrentDelivery) {
    forge::timer_context ctx;

    // An immediately-due timer makes the worker delivery race the owning
    // destructor. Every interleaving must settle before the destructor
    // returns: either the item was discarded (no completion) or the
    // in-flight delivery was waited out, so the receiver state read below
    // can never change afterwards. Sanitizer lanes assert memory safety.
    for (int round = 0; round < 512; ++round) {
        timer_state state;
        {
            auto op = std::execution::connect(
                ctx.schedule_after(0ms),
                timer_receiver{&state});
            std::execution::start(op);
            // Sweep the destruction point across the delivery window.
            for (int spin = 0; spin < round % 37; ++spin) {
                std::this_thread::yield();
            }
        }
        const bool settled = [&] {
            std::lock_guard lk{state.mtx};
            return state.value;
        }();
        std::this_thread::yield();
        std::lock_guard lk{state.mtx};
        EXPECT_EQ(state.value, settled);
        EXPECT_FALSE(state.stopped);
        EXPECT_FALSE(state.error);
    }
}

TEST(TimerContextTest, ScheduleAfterZeroCompletes) {
    forge::timer_context ctx;

    auto result = forge::sync_wait(ctx.schedule_after(0ms));

    EXPECT_TRUE(result.has_value());
}

TEST(TimerContextTest, CustomMemoryResourceControlsTimerStorage) {
    forge_test::counting_resource resource;

    {
        forge::timer_context ctx{
            forge::timer_context_options{.memory = &resource}};

        auto result = forge::sync_wait(ctx.schedule_after(0ms));

        EXPECT_TRUE(result.has_value());
        EXPECT_GT(resource.allocations(), 0u);
        ctx.shutdown();
        ctx.wait();
    }

    EXPECT_EQ(resource.allocations(), resource.deallocations());
}

TEST(TimerContextTest, AllocationFailureCompletesStopped) {
    forge_test::fail_next_resource resource;
    forge::timer_context ctx{
        forge::timer_context_options{.memory = &resource}};
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_after(1h),
        timer_receiver{&state});
    using sender_t = decltype(ctx.schedule_after(1h));
    using signatures_t = std::execution::completion_signatures_of_t<
        sender_t,
        forge::empty_env>;
    static_assert(std::same_as<
        signatures_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(),
            std::execution::set_stopped_t()>>);

    resource.fail_next_allocation();
    std::execution::start(op);

    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
    EXPECT_FALSE(state.error);
    ctx.shutdown();
    ctx.wait();
}

TEST(TimerContextTest, LargeReceiverUsesConnectionStorage) {
    struct large_receiver : timer_receiver {
        std::array<std::byte, 256> padding{};

        void set_value() && noexcept {
            EXPECT_EQ(padding.back(), std::byte{42});
            std::move(static_cast<timer_receiver&>(*this)).set_value();
        }
    };

    forge_test::counting_resource resource;
    {
        forge::timer_context ctx{forge::timer_context_options{.memory = &resource}};
        timer_state state;
        large_receiver receiver{{&state}};
        receiver.padding.back() = std::byte{42};
        const auto before = resource.allocations();
        auto op = std::execution::connect(ctx.schedule_after(0ms), std::move(receiver));
        EXPECT_GT(resource.allocations(), before);
        std::execution::start(op);
        ASSERT_TRUE(wait_done(state));
        ctx.wait();
        EXPECT_TRUE(state.value);
        EXPECT_FALSE(state.stopped);
    }
    EXPECT_EQ(resource.outstanding(), 0u);
}

TEST(TimerContextTest, WarmQueueAllocatesOnlyTheTimerItemAtStart) {
    forge_test::counting_resource resource;
    {
        forge::timer_context ctx{forge::timer_context_options{.memory = &resource}};
        // Grow the queue before measuring. One pending timer can then
        // reuse its capacity independently of the vector's growth policy.
        ASSERT_TRUE(forge::sync_wait(ctx.schedule_after(0ms)));
        ctx.wait();

        timer_state state;
        auto op = std::execution::connect(
            ctx.schedule_after(1h),
            timer_receiver{&state});
        const auto before = resource.allocations();
        std::execution::start(op);
        EXPECT_EQ(resource.allocations() - before, 1u);

        ctx.shutdown();
        ASSERT_TRUE(wait_done(state));
        EXPECT_FALSE(state.value);
        EXPECT_TRUE(state.stopped);
        ctx.wait();
    }
    EXPECT_EQ(resource.outstanding(), 0u);
}

TEST(TimerContextTest, ScheduleAfterDoesNotCompleteBeforeDeadline) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_after(100ms),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ASSERT_TRUE(wait_done(state));
    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
}

TEST(TimerContextTest, ScheduleAtSteadyClockDeadlineDoesNotCompleteEarly) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_at(std::chrono::steady_clock::now() + 100ms),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ASSERT_TRUE(wait_done(state));
    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
}

TEST(TimerContextTest, ScheduleAtSystemClockDeadlineDoesNotCompleteEarly) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_at(std::chrono::system_clock::now() + 100ms),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ASSERT_TRUE(wait_done(state));
    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
}

TEST(TimerContextTest, ScheduleAtPastSystemClockDeadlineCompletesPromptly) {
    forge::timer_context ctx;

    auto result = forge::sync_wait(
        ctx.schedule_at(std::chrono::system_clock::now() - 1h));

    EXPECT_TRUE(result.has_value());
}

TEST(TimerContextTest, ScheduleAfterSaturatesHugeDurations) {
    forge::timer_context ctx;
    timer_state state;
    using seconds = std::chrono::duration<long long>;
    auto op = std::execution::connect(
        ctx.schedule_after(seconds::max()),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ctx.shutdown();
    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(TimerContextTest, ScheduleAtSaturatesMaximumDeadline) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_at(std::chrono::steady_clock::time_point::max()),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ctx.shutdown();
    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

// A lazily started sender must wait its full delay from start(), not from
// composition: the gap between schedule_after() and start() exceeds the
// delay here, so a composition-anchored deadline would fire immediately.
TEST(TimerContextTest, ScheduleAfterAnchorsDelayAtStart) {
    forge::timer_context ctx;
    timer_state state;
    auto sender = ctx.schedule_after(60ms);
    std::this_thread::sleep_for(90ms);

    const auto started = std::chrono::steady_clock::now();
    auto op = std::execution::connect(
        std::move(sender),
        timer_receiver{&state});
    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ASSERT_TRUE(wait_done(state));
    EXPECT_GE(std::chrono::steady_clock::now() - started, 55ms);
    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
}

// A coarse-duration deadline converts through common_type inside a naive
// comparison; time_point<steady_clock, seconds>::max() used to overflow the
// tick multiplication and fire immediately instead of never.
TEST(TimerContextTest, ScheduleAtSaturatesCoarseDurationMaximumDeadline) {
    forge::timer_context ctx;
    timer_state state;
    using coarse_point = std::chrono::time_point<
        std::chrono::steady_clock,
        std::chrono::duration<long long>>;
    auto op = std::execution::connect(
        ctx.schedule_at(coarse_point::max()),
        timer_receiver{&state});

    std::execution::start(op);

    EXPECT_FALSE(wait_done_for(state, 10ms));
    ctx.shutdown();
    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(TimerContextTest, ScheduleAtCoarsePastDeadlineCompletesPromptly) {
    forge::timer_context ctx;

    const auto past = std::chrono::time_point_cast<
        std::chrono::duration<long long>>(
        std::chrono::system_clock::now() - 1h);
    auto result = forge::sync_wait(ctx.schedule_at(past));

    EXPECT_TRUE(result.has_value());
}

// Destroying a started-but-pending operation used to leave the queued item
// holding completion callables that would later fire into a destroyed
// receiver environment; the destructor now claims the completion and
// deregisters the item.
TEST(TimerContextTest, DestroyingPendingOperationDeregistersItem) {
    forge::timer_context ctx;
    timer_state state;
    bool destroyed = false;
    auto factory = [&] {
        return std::execution::connect(
            ctx.schedule_after(10s),
            timer_receiver{&state});
    };
    using op_t = decltype(factory());

    forge_test::operation_destroy_context<op_t> context{&destroyed};
    auto& op = context.emplace_from(factory);
    std::execution::start(op);
    context.reset();

    // The pending count is balanced by the deregistration, so wait()
    // returns instead of hanging on the abandoned 10s timer.
    ctx.wait();
    EXPECT_FALSE(state.done());

    // The context stays fully usable afterwards.
    auto result = forge::sync_wait(ctx.schedule_after(1ms));
    EXPECT_TRUE(result.has_value());
}

TEST(TimerContextTest, MultipleTimersCompleteInDeadlineOrder) {
    forge::timer_context ctx;
    std::mutex mtx;
    std::condition_variable cv;
    std::vector<int> order;

    struct order_receiver {
        using receiver_concept = std::execution::receiver_tag;

        std::mutex* mtx;
        std::condition_variable* cv;
        std::vector<int>* order;
        int value;

        void set_value() && noexcept {
            {
                std::lock_guard lk{*mtx};
                order->push_back(value);
            }
            cv->notify_all();
        }

        void set_error(std::exception_ptr) && noexcept {}
        void set_stopped() && noexcept {}
        auto get_env() const noexcept -> forge::empty_env { return {}; }
    };

    auto op1 = std::execution::connect(
        ctx.schedule_after(80ms),
        order_receiver{&mtx, &cv, &order, 3});
    auto op2 = std::execution::connect(
        ctx.schedule_after(10ms),
        order_receiver{&mtx, &cv, &order, 1});
    auto op3 = std::execution::connect(
        ctx.schedule_after(40ms),
        order_receiver{&mtx, &cv, &order, 2});

    std::execution::start(op1);
    std::execution::start(op2);
    std::execution::start(op3);

    {
        std::unique_lock lk{mtx};
        ASSERT_TRUE(cv.wait_for(lk, 2s, [&] { return order.size() == 3; }));
    }

    EXPECT_EQ(order, (std::vector<int>{1, 2, 3}));
}

TEST(TimerContextTest, ShutdownRejectsNewTimersWithStopped) {
    forge::timer_context ctx;
    ctx.shutdown();

    auto result = forge::sync_wait(ctx.schedule_after(0ms));

    EXPECT_FALSE(result.has_value());
}

TEST(TimerContextTest, ShutdownCompletesPendingTimersStopped) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_after(1h),
        timer_receiver{&state});

    std::execution::start(op);
    ctx.shutdown();

    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(TimerContextTest, PreStoppedReceiverCompletesStopped) {
    forge::timer_context ctx;
    timer_state state;
    std::inplace_stop_source source;
    source.request_stop();
    auto op = std::execution::connect(
        ctx.schedule_after(1h),
        pre_stopped_timer_receiver{{&state}, &source});

    std::execution::start(op);

    ASSERT_TRUE(wait_done(state));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(TimerContextTest, PreStoppedReceiverMayDestroyOperationInCallback) {
    forge::timer_context ctx;
    std::inplace_stop_source source;
    source.request_stop();

    using sender_t = decltype(ctx.schedule_after(1h));
    using receiver_t = self_destroying_timer_receiver;
    using op_t = decltype(std::execution::connect(
        std::declval<sender_t>(),
        std::declval<receiver_t>()));

    bool destroyed = false;
    forge_test::operation_destroy_context<op_t> context{&destroyed};

    auto& op = context.emplace_from([&] {
        return std::execution::connect(
            ctx.schedule_after(1h),
            self_destroying_timer_receiver{&source, &context});
    });
    std::execution::start(op);

    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(context.has_value);
}

TEST(TimerContextTest, EnqueuedStopAllowsReceiverToDestroyOperation) {
    forge::timer_context ctx;
    std::inplace_stop_source source;
    using sender_t = decltype(ctx.schedule_after(1h));
    using op_t = std::execution::connect_result_t<sender_t, self_destroying_timer_receiver>;
    bool destroyed = false;
    forge_test::operation_destroy_context<op_t> context{&destroyed};
    auto& op = context.emplace_from([&] {
        return std::execution::connect(ctx.schedule_after(1h),
            self_destroying_timer_receiver{&source, &context});
    });
    std::execution::start(op);
    source.request_stop();
    ctx.wait();
    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(context.has_value);
}

TEST(TimerContextTest, PreStoppedCompletionAllowsCrossThreadDestruction) {
    forge::timer_context ctx;
    timer_state state;
    std::inplace_stop_source source;
    source.request_stop();

    using sender_t = decltype(ctx.schedule_after(1h));
    using receiver_t = pre_stopped_timer_receiver;
    using op_t = decltype(std::execution::connect(
        std::declval<sender_t>(),
        std::declval<receiver_t>()));

    bool unused = false;
    auto owner = std::make_unique<
        forge_test::operation_destroy_context<op_t>>(&unused);
    auto& op = owner->emplace_from([&] {
        return std::execution::connect(
            ctx.schedule_after(1h),
            pre_stopped_timer_receiver{{&state}, &source});
    });
    std::execution::start(op);
    ASSERT_TRUE(wait_done(state));

    struct destruction_state {
        std::mutex mtx;
        std::condition_variable cv;
        bool returned = false;
    };
    auto destruction = std::make_shared<destruction_state>();
    std::thread destroyer(
        [owner = std::move(owner), destruction]() mutable {
            owner->reset();
            {
                std::lock_guard lk{destruction->mtx};
                destruction->returned = true;
            }
            destruction->cv.notify_all();
        });

    bool returned = false;
    {
        std::unique_lock lk{destruction->mtx};
        returned = destruction->cv.wait_for(
            lk, 2s, [&] { return destruction->returned; });
    }
    if (!returned) {
        destroyer.detach();
        FAIL() << "cross-thread timer operation destruction did not return";
        return;
    }
    destroyer.join();
}

TEST(TimerContextTest, StopAfterEnqueueCompletesStoppedBeforeDeadline) {
    forge::timer_context ctx;
    timer_state state;
    std::inplace_stop_source source;
    auto op = std::execution::connect(
        ctx.schedule_after(1h),
        stopped_timer_receiver{{&state}, &source});

    std::execution::start(op);
    source.request_stop();

    ASSERT_TRUE(wait_done_for(state, 100ms));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(TimerContextTest, RepeatedLongDeadlineStopsWakePromptly) {
    forge::timer_context ctx;

    for (int i = 0; i < 100; ++i) {
        timer_state state;
        std::inplace_stop_source source;
        auto op = std::execution::connect(
            ctx.schedule_after(1h),
            stopped_timer_receiver{{&state}, &source});

        std::execution::start(op);
        source.request_stop();

        ASSERT_TRUE(wait_done_for(state, 100ms));
        EXPECT_FALSE(state.value);
        EXPECT_TRUE(state.stopped);
    }
}

TEST(TimerContextTest, StopAndDeadlineRaceCompletesExactlyOnce) {
    forge::timer_context ctx;

    for (int i = 0; i < 40; ++i) {
        timer_state state;
        std::inplace_stop_source source;
        auto op = std::execution::connect(
            ctx.schedule_after(1ms),
            stopped_timer_receiver{{&state}, &source});

        std::execution::start(op);
        std::thread stopper([&] {
            std::this_thread::sleep_for(1ms);
            source.request_stop();
        });

        ASSERT_TRUE(wait_done(state));
        stopper.join();

        EXPECT_NE(state.value, state.stopped);
    }
}

TEST(TimerContextTest, WaitBlocksUntilDelayedTimerCompletes) {
    forge::timer_context ctx;
    timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_after(20ms),
        timer_receiver{&state});

    std::execution::start(op);
    ctx.wait();

    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
}

TEST(TimerContextTest, WaitObservesActiveCallbackCompletion) {
    forge::timer_context ctx;
    std::mutex mtx;
    std::condition_variable cv;
    bool callback_started = false;
    bool release_callback = false;
    bool callback_finished = false;
    bool wait_returned = false;

    struct blocking_receiver {
        using receiver_concept = std::execution::receiver_tag;

        std::mutex* mtx;
        std::condition_variable* cv;
        bool* callback_started;
        bool* release_callback;
        bool* callback_finished;

        void set_value() && noexcept {
            {
                std::lock_guard lk{*mtx};
                *callback_started = true;
            }
            cv->notify_all();

            std::unique_lock lk{*mtx};
            cv->wait(lk, [&] { return *release_callback; });
            *callback_finished = true;
            lk.unlock();
            cv->notify_all();
        }

        void set_error(std::exception_ptr) && noexcept {}
        void set_stopped() && noexcept {}
        auto get_env() const noexcept -> forge::empty_env { return {}; }
    };

    auto op = std::execution::connect(
        ctx.schedule_after(0ms),
        blocking_receiver{
            &mtx,
            &cv,
            &callback_started,
            &release_callback,
            &callback_finished});

    std::execution::start(op);

    {
        std::unique_lock lk{mtx};
        ASSERT_TRUE(cv.wait_for(lk, 2s, [&] { return callback_started; }));
    }

    std::thread waiter([&] {
        ctx.wait();
        {
            std::lock_guard lk{mtx};
            wait_returned = true;
        }
        cv.notify_all();
    });

    {
        std::unique_lock lk{mtx};
        EXPECT_FALSE(cv.wait_for(lk, 20ms, [&] { return wait_returned; }));
        release_callback = true;
    }
    cv.notify_all();

    waiter.join();

    EXPECT_TRUE(callback_finished);
    EXPECT_TRUE(wait_returned);
}

TEST(TimerContextTest, WaitIncludesReceiverCleanupAfterValueOrStopped) {
    for (bool stopped : {false, true}) {
        SCOPED_TRACE(stopped);
        forge::timer_context ctx;
        forge::async_scope scope;
        std::mutex mutex;
        std::condition_variable cv;
        bool cleanup_entered = false;
        bool release_cleanup = false;
        bool waiter_started = false;
        bool waiter_returned = false;
        auto owned = std::shared_ptr<void>{nullptr, [&](void*) noexcept {
            std::unique_lock lock{mutex};
            cleanup_entered = true;
            cv.notify_all();
            cv.wait(lock, [&] { return release_cleanup; });
            lock.unlock();
            ctx.wait();
        }};
        // spawn may own the last reference after a fast timer completion.
        // Run it independently so either cleanup thread can await our signal.
        std::thread starter{[&, owned = std::move(owned)]() mutable {
            scope.spawn(
                ctx.schedule_after(stopped ? 1h : 0h)
                | std::execution::then([owned = std::move(owned)] noexcept {}));
        }};
        if (stopped) ctx.request_stop();
        {
            std::unique_lock lock{mutex};
            cv.wait(lock, [&] { return cleanup_entered; });
        }
        std::thread waiter{[&] {
            {
                std::lock_guard lock{mutex};
                waiter_started = true;
                cv.notify_all();
            }
            scope.wait();
            ctx.wait();
            std::lock_guard lock{mutex};
            waiter_returned = true;
            cv.notify_all();
        }};
        {
            std::unique_lock lock{mutex};
            EXPECT_TRUE(cv.wait_for(lock, 2s, [&] {
                return cleanup_entered && waiter_started;
            }));
            EXPECT_FALSE(cv.wait_for(lock, 100ms, [&] { return waiter_returned; }));
            release_cleanup = true;
            cv.notify_all();
        }
        waiter.join();
        starter.join();
        EXPECT_TRUE(waiter_returned);
    }
}

TEST(TimerContextTest, FastCompletionCleansUpOnSpawnerBeforeSpawnReturns) {
    for (bool stopped : {false, true}) {
        forge::timer_context ctx;
        forge::async_scope scope;
        if (stopped) ctx.shutdown();
        std::binary_semaphore entered{0}, release{0};
        std::thread::id spawning_thread;
        auto owned = std::shared_ptr<void>{nullptr, [&](void*) noexcept {
            EXPECT_EQ(std::this_thread::get_id(), spawning_thread);
            entered.release();
            release.acquire();
            ctx.wait();
        }};
        std::atomic<bool> spawn_returned{false};
        std::thread starter{[&, owned = std::move(owned)]() mutable {
            spawning_thread = std::this_thread::get_id();
            scope.spawn(finish_before_start_returns{ctx.schedule_after(0ms)}
                | std::execution::then([owned = std::move(owned)] noexcept {}));
            spawn_returned.store(true, std::memory_order_release);
        }};
        entered.acquire();
        EXPECT_FALSE(spawn_returned.load(std::memory_order_acquire));
        release.release();
        starter.join();
        scope.wait();
        ctx.wait();
        EXPECT_TRUE(spawn_returned.load(std::memory_order_acquire));
    }
}

TEST(TimerContextTest, CompletionReleasesSourceBeforeRetainedOperation) {
    for (bool stopped : {false, true}) {
        forge::timer_context ctx;
        forge_test::stop_completion_probe probe;
        auto op = std::execution::connect(
            ctx.schedule_after(stopped ? 1h : 0h), probe.get_receiver());
        std::execution::start(op);
        if (stopped) ctx.shutdown();
        probe.wait();
        ctx.wait();
        EXPECT_FALSE(probe.source);
    }
}

TEST(TimerContextTest, DestroyingContextInsideTimerCallbackIsSafe) {
    auto ctx = std::make_unique<forge::timer_context>();
    timer_state state;

    struct deleting_receiver {
        using receiver_concept = std::execution::receiver_tag;

        std::unique_ptr<forge::timer_context>* context;
        timer_state* state;

        void set_value() && noexcept {
            context->reset();
            {
                std::lock_guard lk{state->mtx};
                state->value = true;
                state->cv.notify_all();
            }
        }

        void set_error(std::exception_ptr) && noexcept {
            {
                std::lock_guard lk{state->mtx};
                state->stopped = true;
                state->cv.notify_all();
            }
        }

        void set_stopped() && noexcept {
            {
                std::lock_guard lk{state->mtx};
                state->stopped = true;
                state->cv.notify_all();
            }
        }

        auto get_env() const noexcept -> forge::empty_env { return {}; }
    };

    auto op = std::execution::connect(
        ctx->schedule_after(0ms),
        deleting_receiver{&ctx, &state});

    std::execution::start(op);

    ASSERT_TRUE(wait_done(state));
    EXPECT_TRUE(state.value);
    EXPECT_FALSE(state.stopped);
    EXPECT_FALSE(ctx);
}
