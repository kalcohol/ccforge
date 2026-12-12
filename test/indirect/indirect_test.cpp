#include <memory>

#include <gtest/gtest.h>

#include "../support/value_allocator.hpp"

#include <compare>
#include <concepts>
#include <functional>
#include <memory_resource>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using vocabulary_test::allocation_resource;
using vocabulary_test::value_allocator;

using Text = std::indirect<std::string>;
static_assert(std::same_as<decltype(*std::declval<Text&>()), std::string&>);
static_assert(std::same_as<decltype(*std::declval<const Text&>()), const std::string&>);
static_assert(std::same_as<decltype(*std::declval<Text&&>()), std::string&&>);
static_assert(std::same_as<decltype(*std::declval<const Text&&>()), const std::string&&>);
static_assert(std::same_as<decltype(std::declval<Text&>().operator->()), std::string*>);
static_assert(std::same_as<decltype(std::declval<const Text&>().operator->()), const std::string*>);
static_assert(!std::is_convertible_v<std::string, Text>);
static_assert(std::is_nothrow_move_constructible_v<Text>);
static_assert(std::is_nothrow_move_assignable_v<Text>);

constexpr bool constexpr_value() {
    std::indirect<int> value;
    if (value.valueless_after_move() || *value != 0) return false;
    value = 42;
    auto copy = value;
    auto moved = std::move(value);
    return value.valueless_after_move() && *copy == 42 && *moved == 42;
}

static_assert(constexpr_value());

TEST(Indirect, DeepCopyAndAssignmentReuse) {
    Text source(std::in_place, 3, 'x');
    Text copy(source);
    ASSERT_FALSE(copy.valueless_after_move());
    EXPECT_NE(std::addressof(*copy), std::addressof(*source));
    copy->append("y");
    EXPECT_EQ(*source, "xxx");

    auto* address = std::addressof(*copy);
    EXPECT_EQ(std::addressof(copy = source), std::addressof(copy));
    EXPECT_EQ(std::addressof(*copy), address);
    EXPECT_EQ(*copy, "xxx");

    EXPECT_EQ(std::addressof(copy = "different"), std::addressof(copy));
    EXPECT_EQ(std::addressof(*copy), address);
    EXPECT_EQ(*std::as_const(copy), "different");
    EXPECT_EQ(std::as_const(copy)->size(), 9u);
}

TEST(Indirect, TransfersOwnershipAndCanRestoreValuelessValue) {
    const std::vector<int> expected{2, 3, 5};
    std::indirect<std::vector<int>> source(std::in_place, {2, 3, 5});
    auto* address = std::addressof(*source);
    auto moved = std::move(source);
    ASSERT_TRUE(source.valueless_after_move());
    ASSERT_FALSE(moved.valueless_after_move());
    EXPECT_EQ(std::addressof(*moved), address);

    auto empty = source;
    EXPECT_TRUE(empty.valueless_after_move());
    decltype(source) also_empty(std::move(empty));
    EXPECT_TRUE(also_empty.valueless_after_move());

    // Use the ADL overload to exchange a valueless state with a value.
    swap(moved, source);
    ASSERT_FALSE(source.valueless_after_move());
    EXPECT_EQ(std::addressof(*source), address);
    EXPECT_TRUE(moved.valueless_after_move());
    EXPECT_EQ(*source, expected);

    source = also_empty;
    ASSERT_TRUE(source.valueless_after_move());
    source = expected;
    ASSERT_FALSE(source.valueless_after_move());
    EXPECT_EQ(*source, expected);
    source = std::move(also_empty);
    EXPECT_TRUE(source.valueless_after_move());
}

struct LessOnly {
    int rank;

    friend bool operator<(const LessOnly& lhs, const LessOnly& rhs) noexcept {
        return lhs.rank < rhs.rank;
    }
};

