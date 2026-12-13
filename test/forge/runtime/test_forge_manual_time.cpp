#include <forge/channel.hpp>
#include <forge/split.hpp>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <exception>
#include <execution>
#include <optional>
#include <stop_token>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;

class manual_clock {
    using duration = std::chrono::milliseconds;

    struct event {
        void (*complete)(event&) noexcept;
        duration deadline{};
        event* next = nullptr;
    };

    duration now_{};
    event* pending_ = nullptr;

    void enqueue(event& item, duration delay) noexcept {
        item.deadline = now_ + delay;
        auto** position = &pending_;
        while (*position && (*position)->deadline <= item.deadline) {
            position = &(*position)->next;
        }
        item.next = *position;
        *position = &item;
    }

    template<class Receiver>
    struct operation : event {
        using operation_state_concept = std::execution::operation_state_tag;

        manual_clock* clock;
        duration delay;
        Receiver receiver;

        operation(manual_clock* owner, duration wait, Receiver rcvr)
            : event{[](event& item) noexcept {
                  auto& op = static_cast<operation&>(item);
                  std::execution::set_value(std::move(op.receiver));
              }},
              clock(owner), delay(wait), receiver(std::move(rcvr)) {}

        operation(const operation&) = delete;
        operation& operator=(const operation&) = delete;

        void start() & noexcept { clock->enqueue(*this, delay); }
    };

    struct timer_sender {
        using sender_concept = std::execution::sender_tag;

        manual_clock* clock;
        duration delay;

        template<class Self, class Env = std::execution::env<>>
        static constexpr auto get_completion_signatures() noexcept
            -> std::execution::completion_signatures<std::execution::set_value_t()> {
            return {};
        }

        auto get_env() const noexcept -> std::execution::env<> { return {}; }

        template<std::execution::receiver Receiver>
        auto connect(Receiver receiver) const -> operation<Receiver> {
            return {clock, delay, std::move(receiver)};
        }
    };

public:
    manual_clock() = default;
    manual_clock(const manual_clock&) = delete;
    manual_clock& operator=(const manual_clock&) = delete;

    auto schedule_after(duration delay) noexcept -> timer_sender {
        return {this, delay};
    }

    // Make timers eligible without dispatching their completions.
    void elapse(duration elapsed) noexcept { now_ += elapsed; }

    // A step fires one due timer, including any inline receiver work.
    bool step() noexcept {
        if (!pending_ || pending_->deadline > now_) return false;
        auto* item = pending_;
        pending_ = item->next;
        item->complete(*item);
        return true;
    }

    std::size_t run_ready() noexcept {
        std::size_t count = 0;
        while (step()) ++count;
        return count;
    }

    void advance(duration elapsed) noexcept {
        const auto target = now_ + elapsed;
        while (pending_ && pending_->deadline <= target) {
            // Visit each deadline, but never rewind past a prior elapse().
            if (now_ < pending_->deadline) now_ = pending_->deadline;
            step();
        }
        now_ = target;
    }
};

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

} // namespace
