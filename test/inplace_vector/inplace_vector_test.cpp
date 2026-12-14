#include <inplace_vector>

#include <algorithm>
#include <array>
#include <compare>
#include <concepts>
#include <cstddef>
#include <memory>
#include <new>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace {

using EmptyVector = std::inplace_vector<std::string, 0>;
using IntVector = std::inplace_vector<int, 4>;

static_assert(std::is_empty_v<EmptyVector>);
static_assert(std::is_trivially_default_constructible_v<EmptyVector>);
static_assert(std::is_trivially_copyable_v<EmptyVector>);
static_assert(std::is_trivially_copyable_v<IntVector>);
static_assert(!std::is_trivially_destructible_v<std::inplace_vector<std::string, 1>>);
static_assert(std::ranges::contiguous_range<IntVector>);
static_assert(std::ranges::contiguous_range<const IntVector>);
static_assert(IntVector::capacity() == 4);
static_assert(IntVector::max_size() == 4);
static_assert(std::same_as<decltype(std::declval<IntVector&>().try_emplace_back(1)),
                           std::optional<int&>>);
static_assert(std::same_as<decltype(std::declval<IntVector&>().try_push_back(1)),
                           std::optional<int&>>);
static_assert(std::same_as<decltype(std::declval<IntVector&>().try_push_back(
                               std::declval<const int&>())), std::optional<int&>>);

template<class Vector>
concept HasTryAppendRange = requires(Vector& vector, std::array<int, 1>& values) {
  vector.try_append_range(values);
};

static_assert(!HasTryAppendRange<IntVector>);

struct LessOnly {
  int value;
  friend bool operator<(LessOnly a, LessOnly b) { return a.value < b.value; }
};

struct NonNegatable {
  operator bool() const { return true; }
  void operator!() const = delete;
};

struct ProxyLess {
  friend NonNegatable operator<(ProxyLess, ProxyLess) { return {}; }
};

template<class T>
concept HasVectorComparison = requires(const std::inplace_vector<T, 2>& v) { v <=> v; };

using LessVector = std::inplace_vector<LessOnly, 2>;
static_assert(HasVectorComparison<LessOnly>);
static_assert(std::same_as<decltype(LessVector{} <=> LessVector{}), std::weak_ordering>);
static_assert(std::convertible_to<NonNegatable, bool>);
static_assert(!HasVectorComparison<ProxyLess>);

#if defined(FORGE_BACKPORT_INPLACE_VECTOR_HPP_INCLUDED)
static_assert([] {
  IntVector values;
  values.push_back(1);
  values.emplace_back(3);
  values.insert(values.begin() + 1, 2);
  values.pop_back();
  values.try_emplace_back(4);
  auto copy = values;
  return copy.size() == 3 && copy[0] == 1 && copy[1] == 2 && copy[2] == 4;
}());

struct MoveWithoutSwap {
  int value;
  explicit MoveWithoutSwap(int i) : value(i) {}
  MoveWithoutSwap(MoveWithoutSwap&&) = default;
  MoveWithoutSwap& operator=(MoveWithoutSwap&&) = default;
  friend void swap(MoveWithoutSwap&, MoveWithoutSwap&) = delete;
};

TEST(InplaceVector, EmplaceRequiresOnlyMoveOperations) {
  std::inplace_vector<MoveWithoutSwap, 3> values;
  values.emplace_back(1);
  values.emplace_back(3);
  values.emplace(values.begin() + 1, 2);
  EXPECT_EQ(values[0].value, 1);
  EXPECT_EQ(values[1].value, 2);
  EXPECT_EQ(values[2].value, 3);
}
#endif

struct ElementError {};

struct LifetimeCounts {
  int live = 0;
  int copies_before_failure = -1;
};

struct Tracked {
  LifetimeCounts& counts;
  int value;

  Tracked(LifetimeCounts& counts, int value) : counts(counts), value(value) {
    if (value < 0) {
      throw ElementError{};
    }
    ++counts.live;
  }

  Tracked(const Tracked& other) : counts(other.counts), value(other.value) {
    if (counts.copies_before_failure == 0) {
      throw ElementError{};
    }
    if (counts.copies_before_failure > 0) {
      --counts.copies_before_failure;
    }
    ++counts.live;
  }

  ~Tracked() { --counts.live; }
};

TEST(InplaceVector, ZeroCapacity) {
  EmptyVector values;
  EXPECT_TRUE(values.empty());
  EXPECT_EQ(values.begin(), values.end());
  EXPECT_EQ(values.rbegin(), values.rend());
  EXPECT_EQ(values.capacity(), 0u);
  EXPECT_EQ(values.max_size(), 0u);
  EXPECT_NO_THROW(EmptyVector::reserve(0));
  EXPECT_THROW(EmptyVector::reserve(1), std::bad_alloc);
  EXPECT_THROW(values.emplace_back("value"), std::bad_alloc);
  EXPECT_FALSE(values.try_emplace_back("value"));
  EXPECT_TRUE(values.empty());
}

