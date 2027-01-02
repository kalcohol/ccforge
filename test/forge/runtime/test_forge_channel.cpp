#include <forge/execution_extensions.hpp>
#include "../../stop_completion_probe.hpp"
#include <gtest/gtest.h>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include "forge_counting_resource.hpp"
#include "operation_destroy.hpp"
#include <execution>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <memory_resource>
#include <optional>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace {

struct send_state {
    bool value = false;
    std::exception_ptr error;
    bool stopped = false;
    int completions = 0;
};

struct send_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::shared_ptr<send_state> state;

    void set_value() && noexcept { ++state->completions; state->value = true; }
    void set_stopped() && noexcept { ++state->completions; state->stopped = true; }
    void set_error(std::exception_ptr error) && noexcept {
        ++state->completions;
        state->error = std::move(error);
    }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

template<class T>
struct recv_state {
    std::optional<T> value;
    bool stopped = false;
};

template<class T>
struct recv_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::shared_ptr<recv_state<T>> state;

    void set_value(T value) && noexcept { state->value.emplace(std::move(value)); }
    void set_stopped() && noexcept { state->stopped = true; }
    template<class E>
    void set_error(E&&) && noexcept {}
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

struct stop_env {
    std::inplace_stop_source* source;

    auto query(std::get_stop_token_t) const noexcept -> std::inplace_stop_token {
        return this->source->get_token();
    }
};

template<class T>
struct stopped_recv_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::shared_ptr<recv_state<T>> state;
    std::inplace_stop_source* source;

    void set_value(T value) && noexcept { state->value.emplace(std::move(value)); }
    void set_stopped() && noexcept { state->stopped = true; }
    template<class E>
    void set_error(E&&) && noexcept {}
    auto get_env() const noexcept -> stop_env { return stop_env{source}; }
};

struct stopped_send_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::shared_ptr<send_state> state;
    std::inplace_stop_source* source;

    void set_value() && noexcept { state->value = true; }
    void set_stopped() && noexcept { state->stopped = true; }
    template<class E>
    void set_error(E&&) && noexcept {}
    auto get_env() const noexcept -> stop_env { return stop_env{source}; }
};

struct reenter_state {
    bool received = false;
    bool sent = false;
};

struct reenter_receiver {
    using receiver_concept = std::execution::receiver_tag;

    forge::bounded_channel<int>* channel;
    std::shared_ptr<reenter_state> state;

    void set_value(int value) && noexcept {
        state->received = (value == 1);
        state->sent = channel->try_send(2);
    }

    void set_stopped() && noexcept {}
    template<class E>
    void set_error(E&&) && noexcept {}
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

struct self_destroying_recv_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::inplace_stop_source* source = nullptr;
    forge_test::destroy_context_base* context = nullptr;

    void set_value(int) && noexcept {}
    void set_stopped() && noexcept { context->destroy(); }
    template<class E>
    void set_error(E&&) && noexcept { context->destroy(); }
    auto get_env() const noexcept -> stop_env { return stop_env{source}; }
};

struct retiring_recv_receiver {
    using receiver_concept = std::execution::receiver_tag;

    forge_test::destroy_context_base* context;
    std::shared_ptr<void> owned;
    int* completions;

    void set_value(int) && noexcept {
        ++*completions;
        context->destroy();
    }
    void set_stopped() && noexcept { context->destroy(); }
    void set_error(std::exception_ptr) && noexcept { context->destroy(); }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

struct retirement_observing_send_receiver {
    using receiver_concept = std::execution::receiver_tag;

    forge::bounded_channel<int>* channel;
    const bool* retired;
    bool* observed;
    int* completions;

    void set_value() && noexcept {
        ++*completions;
        *observed = *retired;
        channel->close();
    }
    void set_stopped() && noexcept { ADD_FAILURE(); }
    void set_error(std::exception_ptr) && noexcept { ADD_FAILURE(); }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

struct shutdown_recv_receiver {
    using receiver_concept = std::execution::receiver_tag;

    forge_test::destroy_context_base* context;
    std::unique_ptr<forge::bounded_channel<int>>* channel;
    std::weak_ptr<void> state;
    int* completions;

