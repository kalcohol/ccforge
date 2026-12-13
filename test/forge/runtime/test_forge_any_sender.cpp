#include <forge/execution_extensions.hpp>
#include <gtest/gtest.h>
#include <forge/any_sender.hpp>
#include <execution>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>

using cs_int = std::execution::completion_signatures<
    std::execution::set_value_t(int),
    std::execution::set_error_t(std::exception_ptr),
    std::execution::set_stopped_t()>;

using int_sender_t = decltype(std::execution::just(1));
using long_long_sender_t = decltype(std::execution::just(1LL));
using zero_sender_t = decltype(std::execution::just());

static_assert(std::constructible_from<
              forge::any_sender_of<cs_int>,
              int_sender_t>);
static_assert(!std::constructible_from<
              forge::any_sender_of<cs_int>,
              long_long_sender_t>);
static_assert(!std::constructible_from<
              forge::any_sender_of<cs_int>,
              zero_sender_t>);

struct sender_move_counts {
    int moves = 0;
    int destroyed = 0;
};

struct rvalue_connect_only_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_int {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        R rcvr;

        void start() & noexcept {
            std::execution::set_value(std::move(rcvr), 5);
        }
    };

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{std::move(rcvr)};
    }
};

constexpr int select_sender(rvalue_connect_only_sender) {
    return 1;
}

constexpr int select_sender(forge::any_sender_of<cs_int>) {
    return 2;
}

static_assert(std::execution::sender<rvalue_connect_only_sender>);
static_assert(!std::constructible_from<
              forge::any_sender_of<cs_int>,
              rvalue_connect_only_sender>);
static_assert(select_sender(rvalue_connect_only_sender{}) == 1);

struct tracking_sender {
    using sender_concept = std::execution::sender_tag;

    sender_move_counts* counts;
    int value;

    tracking_sender(sender_move_counts* c, int v) noexcept
        : counts(c), value(v) {}

    tracking_sender(tracking_sender&& other) noexcept
        : counts(other.counts), value(other.value) {
        ++counts->moves;
    }

    tracking_sender(const tracking_sender&) = delete;

    ~tracking_sender() {
        if (counts) {
            ++counts->destroyed;
        }
    }

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_int {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        int value;
        R rcvr;

        void start() & noexcept {
            std::execution::set_value(std::move(rcvr), value);
        }
    };

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{value, std::move(rcvr)};
    }
};

struct throwing_move_sender {
    using sender_concept = std::execution::sender_tag;

    sender_move_counts* counts;
    int value;

    throwing_move_sender(sender_move_counts* c, int v) noexcept
        : counts(c), value(v) {}

    throwing_move_sender(throwing_move_sender&& other)
        : counts(other.counts), value(other.value) {
        ++counts->moves;
    }

    throwing_move_sender(const throwing_move_sender&) = delete;

    ~throwing_move_sender() {
        if (counts) {
            ++counts->destroyed;
        }
    }

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_int {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        int value;
        R rcvr;

        void start() & noexcept {
            std::execution::set_value(std::move(rcvr), value);
        }
    };

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{value, std::move(rcvr)};
    }
};

static_assert(!std::is_nothrow_move_constructible_v<throwing_move_sender>);

struct alignas(64) over_aligned_sender {
    using sender_concept = std::execution::sender_tag;

    sender_move_counts* counts;
    int value;
    char padding[64]{};

    over_aligned_sender(sender_move_counts* c, int v) noexcept
        : counts(c), value(v) {}

    over_aligned_sender(over_aligned_sender&& other) noexcept
        : counts(other.counts), value(other.value) {
        ++counts->moves;
    }

    over_aligned_sender(const over_aligned_sender&) = delete;

    ~over_aligned_sender() {
        if (counts) {
            ++counts->destroyed;
        }
    }

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_int {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        int value;
        R rcvr;

        void start() & noexcept {
            std::execution::set_value(std::move(rcvr), value);
        }
    };

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{value, std::move(rcvr)};
    }
};

static_assert(alignof(over_aligned_sender) > alignof(std::max_align_t));

enum class consuming_completion { value, error, stopped, connect_error };

