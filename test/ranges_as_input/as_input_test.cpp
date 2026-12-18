#include <ranges>

#if !defined(__cpp_lib_ranges_as_input) || __cpp_lib_ranges_as_input < 202502L
#error "The P3828 names must be advertised by <ranges>"
#endif

#include <concepts>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#ifndef FORGE_TEST_RANGES_AS_INPUT_CORE_ONLY
#include "../support/reserve_hint.hpp"
#include "../support/size_adl.hpp"
#endif

namespace {
namespace ranges = std::ranges;
namespace views = std::views;

constexpr bool input_iteration() {
    int a[]{2, 3, 4};
    auto view = a | views::as_input;
    using V = decltype(view);
    using I = ranges::iterator_t<V>;
    static_assert(std::same_as<V, ranges::as_input_view<ranges::ref_view<int[3]>>>);
    static_assert(ranges::input_range<V> && !ranges::forward_range<V> && !ranges::common_range<V>);
    static_assert(std::movable<I> && !std::copy_constructible<I>);
    auto i = view.begin();
    static_assert(std::same_as<decltype(i++), void>);
    i++;
    if (view.size() != 3 || *i != 3 || view.end() - i != 2 || i - view.end() != -2) return false;
    ++i;
    *i = 7;
    return a[2] == 7 && ++i == view.end();
}
static_assert(input_iteration());

TEST(AsInput, SinglePassIteration) {
    EXPECT_TRUE(input_iteration());
}

#if !defined(FORGE_TEST_RANGES_AS_INPUT_CORE_ONLY)

static_assert(!std::invocable<decltype(views::as_input), int>);
static_assert(!std::invocable<decltype(views::as_input), std::initializer_list<int>>);

template<class R>
concept copy_base = requires(R& r) { r.base(); };

TEST(AsInput, SimpleViewAndOwnership) {
    int data[]{2, 3, 4};
    ranges::as_input_view view(data);
    using V = decltype(view);
    static_assert(ranges::borrowed_range<V>);
    static_assert(std::same_as<ranges::iterator_t<V>, ranges::iterator_t<const V>>);
    static_assert(std::same_as<ranges::sentinel_t<V>, int*>);
    EXPECT_EQ(view.base().begin(), data);
    auto i = view.begin();
    static_assert(std::same_as<decltype(i.base()), int* const&>);
    static_assert(noexcept(i.base()));
    EXPECT_EQ(std::move(i).base(), data);

    auto owned = views::as_input(std::vector<int>{3, 5});
    static_assert(!ranges::borrowed_range<decltype(owned)> && !copy_base<decltype(owned)>);
    auto base = std::move(owned).base();
    EXPECT_EQ(*base.begin(), 3);
    EXPECT_EQ(base.size(), 2u);
}

TEST(AsInput, ExistingInputRangeAndClosureComposition) {
    std::istringstream input("4 8");
    auto values = views::istream<int>(input) | views::as_input;
    static_assert(std::same_as<decltype(values), ranges::istream_view<int>>);
    auto i = values.begin();
    ASSERT_NE(i, values.end());
    EXPECT_EQ(*i, 4);
    ++i;
    ASSERT_NE(i, values.end());
    EXPECT_EQ(*i, 8);

    auto pipeline = views::as_input | views::transform([](int x) { return x * 2; });
    auto result = views::iota(5) | pipeline;
    static_assert(!ranges::forward_range<decltype(result)>);
    EXPECT_EQ(*result.begin(), 10);
}

TEST(AsInput, DirectConstructionWithMoveOnlyIterator) {
    std::istringstream stream("1 3");
    ranges::as_input_view view(views::istream<int>(stream));
    static_assert(!ranges::range<const decltype(view)>);
    auto i = view.begin();
    ASSERT_NE(i, view.end());
    EXPECT_EQ(*i, 1);
    ++i;
    ASSERT_NE(i, view.end());
    EXPECT_EQ(*i, 3);
}

struct qualified : ranges::view_base {
    int data[2]{7, 11};
    constexpr int* begin() { return data; }
    constexpr int* end() { return data + 2; }
    constexpr const int* begin() const { return data; }
    constexpr const int* end() const { return data + 2; }
};

static_assert([] {
    ranges::as_input_view<qualified> view;
    using V = decltype(view);
    using I = ranges::iterator_t<V>;
    using C = ranges::iterator_t<const V>;
    static_assert(std::convertible_to<I, C> && !std::convertible_to<C, I>);
    static_assert(std::same_as<ranges::range_reference_t<const V>, const int&>);
    C i = view.begin();
    ++i;
    return *i == 11 && std::as_const(view).end() - i == 1;
}());

struct tracked {
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    int* p{};
    int* swaps{};
    int& operator*() const { return *p; }
    tracked& operator++() { ++p; return *this; }
    void operator++(int) { ++*this; }
    bool operator==(const tracked&) const = default;
    friend int iter_move(tracked i) noexcept { return *i + 40; }
    friend void iter_swap(tracked i, tracked j) noexcept {
        ++*i.swaps;
        std::swap(*i, *j);
    }
};

TEST(AsInput, CommonInputRangeForwardsIteratorCustomizations) {
    int data[]{2, 7};
    int swaps = 0;
    auto source = ranges::subrange(tracked{data, &swaps}, tracked{data + 2, &swaps});
    static_assert(ranges::common_range<decltype(source)> && !ranges::forward_range<decltype(source)>);
    auto view = source | views::as_input;
    static_assert(!ranges::common_range<decltype(view)>);
    auto i = view.begin();
    auto j = view.begin();
    ++j;
    static_assert(noexcept(ranges::iter_move(i)) && noexcept(ranges::iter_swap(i, j)));
    EXPECT_EQ(ranges::iter_move(i), 42);
    ranges::iter_swap(i, j);
    EXPECT_EQ(swaps, 1);
    EXPECT_EQ(*i, 7);
    EXPECT_EQ(*j, 2);
}

struct unsized : ranges::view_base {
    struct sentinel {
        const int* last{};
        constexpr bool operator==(const int* i) const { return last == i; }
    };
    int data[4]{};
    constexpr const int* begin() const { return data; }
    constexpr sentinel end() const { return {data + 4}; }
};
struct member_hint : unsized {
    constexpr unsigned reserve_hint() const { return 5; }
    friend constexpr int reserve_hint(const member_hint&) { return 6; }
};
struct sized : member_hint {
    constexpr unsigned size() const { return 4; }
};
struct adl_hint : unsized {
    constexpr bool reserve_hint() const { return false; }
    friend constexpr int reserve_hint(const adl_hint&) { return 7; }
};
struct invalid_hint : unsized {
    constexpr double reserve_hint() const { return 1.0; }
};
struct noninteger_hint : unsized {
    constexpr size_adl::token reserve_hint() const { return {}; }
};
struct mutable_hint : unsized {
    constexpr unsigned reserve_hint() { return 8; }
};

template<class R>
concept hinted = requires(R& r) { r.reserve_hint(); };

static_assert(!hinted<ranges::as_input_view<unsized>>);
static_assert(!hinted<ranges::as_input_view<invalid_hint>>);
static_assert(!hinted<ranges::as_input_view<noninteger_hint>>);
static_assert(!hinted<const ranges::as_input_view<mutable_hint>>);
static_assert(ranges::as_input_view(mutable_hint{}).reserve_hint() == 8);
static_assert(ranges::as_input_view(sized{}).reserve_hint() == 4);
static_assert(ranges::as_input_view(member_hint{}).reserve_hint() == 5);
static_assert(ranges::as_input_view(adl_hint{}).reserve_hint() == 7);
static_assert([] {
    int item = 0;
    const auto view = views::as_input(ranges_test::hinted_union{&item});
    return view.reserve_hint() == 5;
}());
static_assert([] {
    int data[3]{};
    const auto view = views::as_input(data);
    return view.reserve_hint() == 3;
}());

#endif
} // namespace