TEST(InplaceVector, CapacityFailuresLeaveContentsUnchanged) {
  using Vector = std::inplace_vector<int, 3>;
  EXPECT_THROW(Vector(4), std::bad_alloc);

  Vector values{1, 2};
  const std::array extra{3, 4};
  auto* const first = values.data();
  EXPECT_THROW(values.resize(4, 9), std::bad_alloc);
  EXPECT_THROW(values.insert(values.cbegin() + 1, 2, 9), std::bad_alloc);
  EXPECT_THROW(values.insert_range(values.cbegin() + 1, extra), std::bad_alloc);
  EXPECT_THROW(values.append_range(extra), std::bad_alloc);
  EXPECT_TRUE(std::ranges::equal(values, std::array{1, 2}));
  EXPECT_EQ(values.data(), first);
  EXPECT_THROW((void)values.at(2), std::out_of_range);

  const int last = 3;
  auto inserted = values.try_push_back(last);
  ASSERT_TRUE(inserted.has_value());
  EXPECT_EQ(std::addressof(*inserted), std::addressof(values.back()));
  EXPECT_FALSE(values.try_push_back(last));
  EXPECT_FALSE(values.try_push_back(4));
  EXPECT_THROW(values.push_back(4), std::bad_alloc);
  EXPECT_TRUE(std::ranges::equal(values, std::array{1, 2, 3}));
}

TEST(InplaceVector, FailedConstructionRollsBackLifetimes) {
  LifetimeCounts counts;
  {
    Tracked fill(counts, 8);
    std::inplace_vector<Tracked, 4> values;
    auto inserted = values.try_emplace_back(counts, 3);
    ASSERT_TRUE(inserted.has_value());
    auto* const original = std::addressof(*inserted);

    EXPECT_THROW(values.try_emplace_back(counts, -1), ElementError);
    EXPECT_THROW(values.emplace_back(counts, -1), ElementError);
    EXPECT_EQ(values.size(), 1u);
    EXPECT_EQ(counts.live, 2);

    counts.copies_before_failure = 1;
    EXPECT_THROW(values.resize(4, fill), ElementError);
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(counts.live, 2);
    EXPECT_EQ(std::addressof(values.front()), original);
    EXPECT_EQ(values.front().value, 3);

    counts.copies_before_failure = -1;
    values.resize(4, fill);
    EXPECT_EQ(counts.live, 5);
    values.pop_back();
    EXPECT_EQ(counts.live, 4);
    values.clear();
    EXPECT_EQ(counts.live, 1);
    EXPECT_TRUE(values.empty());
    values.emplace_back(counts, 6);
    EXPECT_EQ(counts.live, 2);
  }
  EXPECT_EQ(counts.live, 0);
}

struct Input {
  using value_type = int;
  using difference_type = std::ptrdiff_t;
  const int* p;
  int operator*() const { return *p; }
  Input& operator++() { ++p; return *this; }
  void operator++(int) { ++*this; }
  bool operator==(const Input&) const = default;
  friend void operator,(std::size_t, Input&) = delete;
};

TEST(InplaceVector, RangeAssignmentDoesNotRequireCommaOnInputIterator) {
  const int source[]{7, 8, 9};
  IntVector values{1, 2};
  values.assign_range(std::ranges::subrange(Input{source}, Input{source + 3}));
  EXPECT_TRUE(std::ranges::equal(values, source));
}

TEST(InplaceVector, ConstructsAppendsInsertsAndAssignsRanges) {
  std::istringstream input("1 2");
  std::inplace_vector<int, 6> values(std::from_range, std::ranges::istream_view<int>(input));
  EXPECT_TRUE(std::ranges::equal(values, std::array{1, 2}));

  const std::array tail{5, 6};
  values.append_range(tail);
  std::istringstream middle("3 4");
  auto inserted = values.insert_range(values.cbegin() + 2, std::ranges::istream_view<int>(middle));
  EXPECT_EQ(inserted, values.begin() + 2);
  EXPECT_TRUE(std::ranges::equal(values, std::array{1, 2, 3, 4, 5, 6}));

  std::istringstream replacement("9 8");
  values.assign_range(std::ranges::istream_view<int>(replacement));
  EXPECT_TRUE(std::ranges::equal(values, std::array{9, 8}));
}

TEST(InplaceVector, RangesToConsumesSinglePassInputAndChecksCapacity) {
#if defined(__cpp_lib_ranges_to_container) && __cpp_lib_ranges_to_container >= 202202L
  std::istringstream input("1 2 3 4 5 6 7");
  auto odds = std::ranges::istream_view<int>(input)
            | std::views::filter([](int n) { return n % 2 != 0; });
  static_assert(!std::ranges::forward_range<decltype(odds)>);
  static_assert(!std::ranges::common_range<decltype(odds)>);
  auto values = odds | std::ranges::to<IntVector>();
  EXPECT_TRUE(std::ranges::equal(values, std::array{1, 3, 5, 7}));

  // Keep the extent dynamic so exceeding capacity is a runtime condition.
  const std::array source{1, 2, 3, 4, 5};
  const std::span<const int> items(source);
  EXPECT_THROW((void)std::ranges::to<IntVector>(items), std::bad_alloc);
#else
  GTEST_SKIP() << "The standard library lacks C++23 ranges::to";
#endif
}