template<consuming_completion Completion>
struct consuming_sender {
    using sender_concept = std::execution::sender_tag;

    std::unique_ptr<int> value = std::make_unique<int>(47);
    int* connections;

    explicit consuming_sender(int* count) : connections(count) {}
    consuming_sender(consuming_sender&&) = default;
    consuming_sender(const consuming_sender&) = delete;

    // An lvalue signature query would hide this sender from erasure.
    template<class Self, class Env = std::execution::env<>>
        requires (!std::is_lvalue_reference_v<Self>)
    static constexpr auto get_completion_signatures() noexcept -> cs_int { return {}; }

    auto get_env() const noexcept -> forge::empty_env { return {}; }

    template<std::execution::receiver R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;
        std::unique_ptr<int> value;
        R rcvr;

        void start() & noexcept {
            if constexpr (Completion == consuming_completion::error) {
                std::execution::set_error(std::move(rcvr),
                    std::make_exception_ptr(std::runtime_error("consuming sender")));
            } else if constexpr (Completion == consuming_completion::stopped) {
                std::execution::set_stopped(std::move(rcvr));
            } else {
                std::execution::set_value(std::move(rcvr), int(*value));
            }
        }
    };

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> op<R> {
        ++*connections;
        if constexpr (Completion == consuming_completion::connect_error) {
            throw std::runtime_error("consuming connect");
        }
        return {std::move(value), std::move(rcvr)};
    }
};

static_assert(std::constructible_from<forge::any_sender_of<cs_int>, tracking_sender>);
static_assert(std::constructible_from<forge::any_sender_of<cs_int>, throwing_move_sender>);
static_assert(std::constructible_from<forge::any_sender_of<cs_int>, over_aligned_sender>);
static_assert(std::constructible_from<forge::any_sender_of<cs_int>,
    consuming_sender<consuming_completion::value>>);
static_assert(!std::constructible_from<forge::any_sender_of<cs_int>, tracking_sender&>);
static_assert(std::execution::sender_in<tracking_sender, forge::empty_env>);
static_assert(!std::execution::sender_in<tracking_sender&, forge::empty_env>);

TEST(AnySenderTest, DefaultEmptyThrowsOnSyncWait) {
    forge::any_sender_of<cs_int> erased;

    EXPECT_FALSE(bool(erased));
    EXPECT_THROW((void)erased.sync_wait(), std::runtime_error);
}

TEST(AnySenderTest, SyncWaitRunsStoredSender) {
    forge::any_sender_of<cs_int> erased = std::execution::just(42);

    auto result = erased.sync_wait();

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
    EXPECT_TRUE(bool(erased));
    auto repeated = erased.sync_wait();
    ASSERT_TRUE(repeated.has_value());
    EXPECT_EQ(std::get<0>(*repeated), 42);
}

TEST(AnySenderTest, MoveOnlySyncWaitConsumesStorageOnce) {
    int connections = 0;
    forge::any_sender_of<cs_int> erased =
        consuming_sender<consuming_completion::value>{&connections};
    auto result = erased.sync_wait();
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 47);
    EXPECT_FALSE(bool(erased));
    EXPECT_THROW((void)erased.sync_wait(), std::runtime_error);
    EXPECT_EQ(connections, 1);
}

TEST(AnySenderTest, MoveOnlyStoppedWaitEmptiesStorage) {
    int connections = 0;
    forge::any_sender_of<cs_int> erased =
        consuming_sender<consuming_completion::stopped>{&connections};
    EXPECT_FALSE(erased.sync_wait().has_value());
    EXPECT_FALSE(bool(erased));
    EXPECT_THROW((void)erased.sync_wait(), std::runtime_error);
    EXPECT_EQ(connections, 1);
}