    void set_value(int) && noexcept { ADD_FAILURE(); }
    void set_stopped() && noexcept {
        auto* owner = channel;
        auto observed = state;
        ++*completions;
        context->destroy();
        owner->reset();
        EXPECT_FALSE(observed.expired());
    }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

void check_receiver_retirement(bool send_first) {
    forge::bounded_channel<int> channel{0};
    bool destroyed = false;
    bool retired = false;
    bool observed = false;
    int recv_completions = 0;
    int send_completions = 0;
    using recv_sender_t = decltype(channel.async_recv());
    using recv_op_t = std::execution::connect_result_t<recv_sender_t, retiring_recv_receiver>;
    forge_test::operation_destroy_context<recv_op_t> context{&destroyed};
    std::shared_ptr<void> marker(nullptr, [&](void*) { retired = true; });
    auto& recv_op = context.emplace_from([&] {
        return std::execution::connect(channel.async_recv(),
            retiring_recv_receiver{&context, std::move(marker), &recv_completions});
    });
    auto send_op = std::execution::connect(channel.async_send(7),
        retirement_observing_send_receiver{
            &channel, &retired, &observed, &send_completions});
    if (send_first) {
        std::execution::start(send_op);
    } else {
        std::execution::start(recv_op);
    }
    EXPECT_FALSE(destroyed);
    EXPECT_FALSE(retired);
    EXPECT_EQ(send_completions, 0);
    if (send_first) {
        std::execution::start(recv_op);
    } else {
        std::execution::start(send_op);
    }

    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(context.has_value);
    EXPECT_TRUE(retired);
    EXPECT_TRUE(observed);
    EXPECT_EQ(recv_completions, 1);
    EXPECT_EQ(send_completions, 1);
    EXPECT_TRUE(channel.closed());
}

} // namespace

TEST(ChannelTest, RetiresCompletedReceiverBeforeCounterpartCompletion) {
    check_receiver_retirement(false);
}

TEST(ChannelTest, RetiresIncomingReceiverBeforePendingSendCompletion) {
    check_receiver_retirement(true);
}

TEST(ChannelTest, ShutdownKeepsStateAliveWhenReceiverReleasesChannel) {
    auto channel = std::make_unique<forge::bounded_channel<int>>(0);
    std::weak_ptr<void> state = channel->async_recv().state;
    bool destroyed = false;
    int completions = 0;
    using recv_op_t = std::execution::connect_result_t<
        decltype(channel->async_recv()), shutdown_recv_receiver>;
    forge_test::operation_destroy_context<recv_op_t> context{&destroyed};
    auto& op = context.emplace_from([&] {
        return std::execution::connect(channel->async_recv(),
            shutdown_recv_receiver{&context, &channel, state, &completions});
    });
    std::execution::start(op);
    ASSERT_TRUE(channel);
    channel->shutdown();

    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(channel);
    EXPECT_EQ(completions, 1);
    EXPECT_TRUE(state.expired());
}

TEST(ChannelTest, SendThenRecvDeliversValue) {
    forge::bounded_channel<int> channel{1};

    auto sent = forge::sync_wait(channel.async_send(42));
    auto received = forge::sync_wait(channel.async_recv());

    ASSERT_TRUE(sent.has_value());
    ASSERT_TRUE(received.has_value());
    EXPECT_EQ(std::get<0>(*received), 42);
}

TEST(ChannelTest, ComposesWithThreadPool) {
    forge::static_thread_pool pool{1};
    auto scheduler = pool.get_scheduler();
    forge::bounded_channel<int> channel{1};

    ASSERT_TRUE(forge::sync_wait(std::execution::starts_on(scheduler, channel.async_send(1))));
    auto first = forge::sync_wait(std::execution::starts_on(scheduler, channel.async_recv()));
    ASSERT_TRUE(first);
    EXPECT_EQ(std::get<0>(*first), 1);

    ASSERT_TRUE(channel.try_send(2));
    auto second = forge::sync_wait(std::execution::continues_on(channel.async_recv(), scheduler));
    ASSERT_TRUE(second);
    EXPECT_EQ(std::get<0>(*second), 2);

    ASSERT_TRUE(channel.try_send(3));
    auto third = forge::sync_wait(std::execution::when_all(
        std::execution::schedule(scheduler), channel.async_recv()));
    ASSERT_TRUE(third);
    EXPECT_EQ(std::get<0>(*third), 3);
}

TEST(ChannelTest, RecordsDeregisterBeforeCompletionReleasesSource) {
    for (int channel : {0, 1, 2}) {
        forge_test::stop_completion_probe probe;
        using record_t = forge::__channel_detail::__send_record<
            int, forge_test::stop_completion_probe::receiver>;
        record_t record{probe.get_receiver(), 7};
        record.stop_callback.emplace(forge::any_stop_token{probe.source->get_token()},
            record_t::__stop_callback_fn{});
        if (channel == 0) record.complete_value();
        else if (channel == 1) record.complete_error(std::exception_ptr{});
        else record.complete_stopped();
        probe.wait();
        EXPECT_FALSE(probe.source);
    }
    for (bool stopped : {false, true}) {
        forge_test::stop_completion_probe probe;
        using record_t = forge::__channel_detail::__recv_record<
            int, forge_test::stop_completion_probe::receiver>;
        record_t record{probe.get_receiver()};
        record.stop_callback.emplace(forge::any_stop_token{probe.source->get_token()},
            record_t::__stop_callback_fn{});
        if (stopped) record.complete_stopped();
        else {
            record.prepare_value(7);
            record.complete_value();
        }
        probe.wait();
        EXPECT_FALSE(probe.source);
    }
}

TEST(ChannelTest, OptionsConstructorUsesCustomMemoryResource) {
    forge_test::counting_resource resource;

    {
        forge::bounded_channel<int> channel{forge::bounded_channel_options{
            .capacity = 1,
            .memory = &resource,
        }};
        EXPECT_EQ(channel.capacity(), 1u);
        EXPECT_GT(resource.allocations(), 0u);

        ASSERT_TRUE(forge::sync_wait(channel.async_send(1)).has_value());

        auto send_state_ptr = std::make_shared<send_state>();
        auto pending = channel.async_send(2);
        auto send_op = std::execution::connect(
            std::move(pending),
            send_receiver{send_state_ptr});
        std::execution::start(send_op);

        EXPECT_FALSE(send_state_ptr->value);
        EXPECT_GT(resource.allocations(), 0u);

        auto first = forge::sync_wait(channel.async_recv());
        ASSERT_TRUE(first.has_value());
        EXPECT_EQ(std::get<0>(*first), 1);
        EXPECT_TRUE(send_state_ptr->value);
    }

    EXPECT_EQ(resource.allocations(), resource.deallocations());
}

TEST(ChannelTest, BufferedBurstsShareStorageAndReleaseItWhenDrained) {
    forge_test::counting_resource memory;
    forge::bounded_channel<int> channel{forge::bounded_channel_options{4096, &memory}};
    const auto idle = memory.outstanding();
    const auto before = memory.allocations();
    for (int i = 0; i < 128; ++i) {
        ASSERT_TRUE(channel.try_send(i));
    }
    EXPECT_LT(memory.allocations() - before, 64u);
    for (int i = 0; i < 512; ++i) {
        ASSERT_EQ(channel.try_recv(), i);
        ASSERT_TRUE(channel.try_send(128 + i));
    }
    channel.close();
    for (int i = 512; i < 640; ++i) {
        ASSERT_EQ(channel.try_recv(), i);
    }
    EXPECT_FALSE(channel.try_recv());
    EXPECT_EQ(memory.outstanding(), idle);
}

TEST(ChannelTest, FailedBlockGrowthLeavesMoveOnlyInputAvailableForRetry) {
    forge_test::fail_next_resource memory;
    forge::bounded_channel<std::unique_ptr<int>> channel{
        forge::bounded_channel_options{32, &memory}};
    const auto idle = memory.outstanding();
    int retries = 0;
    for (int i = 0; i < 32; ++i) {
        auto value = std::make_unique<int>(i);
        memory.fail_next_allocation();
        try {
            ASSERT_TRUE(channel.try_send(std::move(value)));
        } catch (const std::bad_alloc&) {
            ++retries;
            ASSERT_TRUE(value);
            ASSERT_EQ(*value, i);
            ASSERT_TRUE(channel.try_send(std::move(value)));
        }
        memory.fail_on_allocation(0);
        EXPECT_FALSE(value);
    }
    EXPECT_GT(retries, 2);
    EXPECT_LT(retries, 32);
    auto extra = std::make_unique<int>(32);
    EXPECT_FALSE(channel.try_send(std::move(extra)));
    EXPECT_TRUE(extra);
    for (int i = 0; i < 32; ++i) {
        auto value = channel.try_recv();
        ASSERT_TRUE(value && *value);
        EXPECT_EQ(**value, i);
    }
    EXPECT_EQ(memory.outstanding(), idle);
}

TEST(ChannelTest, PromotionAfterBlockGrowthFailureStaysBehindOlderValues) {
    forge_test::fail_next_resource memory;
    // Two individual messages followed by a full block.
    forge::bounded_channel<int> channel{forge::bounded_channel_options{10, &memory}};
    for (int i = 0; i < 10; ++i) {
        ASSERT_TRUE(channel.try_send(i));
    }
    auto failed = std::make_shared<send_state>();
    auto pending = std::make_shared<send_state>();
    auto op = std::execution::connect(channel.async_send(10), send_receiver{failed});
    auto next = std::execution::connect(channel.async_send(11), send_receiver{pending});
    std::execution::start(op);
    std::execution::start(next);
    memory.fail_next_allocation();
    EXPECT_EQ(channel.try_recv(), 0);
    EXPECT_TRUE(failed->error);
    EXPECT_EQ(failed->completions, 1);
    EXPECT_FALSE(channel.try_send(12));
    EXPECT_EQ(channel.try_recv(), 1);
    EXPECT_TRUE(pending->value);
    EXPECT_EQ(pending->completions, 1);
    channel.close();
    for (int i = 2; i < 10; ++i) {
        EXPECT_EQ(channel.try_recv(), i);
    }
    EXPECT_EQ(channel.try_recv(), 11);
    EXPECT_FALSE(channel.try_recv());
}

struct discard_probe {
    std::function<void()>* release;
    explicit discard_probe(std::function<void()>* fn) noexcept : release(fn) {}
    discard_probe(discard_probe&& other) noexcept
        : release(std::exchange(other.release, nullptr)) {}
    ~discard_probe() {
        if (release) (*release)();
    }
};

TEST(ChannelTest, StopDestroysDiscardedBlocksOutsideChannelLock) {
    forge_test::counting_resource memory;
    int count = 0;
    std::function<void()> release;
    forge::bounded_channel<discard_probe> channel{forge::bounded_channel_options{32, &memory}};
    const auto idle = memory.outstanding();
    release = [&] {
        ++count;
        EXPECT_FALSE(channel.try_recv());
    };
    for (int i = 0; i < 32; ++i) {
        ASSERT_TRUE(channel.try_send(discard_probe{&release}));
    }
    channel.request_stop();
    channel.request_stop();
    EXPECT_EQ(count, 32);
    EXPECT_EQ(memory.outstanding(), idle);
}

TEST(ChannelTest, SendOnlyQueueAcceptsOptionalTags) {
    forge::bounded_channel<std::nullopt_t> missing{4};
    forge::bounded_channel<std::in_place_t> in_place{4};
    for (int i = 0; i < 4; ++i) {
        ASSERT_TRUE(missing.try_send(std::nullopt));
        ASSERT_TRUE(in_place.try_send(std::in_place));
    }
    missing.request_stop();
    in_place.request_stop();
}

struct allocator_sample {
    using allocator_type = std::pmr::polymorphic_allocator<std::byte>;
    std::pmr::memory_resource* resource = nullptr;
    allocator_sample() = default;
    allocator_sample(allocator_sample&&) noexcept = default;
    allocator_sample(std::allocator_arg_t, allocator_type a, allocator_sample&&) noexcept
        : resource(a.resource()) {}
};

TEST(ChannelTest, BufferedConstructionPreservesAllocatorForValuesAndPairs) {
    forge_test::counting_resource memory;
    forge::bounded_channel_options options{8, &memory};
    forge::bounded_channel<allocator_sample> values{options};
    forge::bounded_channel<std::pair<allocator_sample, int>> pairs{options};
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(values.try_send(allocator_sample{}));
        ASSERT_TRUE(pairs.try_send(std::pair{allocator_sample{}, i}));
    }
    for (int i = 0; i < 8; ++i) {
        auto value = values.try_recv();
        auto pair = pairs.try_recv();
        ASSERT_TRUE(value && pair);
        EXPECT_EQ(value->resource, &memory);
        EXPECT_EQ(pair->first.resource, &memory);
        EXPECT_EQ(pair->second, i);
    }
}

TEST(ChannelTest, BufferAllocationFailureCompletesErrorAndPreservesChannel) {
    std::size_t connect_calls = 0;
    std::size_t total = 0;
    auto run = [&](std::size_t nth) {
        SCOPED_TRACE(nth);
        const bool inject = nth != 0 && nth <= total;
        const bool fail_connect = inject && nth <= connect_calls;
        forge_test::fail_next_resource resource;
        {
            forge::bounded_channel<int> channel{forge::bounded_channel_options{
                .capacity = 2, .memory = &resource}};
            ASSERT_TRUE(channel.try_send(0));
            auto state = std::make_shared<send_state>();
            auto sender = channel.async_send(1);
            const auto before = resource.allocations();
            resource.fail_on_allocation(nth);
            bool threw = false;
            try {
                auto op = std::execution::connect(std::move(sender), send_receiver{state});
                if (nth == 0) connect_calls = resource.allocations() - before;
                std::execution::start(op);
            } catch (const std::bad_alloc&) {
                threw = true;
            }
            resource.fail_on_allocation(0);
            const auto allocated = resource.allocations() - before;
            if (nth == 0) total = allocated;
            EXPECT_EQ(allocated, inject ? nth - 1 : total);
            EXPECT_EQ(threw, fail_connect);
            EXPECT_EQ(state->completions, fail_connect ? 0 : 1);
            EXPECT_EQ(state->value, !inject);
            EXPECT_FALSE(state->stopped);
            if (inject && !fail_connect) {
                ASSERT_TRUE(state->error);
                EXPECT_THROW(std::rethrow_exception(state->error), std::bad_alloc);
            } else {
                EXPECT_FALSE(state->error);
            }

            EXPECT_EQ(channel.try_recv(), std::optional{0});
            if (!inject) {
                EXPECT_EQ(channel.try_recv(), std::optional{1});
            }
            EXPECT_FALSE(channel.try_recv());
            EXPECT_TRUE(forge::sync_wait(channel.async_send(2)).has_value());
            auto received = forge::sync_wait(channel.async_recv());
            ASSERT_TRUE(received.has_value());
            EXPECT_EQ(std::get<0>(*received), 2);
        }
        EXPECT_EQ(resource.outstanding(), 0u);
    };

    // Measure both phases on this STL, then include one past the last allocation.
    run(0);
    ASSERT_GT(connect_calls, 0u);
    ASSERT_GT(total, connect_calls);
    for (std::size_t n = 1; n <= total + 1; ++n) run(n);
}

TEST(ChannelTest, FailedBufferPromotionDoesNotLetTrySendOvertakePendingSend) {
    forge_test::fail_next_resource resource;
    forge::bounded_channel<int> channel{forge::bounded_channel_options{
        .capacity = 1,
        .memory = &resource,
    }};
    ASSERT_TRUE(channel.try_send(1));
    auto first_state = std::make_shared<send_state>();
    auto second_state = std::make_shared<send_state>();
    auto first_op = std::execution::connect(channel.async_send(2), send_receiver{first_state});
    auto second_op = std::execution::connect(channel.async_send(3), send_receiver{second_state});
    std::execution::start(first_op);
    std::execution::start(second_op);

    resource.fail_next_allocation();
    EXPECT_EQ(channel.try_recv(), std::optional{1});
    EXPECT_TRUE(first_state->error);
    EXPECT_FALSE(first_state->value);
    EXPECT_FALSE(second_state->value);
    EXPECT_FALSE(channel.try_send(4));
    EXPECT_EQ(channel.try_recv(), std::optional{3});
    EXPECT_TRUE(second_state->value);
    EXPECT_FALSE(second_state->error);
    EXPECT_FALSE(channel.try_recv());
    EXPECT_TRUE(channel.try_send(4));
    EXPECT_EQ(channel.try_recv(), std::optional{4});
    channel.request_stop();
}

TEST(ChannelTest, FailedBufferPromotionKeepsNewAsyncSendBehindPendingSend) {
    forge_test::fail_next_resource resource;
    forge::bounded_channel<int> channel{forge::bounded_channel_options{
        .capacity = 1,
        .memory = &resource,
    }};
    ASSERT_TRUE(channel.try_send(1));
    auto first_state = std::make_shared<send_state>();
    auto second_state = std::make_shared<send_state>();
    auto late_state = std::make_shared<send_state>();
    auto first_op = std::execution::connect(channel.async_send(2), send_receiver{first_state});
    auto second_op = std::execution::connect(channel.async_send(3), send_receiver{second_state});
    auto late_op = std::execution::connect(channel.async_send(4), send_receiver{late_state});
    std::execution::start(first_op);
    std::execution::start(second_op);

    resource.fail_next_allocation();
    EXPECT_EQ(channel.try_recv(), std::optional{1});
    EXPECT_TRUE(first_state->error);
    std::execution::start(late_op);
    EXPECT_FALSE(late_state->value);
    EXPECT_EQ(channel.try_recv(), std::optional{3});
    EXPECT_TRUE(second_state->value);
    EXPECT_FALSE(late_state->value);
    EXPECT_EQ(channel.try_recv(), std::optional{4});
    EXPECT_TRUE(late_state->value);
    EXPECT_FALSE(second_state->error);
    EXPECT_FALSE(late_state->error);
    EXPECT_FALSE(channel.try_recv());
    channel.request_stop();
}

TEST(ChannelTest, FailedPromotionWithBufferedValuesKeepsCloseOrdering) {
    forge_test::fail_next_resource resource;
    forge::bounded_channel<int> channel{forge::bounded_channel_options{
        .capacity = 2,
        .memory = &resource,
    }};
    ASSERT_TRUE(channel.try_send(1));
    ASSERT_TRUE(channel.try_send(2));
    auto failed_state = std::make_shared<send_state>();
    auto pending_state = std::make_shared<send_state>();
    auto late_state = std::make_shared<send_state>();
    auto failed_op = std::execution::connect(channel.async_send(3), send_receiver{failed_state});
    auto pending_op = std::execution::connect(channel.async_send(4), send_receiver{pending_state});
    auto late_op = std::execution::connect(channel.async_send(5), send_receiver{late_state});
    std::execution::start(failed_op);
    std::execution::start(pending_op);
    resource.fail_next_allocation();
    EXPECT_EQ(channel.try_recv(), std::optional{1});
    EXPECT_TRUE(failed_state->error);
    std::execution::start(late_op);
    EXPECT_FALSE(late_state->value);

    channel.close();
    EXPECT_TRUE(pending_state->stopped);
    EXPECT_TRUE(late_state->stopped);
    EXPECT_FALSE(late_state->value);
    EXPECT_EQ(channel.try_recv(), std::optional{2});
    EXPECT_FALSE(channel.try_recv());
    channel.request_stop();
}

TEST(ChannelTest, RecvThenSendDirectlyHandsOffValue) {
    forge::bounded_channel<int> channel{1};
    auto state = std::make_shared<recv_state<int>>();

    auto recv = channel.async_recv();
    auto op = std::execution::connect(std::move(recv), recv_receiver<int>{state});
    std::execution::start(op);

    EXPECT_FALSE(state->value.has_value());
    auto sent = forge::sync_wait(channel.async_send(7));

    ASSERT_TRUE(sent.has_value());
    ASSERT_TRUE(state->value.has_value());
    EXPECT_EQ(*state->value, 7);
}

TEST(ChannelTest, BoundedCapacityBackpressuresPendingSend) {
    forge::bounded_channel<int> channel{1};
    ASSERT_TRUE(forge::sync_wait(channel.async_send(1)).has_value());

    auto send_state_ptr = std::make_shared<send_state>();
    auto pending = channel.async_send(2);
    auto send_op = std::execution::connect(std::move(pending), send_receiver{send_state_ptr});
    std::execution::start(send_op);

    EXPECT_FALSE(send_state_ptr->value);

    auto first = forge::sync_wait(channel.async_recv());
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(std::get<0>(*first), 1);
    EXPECT_TRUE(send_state_ptr->value);

    auto second = forge::sync_wait(channel.async_recv());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(std::get<0>(*second), 2);
}

TEST(ChannelTest, CloseRejectsFutureSendsAndDrainsBufferedValues) {
    forge::bounded_channel<int> channel{2};
    ASSERT_TRUE(forge::sync_wait(channel.async_send(1)).has_value());
    ASSERT_TRUE(forge::sync_wait(channel.async_send(2)).has_value());

    channel.close();

    EXPECT_FALSE(forge::sync_wait(channel.async_send(3)).has_value());

    auto first = forge::sync_wait(channel.async_recv());
    auto second = forge::sync_wait(channel.async_recv());
    auto stopped = forge::sync_wait(channel.async_recv());

    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(std::get<0>(*first), 1);
    EXPECT_EQ(std::get<0>(*second), 2);
    EXPECT_FALSE(stopped.has_value());
}

TEST(ChannelTest, CloseCompletesPendingSendStopped) {
    forge::bounded_channel<int> channel{0};
    auto state = std::make_shared<send_state>();

    auto pending = channel.async_send(1);
    auto op = std::execution::connect(std::move(pending), send_receiver{state});
    std::execution::start(op);

    EXPECT_FALSE(state->value);
    EXPECT_FALSE(state->stopped);

    channel.close();

    EXPECT_FALSE(state->value);
    EXPECT_TRUE(state->stopped);
}

TEST(ChannelTest, CloseDrainsBufferedValueThenStopsPendingReceivers) {
    forge::bounded_channel<int> channel{1};
    ASSERT_TRUE(forge::sync_wait(channel.async_send(9)).has_value());

    auto first = std::make_shared<recv_state<int>>();
    auto second = std::make_shared<recv_state<int>>();
    auto first_recv = channel.async_recv();
    auto second_recv = channel.async_recv();
    auto first_op = std::execution::connect(
        std::move(first_recv),
        recv_receiver<int>{first});
    auto second_op = std::execution::connect(
        std::move(second_recv),
        recv_receiver<int>{second});
    std::execution::start(first_op);
    std::execution::start(second_op);

    ASSERT_TRUE(first->value.has_value());
    EXPECT_EQ(*first->value, 9);
    EXPECT_FALSE(second->stopped);

    channel.close();

    EXPECT_TRUE(second->stopped);
    EXPECT_FALSE(channel.try_recv().has_value());
}

TEST(ChannelTest, RequestStopCancelsPendingOperationsAndDiscardsBuffer) {
    forge::bounded_channel<int> send_channel{0};
    auto send_state_ptr = std::make_shared<send_state>();
    auto send = send_channel.async_send(1);
    auto send_op = std::execution::connect(std::move(send), send_receiver{send_state_ptr});
    std::execution::start(send_op);

    send_channel.request_stop();
    EXPECT_TRUE(send_state_ptr->stopped);

    forge::bounded_channel<int> pending_recv_channel{1};
    auto pending_recv_state = std::make_shared<recv_state<int>>();
    auto pending_recv = pending_recv_channel.async_recv();
    auto pending_recv_op = std::execution::connect(
        std::move(pending_recv),
        recv_receiver<int>{pending_recv_state});
    std::execution::start(pending_recv_op);

    EXPECT_FALSE(pending_recv_state->stopped);
    pending_recv_channel.request_stop();
    EXPECT_TRUE(pending_recv_state->stopped);

    forge::bounded_channel<int> recv_channel{1};
    ASSERT_TRUE(forge::sync_wait(recv_channel.async_send(9)).has_value());
    auto recv_state_ptr = std::make_shared<recv_state<int>>();
    auto recv = recv_channel.async_recv();
    auto recv_op = std::execution::connect(std::move(recv), recv_receiver<int>{recv_state_ptr});
    recv_channel.request_stop();
    std::execution::start(recv_op);

    EXPECT_TRUE(recv_state_ptr->stopped);
    EXPECT_FALSE(recv_channel.try_recv().has_value());
}

TEST(ChannelTest, MoveOnlyValuesWork) {
    forge::bounded_channel<std::unique_ptr<int>> channel{1};

    ASSERT_TRUE(forge::sync_wait(
        channel.async_send(std::make_unique<int>(33))).has_value());
    auto received = forge::sync_wait(channel.async_recv());

    ASSERT_TRUE(received.has_value());
    auto ptr = std::move(std::get<0>(*received));
    ASSERT_TRUE(ptr);
    EXPECT_EQ(*ptr, 33);
}

TEST(ChannelTest, PreStartStopTokenCompletesStoppedWithoutEnqueue) {
    forge::bounded_channel<int> channel{1};
    std::inplace_stop_source source;
    source.request_stop();

    auto recv_state_ptr = std::make_shared<recv_state<int>>();
    auto recv = channel.async_recv();
    auto recv_op = std::execution::connect(
        std::move(recv),
        stopped_recv_receiver<int>{recv_state_ptr, &source});
    std::execution::start(recv_op);

    EXPECT_TRUE(recv_state_ptr->stopped);
    EXPECT_TRUE(channel.try_send(4));

    auto send_state_ptr = std::make_shared<send_state>();
    auto send = channel.async_send(5);
    auto send_op = std::execution::connect(
        std::move(send),
        stopped_send_receiver{send_state_ptr, &source});
    std::execution::start(send_op);

    EXPECT_TRUE(send_state_ptr->stopped);
}

TEST(ChannelTest, PreStartStopTokenAllowsReceiverToDestroyOperation) {
    forge::bounded_channel<int> channel{1};
    std::inplace_stop_source source;
    source.request_stop();

    using sender_t = decltype(channel.async_recv());
    using receiver_t = self_destroying_recv_receiver;
    using op_t = decltype(std::execution::connect(
        std::declval<sender_t>(),
        std::declval<receiver_t>()));

    bool destroyed = false;
    forge_test::operation_destroy_context<op_t> context{&destroyed};

    auto& op = context.emplace_from([&] {
        return std::execution::connect(
            channel.async_recv(),
            self_destroying_recv_receiver{&source, &context});
    });
    std::execution::start(op);

    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(context.has_value);
}

TEST(ChannelTest, PostEnqueueReceiverStopCompletesPendingRecv) {
    forge::bounded_channel<int> channel{1};
    std::inplace_stop_source source;
    auto state = std::make_shared<recv_state<int>>();

    auto recv = channel.async_recv();
    auto recv_op = std::execution::connect(
        std::move(recv),
        stopped_recv_receiver<int>{state, &source});
    std::execution::start(recv_op);

    source.request_stop();
    EXPECT_TRUE(state->stopped);
    EXPECT_TRUE(channel.try_send(4));

    auto value = channel.try_recv();
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 4);
}

