#include "forge_manual_clock.hpp"
#include <forge/async_scope.hpp>
#include <forge/async_semaphore.hpp>
#include <forge/channel.hpp>
#include <forge/scope_exit.hpp>
#include <forge/split.hpp>
#include <forge/task.hpp>
#include <forge/timer_context.hpp>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <latch>
#include <optional>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

using forge_test::manual_clock;

struct completion {
    int values = 0;
    int errors = 0;
    int stops = 0;
    std::optional<int> received;

    auto counts() const noexcept { return std::array{values, errors, stops}; }
};

constexpr std::array pending{0, 0, 0};
constexpr std::array completed{1, 0, 0};
constexpr std::array stopped{0, 0, 1};

struct recording_receiver {
    using receiver_concept = std::execution::receiver_tag;

    completion* result;
    std::inplace_stop_token token{};

    void set_value() && noexcept { ++result->values; }
    void set_value(int value) && noexcept {
        ++result->values;
        result->received = value;
    }
    void set_error(std::exception_ptr) && noexcept { ++result->errors; }
    void set_stopped() && noexcept { ++result->stops; }

    auto get_env() const noexcept {
        return std::execution::env{std::execution::prop(std::get_stop_token_t{}, token)};
    }
};

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L

template<class Clock = manual_clock>
struct timed_writes {
    Clock clock;
    std::chrono::milliseconds delay{1};
    forge::async_semaphore budget{3};
    forge::bounded_channel<int> output{1};
    std::vector<int> admitted;
    std::vector<int> awake;
    std::vector<int> accepted;
    std::array<int, 3> retired{};
};

struct write_error {};

template<class Clock>
forge::task<void> timed_write(timed_writes<Clock>& state, int id, std::size_t weight,
                              bool fail = false) {
    forge::scope_exit done{[&]() noexcept { ++state.retired[id]; }};
    [[maybe_unused]] auto quota = co_await state.budget.acquire(weight);
    state.admitted.push_back(id);
    co_await state.clock.schedule_after(state.delay);
    state.awake.push_back(id);
    if (fail) throw write_error{};
    co_await state.output.async_send(id);
    state.accepted.push_back(id);
}

TEST(ForgeManualTimeTest, ScopeDrainsTimedWritersAndReturnsAllCredits) {
    enum class action { drain, close_channel, stop_timer, stop_send, fail };
    for (auto mode : {action::drain, action::close_channel, action::stop_timer,
                      action::stop_send, action::fail}) {
        SCOPED_TRACE(static_cast<int>(mode));
        timed_writes state;
        forge::async_scope scope;
        EXPECT_TRUE(scope.spawn(timed_write(state, 0, 2)));
        EXPECT_TRUE(scope.spawn(timed_write(state, 1, 3, mode == action::fail)));
        EXPECT_TRUE(scope.spawn(timed_write(state, 2, 1)));
        scope.close();

        // One spare credit cannot bypass the writer waiting for all three.
        EXPECT_EQ(state.admitted, std::vector{0});
        state.clock.advance(1ms);
        EXPECT_EQ(state.admitted, (std::vector{0, 1}));
        EXPECT_EQ(state.accepted, std::vector{0});

        // The middle writer owns all the credits. Stop it on either side
        // of the timer callback while the channel is still full.
        state.clock.elapse(1ms);
        if (mode == action::stop_timer) scope.request_stop();
        EXPECT_TRUE(state.clock.step());
        if (mode == action::stop_send) scope.request_stop();
        if (mode == action::close_channel) state.output.close();
        const auto awake_before_drain = mode == action::stop_timer
            ? std::vector{0} : std::vector{0, 1};
        EXPECT_EQ(state.awake, awake_before_drain);
        EXPECT_EQ(state.accepted, std::vector{0});

        // Graceful close preserves the first message. An unblocked send
        // can fill the slot again and hand its permit to the last writer.
        EXPECT_EQ(state.output.try_recv(), 0);
        state.clock.advance(1ms);
        if (mode == action::drain) {
            EXPECT_EQ(state.output.try_recv(), 1);
            EXPECT_EQ(state.output.try_recv(), 2);
            EXPECT_EQ(state.accepted, (std::vector{0, 1, 2}));
        } else if (mode == action::fail) {
            EXPECT_EQ(state.output.try_recv(), 2);
            EXPECT_EQ(state.accepted, (std::vector{0, 2}));
        } else {
            EXPECT_EQ(state.accepted, std::vector{0});
        }
        EXPECT_FALSE(state.output.try_recv());
        // Stop callback order may vary. A cancelled tail must never pass
        // its timer, even if cancellation of the blocked send freed quota.
        if (mode == action::stop_send || mode == action::stop_timer) {
            EXPECT_EQ(state.awake, awake_before_drain);
        } else {
            EXPECT_EQ(state.awake, (std::vector{0, 1, 2}));
        }
        EXPECT_EQ(state.retired, (std::array{1, 1, 1}));
        EXPECT_TRUE(state.clock.empty());

        // Also drain on assertion failures before the scope's blocking wait.
        scope.shutdown();
        state.output.shutdown();
        state.clock.request_stop();
        state.clock.run_ready();
        scope.wait();
        if (mode == action::fail) {
            EXPECT_THROW(scope.rethrow_if_error(), write_error);
        } else {
            EXPECT_FALSE(scope.first_error());
        }

        completion returned;
        auto verify = std::execution::connect(std::execution::then(state.budget.acquire(3),
            [](forge::async_semaphore::permit p) { return static_cast<int>(p.weight()); }),
            recording_receiver{&returned});
        std::execution::start(verify);
        EXPECT_EQ(returned.counts(), completed);
        EXPECT_EQ(returned.received, 3);
        state.budget.close();
    }
}

