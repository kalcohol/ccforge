#include <optional>

#include <algorithm>
#include <concepts>
#include <functional>
#include <memory>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>

#include <gtest/gtest.h>

namespace {

using IntRef = std::optional<int&>;
using ConstIntRef = std::optional<const int&>;

template<class Optional, class Arg>
concept CanEmplace = requires(Optional& optional, Arg&& arg) {
  optional.emplace(std::forward<Arg>(arg));
};

static_assert(std::is_trivially_copyable_v<std::optional<std::string&>>);
static_assert(std::same_as<decltype(*std::declval<const IntRef&>()), int&>);
static_assert(std::same_as<decltype(*std::declval<IntRef&&>()), int&>);
static_assert(std::constructible_from<IntRef, int&>);
static_assert(std::constructible_from<ConstIntRef, std::in_place_t, int&>);
static_assert(std::constructible_from<ConstIntRef, std::optional<int>&>);
static_assert(std::constructible_from<ConstIntRef, IntRef>);
static_assert(!std::constructible_from<IntRef, const int&>);
static_assert(!std::constructible_from<ConstIntRef, int>);
static_assert(!std::constructible_from<ConstIntRef, short&>);
static_assert(!std::constructible_from<ConstIntRef, std::in_place_t, int>);
static_assert(!std::constructible_from<ConstIntRef, std::optional<int>>);
static_assert(CanEmplace<ConstIntRef, int&>);
static_assert(!CanEmplace<ConstIntRef, int>);
static_assert(std::ranges::view<IntRef>);
static_assert(std::ranges::borrowed_range<IntRef>);
static_assert(std::ranges::contiguous_range<const IntRef>);
static_assert(std::same_as<std::ranges::range_reference_t<const IntRef>, int&>);

struct Value {
  int n;
  constexpr explicit Value(int) : n(1) {}
  constexpr Value(long) : n(2) {}
};

// LWG 4406: return statements use copy-initialization, even when a
// better-matching explicit constructor is available for direct-initialization.
static_assert([] {
  Value value(0);
  std::optional<const Value&> ref(value);
  static_assert(std::same_as<decltype(ref.value_or(0)), Value>);
  if (ref.value_or(0).n != 1) return false;
  ref.reset();
  return ref.value_or(0).n == 2;
}());

struct Noncopyable {
  int value;

  explicit Noncopyable(int value) : value(value) {}
  Noncopyable(const Noncopyable&) = delete;
  Noncopyable& operator=(const Noncopyable&) = delete;
};

TEST(OptionalRef, AssignmentEmplaceAndSwapRebind) {
  Noncopyable first(1);
  Noncopyable second(2);
  std::optional<Noncopyable&> ref(first);
  auto copy = ref;

  ref = second;
  ASSERT_TRUE(ref.has_value());
  EXPECT_EQ(ref.operator->(), &second);
  EXPECT_EQ(copy.operator->(), &first);
  EXPECT_EQ(first.value, 1);
  EXPECT_EQ(second.value, 2);

  EXPECT_EQ(std::addressof(ref.emplace(first)), &first);
  EXPECT_EQ(ref.operator->(), &first);
  copy = std::nullopt;
  ref.swap(copy);
  EXPECT_FALSE(ref.has_value());
  ASSERT_TRUE(copy.has_value());
  EXPECT_EQ(copy.operator->(), &first);
  copy.reset();
  EXPECT_FALSE(copy.has_value());
}

TEST(OptionalRef, ConvertsReferencesAndObservesValues) {
  int value = 11;
  const IntRef ref(std::ref(value));
  *ref = 12;
  EXPECT_EQ(std::addressof(ref.value()), &value);
  EXPECT_EQ(value, 12);

  std::optional<int> owning(15);
  ConstIntRef from_owning(owning);
  ConstIntRef from_reference(IntRef{value});
  EXPECT_EQ(std::addressof(from_owning.value()), std::addressof(*owning));
  EXPECT_EQ(std::addressof(from_reference.value()), &value);
  EXPECT_EQ(from_owning.value_or(0), 15);

  from_owning.reset();
  owning.reset();
  ConstIntRef empty(owning);
  EXPECT_FALSE(empty.has_value());
  EXPECT_EQ(empty.value_or(21), 21);
  EXPECT_THROW((void)empty.value(), std::bad_optional_access);
}

TEST(OptionalRef, MonadicOperationsPreserveReferencesAndShortCircuit) {
  struct Record {
    int member;
  };
  Record record{6};
  const std::optional<Record&> ref(record);
  std::optional<Record&> empty;

  auto project = [](Record& item) -> int& { return item.member; };
  auto projected = ref.transform(project);
  static_assert(std::same_as<decltype(projected), IntRef>);
  ASSERT_TRUE(projected.has_value());
  *projected = 7;
  EXPECT_EQ(record.member, 7);

  auto snapshot = ref.transform([](Record& item) { return item.member; });
  static_assert(std::same_as<decltype(snapshot), std::optional<int>>);
  ASSERT_TRUE(snapshot.has_value());
  *snapshot = 8;
  EXPECT_EQ(record.member, 7);
  EXPECT_FALSE(empty.transform(project).has_value());

  auto attempt = [&project](Record& item) -> IntRef { return project(item); };
  auto result = ref.and_then(attempt);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(std::addressof(*result), &record.member);
  EXPECT_FALSE(empty.and_then(attempt).has_value());

  int calls = 0;
  auto fallback = [&]() -> std::optional<Record&> {
    ++calls;
    return record;
  };
  const auto kept = ref.or_else(fallback);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(std::addressof(*kept), &record);
  EXPECT_EQ(calls, 0);
  auto recovered = empty.or_else(fallback);
  ASSERT_TRUE(recovered.has_value());
  EXPECT_EQ(std::addressof(*recovered), &record);
  EXPECT_EQ(calls, 1);
}

TEST(OptionalRef, ExposesAnEmptyOrOneElementBorrowedRange) {
  IntRef empty;
  EXPECT_EQ(empty.begin(), empty.end());
  EXPECT_EQ(std::ranges::distance(empty), 0);

  int value = 14;
  const IntRef ref(value);
  EXPECT_EQ(std::ranges::distance(ref), 1);
  EXPECT_EQ(std::ranges::data(ref), &value);
  for (int& element : ref) {
    element = 16;
  }
  EXPECT_EQ(value, 16);

  auto [found, end] = [&] {
    IntRef local(value);
    return std::pair{std::ranges::find(std::move(local), 16), local.end()};
  }();
  ASSERT_NE(found, end);
  EXPECT_EQ(std::addressof(*found), &value);
}

}  // namespace
