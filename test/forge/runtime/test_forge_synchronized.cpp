#include <forge/synchronized.hpp>
#include <gtest/gtest.h>

#include <concepts>
#include <latch>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

namespace {

template<class S, class F>
concept can_with_lock = requires(S&& value, F&& fn) {
    std::forward<S>(value).with_lock(std::forward<F>(fn));
};

using synchronized_int = forge::synchronized<int>;

constexpr auto increment = []<class T>(T& value) requires std::same_as<T, int> {
    ++value;
};
constexpr auto read_stored = [](const auto& value) { return value; };
constexpr auto borrow = [](auto& value) -> auto& { return value; };
constexpr auto move_ref = [](auto& value) -> auto&& { return std::move(value); };

static_assert(!std::is_copy_constructible_v<synchronized_int>);
static_assert(!std::is_copy_assignable_v<synchronized_int>);
static_assert(!std::is_move_constructible_v<synchronized_int>);
static_assert(!std::is_move_assignable_v<synchronized_int>);
static_assert(!std::is_convertible_v<int, synchronized_int>);

static_assert(can_with_lock<synchronized_int&, decltype(increment)>);
static_assert(!can_with_lock<const synchronized_int&, decltype(increment)>);
static_assert(can_with_lock<synchronized_int&, decltype(read_stored)>);
static_assert(can_with_lock<const synchronized_int&, decltype(read_stored)>);
static_assert(!can_with_lock<synchronized_int, decltype(read_stored)>);
static_assert(!can_with_lock<const synchronized_int, decltype(read_stored)>);
static_assert(!can_with_lock<synchronized_int&, decltype(borrow)>);
static_assert(!can_with_lock<const synchronized_int&, decltype(borrow)>);
static_assert(!can_with_lock<synchronized_int&, decltype(move_ref)>);
static_assert(!can_with_lock<const synchronized_int&, decltype(move_ref)>);

struct immovable {
    immovable(int lhs, int rhs) : sum(lhs + rhs) {}
    immovable(const immovable&) = delete;
    immovable(immovable&&) = delete;

    int sum;
};

static_assert(!can_with_lock<forge::synchronized<immovable>&, decltype(&immovable::sum)>);

struct observed_mutex {
    static inline thread_local bool held = false;

    void lock() {
        mutex.lock();
        held = true;
    }

    void unlock() noexcept {
        held = false;
        mutex.unlock();
    }

    std::mutex mutex;
};

} // namespace

TEST(ForgeSynchronizedTest, ConstructsAndReturnsValuesUnderLock) {
    synchronized_int zero;
    EXPECT_EQ(zero.with_lock(read_stored), 0);

    synchronized_int value{41};
    value.with_lock(increment);
    auto copy = std::as_const(value).with_lock([](auto& stored) {
        static_assert(std::same_as<decltype(stored), const int&>);
        return std::make_unique<int>(stored);
    });
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(*copy, 42);

    const forge::synchronized<immovable> in_place{std::in_place, 17, 25};
    EXPECT_EQ(in_place.with_lock([](const immovable& stored) { return stored.sum; }), 42);
}

TEST(ForgeSynchronizedTest, UnlocksWhenCallbackThrows) {
    forge::synchronized<int, observed_mutex> value;
    EXPECT_THROW(value.with_lock([](int& stored) {
        EXPECT_TRUE(observed_mutex::held);
        stored = 42;
        throw std::runtime_error{"callback"};
    }), std::runtime_error);
    ASSERT_FALSE(observed_mutex::held);

    EXPECT_EQ(std::as_const(value).with_lock([](const int& stored) {
        EXPECT_TRUE(observed_mutex::held);
        return stored;
    }), 42);
    EXPECT_FALSE(observed_mutex::held);
}

TEST(ForgeSynchronizedTest, SerializesReadersAndWriters) {
    struct counters {
        int count = 0;
        int twice_count = 0;
    };
    forge::synchronized<counters> value;
    constexpr int iterations = 1000;
    std::latch start{3};
    auto write = [&] {
        start.arrive_and_wait();
        for (int i = 0; i < iterations; ++i) {
            value.with_lock([](auto& current) {
                ++current.count;
                current.twice_count += 2;
            });
        }
    };

    bool consistent = true;
    std::thread first{write};
    std::thread second{write};
    std::thread reader{[&] {
        start.arrive_and_wait();
        for (int i = 0; i < iterations; ++i) {
            consistent &= std::as_const(value).with_lock([](const counters& current) {
                return current.twice_count == 2 * current.count;
            });
        }
    }};
    first.join();
    second.join();
    reader.join();

    EXPECT_TRUE(consistent);
    EXPECT_EQ(std::as_const(value).with_lock([](const counters& current) {
        return current.count;
    }), 2 * iterations);
}