TEST(Indirect, ValueComparisonAndHash) {
    std::indirect lhs(3);
    std::indirect rhs(std::allocator_arg, std::allocator<int>{}, 3L);
    static_assert(std::same_as<decltype(lhs), std::indirect<int>>);
    static_assert(std::same_as<decltype(rhs), std::indirect<long>>);

    EXPECT_TRUE(lhs == rhs);
    EXPECT_TRUE(rhs == 3);
    EXPECT_TRUE(3L == lhs);
    EXPECT_TRUE(lhs < 4L);
    EXPECT_TRUE(2L < lhs);
    EXPECT_TRUE((lhs <=> rhs) == std::strong_ordering::equal);
    EXPECT_EQ(std::hash<decltype(lhs)>{}(lhs), std::hash<int>{}(3));

    auto lhs_value = std::move(lhs);
    auto rhs_value = std::move(rhs);
    EXPECT_TRUE(lhs == rhs);
    EXPECT_TRUE(lhs < rhs_value);
    EXPECT_TRUE(rhs < lhs_value);
    EXPECT_FALSE(lhs == 3);
    EXPECT_TRUE(lhs < 3);
    auto empty = lhs;
    EXPECT_EQ(std::hash<decltype(lhs)>{}(lhs), std::hash<decltype(empty)>{}(empty));

    std::indirect<LessOnly> lower(std::in_place, 1);
    std::indirect<LessOnly> higher(std::in_place, 2);
    EXPECT_TRUE((lower <=> higher) == std::weak_ordering::less);
}

struct Box {
    struct Impl;
    std::indirect<Impl> value;
};

struct Box::Impl {
    int payload;
};

TEST(Indirect, MemberCanNameAnIncompleteType) {
    Box original{std::indirect<Box::Impl>(std::in_place, 11)};
    Box copy = original;
    copy.value->payload = 17;
    EXPECT_EQ(original.value->payload, 11);
    EXPECT_EQ(std::as_const(copy).value->payload, 17);
}

