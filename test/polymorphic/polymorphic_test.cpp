#include <memory>

#include <gtest/gtest.h>

#include "../support/value_allocator.hpp"

#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <memory_resource>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

using vocabulary_test::allocation_resource;
using vocabulary_test::value_allocator;

class Payload {
public:
    virtual int value() const = 0;
    virtual void set_value(int value) = 0;

protected:
    ~Payload() = default;
};

class Prefix {
public:
    virtual int tag() const { return 123; }

protected:
    ~Prefix() = default;
};

class alignas(64) Counter final : public Prefix, public Payload {
public:
    explicit Counter(int initial_value, int bias = 0) : value_(initial_value), bias_(bias) {}

    int value() const override { return value_ + bias_; }
    void set_value(int value) override { value_ = value - bias_; }

private:
    int value_;
    const int bias_;
};

class Sequence final : public Payload {
public:
    Sequence(std::initializer_list<int> values, int index) : values_(values), index_(index) {}

    int value() const override { return values_[index_]; }
    void set_value(int value) override { values_[index_] = value; }

private:
    std::vector<int> values_;
    std::size_t index_;
};

using Value = std::polymorphic<Payload>;
static_assert(std::same_as<decltype(*std::declval<Value&>()), Payload&>);
static_assert(std::same_as<decltype(*std::declval<const Value&>()), const Payload&>);
static_assert(std::same_as<decltype(*std::declval<Value&&>()), Payload&>);
static_assert(std::same_as<decltype(*std::declval<const Value&&>()), const Payload&>);
static_assert(std::same_as<decltype(std::declval<Value&>().operator->()), Payload*>);
static_assert(std::same_as<decltype(std::declval<const Value&>().operator->()), const Payload*>);
static_assert(std::is_constructible_v<Value, Counter>);
static_assert(!std::is_convertible_v<Counter, Value>);
static_assert(!std::is_assignable_v<Value&, Counter>);
static_assert(!std::is_copy_assignable_v<Counter>);
static_assert(!std::has_virtual_destructor_v<Payload>);
static_assert(std::is_nothrow_move_constructible_v<Value>);
static_assert(std::is_nothrow_move_assignable_v<Value>);

TEST(Polymorphic, CopiesAndAssignmentsPreserveCompleteDerivedType) {
    Counter initial(7, 2);
    Value original(initial);
    Value copy(original);
    ASSERT_FALSE(copy.valueless_after_move());
    const auto* cloned = dynamic_cast<const Counter*>(std::as_const(copy).operator->());
    ASSERT_NE(cloned, nullptr);
    EXPECT_EQ(cloned->tag(), 123);
    EXPECT_NE(std::addressof(*original), std::addressof(*copy));
    copy->set_value(11);
    EXPECT_EQ(initial.value(), 9);
    EXPECT_EQ(std::as_const(original)->value(), 9);
    EXPECT_EQ((*copy).value(), 11);

    Value destination(std::in_place_type<Sequence>, {3, 5, 7}, 1);
    EXPECT_EQ(destination->value(), 5);
    EXPECT_EQ(std::addressof(destination = copy), std::addressof(destination));
    ASSERT_FALSE(destination.valueless_after_move());
    EXPECT_EQ(destination->value(), 11);
    EXPECT_NE(dynamic_cast<const Counter*>(std::as_const(destination).operator->()), nullptr);
    destination->set_value(13);
    EXPECT_EQ(copy->value(), 11);
}

TEST(Polymorphic, MoveAndSwapCanTransferAValuelessState) {
    Value original(std::in_place_type<Counter>, 17);
    Value moved(std::move(original));
    ASSERT_FALSE(moved.valueless_after_move());
    EXPECT_EQ(moved->value(), 17);

    Value destination(std::in_place_type<Sequence>, {1, 2, 3}, 0);
    destination = std::move(moved);
    ASSERT_TRUE(moved.valueless_after_move());
    ASSERT_FALSE(destination.valueless_after_move());
    EXPECT_EQ(destination->value(), 17);
    EXPECT_NE(dynamic_cast<const Counter*>(std::as_const(destination).operator->()), nullptr);

    Value empty(moved);
    EXPECT_TRUE(empty.valueless_after_move());
    Value also_empty(std::move(empty));
    EXPECT_TRUE(also_empty.valueless_after_move());
    swap(destination, moved);
    EXPECT_TRUE(destination.valueless_after_move());
    ASSERT_FALSE(moved.valueless_after_move());
    EXPECT_EQ(moved->value(), 17);
    moved = also_empty;
    ASSERT_TRUE(moved.valueless_after_move());
    moved = Value(std::in_place_type<Counter>, 21);
    ASSERT_FALSE(moved.valueless_after_move());
    EXPECT_EQ(moved->value(), 21);
}

struct Box {
    struct Impl;
    std::polymorphic<Impl> value;
};

struct Box::Impl {
    int payload = 0;
};

