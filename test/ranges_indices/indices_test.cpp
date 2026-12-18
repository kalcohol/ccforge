#include <ranges>

#if !defined(__cpp_lib_ranges_indices) || __cpp_lib_ranges_indices < 202506L
#error "<ranges> must advertise views::indices"
#endif

#include <array>
#include <concepts>
#include <cstddef>
#include <limits>
#include <utility>

#include "../support/size_adl.hpp"

#include <gtest/gtest.h>

namespace {
namespace ranges = std::ranges;
namespace views = std::views;

struct convertible {
    constexpr operator int() const { return 4; }
};
enum count { four = 4 };

template<class T>
concept index_bound = std::invocable<decltype(views::indices), T>;

static_assert(!index_bound<bool> && !index_bound<const bool&>);
static_assert(!index_bound<convertible> && !index_bound<count> && !index_bound<double>);
static_assert(!index_bound<size_adl::token>);
static_assert(!index_bound<int(&)[2]> && !index_bound<int(&)()> && !index_bound<int*>);

template<class T>
constexpr bool index_case(T n) {
    const auto values = views::indices(n);
    static_assert(std::same_as<decltype(views::indices(n)), decltype(views::iota(T(0), n))>);
    static_assert(std::same_as<ranges::range_value_t<decltype(values)>, T>);
#ifdef FORGE_BACKPORT_RANGES_INDICES_HPP_INCLUDED
    static_assert(noexcept(views::indices(n)) == noexcept(views::iota(T(0), n)));
#else
    // Some standard libraries declare the integer-only CPO unconditionally noexcept.
    static_assert(!noexcept(views::iota(T(0), n)) || noexcept(views::indices(n)));
#endif
    T i{};
    for (auto value : values) {
        if (value != i++) return false;
    }
    return i == n;
}

static_assert(index_case(0) && index_case(5u) && index_case(5ll) && index_case(std::size_t{5}));
static_assert(index_case(static_cast<unsigned char>(4)) && index_case(static_cast<short>(4)));
constexpr auto largest = std::numeric_limits<std::size_t>::max();
static_assert(views::indices(largest).size() == largest);

// An implementation-defined difference type need not itself be an iota iterator's value type.
template<class T>
consteval bool follows_iota() {
    if constexpr (requires { views::iota(T(0), T(3)); }) {
        return index_bound<T> &&
            std::same_as<decltype(views::indices(T(3))), decltype(views::iota(T(0), T(3)))>;
    } else {
        return !index_bound<T>;
    }
}

using wider = ranges::range_difference_t<decltype(views::iota(0ull))>;
static_assert(follows_iota<wider>());
static_assert(follows_iota<unsigned long long>());

TEST(Indices, EvaluatesBoundOnceAndComposes) {
    constexpr std::array values{3, 5, 7};
    std::size_t calls = 0;
    auto bound = [&] { ++calls; return values.size(); };
    auto products = views::indices(bound()) | views::transform([&](auto i) {
        return (i + 1) * values[i];
    });
    std::size_t sum = 0;
    for (auto product : products) sum += product;
    EXPECT_EQ(sum, 34u);
    EXPECT_EQ(calls, 1u);
}

} // namespace