TEST(ChannelTest, EnqueuedStopAllowsReceiverToDestroyOperation) {
    forge::bounded_channel<int> channel{1};
    std::inplace_stop_source source;
    using sender_t = decltype(channel.async_recv());
    using op_t = std::execution::connect_result_t<sender_t, self_destroying_recv_receiver>;
    bool destroyed = false;
    forge_test::operation_destroy_context<op_t> context{&destroyed};
    auto& op = context.emplace_from([&] {
        return std::execution::connect(channel.async_recv(),
            self_destroying_recv_receiver{&source, &context});
    });
    std::execution::start(op);
    source.request_stop();
    EXPECT_TRUE(destroyed);
    EXPECT_FALSE(context.has_value);
}

TEST(ChannelTest, PostEnqueueReceiverStopCompletesPendingSend) {
    forge::bounded_channel<int> channel{1};
    ASSERT_TRUE(forge::sync_wait(channel.async_send(1)).has_value());

    std::inplace_stop_source source;
    auto state = std::make_shared<send_state>();

    auto send = channel.async_send(2);
    auto send_op = std::execution::connect(
        std::move(send),
        stopped_send_receiver{state, &source});
    std::execution::start(send_op);

    EXPECT_FALSE(state->stopped);
    source.request_stop();
    EXPECT_TRUE(state->stopped);
    EXPECT_FALSE(state->value);

    auto first = channel.try_recv();
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(*first, 1);
    EXPECT_FALSE(channel.try_recv().has_value());
}

