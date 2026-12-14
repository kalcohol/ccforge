#include <ranges>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <forward_list>
#include <iterator>
#include <list>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef FORGE_TEST_RANGES_CONCAT_CORE_ONLY
#include "../support/reserve_hint.hpp"
#endif

#ifdef FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED
struct concat_position {
    int n{};
    int operator*() const { return n; }
    concat_position& operator++() { ++n; return *this; }
    concat_position operator++(int) { auto old = *this; ++*this; return old; }
    bool operator==(const concat_position&) const = default;
};

template<>
struct std::iterator_traits<concat_position> {
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using reference = int;
    using pointer = void;
    using iterator_concept = std::forward_iterator_tag;
};
#endif

namespace {

namespace rv = std::views;
namespace rg = std::ranges;
using row = int[3];

#ifdef FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED
using positions = rg::subrange<concat_position>;
using combined = decltype(rv::concat(positions{}, positions{}));
static_assert(rg::forward_range<combined>);
static_assert(std::same_as<typename rg::iterator_t<combined>::iterator_category,
                           std::input_iterator_tag>);
#endif

static_assert(__cpp_lib_ranges_concat >= 202403L);
static_assert(!std::invocable<decltype(rv::concat)>);
static_assert(!std::invocable<decltype(rv::concat), row&, std::vector<std::string>&>);
static_assert(std::same_as<decltype(rv::concat(std::declval<row&>())), rg::ref_view<row>>);
static_assert(std::same_as<decltype(rv::concat(std::declval<row&>(), std::declval<row&>())),
                           rg::concat_view<rg::ref_view<row>, rg::ref_view<row>>>);

struct concat_item { int value; };
using item_view = rg::single_view<concat_item>;
using items = rg::concat_view<item_view, item_view>;
void operator&(items&) = delete;
void operator&(const items&) = delete;

// [range.concat.view] binds both iterators to this, independent of operator&.
static_assert([] {
    auto range = rv::concat(rv::single(concat_item{3}), rv::single(concat_item{4}));
    return range.end() - range.begin() == 2 &&
           std::as_const(range).end() - std::as_const(range).begin() == 2;
}());

constexpr bool array_positions() {
    int a[]{3, 2}, b[]{1}, c[]{5, 4};
    auto empty = rv::empty<int>;
    auto range = rv::concat(empty, a, empty, b, c, empty);
    static_assert(rg::random_access_range<const decltype(range)>);
    static_assert(!rg::contiguous_range<decltype(range)>);
    static_assert(!rg::borrowed_range<decltype(range)>);
    const int expected[]{3, 2, 1, 5, 4};
    if (range.size() != 5 || range.end() - range.begin() != 5) return false;
    for (int i = 0; i <= 5; ++i) {
        for (int j = 0; j <= 5; ++j) {
            auto x = i + range.begin();
            auto y = range.end() - (5 - j);
            if (y - x != j - i || (x < y) != (i < j) || x + (j - i) != y) return false;
            if (j != 5 && x[j - i] != expected[j]) return false;
        }
    }
    range[2] = 11;
    return b[0] == 11 && rv::concat(empty, empty).empty();
}
static_assert(array_positions());

TEST(RangesConcat, EmptySegmentsAndRepeatedIteratorTypes) {
    EXPECT_TRUE(array_positions());
    std::vector<int> a{5, 1}, b{4, 2}, c{3};
    auto values = rv::concat(a, b, c);
    rg::sort(values);
    EXPECT_TRUE(rg::equal(values, rv::iota(1, 6)));
    EXPECT_EQ(c.front(), 5);
}

TEST(RangesConcat, CommonReferencesAndTraversal) {
    int a[]{1, 2};
    const int b[]{3};
    auto read_only = rv::concat(a, b);
    static_assert(std::same_as<rg::range_reference_t<decltype(read_only)>, const int&>);
    static_assert(std::same_as<rg::range_rvalue_reference_t<decltype(read_only)>, const int&&>);
    auto&& item = rg::iter_move(read_only.begin());
    EXPECT_EQ(&item, &a[0]);

    auto mixed = rv::concat(a, rv::single(3L));
    static_assert(std::same_as<rg::range_reference_t<decltype(mixed)>, long>);
#ifndef FORGE_TEST_RANGES_CONCAT_CORE_ONLY
    static_assert(std::same_as<typename rg::iterator_t<decltype(mixed)>::iterator_category,
                               std::input_iterator_tag>);
#endif
    EXPECT_EQ(mixed.back(), 3L);

    std::list<int> tail{3, 4};
    auto seq = rv::concat(a, rv::empty<int>, tail);
    static_assert(rg::bidirectional_range<decltype(seq)> && !rg::random_access_range<decltype(seq)>);
    rg::iter_swap(seq.begin(), --seq.end());
    EXPECT_EQ(a[0], 4);
    EXPECT_EQ(tail.back(), 1);
    auto it = seq.end();
    --it;
    --it;
    EXPECT_EQ(*--it, 2);

    std::forward_list<int> f{5};
    auto forward = rv::concat(f, tail);
    static_assert(rg::forward_range<decltype(forward)> && !rg::bidirectional_range<decltype(forward)>);
    EXPECT_EQ(*forward.begin()++, 5);
}

TEST(RangesConcat, NoEagerInputOrInfiniteTailTraversal) {
    std::istringstream stream{"7 8"};
    int prefix[]{6};
    auto values = rv::concat(prefix, rv::istream<int>(stream), rv::single(9));
    static_assert(!rg::forward_range<decltype(values)> && !rg::common_range<decltype(values)>);
    auto pos = values.begin();
    EXPECT_EQ(stream.peek(), '7');
    for (int n = 6; n < 10; ++n, ++pos) EXPECT_EQ(*pos, n);
    EXPECT_EQ(pos, values.end());

    auto infinite = rv::concat(prefix, rv::iota(7));
    static_assert(rg::random_access_range<decltype(infinite)> && !rg::sized_range<decltype(infinite)>);
    EXPECT_EQ(infinite[100], 106);
    EXPECT_EQ(infinite.begin() + 15 - infinite.begin(), 15);
}

#ifndef FORGE_TEST_RANGES_CONCAT_CORE_ONLY
struct hint_range : rg::view_base {
    int* data;
    explicit hint_range(int* p) : data(p) {}
    auto begin() const { return data; }
    auto end() const { return std::unreachable_sentinel; }
    int reserve_hint() const { return 5; }
};

TEST(RangesConcat, SizeHintsAndSentinelDistance) {
    int a[]{1, 2, 3};
    const auto hinted = rv::concat(hint_range{a}, a);
    static_assert(!rg::sized_range<decltype(hinted)>);
    EXPECT_EQ(hinted.reserve_hint(), 8u);
    const auto from_union = rv::concat(ranges_test::hinted_union{a}, a);
    EXPECT_EQ(from_union.reserve_hint(), 8u);
    auto pair = rv::concat(a, a);
    EXPECT_EQ(std::as_const(pair).reserve_hint(), 6u);
    EXPECT_EQ(std::default_sentinel - pair.begin(), 6);
    EXPECT_EQ((pair.begin() + 4) - std::default_sentinel, -2);
    auto two = rv::concat(rv::single(1), rv::single(2));
    rg::iterator_t<const decltype(two)> other = ++two.begin();
    EXPECT_EQ(*other, 2);
    EXPECT_EQ(other - std::as_const(two).begin(), 1);
}
#endif

} // namespace
