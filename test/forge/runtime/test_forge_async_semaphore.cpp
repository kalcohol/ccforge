#include <forge/async_semaphore.hpp>
#include <forge/channel.hpp>

#include "operation_destroy.hpp"
#include <gtest/gtest.h>

#include <execution>
#include <memory>
#include <optional>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

namespace ex = std::execution;
using semaphore = forge::async_semaphore;
using permit = semaphore::permit;
static_assert(!std::is_copy_constructible_v<permit>);
static_assert(std::is_nothrow_move_constructible_v<permit>);
static_assert(std::is_nothrow_move_assignable_v<permit>);

struct outcome {
    int stopped{};
    int errors{};
    int values{};
    std::optional<permit> grant;
};

struct stop_env {
    std::inplace_stop_token token;
    auto query(std::get_stop_token_t) const noexcept { return token; }
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    outcome* result;
    std::inplace_stop_token token{};
    forge_test::destroy_context_base* dispose{};

    auto get_env() const noexcept { return stop_env{token}; }
    void set_value(permit p) && noexcept {
        ++result->values;
        result->grant.emplace(std::move(p));
        if (dispose) dispose->destroy();
    }
    void set_stopped() && noexcept {
        ++result->stopped;
        if (dispose) dispose->destroy();
    }
    void set_error(std::exception_ptr) && noexcept { ++result->errors; }
};

permit take(semaphore& budget, std::size_t amount) {
    return std::get<0>(*std::this_thread::sync_wait(budget.acquire(amount)));
}

TEST(AsyncSemaphore, RejectsInvalidWeightsBeforeEnqueue) {
    EXPECT_THROW((void)semaphore{0}, std::invalid_argument);
    semaphore budget{8};
    EXPECT_THROW((void)budget.acquire(0), std::invalid_argument);
    EXPECT_THROW((void)budget.acquire(9), std::invalid_argument);
    EXPECT_EQ(take(budget, 8).weight(), 8u);
}

TEST(AsyncSemaphore, OutOfOrderReportsHoldCapacityUntilConsumed) {
    struct report {
        int id;
        permit credit;
    };
    semaphore budget{2};
    forge::bounded_channel<report> results{2};
    auto first = take(budget, 1);
    auto second = take(budget, 1);
    outcome waiting;
    auto request = ex::connect(budget.acquire(1), receiver{&waiting});
    ex::start(request);
    ASSERT_TRUE(results.try_send(report{2, std::move(second)}));
    ASSERT_TRUE(results.try_send(report{1, std::move(first)}));
    EXPECT_FALSE(waiting.grant);
    auto item = results.try_recv();
    ASSERT_TRUE(item);
    EXPECT_EQ(item->id, 2);
    EXPECT_FALSE(waiting.grant);
    item.reset();
    ASSERT_TRUE(waiting.grant);
    EXPECT_EQ(waiting.values, 1);
    results.close();
    auto last = results.try_recv();
    ASSERT_TRUE(last);
    EXPECT_EQ(last->id, 1);
    last.reset();
    waiting.grant.reset();
    EXPECT_EQ(take(budget, 2).weight(), 2u);
}

TEST(AsyncSemaphore, LargeHeadCannotBeBypassedAndMovesReturnWeightOnce) {
    semaphore budget{5};
    auto first = take(budget, 3);
    auto second = take(budget, 1);
    outcome big, small;
    auto a = ex::connect(budget.acquire(4), receiver{&big});
    auto b = ex::connect(budget.acquire(1), receiver{&small});
    ex::start(a);
    ex::start(b);
    EXPECT_FALSE(small.grant);
    second = std::move(first);
    EXPECT_EQ(first.weight(), 0u);
    EXPECT_EQ(second.weight(), 3u);
    EXPECT_FALSE(big.grant);
    EXPECT_FALSE(small.grant);
    second.release();
    second.release();
    ASSERT_TRUE(big.grant);
    ASSERT_TRUE(small.grant);
    EXPECT_EQ(big.grant->weight(), 4u);
    EXPECT_EQ(small.grant->weight(), 1u);
    big.grant.reset();
    small.grant.reset();
    EXPECT_EQ(take(budget, 5).weight(), 5u);
}

TEST(AsyncSemaphore, StopBeforeStartAndRemovingTheHeadBothMakeProgress) {
    semaphore budget{5};
    auto held = take(budget, 3);
    std::inplace_stop_source stop;
    outcome big, small, late;
    auto a = ex::connect(budget.acquire(4), receiver{&big, stop.get_token()});
    auto b = ex::connect(budget.acquire(2), receiver{&small});
    auto c = ex::connect(budget.acquire(1), receiver{&late, stop.get_token()});
    ex::start(a);
    ex::start(b);
    EXPECT_FALSE(small.grant);
    stop.request_stop();
    EXPECT_EQ(big.stopped, 1);
    EXPECT_EQ(small.values, 1);
    ex::start(c);
    EXPECT_EQ(late.stopped, 1);
}

TEST(AsyncSemaphore, CloseAndOwnerDestructionKeepGrantedPermitsValid) {
    auto budget = std::make_unique<semaphore>(3);
    auto held = take(*budget, 3);
    auto saved = budget->acquire(3);
    outcome waiting;
    auto op = ex::connect(saved, receiver{&waiting});
    ex::start(op);
    budget->close();
    budget->close();
    EXPECT_EQ(waiting.stopped, 1);
    EXPECT_FALSE(std::this_thread::sync_wait(budget->acquire(1)));
    budget.reset();
    EXPECT_FALSE(std::this_thread::sync_wait(saved));
    EXPECT_EQ(held.weight(), 3u);
    held.release();
    EXPECT_EQ(waiting.stopped, 1);
}