TEST(AnySenderTest, MoveOnlyErrorAndConnectFailureEmptyStorage) {
    int connections = 0;
    forge::any_sender_of<cs_int> error =
        consuming_sender<consuming_completion::error>{&connections};
    EXPECT_THROW((void)error.sync_wait(), std::runtime_error);
    EXPECT_FALSE(bool(error));
    EXPECT_THROW((void)error.sync_wait(), std::runtime_error);
    EXPECT_EQ(connections, 1);

    forge::any_sender_of<cs_int> connect_error =
        consuming_sender<consuming_completion::connect_error>{&connections};
    EXPECT_THROW((void)connect_error.sync_wait(), std::runtime_error);
    EXPECT_FALSE(bool(connect_error));
    EXPECT_THROW((void)connect_error.sync_wait(), std::runtime_error);
    EXPECT_EQ(connections, 2);
}

using cs_empty = std::execution::completion_signatures<
    std::execution::set_value_t(),
    std::execution::set_error_t(int),
    std::execution::set_stopped_t()>;

static_assert(&forge::sync_wait == &std::this_thread::sync_wait);
static_assert(!std::constructible_from<forge::any_sender_of<cs_empty>,
    decltype(std::execution::just_stopped())>);
static_assert(!std::constructible_from<forge::any_sender_of<cs_empty>,
    decltype(std::execution::just_error(42))>);

struct multi_shape_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(int),
            std::execution::set_value_t(const int&)> { return {}; }

    template<std::execution::receiver R>
    auto connect(R r) const {
        return std::execution::connect(std::execution::just(42), std::move(r));
    }
};

static_assert(!std::constructible_from<forge::any_sender_of<cs_int>, multi_shape_sender>);

template<class E>
struct const_ref_error_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(int), std::execution::set_error_t(const E&)> { return {}; }

    template<class R>
    struct operation {
        using operation_state_concept = std::execution::operation_state_tag;
        R receiver;
        E error{};

        void start() & noexcept {
            std::execution::set_error(std::move(receiver), std::as_const(error));
        }
    };

    template<std::execution::receiver R>
    auto connect(R r) const -> operation<R> { return {std::move(r)}; }
};

struct deleted_mutable_copy_error {
    deleted_mutable_copy_error() = default;
    deleted_mutable_copy_error(const deleted_mutable_copy_error&) = default;
    deleted_mutable_copy_error(deleted_mutable_copy_error&) = delete;
};

static_assert(std::constructible_from<forge::any_sender_of<cs_int>, const_ref_error_sender<int>>);
static_assert(!std::constructible_from<forge::any_sender_of<cs_int>,
    const_ref_error_sender<std::unique_ptr<int>>>);
static_assert(!std::constructible_from<forge::any_sender_of<cs_int>,
    const_ref_error_sender<deleted_mutable_copy_error>>);

template<class E>
struct mutable_ref_error_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(int), std::execution::set_error_t(E&)> { return {}; }

    template<class R>
    struct operation {
        using operation_state_concept = std::execution::operation_state_tag;
        R receiver;
        E error{};

        void start() & noexcept {
            std::execution::set_error(std::move(receiver), error);
        }
    };

    template<std::execution::receiver R>
    auto connect(R r) const -> operation<R> { return {std::move(r)}; }
};

struct deleted_const_copy_error {
    deleted_const_copy_error() = default;
    deleted_const_copy_error(deleted_const_copy_error&) = default;
    deleted_const_copy_error(const deleted_const_copy_error&) = delete;
};

static_assert(!std::constructible_from<forge::any_sender_of<cs_int>,
    mutable_ref_error_sender<deleted_const_copy_error>>);

template<bool RequireEmptyReceiver>
struct receiver_sensitive_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_int { return {}; }

    template<std::execution::receiver R>
        requires (std::is_empty_v<R> == RequireEmptyReceiver)
    auto connect(R receiver) const {
        return std::execution::connect(std::execution::just(23), std::move(receiver));
    }
};

static_assert(!std::constructible_from<forge::any_sender_of<cs_int>, receiver_sensitive_sender<true>>);
static_assert(std::constructible_from<forge::any_sender_of<cs_int>, receiver_sensitive_sender<false>>);

TEST(AnySenderTest, ProbesTheReceiverUsedForConsumption) {
    forge::any_sender_of<cs_int> erased = receiver_sensitive_sender<false>{};
    EXPECT_EQ(erased.sync_wait(), std::optional{std::tuple{23}});
}

