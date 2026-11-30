// Public bulk calls with the native execution policy objects. This source is
// registered only in a mode whose native library provides the objects, and it
// does not compile anywhere else, so the test cannot pass without its cases.
#include <execution>
#include <gtest/gtest.h>

#include "../bulk_policy_probe.hpp"
#include "native_policy_config.hpp"

#include <concepts>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

static_assert(FORGE_NATIVE_EXECUTION_POLICY_OBJECTS,
    "Register this source only where native execution policy objects exist");
// The pipe form needs a copyable policy ([exec.adapt.obj]). Where the native
// policies are not copyable, a configure probe pins the rejection instead.
static_assert(std::constructible_from<std::execution::parallel_policy, const std::execution::parallel_policy&> ==
              bool(FORGE_TEST_EXPECT_POLICY_COPYABLE));

namespace {

using namespace bulk_policy_probe;

struct volatile_callback {
    int* calls;
    explicit volatile_callback(int& n) noexcept : calls(&n) {}
    volatile_callback(volatile_callback&) = default;
    volatile_callback(const volatile_callback&) = default;
    explicit volatile_callback(volatile volatile_callback& other) noexcept : calls(other.calls) {}
    void operator()(int, int&) const noexcept { ++*calls; }
};

template<class Algo, class Policy, class Fn>
void check_native(Algo algo, const Policy& policy, Fn fn) {
    auto sender = algo(ex::just(10), policy, 3, fn);
    auto& [tag, data, child] = sender;
    auto& [bound_policy, shape, fn_in_sender] = data;
    using S = decltype(sender);
    using stored = decltype(bound_policy);
    static_assert(std::same_as<ex::tag_of_t<S>, Algo>);
    static_assert(std::same_as<decltype(tag), Algo>);
    static_assert(std::same_as<decltype(shape), int>);
    static_assert(std::same_as<decltype(fn_in_sender), Fn>);
    EXPECT_EQ(shape, 3);
    if constexpr (std::copy_constructible<Policy>) {
        static_assert(std::same_as<stored, Policy>);
        EXPECT_NE(std::addressof(bound_policy), std::addressof(policy));
    } else {
        static_assert(std::same_as<stored, const Policy&>);
        EXPECT_EQ(std::addressof(bound_policy), std::addressof(policy));
    }
    auto result = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 13);
    if constexpr (std::constructible_from<Policy, const Policy&>) {
        auto bound = algo(policy, 3, fn);
        static_assert(std::same_as<decltype(bound.__policy_), Policy>);
        auto from_bound = ex::just(10) | bound;
        static_assert(std::same_as<decltype(from_bound), S>);
        auto bound_result = std::this_thread::sync_wait(std::move(from_bound));
        ASSERT_TRUE(bound_result.has_value());
        EXPECT_EQ(std::get<0>(*bound_result), 13);
    }
}

template<class Policy>
void check_native_policy(const Policy& policy) {
    static_assert(std::is_execution_policy_v<Policy>);
    check_native(ex::bulk, policy, callback<false>{});
    check_native(ex::bulk_unchunked, policy, callback<false>{});
    check_native(ex::bulk_chunked, policy, callback<true>{});
}

template<class Algo, class Policy>
void check_volatile_binding(Algo algo, const Policy& policy) {
    if constexpr (std::constructible_from<Policy, const Policy&>) {
        int calls = 0;
        volatile volatile_callback fn{calls};
        auto closure = algo(policy, 1, fn);
        auto result = std::this_thread::sync_wait(ex::just(1) | closure);
        ASSERT_TRUE(result);
        EXPECT_EQ(calls, 1);
    } else {
        GTEST_SKIP() << "Native policy cannot be bound to the closure";
    }
}

template<class Policy>
void check_closure_assignment(const Policy& policy) {
    if constexpr (std::constructible_from<Policy, const Policy&>) {
        auto check = [&]<class Algo, class Fn>(Algo algo, Fn fn, int expected) {
            auto closure = algo(policy, 3, fn);
            closure = algo(policy, 4, Fn{});
            auto result = std::this_thread::sync_wait(ex::just(10) | closure);
            ASSERT_TRUE(result);
            EXPECT_EQ(std::get<0>(*result), expected);
        };
        check(ex::bulk, callback<false>{}, 16);
        check(ex::bulk_unchunked, callback<false>{}, 16);
        check(ex::bulk_chunked, callback<true>{}, 14);
    } else {
        GTEST_SKIP() << "Native policy cannot be bound to the closure";
    }
}

} // namespace

TEST(ExecutionBulkNativePolicy, Seq) { check_native_policy(ex::seq); }
TEST(ExecutionBulkNativePolicy, Par) { check_native_policy(ex::par); }
TEST(ExecutionBulkNativePolicy, ParUnseq) { check_native_policy(ex::par_unseq); }
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
TEST(ExecutionBulkNativePolicy, Unseq) { check_native_policy(ex::unseq); }
#endif

TEST(ExecutionBulkNativePolicy, UnchunkedVisitsEveryIndexInOrder) {
    std::vector<int> indexes;

    auto sndr = ex::bulk_unchunked(ex::just(5), ex::seq, 3, [&indexes](int index, int& value) {
        indexes.push_back(index);
        value += index;
    });
    auto result = std::this_thread::sync_wait(std::move(sndr));

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(indexes, (std::vector<int>{0, 1, 2}));
    EXPECT_EQ(std::get<0>(*result), 8);
}

TEST(ExecutionBulkNativePolicy, ChunkedUsesOneSerialChunk) {
    int calls = 0;

    auto sndr = ex::bulk_chunked(ex::just(2), ex::par, 4, [&calls](int begin, int end, int& value) {
        ++calls;
        value += end - begin;
    });
    auto result = std::this_thread::sync_wait(std::move(sndr));

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(std::get<0>(*result), 6);
}

TEST(ExecutionBulkNativePolicy, BoundCallableAdmitsExplicitVolatileCapture) {
    check_volatile_binding(ex::bulk, ex::seq);
}

TEST(ExecutionBulkNativePolicy, BoundClosureIsAssignableAcrossCallableInputCategories) {
    check_closure_assignment(ex::seq);
}