TEST(ForgeManualTimeTest, BlockedWriterCompletesOnceWhenStopRacesWithReceive) {
    enum class order { stop_first, receive_first, race };
    for (auto mode : {order::stop_first, order::receive_first, order::race}) {
        SCOPED_TRACE(static_cast<int>(mode));
        timed_writes state;
        completion writer, returned;
        forge::async_scope scope;
        EXPECT_TRUE(scope.spawn(timed_write(state, 0, 2)));
        EXPECT_TRUE(scope.spawn(timed_write(state, 1, 3)
            | std::execution::then([&]() noexcept { ++writer.values; })
            | std::execution::upon_stopped([&]() noexcept { ++writer.stops; })));
        scope.close();

        // Finish both timers on the driver. The second writer now holds
        // every credit while waiting for the first message to be removed.
        state.clock.advance(2ms);
        EXPECT_TRUE(state.clock.empty());
        EXPECT_EQ(state.awake, (std::vector{0, 1}));
        EXPECT_EQ(state.accepted, std::vector{0});
        EXPECT_EQ(writer.counts(), pending);
        auto verify = std::execution::connect(std::execution::then(state.budget.acquire(3),
            [](forge::async_semaphore::permit p) { return static_cast<int>(p.weight()); }),
            recording_receiver{&returned});
        std::execution::start(verify);
        EXPECT_EQ(returned.counts(), pending);

        std::optional<int> first;
        std::latch ready{2};
        std::thread reader([&] {
            ready.arrive_and_wait();
            first = state.output.try_recv();
        });
        if (mode == order::stop_first) scope.request_stop();
        ready.arrive_and_wait();
        if (mode == order::race) scope.request_stop();
        reader.join();
        if (mode == order::receive_first) scope.request_stop();

        EXPECT_EQ(first, 0);
        EXPECT_EQ(returned.counts(), completed);
        EXPECT_EQ(returned.received, 3);
        EXPECT_EQ(state.retired, (std::array{1, 1, 0}));
        // Closing after both contenders finish must not decide the result.
        EXPECT_EQ(writer.values + writer.stops, 1);
        state.output.close();
        state.budget.close();
        scope.wait();
        EXPECT_FALSE(scope.first_error());
        if (auto second = state.output.try_recv()) {
            EXPECT_NE(mode, order::stop_first);
            EXPECT_EQ(*second, 1);
            EXPECT_EQ(writer.counts(), completed);
            EXPECT_EQ(state.accepted, (std::vector{0, 1}));
        } else {
            EXPECT_NE(mode, order::receive_first);
            EXPECT_EQ(writer.counts(), stopped);
            EXPECT_EQ(state.accepted, std::vector{0});
        }
        EXPECT_FALSE(state.output.try_recv());
    }
}

