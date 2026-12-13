#include <numeric>

#if !defined(__cpp_lib_saturation_arithmetic) || __cpp_lib_saturation_arithmetic < 202603L
#error "<numeric> must advertise the P4052 spellings"
#endif

#include <algorithm>
#include <climits>
#include <concepts>
#include <limits>
#include <type_traits>
#include <version>

#include <gtest/gtest.h>

namespace {
static_assert(__cpp_lib_saturation_arithmetic >= 202603L);
static_assert(std::gcd(15, 6) == 3);

template<class T, class U>
concept any_binary = requires(T x, U y) { std::saturating_add(x, y); }
                  || requires(T x, U y) { std::saturating_sub(x, y); }
                  || requires(T x, U y) { std::saturating_mul(x, y); }
                  || requires(T x, U y) { std::saturating_div(x, y); };

template<class T>
concept excluded = !any_binary<T, T>
    && !requires(T x) { std::saturating_cast<int>(x); }
    && !requires(int x) { std::saturating_cast<T>(x); };

enum plain_enum { item };
struct convertible { operator int() const { return 1; } };
static_assert(excluded<bool> && excluded<char> && excluded<wchar_t>);
static_assert(excluded<char8_t> && excluded<char16_t> && excluded<char32_t>);
static_assert(excluded<float> && excluded<int*> && excluded<plain_enum> && excluded<convertible>);
static_assert(!any_binary<int, unsigned> && !any_binary<short, int>);

template<class T>
concept constant_zero_division = requires {
    typename std::integral_constant<T, std::saturating_div(T{1}, T{0})>;
};
static_assert(!constant_zero_division<int> && !constant_zero_division<unsigned>);

template<class T>
constexpr bool boundaries() {
    static_assert(requires(T x, T y) {
        { std::saturating_add(x, y) } noexcept -> std::same_as<T>;
        { std::saturating_sub(x, y) } noexcept -> std::same_as<T>;
        { std::saturating_mul(x, y) } noexcept -> std::same_as<T>;
        { std::saturating_div(x, y) } noexcept -> std::same_as<T>;
        { std::saturating_cast<T>(x) } noexcept -> std::same_as<T>;
    });
    constexpr T lo = (std::numeric_limits<T>::min)();
    constexpr T hi = (std::numeric_limits<T>::max)();
    constexpr T half = hi / 2;
    if (std::saturating_add(hi, T{1}) != hi ||
        std::saturating_add(hi, hi) != hi ||
        std::saturating_sub(lo, T{1}) != lo ||
        std::saturating_sub(lo, hi) != lo ||
        std::saturating_mul(hi, hi) != hi ||
        std::saturating_mul(T{2}, half) != hi - 1 ||
        std::saturating_mul(T{2}, T(half + 1)) != hi ||
        std::saturating_mul(hi, T{0}) != 0 ||
        std::saturating_div(hi, T{2}) != half ||
        std::saturating_cast<T>(hi) != hi ||
        std::saturating_cast<T>(lo) != lo) return false;
    if constexpr (std::numeric_limits<T>::is_signed) {
        return std::saturating_add(lo, lo) == lo &&
               std::saturating_add(lo, hi) == -1 &&
               std::saturating_sub(hi, lo) == hi &&
               std::saturating_sub(T{-1}, lo) == hi &&
               std::saturating_mul(lo, lo) == hi &&
               std::saturating_mul(lo, T{-1}) == hi &&
               std::saturating_mul(lo, T{1}) == lo &&
               std::saturating_mul(lo, T{2}) == lo &&
               std::saturating_mul(T{2}, lo) == lo &&
               std::saturating_mul(T{-3}, T{-2}) == 6 &&
               std::saturating_div(lo, T{-1}) == hi &&
               std::saturating_div(T{-7}, T{2}) == -3;
    }
    return std::saturating_sub(T{0}, hi) == 0 && std::saturating_cast<T>(-1) == 0;
}

static_assert(boundaries<signed char>() && boundaries<unsigned char>());
static_assert(boundaries<short>() && boundaries<unsigned short>());
static_assert(boundaries<int>() && boundaries<unsigned>());
static_assert(boundaries<long>() && boundaries<unsigned long>());
static_assert(boundaries<long long>() && boundaries<unsigned long long>());

static_assert(std::saturating_cast<int>(ULLONG_MAX) == INT_MAX);
static_assert(std::saturating_cast<unsigned>(LLONG_MIN) == 0u);
static_assert(std::saturating_cast<signed char>(LLONG_MIN) == SCHAR_MIN);
static_assert(std::saturating_cast<unsigned char>(ULLONG_MAX) == UCHAR_MAX);
static_assert(std::saturating_cast<unsigned long long>(LLONG_MAX) == LLONG_MAX);
static_assert(std::saturating_cast<long long>(static_cast<unsigned char>(42)) == 42);

#if defined(__SIZEOF_INT128__) && defined(FORGE_BACKPORT_SATURATION_ARITHMETIC_HPP_INCLUDED)
__extension__ using wide_signed = __int128;
__extension__ using wide_unsigned = unsigned __int128;
static_assert(boundaries<wide_signed>() && boundaries<wide_unsigned>());
static_assert(std::saturating_cast<long long>(wide_signed{1} << 100) == LLONG_MAX);
#endif

TEST(SaturationArithmetic, IntegerBoundaries) {
    EXPECT_TRUE(boundaries<signed char>());
    EXPECT_TRUE(boundaries<unsigned char>());
    EXPECT_TRUE(boundaries<short>());
    EXPECT_TRUE(boundaries<unsigned short>());
    EXPECT_TRUE(boundaries<int>());
    EXPECT_TRUE(boundaries<unsigned>());
    EXPECT_TRUE(boundaries<long>());
    EXPECT_TRUE(boundaries<unsigned long>());
    EXPECT_TRUE(boundaries<long long>());
    EXPECT_TRUE(boundaries<unsigned long long>());
}

#if CHAR_BIT == 8
template<class T>
constexpr long clamp_to(long value) {
    return std::clamp<long>(value, (std::numeric_limits<T>::min)(),
                           (std::numeric_limits<T>::max)());
}

// All 8-bit inputs and products fit into long, including on 16-bit int targets.
template<class T, class Other>
void check_all_pairs() {
    constexpr long lo = (std::numeric_limits<T>::min)();
    constexpr long hi = (std::numeric_limits<T>::max)();
    for (long a = lo; a <= hi; ++a) {
        const T x = static_cast<T>(a);
        ASSERT_EQ(std::saturating_cast<Other>(x), clamp_to<Other>(a));
        for (long b = lo; b <= hi; ++b) {
            const T y = static_cast<T>(b);
            ASSERT_EQ(std::saturating_add(x, y), clamp_to<T>(a + b)) << a << ", " << b;
            ASSERT_EQ(std::saturating_sub(x, y), clamp_to<T>(a - b)) << a << ", " << b;
            ASSERT_EQ(std::saturating_mul(x, y), clamp_to<T>(a * b)) << a << ", " << b;
            if (b != 0) {
                ASSERT_EQ(std::saturating_div(x, y), clamp_to<T>(a / b)) << a << ", " << b;
            }
        }
    }
}

TEST(SaturationArithmetic, EveryBytePair) {
    check_all_pairs<signed char, unsigned char>();
    check_all_pairs<unsigned char, signed char>();
}
#endif
} // namespace
