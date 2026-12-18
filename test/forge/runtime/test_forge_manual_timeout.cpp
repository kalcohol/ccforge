#include "forge_manual_clock.hpp"
#include <forge/io/combinators.hpp>
#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <concepts>
#include <exception>
#include <execution>
#include <optional>
#include <stop_token>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L

namespace {

namespace io = forge::io;
using namespace std::chrono_literals;
using forge_test::manual_clock;
using milliseconds = manual_clock::duration;
using read_result = io::io_result<int>;
using result = io::io_result<io::when_any_result<read_result, io::io_result<>>>;

using timer = decltype(std::declval<manual_clock&>().schedule_after(0ms));
using real_timer = decltype(std::declval<forge::timer_context&>().schedule_after(0ms));
static_assert(std::same_as<std::execution::completion_signatures_of_t<timer>,
                           std::execution::completion_signatures_of_t<real_timer>>);

struct observation {
    int completions = 0;
    bool stopped = false;
    std::optional<result> value;
};

struct receiver {
    using receiver_concept = std::execution::receiver_tag;

    observation& out;
    std::inplace_stop_token token{};

    auto get_env() const noexcept {
        return std::execution::env{std::execution::prop(std::get_stop_token, token)};
    }

    void set_value(result value) && noexcept {
        ++out.completions;
        out.value.emplace(std::move(value));
    }

    void set_stopped() && noexcept {
        ++out.completions;
        out.stopped = true;
    }