TEST(Indirect, PropagatingAllocatorFollowsValue) {
    using Allocator = value_allocator<int, true, true, true>;
    using Value = std::indirect<int, Allocator>;
    static_assert(std::is_nothrow_move_assignable_v<Value>);
    static_assert(std::is_nothrow_swappable_v<Value>);
    allocation_resource first;
    allocation_resource second;
    allocation_resource selected_on_copy;
    {
        const Allocator first_allocator(&first, &selected_on_copy);
        const Allocator second_allocator(&second);
        Value source(std::allocator_arg, first_allocator, 7);
        Value copy(source);
        EXPECT_EQ(copy.get_allocator().resource(), &selected_on_copy);
        ASSERT_FALSE(copy.valueless_after_move());
        EXPECT_EQ(*copy, 7);

        Value destination(std::allocator_arg, second_allocator, source);
        EXPECT_EQ(destination.get_allocator(), second_allocator);
        destination = source;
        EXPECT_EQ(destination.get_allocator(), first_allocator);
        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(*destination, 7);
        EXPECT_TRUE(second.clean());

        auto* address = std::addressof(*source);
        Value moved(std::allocator_arg, second_allocator, 17);
        moved = std::move(source);
        EXPECT_TRUE(source.valueless_after_move());
        EXPECT_EQ(moved.get_allocator(), first_allocator);
        ASSERT_FALSE(moved.valueless_after_move());
        EXPECT_EQ(std::addressof(*moved), address);

        swap(moved, copy);
        EXPECT_EQ(moved.get_allocator().resource(), &selected_on_copy);
        EXPECT_EQ(copy.get_allocator(), first_allocator);
        ASSERT_FALSE(copy.valueless_after_move());
        EXPECT_EQ(std::addressof(*copy), address);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
    EXPECT_TRUE(selected_on_copy.clean());
}

TEST(Indirect, UnequalAllocatorMoveAcceptsMoveOnlyValue) {
    using Payload = std::unique_ptr<int>;
    using Allocator = value_allocator<Payload>;
    using Value = std::indirect<Payload, Allocator>;
    static_assert(!std::is_nothrow_move_assignable_v<Value>);
    allocation_resource first;
    allocation_resource second;
    {
        const Allocator first_allocator(&first);
        const Allocator second_allocator(&second);
        auto payload = std::make_unique<int>(21);
        const int* address = payload.get();
        Value source(std::allocator_arg, first_allocator, std::move(payload));
        Value moved(std::allocator_arg, second_allocator, std::move(source));
        EXPECT_EQ(moved.get_allocator(), second_allocator);
        ASSERT_FALSE(moved.valueless_after_move());
        EXPECT_EQ(moved->get(), address);

        Value destination(std::allocator_arg, first_allocator);
        destination = std::move(moved);
        EXPECT_EQ(destination.get_allocator(), first_allocator);
        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(destination->get(), address);
#if !defined(FORGE_TEST_PARTIAL_INDIRECT)
        // The native probe checks this postcondition separately.
        EXPECT_TRUE(source.valueless_after_move());
        EXPECT_TRUE(moved.valueless_after_move());
#endif
        moved = std::make_unique<int>(34);
        ASSERT_FALSE(moved.valueless_after_move());
        EXPECT_EQ(**moved, 34);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}

TEST(Indirect, PmrConstructsPayloadWithDestinationResource) {
    using Payload = std::pmr::vector<int>;
    using Value = std::pmr::indirect<Payload>;
    using Allocator = Value::allocator_type;
    allocation_resource first;
    allocation_resource second;
    {
        Value source(std::allocator_arg, Allocator(&first), std::in_place, {1, 2, 3});
        Value destination(std::allocator_arg, Allocator(&second), source);
        EXPECT_EQ(source->get_allocator().resource(), &first);
        EXPECT_EQ(destination.get_allocator().resource(), &second);
        EXPECT_EQ(destination->get_allocator().resource(), &second);

        source->push_back(5);
        destination = source;
        EXPECT_EQ(destination.get_allocator().resource(), &second);
        EXPECT_EQ(destination->get_allocator().resource(), &second);
        EXPECT_EQ(*destination, *source);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}

struct ConstructionError {};
struct MoveError {};

struct ThrowingValue {
    int payload;

    explicit ThrowingValue(int value) : payload(value) {}
    explicit ThrowingValue(ConstructionError) { throw ConstructionError{}; }
    ThrowingValue(const ThrowingValue&) { throw ConstructionError{}; }
    ThrowingValue(ThrowingValue&&) { throw MoveError{}; }
    ThrowingValue& operator=(const ThrowingValue&) = default;
};

TEST(Indirect, FailedConstructionAndReplacementReleaseStorage) {
    using Allocator = value_allocator<ThrowingValue>;
    using Value = std::indirect<ThrowingValue, Allocator>;
    allocation_resource first;
    allocation_resource second;
    const Allocator first_allocator(&first);
    const Allocator second_allocator(&second);
    EXPECT_THROW((Value(std::allocator_arg, first_allocator, std::in_place,
                        ConstructionError{})), ConstructionError);
    EXPECT_TRUE(first.clean());
    {
        Value source(std::allocator_arg, first_allocator, std::in_place, 7);
        Value destination(std::allocator_arg, second_allocator, std::in_place, 13);
        const auto outstanding = second.outstanding();
        EXPECT_THROW((Value(std::allocator_arg, second_allocator, source)), ConstructionError);
        EXPECT_EQ(second.outstanding(), outstanding);
        EXPECT_THROW(destination = source, ConstructionError);
        EXPECT_EQ(second.outstanding(), outstanding);
        EXPECT_THROW(destination = std::move(source), MoveError);
        EXPECT_EQ(second.outstanding(), outstanding);

        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(destination->payload, 13);
        EXPECT_EQ(destination.get_allocator(), second_allocator);
        ASSERT_FALSE(source.valueless_after_move());
        EXPECT_EQ(source->payload, 7);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}

} // namespace
