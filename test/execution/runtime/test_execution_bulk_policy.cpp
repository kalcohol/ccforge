#include <execution>
#include <gtest/gtest.h>

#include "../bulk_policy_probe.hpp"

#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

enum class capture { lvalue, const_lvalue, rvalue, const_rvalue };
template<capture Category, class T>
decltype(auto) pass_as(T& value) {
    if constexpr (Category == capture::lvalue) return (value);
    if constexpr (Category == capture::const_lvalue) return std::as_const(value);
    if constexpr (Category == capture::rvalue) return std::move(value);
    if constexpr (Category == capture::const_rvalue) return std::move(std::as_const(value));
}

using namespace bulk_policy_probe;

struct counted_callback : copyable_policy {
    using copyable_policy::copyable_policy;
    counted_callback(counted_callback& other) noexcept : copyable_policy(other) {}
    counted_callback(const counted_callback& other) noexcept : copyable_policy(other) {}
    counted_callback(counted_callback&& other) noexcept : copyable_policy(std::move(other)) {}
    counted_callback(const counted_callback&& other) noexcept : copyable_policy(std::move(other)) {}
    void operator()(int, int&) const noexcept {}
    void operator()(int, int, int&) const noexcept {}
};

template<capture Category, class Tag>
void check_direct_capture(Tag) {
    policy_state policy_counts, callable_counts;
    copyable_policy policy{policy_counts};
    counted_callback fn{callable_counts};
    auto s = ex::__forge_bulk::__make_bulk<Tag>(
        ex::just(10), pass_as<Category>(policy), 3, pass_as<Category>(fn));
    static_assert(ex::sender_in<decltype(s), ex::env<>>);
    auto& [tag, data, child] = s;
    auto& [p, n, f] = data;
    EXPECT_NE(std::addressof(policy), std::addressof(p));
    EXPECT_NE(std::addressof(fn), std::addressof(f));
    EXPECT_EQ(n, 3);
    std::array<int, 4> expected{};
    ++expected[static_cast<std::size_t>(Category)];
    ++expected[static_cast<std::size_t>(capture::rvalue)]; // data moved into sender
    EXPECT_EQ(policy_counts.constructions, expected);
    EXPECT_EQ(callable_counts.constructions, expected);
}

template<bool Chunked, category Category, bool Pipe>
void check_owned() {
    policy_state state;
    int calls = 0;
    {
        bound_t<Chunked, copyable_policy> bound{
            {}, copyable_policy{state}, 3, callback<Chunked>{&calls}};
        ASSERT_EQ(state.alive, 1);
        state.constructions = {};
        auto sender = apply<Category, Pipe>(bound);
        static_assert(std::same_as<stored_policy_t<decltype(sender)>, copyable_policy>);
        EXPECT_EQ(state.alive, 2);
        for (std::size_t i = 0; i != state.constructions.size(); ++i) {
            EXPECT_EQ(state.constructions[i], (i == static_cast<std::size_t>(Category) ? 1 : 0) +
                      (i == static_cast<std::size_t>(category::rvalue) ? 1 : 0));
        }
        EXPECT_NE(std::addressof(sender.__policy), std::addressof(bound.__policy_));
        bound.__policy_.value = 99;
        EXPECT_EQ(sender.__policy.value, 7);
        auto copy = sender;
        auto moved = std::move(copy);
        EXPECT_EQ(moved.__policy.value, 7);
        auto result = std::this_thread::sync_wait(std::move(moved));
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), 13);
        EXPECT_EQ(calls, Chunked ? 1 : 3);
    }
    EXPECT_EQ(state.alive, 0);
}