TEST(InplaceVector, CopiesAliasedValuesAndPreservesEarlierIterators) {
  std::inplace_vector<std::string, 6> values{"first", "middle", "last"};
  auto first = values.begin();
  auto* const first_address = std::addressof(*first);
  auto inserted = values.insert(values.cbegin() + 1, 2, values.back());
  EXPECT_EQ(inserted, values.begin() + 1);
  EXPECT_EQ(first, values.begin());
  EXPECT_EQ(std::addressof(*first), first_address);
  const std::array<std::string, 5> expected{"first", "last", "last", "middle", "last"};
  EXPECT_TRUE(std::ranges::equal(values, expected));

  auto& appended = values.push_back(values.front());
  EXPECT_EQ(std::addressof(appended), std::addressof(values.back()));
  EXPECT_EQ(appended, "first");
  EXPECT_EQ(std::to_address(values.cbegin()), values.data());
  EXPECT_EQ(values.cend() - values.cbegin(), 6);
  EXPECT_EQ(*values.rbegin(), "first");

  auto next = values.erase(values.cbegin() + 1, values.cbegin() + 3);
  EXPECT_EQ(next, values.begin() + 1);
  EXPECT_EQ(first, values.begin());
  const std::array<std::string, 4> remaining{"first", "middle", "last", "first"};
  EXPECT_TRUE(std::ranges::equal(values, remaining));
}

TEST(InplaceVector, MovesElementsAndLeavesFullTryPushArgumentIntact) {
  using Vector = std::inplace_vector<std::unique_ptr<int>, 2>;
  Vector values;
  auto first = std::make_unique<int>(1);
  auto* const first_address = first.get();
  auto inserted = values.try_push_back(std::move(first));
  ASSERT_TRUE(inserted.has_value());
  EXPECT_EQ(inserted->get(), first_address);
  EXPECT_EQ(first, nullptr);

  auto second = std::make_unique<int>(2);
  auto* const second_address = second.get();
  auto front = values.insert(values.cbegin(), std::move(second));
  EXPECT_EQ(front, values.begin());
  ASSERT_EQ(values.size(), 2u);
  EXPECT_EQ(values.front().get(), second_address);
  EXPECT_EQ(values.back().get(), first_address);

  auto extra = std::make_unique<int>(3);
  auto* const extra_address = extra.get();
  EXPECT_FALSE(values.try_push_back(std::move(extra)));
  EXPECT_EQ(extra.get(), extra_address);

  Vector moved(std::move(values));
  ASSERT_EQ(moved.size(), 2u);
  EXPECT_EQ(moved.front().get(), second_address);
  EXPECT_EQ(moved.back().get(), first_address);
}

TEST(InplaceVector, EveryInsertionPositionAndLength) {
  for (std::size_t count = 0; count <= 8; ++count) {
    for (std::size_t pos = 0; pos <= count; ++pos) {
      for (std::size_t n = 0; n <= 8 - count; ++n) {
        std::inplace_vector<int, 8> actual;
        std::vector<int> expected;
        for (std::size_t i = 0; i < count; ++i) {
          actual.push_back(static_cast<int>(i));
          expected.push_back(static_cast<int>(i));
        }
        auto it = actual.insert(actual.begin() + pos, n, -1);
        expected.insert(expected.begin() + pos, n, -1);
        EXPECT_EQ(it, actual.begin() + pos);
        EXPECT_TRUE(std::ranges::equal(actual, expected));
        actual.erase(it, it + n);
        EXPECT_EQ(actual.size(), count);
        for (std::size_t i = 0; i < count; ++i)
          EXPECT_EQ(actual[i], static_cast<int>(i));
      }
    }
  }
}

TEST(InplaceVector, NontrivialCopyMoveSwapAndErasure) {
  using Strings = std::inplace_vector<std::string, 5>;
  Strings a{"alpha", "beta", "beta"};
  auto b = a;
  EXPECT_EQ(a, b);
  b.front() = "gamma";
  EXPECT_LT(a, b);
  Strings c{"x"};
  c = a;
  EXPECT_EQ(c, a);
  c = Strings{"x", "y"};
  swap(c, a);
  EXPECT_EQ(a, (Strings{"x", "y"}));
  EXPECT_EQ(std::erase(c, "beta"), 2u);
  EXPECT_EQ(c, (Strings{"alpha"}));
  c = std::move(b);
  EXPECT_EQ(std::erase_if(c, [](const std::string& s) { return s.size() == 5; }), 1u);
  EXPECT_EQ(c, (Strings{"beta", "beta"}));
}

}  // namespace