template<bool Stop>
struct empty_value_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> cs_empty { return {}; }

    template<class R>
    struct operation {
        using operation_state_concept = std::execution::operation_state_tag;
        R receiver;

        operation(R r) : receiver(std::move(r)) {}
        operation(const operation&) = delete;

        void start() & noexcept {
            if constexpr (Stop) {
                std::execution::set_stopped(std::move(receiver));
            } else {
                std::execution::set_error(std::move(receiver), 42);
            }
        }
    };

    template<std::execution::receiver R>
    auto connect(R r) const -> operation<R> { return operation<R>(std::move(r)); }
};

TEST(AnySenderTest, SyncWaitPreservesStopped) {
    forge::any_sender_of<cs_empty> erased = empty_value_sender<true>{};
    auto result = erased.sync_wait();

    static_assert(std::is_same_v<decltype(result), std::optional<std::tuple<>>>);
    EXPECT_FALSE(result.has_value());
}

TEST(AnySenderTest, SyncWaitPreservesError) {
    forge::any_sender_of<cs_empty> erased = empty_value_sender<false>{};

    try {
        (void)erased.sync_wait();
        FAIL() << "Expected the stored error";
    } catch (int error) {
        EXPECT_EQ(error, 42);
    }
}

// [exec.snd.transform] runs the completion and start transforms. Each
// [exec.domain.default] fallback materializes a move-only rvalue once.
static void expect_consumed(const sender_move_counts& counts, int storage_moves) {
    constexpr int transform_moves = 2;
    EXPECT_EQ(counts.moves, storage_moves + transform_moves);
    EXPECT_EQ(counts.destroyed, storage_moves + transform_moves + 1);
}

TEST(AnySenderTest, MoveConstructsSmallObjectStorageSender) {
    sender_move_counts counts;

    {
        forge::any_sender_of<cs_int> erased = tracking_sender{&counts, 17};
        EXPECT_EQ(counts.moves, 1);
        EXPECT_EQ(counts.destroyed, 1);

        forge::any_sender_of<cs_int> moved(std::move(erased));
        EXPECT_EQ(counts.moves, 2);
        EXPECT_EQ(counts.destroyed, 2);

        auto result = moved.sync_wait();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), 17);
        EXPECT_FALSE(bool(moved));
        expect_consumed(counts, 2);
    }

    expect_consumed(counts, 2);
}

TEST(AnySenderTest, MoveAssignsSmallObjectStorageSender) {
    sender_move_counts counts;

    {
        forge::any_sender_of<cs_int> first = tracking_sender{&counts, 21};
        forge::any_sender_of<cs_int> second = std::execution::just(1);

        second = std::move(first);
        EXPECT_FALSE(bool(first));
        EXPECT_EQ(counts.moves, 2);
        EXPECT_EQ(counts.destroyed, 2);

        auto result = second.sync_wait();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), 21);
        EXPECT_FALSE(bool(second));
    }

    expect_consumed(counts, 2);
}

TEST(AnySenderTest, ThrowingMoveSmallSenderUsesHeapFallback) {
    sender_move_counts counts;

    {
        forge::any_sender_of<cs_int> erased =
            throwing_move_sender{&counts, 29};
        EXPECT_EQ(counts.moves, 1);
        EXPECT_EQ(counts.destroyed, 1);

        forge::any_sender_of<cs_int> moved(std::move(erased));
        EXPECT_FALSE(bool(erased));
        EXPECT_EQ(counts.moves, 1);

        auto result = moved.sync_wait();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), 29);
        EXPECT_FALSE(bool(moved));
        expect_consumed(counts, 1);
    }

    expect_consumed(counts, 1);
}

TEST(AnySenderTest, DestroysOverAlignedHeapFallbackSender) {
    sender_move_counts counts;

    {
        forge::any_sender_of<cs_int> erased =
            over_aligned_sender{&counts, 33};
        EXPECT_EQ(counts.moves, 1);
        EXPECT_EQ(counts.destroyed, 1);
        auto result = erased.sync_wait();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), 33);
        EXPECT_FALSE(bool(erased));
        expect_consumed(counts, 1);
    }

    expect_consumed(counts, 1);
}