TEST(ChannelTest, CancelingTailRecvPreservesFifoOnAppend) {
    forge::bounded_channel<int> channel{0};
    std::inplace_stop_source first_stop, second_stop;
    auto first = std::make_shared<recv_state<int>>();
    auto second = std::make_shared<recv_state<int>>();
    auto third = std::make_shared<recv_state<int>>();
    auto fourth = std::make_shared<recv_state<int>>();
    auto fifth = std::make_shared<recv_state<int>>();
    auto a = std::execution::connect(channel.async_recv(), recv_receiver<int>{first});
    auto b = std::execution::connect(channel.async_recv(), recv_receiver<int>{second});
    auto c = std::execution::connect(channel.async_recv(),
        stopped_recv_receiver<int>{third, &first_stop});
    auto d = std::execution::connect(channel.async_recv(),
        stopped_recv_receiver<int>{fourth, &second_stop});
    auto e = std::execution::connect(channel.async_recv(), recv_receiver<int>{fifth});

    std::execution::start(a);
    std::execution::start(b);
    std::execution::start(c);
    // The new tail is first an interior node, then the only node.
    first_stop.request_stop();
    std::execution::start(d);
    EXPECT_TRUE(channel.try_send(11));
    second_stop.request_stop();
    std::execution::start(e);
    EXPECT_TRUE(channel.try_send(22));
    EXPECT_TRUE(channel.try_send(33));
    channel.close();

    EXPECT_EQ(first->value, 11);
    EXPECT_EQ(second->value, 22);
    EXPECT_TRUE(third->stopped && !third->value);
    EXPECT_TRUE(fourth->stopped && !fourth->value);
    EXPECT_EQ(fifth->value, 33);
}