template<bool Chunked, category Category, bool Pipe, class Policy>
void check_borrowed(int shape) {
    policy_state state;
    int calls = 0;
    {
        bound_t<Chunked, Policy> bound{{}, Policy{state}, shape, callback<Chunked>{&calls}};
        ASSERT_EQ(state.alive, 1);
        state.constructions = {};
        auto sender = apply<Category, Pipe>(bound);
        static_assert(std::same_as<stored_policy_t<decltype(sender)>, const Policy&>);
        EXPECT_EQ(std::addressof(sender.__policy), std::addressof(bound.__policy_));
        bound.__policy_.value = 99;
        EXPECT_EQ(sender.__policy.value, 99);
        auto copy = sender;
        auto moved = std::move(copy);
        EXPECT_EQ(std::addressof(copy.__policy), std::addressof(bound.__policy_));
        EXPECT_EQ(std::addressof(moved.__policy), std::addressof(bound.__policy_));
        EXPECT_EQ(state.alive, 1);
        EXPECT_EQ(state.constructions, (std::array<int, 4>{}));
        auto result = std::this_thread::sync_wait(std::move(moved));
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(std::get<0>(*result), shape > 0 ? 13 : 10);
        EXPECT_EQ(calls, shape > 0 ? (Chunked ? 1 : 3) : 0);
        EXPECT_EQ(state.alive, 1);
        EXPECT_EQ(state.constructions, (std::array<int, 4>{}));
    }
    EXPECT_EQ(state.alive, 0);
}

template<bool Chunked, bool Pipe>
void check_owned_categories() {
    check_owned<Chunked, category::lvalue, Pipe>();
    check_owned<Chunked, category::const_lvalue, Pipe>();
    check_owned<Chunked, category::rvalue, Pipe>();
    check_owned<Chunked, category::const_rvalue, Pipe>();
}

template<bool Chunked, bool Pipe, class Policy>
void check_borrowed_categories() {
    for (int shape : {3, 0, -1}) {
        SCOPED_TRACE(shape);
        check_borrowed<Chunked, category::lvalue, Pipe, Policy>(shape);
        check_borrowed<Chunked, category::const_lvalue, Pipe, Policy>(shape);
        check_borrowed<Chunked, category::rvalue, Pipe, Policy>(shape);
        check_borrowed<Chunked, category::const_rvalue, Pipe, Policy>(shape);
    }
}

} // namespace

TEST(ExecutionBulkPolicy, CopyableImplementationPoliciesOwnExactCvrefCopies) {
    check_owned_categories<false, false>();
    check_owned_categories<false, true>();
    check_owned_categories<true, false>();
    check_owned_categories<true, true>();
}

TEST(ExecutionBulkPolicy, MoveOnlyImplementationPoliciesRemainBorrowed) {
    check_borrowed_categories<false, false, move_only_policy>();
    check_borrowed_categories<false, true, move_only_policy>();
    check_borrowed_categories<true, false, move_only_policy>();
    check_borrowed_categories<true, true, move_only_policy>();
}

TEST(ExecutionBulkPolicy, ImmovableImplementationPoliciesRemainBorrowed) {
    check_borrowed_categories<false, false, immovable_policy>();
    check_borrowed_categories<false, true, immovable_policy>();
    check_borrowed_categories<true, false, immovable_policy>();
    check_borrowed_categories<true, true, immovable_policy>();
}

TEST(ExecutionBulkPolicy, ExplicitCopyIsNotTheCopyConstructibleConcept) {
    bound_t<false, explicit_copy_policy> bound{{}, explicit_copy_policy{}, 3, {}};
    auto sender = bound(ex::just(10));
    static_assert(std::same_as<stored_policy_t<decltype(sender)>, const explicit_copy_policy&>);
    EXPECT_EQ(std::addressof(sender.__policy), std::addressof(bound.__policy_));
    auto result = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 13);
}

TEST(ExecutionBulkPolicy, ThrowingCopiesAreNotReplacedByBorrowing) {
    bool should_throw = false;
    bound_t<false, throwing_copy_policy> bound{{}, throwing_copy_policy{should_throw}, 3, {}};
    should_throw = true;
    EXPECT_THROW((void)bound(ex::just(10)), policy_failure);
    EXPECT_THROW((void)(ex::just(10) | std::as_const(bound)), policy_failure);
    should_throw = false;
    auto result = std::this_thread::sync_wait(bound(ex::just(10)));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 13);
}

TEST(ExecutionBulkPolicy, DirectCaptureAndProductMoveAreSeparate) {
    auto check = [](auto tag) {
        check_direct_capture<capture::lvalue>(tag);
        check_direct_capture<capture::const_lvalue>(tag);
        check_direct_capture<capture::rvalue>(tag);
        check_direct_capture<capture::const_rvalue>(tag);
    };
    check(ex::bulk);
    check(ex::bulk_chunked);
    check(ex::bulk_unchunked);
}