    void set_error(std::exception_ptr) && noexcept {
        ++out.completions;
        ADD_FAILURE() << "Unexpected error completion";
    }
};

read_result busy() {
    return read_result::failure(std::make_error_code(std::errc::resource_unavailable_try_again), 0);
}

template<class Timers, class Read>
auto retry(Timers& timers, Read read, std::array<milliseconds, 2> delay = {5ms, 10ms})
    -> io::io_task<read_result> {
    for (std::size_t attempt = 0; ; ++attempt) {
        auto value = read();
        if (value.error() != std::errc::resource_unavailable_try_again || attempt == delay.size())
            co_return value;
        co_await io::await_sender(timers.schedule_after(delay[attempt]));
    }
}

template<class Read>
auto timed_read(manual_clock& timers, Read read, milliseconds timeout) {
    // Substitute only the timer sender, exercising the same race and result
    // mapping as with_timeout, including the losing child's stop acknowledgement.
    auto alarm = io::__timer_await_detail::await_timer_result(timers.schedule_after(timeout));
    return io::__io_combinator_detail::with_alarm(
        retry(timers, std::move(read)), std::move(alarm), {});
}

TEST(ForgeManualTimeoutTest, BackoffUsesLogicalDeadlinesAndDrainsAlarm) {
    manual_clock timers;
    std::vector<milliseconds> attempts;
    auto read = [&] {
        attempts.push_back(timers.now().time_since_epoch());
        return attempts.size() == 3 ? read_result::success(42) : busy();
    };
    observation out;
    auto work = std::execution::connect(timed_read(timers, read, 1h), receiver{out});
    EXPECT_TRUE(attempts.empty());
    std::execution::start(work);
    timers.advance(4ms);
    EXPECT_EQ(attempts, (std::vector{0ms}));
    EXPECT_EQ(out.completions, 0);
    timers.advance(11ms);
    EXPECT_EQ(attempts, (std::vector{0ms, 5ms, 15ms}));
    ASSERT_TRUE(out.value && out.value->has_value());
    auto& payload = io::get<1>(*out.value);
    EXPECT_EQ(payload.winner, 0u);
    ASSERT_TRUE(payload.first);
    EXPECT_EQ(io::get<1>(*payload.first), 42);
    EXPECT_TRUE(timers.empty());
    timers.advance(1h);
    EXPECT_EQ(out.completions, 1);
}

TEST(ForgeManualTimeoutTest, TimeoutWaitsForRetryToAcknowledgeStop) {
    manual_clock timers;
    int reads = 0;
    observation out;
    auto work = std::execution::connect(
        timed_read(timers, [&] { ++reads; return busy(); }, 10ms), receiver{out});
    std::execution::start(work);
    timers.advance(9ms);
    EXPECT_EQ(reads, 2);
    EXPECT_EQ(out.completions, 0);
    timers.elapse(1ms);
    ASSERT_TRUE(timers.step());
    EXPECT_EQ(out.completions, 0);
    ASSERT_TRUE(timers.step());
    ASSERT_TRUE(out.value);
    EXPECT_EQ(out.value->error(), std::errc::timed_out);
    EXPECT_EQ(io::get<1>(*out.value).winner, 1u);
    EXPECT_TRUE(timers.empty());
    timers.advance(1h);
    EXPECT_EQ(reads, 2);
    EXPECT_EQ(out.completions, 1);
}

TEST(ForgeManualTimeoutTest, TiesResolveByRegistrationOrderOnTheManualClock) {
    for (auto budget : {5ms, 15ms}) {
        SCOPED_TRACE(budget.count());
        manual_clock timers;
        int reads = 0;
        observation out;
        auto read = [&] {
            return ++reads == (budget == 5ms ? 2 : 3) ? read_result::success(42) : busy();
        };
        auto work = std::execution::connect(timed_read(timers, read, budget), receiver{out});
        std::execution::start(work);
        timers.advance(budget);
        ASSERT_TRUE(out.value);
        // The first retry precedes the alarm. The next retry was enqueued afterwards.
        EXPECT_EQ(out.value->has_value(), budget == 5ms);
        if (budget == 15ms) EXPECT_EQ(out.value->error(), std::errc::timed_out);
        EXPECT_EQ(out.completions, 1);
        EXPECT_EQ(reads, 2);
        EXPECT_TRUE(timers.empty());
    }
}

TEST(ForgeManualTimeoutTest, DownstreamStopCancelsBothAndSuppressesFurtherReads) {
    manual_clock timers;
    std::inplace_stop_source source;
    int reads = 0;
    observation out;
    auto work = std::execution::connect(
        timed_read(timers, [&] { ++reads; return busy(); }, 1h), receiver{out, source.get_token()});
    std::execution::start(work);
    timers.advance(2ms);
    ASSERT_TRUE(source.request_stop());
    ASSERT_TRUE(timers.step());
    EXPECT_EQ(out.completions, 0);
    ASSERT_TRUE(timers.step());
    EXPECT_TRUE(timers.empty());
    timers.advance(2h);
    EXPECT_EQ(out.completions, 1);
    EXPECT_TRUE(out.stopped);
    EXPECT_FALSE(out.value);
    EXPECT_EQ(reads, 1);
}

TEST(ForgeManualTimeoutTest, ReadErrorsKeepTheirIdentity) {
    for (bool temporary : {true, false}) {
        manual_clock timers;
        int reads = 0;
        observation out;
        auto read = [&] {
            ++reads;
            if (temporary) return busy();
            return read_result::failure(std::make_error_code(std::errc::invalid_argument), 0);
        };
        auto work = std::execution::connect(timed_read(timers, read, 1h), receiver{out});
        std::execution::start(work);
        timers.advance(1h);
        ASSERT_TRUE(out.value);
        EXPECT_EQ(out.value->error(), temporary ? std::errc::resource_unavailable_try_again
                                                 : std::errc::invalid_argument);
        EXPECT_EQ(reads, temporary ? 3 : 1);
        EXPECT_EQ(out.completions, 1);
        EXPECT_TRUE(timers.empty());
    }
}

TEST(ForgeManualTimeoutTest, PublicTimeoutAcceptsTheSameRetryWithARealTimer) {
    forge::timer_context timers;
    int reads = 0;
    auto read = [&] { return ++reads == 2 ? read_result::success(42) : busy(); };
    auto done = std::this_thread::sync_wait(
        io::with_timeout(retry(timers, read, {0ms, 0ms}), 1h, timers));
    timers.wait();
    ASSERT_TRUE(done && std::get<0>(*done).has_value());
    auto& payload = io::get<1>(std::get<0>(*done));
    ASSERT_TRUE(payload.first);
    EXPECT_EQ(io::get<1>(*payload.first), 42);
    EXPECT_EQ(reads, 2);
}

} // namespace

#endif