TEST(ChannelTest, CancelingMiddlePendingSendPreservesFifo) {
    forge::bounded_channel<int> channel{0};
    std::inplace_stop_source middle_stop;
    auto first_state = std::make_shared<send_state>();
    auto middle_state = std::make_shared<send_state>();
    auto last_state = std::make_shared<send_state>();

    auto first_op = std::execution::connect(
        channel.async_send(1),
        send_receiver{first_state});
    auto middle_op = std::execution::connect(
        channel.async_send(2),
        stopped_send_receiver{middle_state, &middle_stop});
    auto last_op = std::execution::connect(
        channel.async_send(3),
        send_receiver{last_state});
    std::execution::start(first_op);
    std::execution::start(middle_op);
    std::execution::start(last_op);

    middle_stop.request_stop();
    EXPECT_TRUE(middle_state->stopped);

    auto first = channel.try_recv();
    auto last = channel.try_recv();
    ASSERT_TRUE(first.has_value());
    ASSERT_TRUE(last.has_value());
    EXPECT_EQ(*first, 1);
    EXPECT_EQ(*last, 3);
    EXPECT_TRUE(first_state->value);
    EXPECT_TRUE(last_state->value);
    EXPECT_FALSE(channel.try_recv().has_value());
}

// These completions are nested on the requesting thread. Record without
// allocating in a receiver, and count any extras even after the trace is full.
struct send_trace {
    enum event { unexpected, cancelled, promoted, closing, rejected, finished };
    std::array<event, 5> events{};
    std::size_t count = 0;