TEST(ForgeTimerDeliveryTest, DueWriterCompletesOnceWhenStopRacesWithDispatch) {
    enum class order { stop_first, dispatch_first, race };
    for (auto mode : {order::stop_first, order::dispatch_first, order::race}) {
        SCOPED_TRACE(static_cast<int>(mode));
        timed_writes<forge::timer_context> state;
        state.delay = 0ms;
        completion writer, returned;
        std::latch entered{1};
        std::latch ready{2};
        forge::async_scope blocker, scope;
        auto verify = std::execution::connect(std::execution::then(state.budget.acquire(3),
            [](forge::async_semaphore::permit p) { return static_cast<int>(p.weight()); }),
            recording_receiver{&returned});

        // Hold the only timer worker outside the writer's stop scope.
        forge::scope_exit unblock{[&]() noexcept { ready.count_down(); }};
        ASSERT_TRUE(blocker.spawn(state.clock.schedule_after(0ms)
            | std::execution::then([&]() noexcept {
                  entered.count_down();
                  ready.arrive_and_wait();
              })));
        entered.wait();
        ASSERT_TRUE(scope.spawn(timed_write(state, 0, 3)
            | std::execution::then([&]() noexcept { ++writer.values; })
            | std::execution::upon_stopped([&]() noexcept { ++writer.stops; })));
        scope.close();
        std::execution::start(verify);
        EXPECT_EQ(state.admitted, std::vector{0});
        EXPECT_TRUE(state.awake.empty());
        EXPECT_EQ(writer.counts(), pending);
        EXPECT_EQ(returned.counts(), pending);

        if (mode == order::stop_first) scope.request_stop();
        unblock.release();
        ready.arrive_and_wait();
        if (mode == order::race) scope.request_stop();
        state.clock.wait();
        if (mode == order::dispatch_first) scope.request_stop();

        EXPECT_EQ(writer.values + writer.stops, 1);
        EXPECT_EQ(returned.counts(), completed);
        EXPECT_EQ(returned.received, 3);
        EXPECT_EQ(state.retired[0], 1);
        state.output.close();
        state.budget.close();
        scope.wait();
        EXPECT_FALSE(scope.first_error());
        // Stop can also arrive after the timer but before the send.
        if (mode == order::stop_first) EXPECT_TRUE(state.awake.empty());
        if (auto message = state.output.try_recv()) {
            EXPECT_NE(mode, order::stop_first);
            EXPECT_EQ(*message, 0);
            EXPECT_EQ(writer.counts(), completed);
            EXPECT_EQ(state.awake, std::vector{0});
            EXPECT_EQ(state.accepted, std::vector{0});
        } else {
            EXPECT_NE(mode, order::dispatch_first);
            EXPECT_EQ(writer.counts(), stopped);
            EXPECT_TRUE(state.accepted.empty());
        }
        EXPECT_FALSE(state.output.try_recv());
    }
}

#endif

TEST(ForgeManualTimeTest, EqualDeadlinesStayFifoWhenSharedSenderReschedules) {
    manual_clock clock;
    std::vector<int> order;
    completion first, second, peer, later;

    auto shared = forge::split(std::execution::let_value(clock.schedule_after(2ms), [&] {
        order.push_back(1);
        return std::execution::then(clock.schedule_after(0ms), [&] {
            order.push_back(3);
            return 42;
        });
    }));
    auto first_op = std::execution::connect(shared, recording_receiver{&first});
    auto second_op = std::execution::connect(shared, recording_receiver{&second});
    auto peer_op = std::execution::connect(
        std::execution::then(clock.schedule_after(2ms), [&] { order.push_back(2); }),
        recording_receiver{&peer});
    auto later_op = std::execution::connect(
        std::execution::then(clock.schedule_after(4ms), [&] { order.push_back(4); }),
        recording_receiver{&later});

    std::execution::start(later_op);
    std::execution::start(first_op);
    std::execution::start(second_op);
    std::execution::start(peer_op);
    clock.advance(1ms);
    EXPECT_TRUE(order.empty());
    EXPECT_EQ(first.counts(), pending);
    EXPECT_EQ(second.counts(), pending);
    EXPECT_EQ(peer.counts(), pending);
    EXPECT_EQ(later.counts(), pending);

    clock.advance(3ms);
    EXPECT_EQ(order, (std::vector{1, 2, 3, 4}));
    EXPECT_EQ(first.counts(), completed);
    EXPECT_EQ(second.counts(), completed);
    EXPECT_EQ(peer.counts(), completed);
    EXPECT_EQ(later.counts(), completed);
    EXPECT_EQ(first.received, 42);
    EXPECT_EQ(second.received, 42);
}

