#include <forge/execution_extensions.hpp>
#include <gtest/gtest.h>
#include <forge/channel.hpp>
#include <forge/resource_context.hpp>
#include <forge/start_detached.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/timer_context.hpp>
#include "forge_counting_resource.hpp"
#include <execution>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <tuple>

namespace {

using namespace std::chrono_literals;

struct stop_probe {
    bool possible = false;
    bool requested = false;
};

struct stop_probe_sender {
    using sender_concept = std::execution::sender_tag;

    std::shared_ptr<stop_probe> probe;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t()> {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        R rcvr;
        std::shared_ptr<stop_probe> probe;

        op(R r, std::shared_ptr<stop_probe> p)
            : rcvr(std::move(r)), probe(std::move(p)) {}
        op(op&&) = delete;
        op& operator=(op&&) = delete;
        op(const op&) = delete;
        op& operator=(const op&) = delete;

        void start() & noexcept {
            auto token = std::get_stop_token(std::execution::get_env(rcvr));
            probe->possible = token.stop_possible();
            probe->requested = token.stop_requested();
            std::execution::set_value(std::move(rcvr));
        }
    };

    template<class R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{std::move(rcvr), std::move(probe)};
    }
};

struct resource_timer_state {
    std::mutex mtx;
    std::condition_variable cv;
    bool value = false;
    bool stopped = false;
};

struct resource_timer_receiver {
    using receiver_concept = std::execution::receiver_tag;

    resource_timer_state* state;

    void set_value() && noexcept {
        {
            std::lock_guard lk{state->mtx};
            state->value = true;
        }
        state->cv.notify_all();
    }

    void set_error(std::exception_ptr) && noexcept {
        std::terminate();
    }

    void set_stopped() && noexcept {
        {
            std::lock_guard lk{state->mtx};
            state->stopped = true;
        }
        state->cv.notify_all();
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }
};

} // namespace

static_assert(std::execution::scheduler<forge::resource_context::scheduler>);