    void record(event e) noexcept {
        if (count < events.size()) events[count] = e;
        ++count;
    }

    struct receiver {
        using receiver_concept = std::execution::receiver_tag;
        send_trace* trace;
        event on_value;
        event on_stopped;
        std::inplace_stop_token token{};

        void set_value() && noexcept { trace->record(on_value); }
        void set_stopped() && noexcept { trace->record(on_stopped); }
        void set_error(std::exception_ptr) && noexcept { trace->record(unexpected); }
        auto get_env() const noexcept {
            return std::execution::prop(std::get_stop_token, token);
        }
    };
};

TEST(ChannelTest, CancelledSenderCanPromoteOneSuccessorThenCloseOrStop) {
    using log = send_trace;
    for (bool discard : {false, true}) {
        SCOPED_TRACE(discard);
        forge::bounded_channel<int> channel{1};
        ASSERT_TRUE(channel.try_send(1));
        std::inplace_stop_source stop;
        log trace;
        std::optional<int> drained;
        auto head = channel.async_send(2) | std::execution::upon_stopped([&] {
            trace.record(log::cancelled);
            // The cancelled head must already be out of the queue. Reading
            // one item promotes 3, leaving only 4 pending for close or stop.
            drained = channel.try_recv();
            trace.record(log::closing);
            if (discard) channel.request_stop();
            else channel.close();
        });
        auto first = std::execution::connect(std::move(head),
            log::receiver{&trace, log::finished, log::unexpected, stop.get_token()});
        auto second = std::execution::connect(channel.async_send(3),
            log::receiver{&trace, log::promoted, log::unexpected});
        auto third = std::execution::connect(channel.async_send(4),
            log::receiver{&trace, log::unexpected, log::rejected});
        std::execution::start(first);
        std::execution::start(second);
        std::execution::start(third);
        EXPECT_EQ(trace.count, 0u);

        stop.request_stop();
        EXPECT_EQ(drained, 1);
        EXPECT_EQ(channel.try_recv(), discard ? std::nullopt : std::optional{3});
        EXPECT_FALSE(channel.try_recv());
        channel.shutdown();
        EXPECT_EQ(trace.count, trace.events.size());
        EXPECT_EQ(trace.events, (std::array{log::cancelled, log::promoted, log::closing,
                                            log::rejected, log::finished}));
    }
}

