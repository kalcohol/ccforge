#include <ranges>

#if !defined(__cpp_lib_ranges_cache_latest) || __cpp_lib_ranges_cache_latest < 202411L
#error "<ranges> must advertise views::cache_latest"
#endif

#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <sstream>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#ifndef FORGE_TEST_RANGES_CACHE_LATEST_CORE_ONLY
#include "../support/reserve_hint.hpp"
#endif

namespace {
namespace ranges = std::ranges;
namespace views = std::views;

using view = ranges::cache_latest_view<ranges::ref_view<int[3]>>;
using iter = ranges::iterator_t<view>;
using last = ranges::sentinel_t<view>;
static_assert(ranges::view<view> && ranges::input_range<view>);
static_assert(!ranges::forward_range<view> && !ranges::range<const view>);
static_assert(!ranges::common_range<view> && !ranges::borrowed_range<view>);
static_assert(ranges::sized_range<view> && requires(const view& v) { v.size(); });
static_assert(std::movable<iter> && !std::copy_constructible<iter>);
static_assert(std::default_initializable<last> && std::sized_sentinel_for<last, iter>);
static_assert(std::same_as<decltype(std::declval<iter&>()++), void>);
static_assert(std::same_as<decltype(std::declval<const iter&>().base()), int* const&>);
static_assert(std::same_as<decltype(std::declval<iter&&>().base()), int*>);
static_assert(std::same_as<decltype(std::declval<const last&>().base()), int*>);
static_assert(!std::convertible_to<ranges::ref_view<int[3]>, view>);
static_assert(std::default_initializable<ranges::cache_latest_view<ranges::empty_view<int>>>);
static_assert(!std::default_initializable<view>);
static_assert(!std::invocable<decltype(views::cache_latest), int>);
static_assert(!std::invocable<decltype(views::cache_latest), std::initializer_list<int>>);

constexpr bool iteration() {
    int data[]{1, 3, 9};
    auto r = data | views::cache_latest;
    static_assert(std::same_as<decltype(r), view>);
    if (r.size() != 3 || std::as_const(r).size() != 3 || r.base().begin() != data) return false;
#ifndef FORGE_TEST_RANGES_CACHE_LATEST_CORE_ONLY
    if (r.reserve_hint() != 3 || std::as_const(r).reserve_hint() != 3) return false;
#endif
    auto i = r.begin();
    auto end = r.end();
    if (end.base() != data + 3 || i.base() != data || end - i != 3 || i - end != -3) return false;
    if (std::addressof(*i) != data || *i != 1) return false;
    *i = 7;
    i++;
    if (data[0] != 7 || *i != 3 || *++i != 9) return false;
    ++i;
    return i == end && end == i && std::move(i).base() == data + 3;
}
static_assert(iteration());

constexpr bool cached_value() {
    int data[]{5, 6};
    auto transform = views::transform([](int x) { return x * x; }) | views::cache_latest;
    auto r = data | transform;
    auto i = r.begin();
    static_assert(std::same_as<decltype(*i), int&>);
    static_assert(std::same_as<decltype(ranges::iter_move(i)), int>);
    if (*i != 25) return false;
    *i = 11;
    // iter_move delegates to the underlying iterator, bypassing the cache.
    if (*i != 11 || ranges::iter_move(i) != 25) return false;
    return *++i == 36;
}
static_assert(cached_value());

#ifndef FORGE_TEST_RANGES_CACHE_LATEST_CORE_ONLY
constexpr bool hint_only() {
    int data[]{1};
    auto r = views::cache_latest(ranges_test::hinted_union{data});
    static_assert(!ranges::sized_range<decltype(r)>);
    static_assert(!std::sized_sentinel_for<decltype(r.end()), decltype(r.begin())>);
    return r.reserve_hint() == 5 && std::as_const(r).reserve_hint() == 5;
}
static_assert(hint_only());
#endif

struct address_sensitive {
    int n;
    void operator&() const = delete;
};

TEST(CacheLatest, ReferencesAndProxies) {
    address_sensitive data[]{{1}, {2}};
    auto ref = views::cache_latest(data);
    EXPECT_EQ(std::addressof(*ref.begin()), data);
    auto xref = data | views::transform([](address_sensitive& x) -> address_sensitive&& {
        return std::move(x);
    }) | views::cache_latest;
    auto i = xref.begin();
    static_assert(std::same_as<decltype(*i), address_sensitive&>);
    static_assert(std::same_as<decltype(ranges::iter_move(i)), address_sensitive&&>);
    (*i).n = 7;
    EXPECT_EQ(data[0].n, 7);
    EXPECT_EQ(std::addressof(*i), data);

    std::vector<bool> mask{false, true};
    auto bit = mask | views::cache_latest;
    *bit.begin() = true;
    EXPECT_TRUE(mask.front());
}

struct tracked {
    int& live;
    int value;
    tracked(int& count, int v) : live(count), value(v) { ++live; }
    tracked(const tracked&) = delete;
    tracked(tracked&&) = delete;
    ~tracked() { --live; }
};

struct make_value {
    int* live;
    tracked operator()(int v) const { return tracked(*live, v); }
};

TEST(CacheLatest, ImmovableResultsStayWithTheirOriginalView) {
    int data[]{1, 2};
    int live = 0;
    auto r = data | views::transform(make_value{&live}) | views::cache_latest;
    static_assert(std::copyable<decltype(r)>);
    auto i = r.begin();
    EXPECT_EQ((*i).value, 1);
    auto x = r;
    EXPECT_EQ(live, 1);
    EXPECT_EQ((*x.begin()).value, 1);
    EXPECT_EQ(live, 2);
    auto& alias = x;
    x = alias;
    EXPECT_EQ(live, 2);
    x = r;
    EXPECT_EQ(live, 1);
    EXPECT_EQ((*x.begin()).value, 1);
    EXPECT_EQ(live, 2);
    auto y = std::move(x);
    EXPECT_EQ(live, 1);
    EXPECT_EQ((*y.begin()).value, 1);
    EXPECT_EQ(live, 2);
    r = std::move(y);
    EXPECT_EQ(live, 0);
    auto j = r.begin();
    EXPECT_EQ((*j).value, 1);
    EXPECT_EQ(live, 1);
    ++j;
    EXPECT_EQ(live, 0);
    EXPECT_EQ((*j).value, 2);
    ++j;
    EXPECT_EQ(live, 0);
}

TEST(CacheLatest, RepeatedDereferenceAfterThrow) {
    int data[]{4};
    int attempts = 0;
    auto r = data | views::transform([&](int v) {
        if (++attempts == 1) throw v;
        return v;
    }) | views::cache_latest;
    auto it = r.begin();
    EXPECT_THROW((void)*it, int);
    EXPECT_EQ(*it, 4);
    EXPECT_EQ(*it, 4);
    EXPECT_EQ(attempts, 2);
}

TEST(CacheLatest, OwnedAndSinglePass) {
    auto empty = views::empty<int> | views::cache_latest;
    EXPECT_TRUE(empty.begin() == empty.end());
    auto owned = views::cache_latest(std::vector<int>{3, 4});
    EXPECT_EQ(*owned.begin(), 3);
    std::istringstream stream("1 2 3");
    auto input = views::istream<int>(stream) | views::cache_latest;
    auto k = input.begin();
    EXPECT_EQ(*k, 1);
    EXPECT_EQ(*k, 1);
    EXPECT_EQ(*++k, 2);
    EXPECT_EQ(*++k, 3);
}

struct watched_iterator {
    using value_type = int;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    int* pos;
    int* moves;
    int* swaps;
    bool* fail;
    int& operator*() const noexcept { return *pos; }
    watched_iterator& operator++() {
        if (*fail) throw 7;
        ++pos;
        return *this;
    }
    void operator++(int) { ++*this; }
    friend bool operator==(watched_iterator x, watched_iterator y) { return x.pos == y.pos; }
    friend int&& iter_move(const watched_iterator& i) noexcept {
        ++*i.moves;
        return std::move(*i.pos);
    }
    friend void iter_swap(const watched_iterator& x, const watched_iterator& y) noexcept {
        ++*x.swaps;
        std::swap(*x.pos, *y.pos);
    }
};

TEST(CacheLatest, ForwardsCustomOperationsAndClearsBeforeAdvancing) {
    int data[]{4, 9};
    int moves = 0, swaps = 0, live = 0;
    bool fail = false;
    watched_iterator begin{data, &moves, &swaps, &fail};
    watched_iterator mid{data + 1, &moves, &swaps, &fail};
    watched_iterator end{data + 2, &moves, &swaps, &fail};
    auto base = ranges::subrange(begin, end);
    auto x = base | views::cache_latest;
    auto y = ranges::subrange(mid, end) | views::cache_latest;
    auto i = x.begin();
    auto j = y.begin();
    static_assert(noexcept(ranges::iter_move(i)) && noexcept(ranges::iter_swap(i, j)));
    EXPECT_EQ(ranges::iter_move(i), 4);
    EXPECT_EQ(moves, 1);
    ranges::iter_swap(i, j);
    EXPECT_EQ(swaps, 1);
    EXPECT_EQ(data[0], 9);
    EXPECT_EQ(data[1], 4);
    auto z = base | views::transform(make_value{&live}) | views::cache_latest;
    auto k = z.begin();
    EXPECT_EQ((*k).value, 9);
    EXPECT_EQ(live, 1);
    fail = true;
    EXPECT_THROW(++k, int);
    EXPECT_EQ(live, 0);
}

} // namespace