TEST(Polymorphic, MemberCanNameAnIncompleteType) {
    Box original{std::polymorphic<Box::Impl>()};
    ASSERT_FALSE(original.value.valueless_after_move());
    EXPECT_EQ(original.value->payload, 0);
    original.value->payload = 11;
    Box copy = original;
    copy.value->payload = 17;
    EXPECT_EQ(original.value->payload, 11);
    EXPECT_EQ(std::as_const(copy).value->payload, 17);
}

TEST(Polymorphic, PropagatingAllocatorFollowsValue) {
    using Allocator = value_allocator<Payload, true, true, true>;
    using AllocatedValue = std::polymorphic<Payload, Allocator>;
    static_assert(std::is_nothrow_move_assignable_v<AllocatedValue>);
    static_assert(std::is_nothrow_swappable_v<AllocatedValue>);
    allocation_resource first;
    allocation_resource second;
    allocation_resource selected_on_copy;
    {
        const Allocator first_allocator(&first, &selected_on_copy);
        const Allocator second_allocator(&second);
        AllocatedValue source(std::allocator_arg, first_allocator, std::in_place_type<Counter>, 7);
        AllocatedValue copy(source);
        EXPECT_EQ(copy.get_allocator().resource(), &selected_on_copy);
        ASSERT_FALSE(copy.valueless_after_move());
        EXPECT_EQ(copy->value(), 7);

        AllocatedValue destination(std::allocator_arg, second_allocator, source);
        EXPECT_EQ(destination.get_allocator(), second_allocator);
        destination = source;
        EXPECT_EQ(destination.get_allocator(), first_allocator);
        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(destination->value(), 7);
        EXPECT_TRUE(second.clean());

        AllocatedValue moved(std::allocator_arg, second_allocator,
                             std::in_place_type<Sequence>, {1, 2, 3}, 1);
        moved = std::move(source);
        EXPECT_TRUE(source.valueless_after_move());
        EXPECT_EQ(moved.get_allocator(), first_allocator);
        ASSERT_FALSE(moved.valueless_after_move());
        EXPECT_EQ(moved->value(), 7);
        EXPECT_NE(dynamic_cast<const Counter*>(std::as_const(moved).operator->()), nullptr);

        copy->set_value(9);
        swap(moved, copy);
        EXPECT_EQ(moved.get_allocator().resource(), &selected_on_copy);
        EXPECT_EQ(copy.get_allocator(), first_allocator);
        EXPECT_EQ(moved->value(), 9);
        EXPECT_EQ(copy->value(), 7);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
    EXPECT_TRUE(selected_on_copy.clean());
}

TEST(Polymorphic, UnequalAllocatorMovesPreserveDerivedTypeAndAllocator) {
    using Allocator = value_allocator<Payload>;
    using AllocatedValue = std::polymorphic<Payload, Allocator>;
    static_assert(!std::is_nothrow_move_assignable_v<AllocatedValue>);
    allocation_resource first;
    allocation_resource second;
    {
        const Allocator first_allocator(&first);
        const Allocator second_allocator(&second);
        AllocatedValue source(std::allocator_arg, first_allocator, Counter(19, 2));
        AllocatedValue moved(std::allocator_arg, second_allocator, std::move(source));
        ASSERT_FALSE(moved.valueless_after_move());
        EXPECT_EQ(moved.get_allocator(), second_allocator);
        EXPECT_EQ(moved->value(), 21);
        EXPECT_NE(dynamic_cast<const Counter*>(std::as_const(moved).operator->()), nullptr);

        AllocatedValue destination(std::allocator_arg, first_allocator,
                                   std::in_place_type<Sequence>, {1, 2, 3}, 1);
        destination = std::move(moved);
        EXPECT_EQ(destination.get_allocator(), first_allocator);
        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(destination->value(), 21);
        EXPECT_NE(dynamic_cast<const Counter*>(std::as_const(destination).operator->()), nullptr);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}

TEST(Polymorphic, PmrConstructsPayloadWithDestinationResource) {
    using Sequence = std::pmr::vector<int>;
    using PmrValue = std::pmr::polymorphic<Sequence>;
    using Allocator = PmrValue::allocator_type;
    allocation_resource first;
    allocation_resource second;
    {
        PmrValue source(std::allocator_arg, Allocator(&first),
                        std::in_place_type<Sequence>, {1, 2, 3});
        PmrValue destination(std::allocator_arg, Allocator(&second), source);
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

#if defined(FORGE_BACKPORT_POLYMORPHIC_HPP_INCLUDED)
template<class Allocator>
struct ExtendedMove final : Payload {
    using allocator_type = Allocator;
    int number = 0;
    bool* moved;

    explicit ExtendedMove(bool& flag) : moved(&flag) {}
    ExtendedMove(const ExtendedMove&) = default;
    ExtendedMove(ExtendedMove&&) = delete;

    ExtendedMove(std::allocator_arg_t, allocator_type, bool& flag) : ExtendedMove(flag) {}
    ExtendedMove(std::allocator_arg_t, allocator_type, const ExtendedMove& other)
        : ExtendedMove(other) {}
    ExtendedMove(std::allocator_arg_t, allocator_type, ExtendedMove&& other)
        : ExtendedMove(other) { *moved = true; }

    int value() const override { return number; }
    void set_value(int n) override { number = n; }
};

template<class Allocator>
void check_ordinary_construction() {
    using Concrete = ExtendedMove<Allocator>;
    static_assert(std::uses_allocator_v<Concrete, Allocator>);
    bool moved = false;
    std::polymorphic<Payload, Allocator> original(std::in_place_type<Concrete>, moved);
    original->set_value(17);
    auto copy = original;
    copy->set_value(23);
    EXPECT_EQ(original->value(), 17);
    EXPECT_EQ(copy->value(), 23);
    EXPECT_FALSE(moved);
}

TEST(Polymorphic, CopiesAllocatorAwareValuesWithOrdinaryConstruction) {
    check_ordinary_construction<std::allocator<Payload>>();
    check_ordinary_construction<value_allocator<Payload>>();
}

TEST(Polymorphic, UsesAllocatorExtendedMoveWithoutOrdinaryMove) {
    using Owner = std::pmr::polymorphic<Payload>;
    using Concrete = ExtendedMove<Owner::allocator_type>;
    allocation_resource first;
    allocation_resource second;
    bool moved = false;
    {
        Owner a(std::allocator_arg, &first, std::in_place_type<Concrete>, moved);
        a->set_value(17);
        Owner b(std::allocator_arg, &second, std::move(a));
        EXPECT_TRUE(moved);
        EXPECT_EQ(b->value(), 17);
    }
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}
#endif

struct ConstructionError {};
struct MoveError {};

class Lifetime {
public:
    explicit Lifetime(int& live) : live_(live) { ++live_; }
    Lifetime(const Lifetime& other) : Lifetime(other.live_) {}
    ~Lifetime() { --live_; }

private:
    int& live_;
};

class TrackedPayload final : public Payload {
public:
    TrackedPayload(int& live, int value, bool reject_copy = false)
        : lifetime_(live), value_(value), reject_copy_(reject_copy) {}

    TrackedPayload(int& live, ConstructionError) : lifetime_(live), value_(0) {
        throw ConstructionError{};
    }

    TrackedPayload(const TrackedPayload& other)
        : lifetime_(other.lifetime_), value_(other.value_), reject_copy_(other.reject_copy_) {
        if (reject_copy_) throw ConstructionError{};
    }

    TrackedPayload(TrackedPayload&& other) : lifetime_(other.lifetime_), value_(other.value_) {
        throw MoveError{};
    }

    int value() const override { return value_; }
    void set_value(int value) override { value_ = value; }

private:
    Lifetime lifetime_;
    int value_;
    bool reject_copy_ = false;
};

TEST(Polymorphic, DestroysDerivedObjectThroughNonVirtualBase) {
    int live = 0;
    {
        Value original(std::in_place_type<TrackedPayload>, live, 7);
        EXPECT_EQ(live, 1);
        Value copy(original);
        EXPECT_EQ(live, 2);

        copy = Value(std::in_place_type<Counter>, 11);
        EXPECT_EQ(live, 1);
        EXPECT_EQ(copy->value(), 11);
    }
    EXPECT_EQ(live, 0);
}

TEST(Polymorphic, FailedConstructionAndReplacementReleaseStorage) {
    using Allocator = value_allocator<Payload>;
    using AllocatedValue = std::polymorphic<Payload, Allocator>;
    allocation_resource first;
    allocation_resource second;
    const Allocator first_allocator(&first);
    const Allocator second_allocator(&second);
    int live = 0;
    EXPECT_THROW((AllocatedValue(std::allocator_arg, first_allocator,
                                 std::in_place_type<TrackedPayload>, live, ConstructionError{})),
                 ConstructionError);
    EXPECT_EQ(live, 0);
    EXPECT_TRUE(first.clean());
    {
        AllocatedValue source(std::allocator_arg, first_allocator,
                              std::in_place_type<TrackedPayload>, live, 7, true);
        AllocatedValue destination(std::allocator_arg, second_allocator,
                                   std::in_place_type<Counter>, 13);
        const auto outstanding = second.outstanding();
        EXPECT_THROW((AllocatedValue(std::allocator_arg, second_allocator, source)),
                     ConstructionError);
        EXPECT_EQ(second.outstanding(), outstanding);
        EXPECT_EQ(live, 1);
        EXPECT_THROW(destination = source, ConstructionError);
        EXPECT_EQ(second.outstanding(), outstanding);
        EXPECT_EQ(live, 1);
        EXPECT_THROW(destination = std::move(source), MoveError);
        EXPECT_EQ(second.outstanding(), outstanding);
        EXPECT_EQ(live, 1);

        ASSERT_FALSE(destination.valueless_after_move());
        EXPECT_EQ(destination->value(), 13);
        EXPECT_EQ(destination.get_allocator(), second_allocator);
        ASSERT_FALSE(source.valueless_after_move());
        EXPECT_EQ(source->value(), 7);
    }
    EXPECT_EQ(live, 0);
    EXPECT_TRUE(first.clean());
    EXPECT_TRUE(second.clean());
}

} // namespace