TEST(ChannelTest, ReceiveCanStopTheSelectedSenderAndCloseBeforeItsCompletion) {
    using log = send_trace;
    for (std::size_t capacity : {0u, 1u, 2u}) {
        for (bool discard : {false, true}) {
            SCOPED_TRACE(capacity);
            SCOPED_TRACE(discard);
            forge::bounded_channel<int> channel{capacity};
            for (std::size_t i = 0; i < capacity; ++i) {
                ASSERT_TRUE(channel.try_send(static_cast<int>(i + 1)));
            }

            std::inplace_stop_source stop;
            log trace;
            auto first = std::execution::connect(channel.async_send(3),
                log::receiver{&trace, log::promoted, log::unexpected, stop.get_token()});
            auto next = std::execution::connect(channel.async_send(4),
                log::receiver{&trace, log::unexpected, log::rejected});
            std::execution::start(first);
            std::execution::start(next);
            EXPECT_EQ(trace.count, 0u);

            int received = 0;
            auto read = channel.async_recv() | std::execution::then([&](int value) noexcept {
                received = value;
                // The read has committed 3 by handoff or promotion. At
                // capacity two, 2 still precedes 3. Only 4 is waiting.
                trace.record(log::closing);
                stop.request_stop();
                if (discard) channel.request_stop();
                else channel.close();
            });
            auto op = std::execution::connect(std::move(read),
                log::receiver{&trace, log::finished, log::unexpected});
            std::execution::start(op);
            EXPECT_EQ(received, capacity == 0 ? 3 : 1);
            if (capacity != 0 && !discard) {
                if (capacity == 2) {
                    EXPECT_EQ(channel.try_recv(), 2);
                }
                EXPECT_EQ(channel.try_recv(), 3);
            }
            EXPECT_FALSE(channel.try_recv());
            channel.shutdown();
            EXPECT_EQ(trace.count, 4u);
            const decltype(trace.events) expected{log::closing, log::rejected, log::finished, log::promoted};
            EXPECT_EQ(trace.events, expected);
        }
    }
}