TEST(ForgeManualTimeTest, OverdueTimersRescheduleFromDispatchTime) {
    for (bool drain_ready : {true, false}) {
        SCOPED_TRACE(drain_ready);
        manual_clock clock;
        std::vector<int> order;
        completion immediate, delayed;
        auto chain = [&](int id, auto delay) {
            return std::execution::let_value(clock.schedule_after(id * 1ms), [&, id, delay] {
                order.push_back(id);
                return std::execution::then(clock.schedule_after(delay), [&, id] {
                    order.push_back(id + 2);
                });
            });
        };
        auto first = std::execution::connect(chain(1, 0ms), recording_receiver{&immediate});
        auto second = std::execution::connect(chain(2, 1ms), recording_receiver{&delayed});
        std::execution::start(first);
        std::execution::start(second);

        clock.elapse(5ms);
        EXPECT_TRUE(order.empty());
        if (drain_ready) {
            EXPECT_EQ(clock.run_ready(), 3u);
        } else {
            clock.advance(0ms);
        }
        EXPECT_EQ(order, (std::vector{1, 2, 3}));
        EXPECT_EQ(immediate.counts(), completed);
        EXPECT_EQ(delayed.counts(), pending);
        EXPECT_FALSE(clock.step());

        clock.advance(1ms);
        EXPECT_EQ(order, (std::vector{1, 2, 3, 4}));
        EXPECT_EQ(delayed.counts(), completed);
        EXPECT_EQ(clock.run_ready(), 0u);
    }
}

TEST(ForgeManualTimeTest, InterruptBlockedSendBetweenEqualDeadlineTimers) {
    for (bool close_channel : {true, false}) {
        SCOPED_TRACE(close_channel);
        manual_clock clock;
        forge::bounded_channel<int> channel{1};
        ASSERT_TRUE(channel.try_send(1));
        std::inplace_stop_source stop;
        completion sent, received;
        auto send_op = std::execution::connect(
            std::execution::let_value(clock.schedule_after(2ms), [&] {
                return channel.async_send(2);
            }),
            recording_receiver{&sent, stop.get_token()});
        auto receive_op = std::execution::connect(
            std::execution::let_value(clock.schedule_after(2ms), [&] {
                return channel.async_recv();
            }),
            recording_receiver{&received});
        std::execution::start(send_op);
        std::execution::start(receive_op);

        clock.elapse(1ms);
        EXPECT_FALSE(clock.step());
        clock.elapse(1ms);
        EXPECT_TRUE(clock.step());
        EXPECT_EQ(sent.counts(), pending);
        EXPECT_EQ(received.counts(), pending);
        if (close_channel) {
            channel.close();
        } else {
            EXPECT_TRUE(stop.request_stop());
        }
        EXPECT_EQ(sent.counts(), stopped);
        EXPECT_EQ(received.counts(), pending);

        EXPECT_TRUE(clock.step());
        EXPECT_EQ(received.counts(), completed);
        EXPECT_EQ(received.received, 1);
        EXPECT_FALSE(channel.try_recv().has_value());
        EXPECT_EQ(sent.counts(), stopped);
        EXPECT_FALSE(clock.step());
    }
}

TEST(ForgeManualTimeTest, ChannelReceiveCompletesOnceForEitherDeadlineOrder) {
    for (bool stop_first : {true, false}) {
        SCOPED_TRACE(stop_first);
        manual_clock clock;
        forge::bounded_channel<int> channel{1};
        std::inplace_stop_source stop;
        completion received, sent, requested;

        auto receive_op = std::execution::connect(
            channel.async_recv(), recording_receiver{&received, stop.get_token()});
        auto send_op = std::execution::connect(
            std::execution::let_value(clock.schedule_after(2ms), [&] {
                return channel.async_send(42);
            }),
            recording_receiver{&sent});
        auto stop_op = std::execution::connect(
            std::execution::then(clock.schedule_after(2ms), [&] noexcept {
                EXPECT_TRUE(stop.request_stop());
            }),
            recording_receiver{&requested});

        std::execution::start(receive_op);
        if (stop_first) {
            std::execution::start(stop_op);
            std::execution::start(send_op);
        } else {
            std::execution::start(send_op);
            std::execution::start(stop_op);
        }
        clock.advance(1ms);
        EXPECT_EQ(received.counts(), pending);
        EXPECT_EQ(sent.counts(), pending);
        EXPECT_EQ(requested.counts(), pending);

        clock.advance(1ms);
        EXPECT_EQ(received.counts(), stop_first ? stopped : completed);
        EXPECT_EQ(sent.counts(), completed);
        EXPECT_EQ(requested.counts(), completed);
        if (stop_first) {
            EXPECT_FALSE(received.received.has_value());
            EXPECT_EQ(channel.try_recv(), 42);
        } else {
            EXPECT_EQ(received.received, 42);
            EXPECT_FALSE(channel.try_recv().has_value());
        }
        channel.shutdown();
        EXPECT_EQ(received.counts(), stop_first ? stopped : completed);
    }
}