TEST(AsyncSemaphore, OwnerDestructionStopsOutstandingRequests) {
    auto budget = std::make_unique<semaphore>(3);
    auto held = take(*budget, 2);
    outcome a, b;
    auto first = ex::connect(budget->acquire(2), receiver{&a});
    auto next = ex::connect(budget->acquire(1), receiver{&b});
    ex::start(first);
    ex::start(next);
    budget.reset();
    held.release();
    EXPECT_EQ(a.stopped, 1);
    EXPECT_EQ(b.stopped, 1);
    EXPECT_FALSE(a.grant);
    EXPECT_FALSE(b.grant);
}

TEST(AsyncSemaphore, InlineCloseRejectsTailWithoutRevokingCurrentPermit) {
    semaphore budget{2};
    auto held = take(budget, 2);
    outcome a, b;
    auto first = ex::connect(budget.acquire(1) | ex::then([&](permit current) {
        budget.close();
        EXPECT_EQ(current.weight(), 1u);
        EXPECT_EQ(b.stopped, 0);
        return current;
    }), receiver{&a});
    auto next = ex::connect(budget.acquire(1), receiver{&b});
    ex::start(first);
    ex::start(next);
    held.release();
    EXPECT_EQ(a.values, 1);
    EXPECT_EQ(b.stopped, 1);
    EXPECT_FALSE(b.grant);
}

TEST(AsyncSemaphore, InlineReturnAndStopRecheckTheWeightedQueueAfterDelivery) {
    enum class order { return_only, stop_first, return_first };
    for (auto action : {order::return_only, order::stop_first, order::return_first}) {
        SCOPED_TRACE(static_cast<int>(action));
        semaphore budget{3};
        auto held = take(budget, 3);
        std::inplace_stop_source stop;
        outcome lead, big, small;
        auto a = ex::connect(budget.acquire(2) | ex::then([&](permit current) {
            // One unit is available, but the head needs all three.
            if (action == order::stop_first) stop.request_stop();
            current.release();
            if (action == order::return_first) stop.request_stop();
            EXPECT_EQ(big.values + big.stopped + big.errors, 0);
            EXPECT_EQ(small.values + small.stopped + small.errors, 0);
            return current;
        }), receiver{&lead});
        auto b = ex::connect(budget.acquire(3), receiver{&big, stop.get_token()});
        auto c = ex::connect(budget.acquire(1), receiver{&small});
        ex::start(a);
        ex::start(b);
        ex::start(c);
        held.release();

        EXPECT_EQ(lead.values, 1);
        EXPECT_EQ(big.stopped, action != order::return_only);
        EXPECT_EQ(big.values, action == order::return_only);
        EXPECT_EQ(small.values, action != order::return_only);
        big.grant.reset();
        EXPECT_EQ(small.values, 1);
        EXPECT_EQ(big.errors + small.errors + small.stopped, 0);
        budget.close();
    }
}

TEST(AsyncSemaphore, CompletionMayDestroyItsOwnOperation) {
    for (bool cancel : {false, true}) {
        semaphore budget{1};
        auto held = take(budget, 1);
        std::inplace_stop_source stop;
        outcome result;
        bool destroyed = false;
        using op = decltype(ex::connect(budget.acquire(1), receiver{&result}));
        forge_test::operation_destroy_context<op> storage{&destroyed};
        ex::start(storage.emplace_from([&] {
            return ex::connect(budget.acquire(1), receiver{&result, stop.get_token(), &storage});
        }));
        if (cancel) stop.request_stop();
        held.release();
        EXPECT_TRUE(destroyed);
        EXPECT_EQ(result.values, !cancel);
        EXPECT_EQ(result.stopped, cancel);
    }
}

TEST(AsyncSemaphore, ConcurrentStopAndReturnCompleteExactlyOnce) {
    for (int i = 0; i < 64; ++i) {
        semaphore budget{2};
        auto held = take(budget, 2);
        std::inplace_stop_source stop;
        outcome result;
        auto op = ex::connect(budget.acquire(2), receiver{&result, stop.get_token()});
        ex::start(op);
        std::thread worker([p = std::move(held)]() mutable { p.release(); });
        stop.request_stop();
        worker.join();
        EXPECT_EQ(result.values + result.stopped, 1);
        EXPECT_EQ(result.errors, 0);
        result.grant.reset();
        EXPECT_EQ(take(budget, 2).weight(), 2u);
    }
}

struct returning_receiver {
    using receiver_concept = ex::receiver_tag;
    int* calls;
    bool* inside;
    void set_value(permit p) && noexcept {
        EXPECT_FALSE(*inside);
        *inside = true;
        p.release();
        ++*calls;
        *inside = false;
    }
    void set_stopped() && noexcept { ADD_FAILURE(); }
    void set_error(std::exception_ptr) && noexcept { ADD_FAILURE(); }
};

TEST(AsyncSemaphore, InlineReturnsDoNotNestReceivers) {
    semaphore budget{1};
    auto held = take(budget, 1);
    int calls = 0;
    bool inside = false;
    returning_receiver recv{&calls, &inside};
    using op = decltype(ex::connect(budget.acquire(1), recv));
    std::vector<std::unique_ptr<op>> pending;
    for (int i = 0; i < 4096; ++i) {
        pending.emplace_back(new op(ex::connect(budget.acquire(1), recv)));
        ex::start(*pending.back());
    }
    EXPECT_EQ(calls, 0);
    held.release();
    EXPECT_EQ(calls, 4096);
}

} // namespace