TEST(ChannelTest, CompletionDoesNotHoldChannelMutex) {
    forge::bounded_channel<int> channel{1};
    auto state = std::make_shared<reenter_state>();

    auto recv = channel.async_recv();
    auto recv_op = std::execution::connect(
        std::move(recv),
        reenter_receiver{&channel, state});
    std::execution::start(recv_op);

    ASSERT_TRUE(forge::sync_wait(channel.async_send(1)).has_value());
    EXPECT_TRUE(state->received);
    EXPECT_TRUE(state->sent);

    auto second = channel.try_recv();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*second, 2);
}

TEST(ChannelTest, CrossThreadCompletionReleasesStopCallbackBeforeReceiverReturns) {
    forge::bounded_channel<int> channel{0};
    std::atomic<bool> waiter_started{false};
    std::atomic<bool> waiter_done{false};
    std::atomic<bool> got_value{false};

    std::thread waiter{[&] {
        waiter_started.store(true, std::memory_order_release);
        auto result = forge::sync_wait(channel.async_recv());
        got_value.store(
            result.has_value() && std::get<0>(*result) == 7,
            std::memory_order_release);
        waiter_done.store(true, std::memory_order_release);
    }};

    while (!waiter_started.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }

    bool sent = false;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    while (!sent && std::chrono::steady_clock::now() < deadline) {
        sent = channel.try_send(7);
        if (!sent) {
            std::this_thread::yield();
        }
    }

    if (!sent) {
        channel.request_stop();
        waiter.join();
        FAIL() << "receiver did not become pending before timeout";
    }

    waiter.join();
    EXPECT_TRUE(waiter_done.load(std::memory_order_acquire));
    EXPECT_TRUE(got_value.load(std::memory_order_acquire));
}

TEST(ChannelTest, TrySendTryRecv) {
    forge::bounded_channel<int> channel{1};

    EXPECT_TRUE(channel.try_send(10));
    EXPECT_FALSE(channel.try_send(11));

    auto value = channel.try_recv();
    ASSERT_TRUE(value.has_value());
    EXPECT_EQ(*value, 10);
    EXPECT_FALSE(channel.try_recv().has_value());
}

TEST(ChannelTest, RejectedTrySendLeavesRvalueArgumentIntact) {
    forge::bounded_channel<std::unique_ptr<int>> channel{1};

    ASSERT_TRUE(channel.try_send(std::make_unique<int>(1)));

    auto second = std::make_unique<int>(2);
    EXPECT_FALSE(channel.try_send(std::move(second)));
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(*second, 2);

    channel.close();
    EXPECT_FALSE(channel.try_send(std::move(second)));
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(*second, 2);
}

TEST(ChannelTest, RejectedTrySendCopyableLvalueCanRetry) {
    forge::bounded_channel<std::string> channel{1};
    const std::string payload(64, 'x');

    ASSERT_TRUE(channel.try_send(std::string(64, 'a')));

    // A full channel rejects the lvalue without consuming it.
    EXPECT_FALSE(channel.try_send(payload));
    EXPECT_EQ(payload, std::string(64, 'x'));

    // After space frees up, retrying the same lvalue succeeds by copy.
    auto first = channel.try_recv();
    ASSERT_TRUE(first.has_value());
    EXPECT_TRUE(channel.try_send(payload));
    EXPECT_EQ(payload, std::string(64, 'x'));

    auto second = channel.try_recv();
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(*second, payload);
}

TEST(ChannelTest, ConcurrentProducersConsumers) {
    forge::bounded_channel<int> channel{8};
    std::atomic<int> sum{0};
    std::atomic<bool> failed{false};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{5};
    std::vector<std::thread> threads;

    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&, i] {
            for (int j = 0; j < 25; ++j) {
                while (!channel.try_send(i * 25 + j)) {
                    if (failed.load(std::memory_order_acquire)
                        || std::chrono::steady_clock::now() >= deadline) {
                        failed.store(true, std::memory_order_release);
                        return;
                    }
                    std::this_thread::yield();
                }
            }
        });
    }

    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < 25; ++j) {
                std::optional<int> value;
                while (!(value = channel.try_recv())) {
                    if (failed.load(std::memory_order_acquire)
                        || std::chrono::steady_clock::now() >= deadline) {
                        failed.store(true, std::memory_order_release);
                        return;
                    }
                    std::this_thread::yield();
                }
                sum.fetch_add(*value, std::memory_order_acq_rel);
            }
        });
    }

    for (auto& thread : threads) {
        thread.join();
    }

    ASSERT_FALSE(failed.load(std::memory_order_acquire));
    EXPECT_EQ(sum.load(std::memory_order_acquire), 4950);
}