TEST(ForgeManualTimeTest, AbsoluteDeadlineAndRelativeDelayStartedLate) {
    manual_clock clock;
    completion a, b;
    auto at = std::execution::connect(clock.schedule_at(clock.now() + 5ms), recording_receiver{&a});
    auto after = std::execution::connect(clock.schedule_after(5ms), recording_receiver{&b});
    clock.elapse(20ms);
    std::execution::start(after);
    std::execution::start(at);
    EXPECT_EQ(clock.run_ready(), 1u);
    EXPECT_EQ(a.values, 1);
    EXPECT_EQ(b.counts(), pending);
    clock.advance(5ms);
    EXPECT_EQ(b.values, 1);
    EXPECT_TRUE(clock.empty());
}

TEST(ForgeManualTimeTest, BetweenEqualDeadlineCallbacksStopCanStillWin) {
    for (bool first : {true, false}) {
        manual_clock clock;
        std::inplace_stop_source source;
        completion target, stopper;
        auto wait = std::execution::connect(clock.schedule_after(1ms),
                                            recording_receiver{&target, source.get_token()});
        auto stop = std::execution::connect(
            std::execution::then(clock.schedule_after(1ms), [&] { source.request_stop(); }),
            recording_receiver{&stopper});
        if (first) std::execution::start(stop);
        std::execution::start(wait);
        if (!first) std::execution::start(stop);
        clock.elapse(1ms);
        ASSERT_TRUE(clock.step());
        EXPECT_EQ(target.counts(), first ? pending : completed);
        ASSERT_TRUE(clock.step());
        EXPECT_EQ(target.counts(), first ? stopped : completed);
        EXPECT_EQ(stopper.values, 1);
        EXPECT_FALSE(clock.step());
    }
}

TEST(ForgeManualTimeTest, PreStopShutdownAndRejection) {
    manual_clock clock;
    std::inplace_stop_source source;
    source.request_stop();
    completion a, b, c;
    auto waiting = std::execution::connect(clock.schedule_after(1h), recording_receiver{&a});
    auto pre = std::execution::connect(clock.schedule_after(1h), recording_receiver{&b, source.get_token()});
    auto late = std::execution::connect(clock.schedule_after(1h), recording_receiver{&c});
    std::execution::start(waiting);
    std::execution::start(pre);
    EXPECT_EQ(b.stops, 1);
    clock.request_stop();
    std::execution::start(late);
    EXPECT_EQ(c.stops, 1);
    EXPECT_EQ(clock.run_ready(), 1u);
    EXPECT_EQ(a.stops, 1);
    EXPECT_TRUE(clock.empty());
}

TEST(ForgeManualTimeTest, SaturatesAtUpperBoundAndNeverRunsBackward) {
    manual_clock clock;
    completion a, b;
    clock.elapse(1ms);
    auto neg = std::execution::connect(clock.schedule_after(-1ms), recording_receiver{&a});
    auto far = std::execution::connect(
        clock.schedule_after(manual_clock::duration::max()), recording_receiver{&b});
    std::execution::start(far);
    std::execution::start(neg);
    clock.advance(-1ms);
    EXPECT_EQ(clock.now().time_since_epoch(), 1ms);
    EXPECT_EQ(a.values, 1);
    EXPECT_EQ(b.counts(), pending);
    clock.advance(manual_clock::duration::max());
    EXPECT_EQ(clock.now(), manual_clock::time_point::max());
    EXPECT_EQ(b.values, 1);
    EXPECT_TRUE(clock.empty());
}

} // namespace