TEST(ResourceContextTest, SchedulerWorkRuns) {
    forge::resource_context ctx{1};

    auto result = forge::sync_wait(
        std::execution::schedule(ctx.get_scheduler())
        | std::execution::then([] { return 42; }));

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(ResourceContextTest, OptionsConstructorUsesCustomMemoryResourceForRuntimeQueue) {
    forge_test::counting_resource resource;

    {
        forge::resource_context ctx{forge::resource_context_options{
            .thread_count = 1,
            .queue_capacity = std::nullopt,
            .memory = &resource,
        }};
        auto scheduler = ctx.get_scheduler();

        std::mutex mtx;
        std::condition_variable cv;
        bool first_started = false;
        bool release_first = false;
        std::atomic<int> completed{0};

        ASSERT_TRUE(ctx.spawn(
            std::execution::schedule(scheduler)
            | std::execution::then([&] noexcept {
                {
                    std::lock_guard lk{mtx};
                    first_started = true;
                }
                cv.notify_all();
                std::unique_lock lk{mtx};
                cv.wait(lk, [&] { return release_first; });
            })));

        {
            std::unique_lock lk{mtx};
            ASSERT_TRUE(cv.wait_for(lk, 2s, [&] { return first_started; }));
        }

        for (int i = 0; i < 8; ++i) {
            ASSERT_TRUE(ctx.spawn(
                std::execution::schedule(scheduler)
                | std::execution::then([&] noexcept {
                    completed.fetch_add(1, std::memory_order_relaxed);
                })));
        }

        EXPECT_GT(resource.allocations(), 0u);

        {
            std::lock_guard lk{mtx};
            release_first = true;
        }
        cv.notify_all();
        ctx.wait();

        EXPECT_EQ(completed.load(std::memory_order_relaxed), 8);
    }

    EXPECT_EQ(resource.allocations(), resource.deallocations());
}

TEST(ResourceContextTest, CallbackConstructionFailureReleasesPoolStorage) {
    struct move_error {};
    struct callback {
        callback() = default;
        callback(callback&&) { throw move_error{}; }
        void operator()() noexcept {}
    };

    forge_test::counting_resource resource;
    EXPECT_THROW((void)forge::__pool_detail::__task::make(callback{}, &resource), move_error);
    EXPECT_EQ(resource.allocations(), 1u);
    EXPECT_EQ(resource.outstanding(), 0u);
}

TEST(ResourceContextTest, TimerReceiverAllocationFailureLeavesNoOutstandingStorage) {
    forge_test::fail_next_resource resource;
    {
        forge::timer_context ctx{forge::timer_context_options{.memory = &resource}};
        resource_timer_state state;
        const auto live = resource.outstanding();
        resource.fail_next_allocation();
        EXPECT_THROW((void)std::execution::connect(
            ctx.schedule_after(1h), resource_timer_receiver{&state}), std::bad_alloc);
        EXPECT_EQ(resource.outstanding(), live);
    }
    EXPECT_EQ(resource.outstanding(), 0u);
}

TEST(ResourceContextTest, OptionsConstructorForwardsResourceToAsyncScope) {
    forge_test::counting_resource resource;

    {
        forge::resource_context ctx{forge::resource_context_options{
            .thread_count = 1,
            .queue_capacity = std::nullopt,
            .memory = &resource,
        }};
        auto before_spawn = resource.allocations();

        ASSERT_TRUE(ctx.spawn(std::execution::just()));
        ctx.wait();

        EXPECT_GT(resource.allocations(), before_spawn);
    }

    EXPECT_EQ(resource.allocations(), resource.deallocations());
}

TEST(ResourceContextTest, TimerWorkRuns) {
    forge::resource_context ctx{1};

    auto result = forge::sync_wait(ctx.schedule_after(0ms));

    EXPECT_TRUE(result.has_value());
}

TEST(ResourceContextTest, SpawnedScopeWorkIsWaited) {
    forge::resource_context ctx{1};
    std::atomic<bool> completed{false};

    ASSERT_TRUE(ctx.spawn(
        std::execution::schedule(ctx.get_scheduler())
        | std::execution::then([&] noexcept {
            completed.store(true, std::memory_order_release);
        })));

    ctx.wait();

    EXPECT_TRUE(completed.load(std::memory_order_acquire));
}

TEST(ResourceContextTest, ShutdownRejectsNewSpawn) {
    forge::resource_context ctx{1};
    ctx.shutdown();

    EXPECT_FALSE(ctx.spawn(std::execution::just()));
}

TEST(ResourceContextTest, RequestStopIsVisibleToSpawnedWork) {
    forge::resource_context ctx{1};
    auto first = std::make_shared<stop_probe>();
    auto second = std::make_shared<stop_probe>();

    ASSERT_TRUE(ctx.spawn(stop_probe_sender{first}));
    ctx.request_stop();
    ASSERT_TRUE(ctx.spawn(stop_probe_sender{second}));
    ctx.wait();

    EXPECT_TRUE(first->possible);
    EXPECT_FALSE(first->requested);
    EXPECT_TRUE(second->possible);
    EXPECT_TRUE(second->requested);
}

TEST(ResourceContextTest, RequestStopCancelsPendingRuntimeTimer) {
    forge::resource_context ctx{1};
    resource_timer_state state;
    auto op = std::execution::connect(
        ctx.schedule_after(1h),
        resource_timer_receiver{&state});
    std::execution::start(op);

    ctx.request_stop();

    std::unique_lock lk{state.mtx};
    ASSERT_TRUE(state.cv.wait_for(
        lk, 2s, [&] { return state.value || state.stopped; }));
    EXPECT_FALSE(state.value);
    EXPECT_TRUE(state.stopped);
}

TEST(ResourceContextTest, TimerCallbackCanSpawnCpuWork) {
    forge::resource_context ctx{1};
    std::atomic<bool> completed{false};

    forge::start_detached(
        ctx.schedule_after(0ms)
        | std::execution::then([&] noexcept {
            (void)ctx.spawn(
                std::execution::schedule(ctx.get_scheduler())
                | std::execution::then([&] noexcept {
                    completed.store(true, std::memory_order_release);
                }));
        }));

    ctx.wait();

    EXPECT_TRUE(completed.load(std::memory_order_acquire));
}

TEST(ResourceContextTest, DestructorWaitsForScopedWork) {
    std::atomic<bool> completed{false};
    std::mutex mtx;
    std::condition_variable cv;
    bool started = false;
    bool release = false;
    bool before_context_destructor = false;
    bool destructor_returned = false;
    std::atomic<bool> spawned{false};

    struct destructor_probe {
        std::mutex* mtx;
        std::condition_variable* cv;
        bool* flag;

        ~destructor_probe() {
            std::lock_guard lk{*mtx};
            *flag = true;
            cv->notify_all();
        }
    };

    std::thread owner{[&] {
        {
            forge::resource_context ctx{1};
            destructor_probe probe{&mtx, &cv, &before_context_destructor};
            spawned.store(ctx.spawn(
                std::execution::schedule(ctx.get_scheduler())
                | std::execution::then([&] noexcept {
                    std::unique_lock lk{mtx};
                    started = true;
                    cv.notify_all();
                    cv.wait(lk, [&] { return release; });
                    completed.store(true, std::memory_order_release);
                })),
                std::memory_order_release);
        }
        std::lock_guard lk{mtx};
        destructor_returned = true;
        cv.notify_all();
    }};

    struct owner_thread_guard {
        std::thread* owner;
        std::mutex* mtx;
        std::condition_variable* cv;
        bool* release;

        ~owner_thread_guard() {
            if (owner != nullptr && owner->joinable()) {
                {
                    std::lock_guard lk{*mtx};
                    *release = true;
                }
                cv->notify_all();
                owner->join();
            }
        }
    };
    [[maybe_unused]] owner_thread_guard owner_guard{&owner, &mtx, &cv, &release};

    {
        std::unique_lock lk{mtx};
        ASSERT_TRUE(cv.wait_for(
            lk,
            std::chrono::seconds{2},
            [&] { return started && before_context_destructor; }));
        EXPECT_TRUE(spawned.load(std::memory_order_acquire));
        EXPECT_FALSE(cv.wait_for(
            lk,
            std::chrono::milliseconds{50},
            [&] { return destructor_returned; }));
        release = true;
        cv.notify_all();
    }

    owner.join();
    EXPECT_TRUE(spawned.load(std::memory_order_acquire));
    EXPECT_TRUE(completed.load(std::memory_order_acquire));
}

TEST(ResourceContextTest, FakeCommandLoopExitsWhenCommandChannelCloses) {
    forge::resource_context ctx{1};
    forge::bounded_channel<int> commands{2};
    forge::bounded_channel<int> events{2};

    ASSERT_TRUE(ctx.spawn(
        std::execution::schedule(ctx.get_scheduler())
        | std::execution::then([&] noexcept {
            while (true) {
                auto command = forge::sync_wait(commands.async_recv());
                if (!command) {
                    break;
                }
                (void)forge::sync_wait(
                    events.async_send(std::get<0>(*command) + 1));
            }
        })));

    ASSERT_TRUE(forge::sync_wait(commands.async_send(41)).has_value());
    auto event = forge::sync_wait(events.async_recv());
    ASSERT_TRUE(event.has_value());
    EXPECT_EQ(std::get<0>(*event), 42);

    commands.close();
    ctx.wait();
}
