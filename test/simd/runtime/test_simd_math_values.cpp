#include "simd_test_common.hpp"
#include <gtest/gtest.h>
#include <cmath>
#include <limits>

namespace {
template<class T> void same_value(T actual, T expected) {
    if (std::isnan(expected)) {
        EXPECT_TRUE(std::isnan(actual));
    } else {
        EXPECT_EQ(actual, expected);
        if (expected == T(0)) {
            EXPECT_EQ(std::signbit(actual), std::signbit(expected));
        }
    }
}
template<class T> void special_values() {
    using V = std::simd::vec<T, 9>;
    const T inf = std::numeric_limits<T>::infinity();
    const T nan = std::numeric_limits<T>::quiet_NaN();
    const T tiny = std::numeric_limits<T>::denorm_min();
    const T lanes[]{T(0), -T(0), inf, -inf, nan, tiny, -tiny, T(4), T(-1)};
    const V x([&](auto i) { return lanes[int(i)]; });
    const auto roots = std::simd::sqrt(x);
    const auto sines = std::simd::sin(x);
    const auto exps = std::simd::exp(x);
    const auto fused = std::simd::fma(x, V(T(1)), V(-T(0)));
    for (int i = 0; i < 9; ++i) {
        same_value(T(roots[i]), std::sqrt(lanes[i]));
        same_value(T(sines[i]), std::sin(lanes[i]));
        same_value(T(exps[i]), std::exp(lanes[i]));
        same_value(T(fused[i]), std::fma(lanes[i], T(1), -T(0)));
    }
    // (1 + e)(1 - e) - 1 is exactly -e^2. A rounded product would lose it.
    const T step = std::numeric_limits<T>::epsilon();
    const auto residual = std::simd::fma(V(T(1) + step), V(T(1) - step), V(T(-1)));
    same_value(T(residual[0]), std::fma(T(1) + step, T(1) - step, T(-1)));
    if constexpr (std::numeric_limits<T>::radix == 2 && std::numeric_limits<T>::is_iec559) {
        same_value(T(residual[0]), -step * step);
    }
}

template<class T> void finite_parts() {
    using limits = std::numeric_limits<T>;
    if constexpr (limits::radix != 2 || !limits::is_iec559) {
        GTEST_SKIP() << "These exact decompositions need binary IEC 60559";
    }
    using V = std::simd::vec<T, 9>;
    const T tiny = limits::denorm_min();
    const T top = T(1) - limits::epsilon() / T(2);
    const T inputs[]{T(0), -T(0), tiny, -tiny, -limits::min(), limits::max(),
                     T(-1.75), T(0.5), T(-2)};
    const T fractions[]{T(0), -T(0), T(0.5), T(-0.5), T(-0.5), top,
                        T(-0.875), T(0.5), T(-0.5)};
    constexpr int tiny_exp = limits::min_exponent - limits::digits + 1;
    const int powers[]{0, 0, tiny_exp, tiny_exp, limits::min_exponent,
                       limits::max_exponent, 1, 0, 2};
    V x([&](auto i) { return inputs[int(i)]; });
    std::simd::rebind_t<int, V> exponents(42);
    const auto fraction = std::simd::frexp(x, &exponents);
    const auto restored = std::simd::ldexp(fraction, exponents);

    // The input and the integral output can be the same vector.
    const auto remainder = std::simd::modf(x, &x);
    const T integral[]{T(0), -T(0), T(0), -T(0), -T(0), limits::max(),
                       T(-1), T(0), T(-2)};
    const T residual[]{T(0), -T(0), tiny, -tiny, -limits::min(), T(0),
                       T(-0.75), T(0.5), -T(0)};
    for (int i = 0; i < V::size; ++i) {
        SCOPED_TRACE(i);
        same_value(T(fraction[i]), fractions[i]);
        EXPECT_EQ(int(exponents[i]), powers[i]);
        same_value(T(restored[i]), inputs[i]);
        same_value(T(x[i]), integral[i]);
        same_value(T(remainder[i]), residual[i]);
    }
}
TEST(SimdMathValues, FloatFiniteParts) { finite_parts<float>(); }
TEST(SimdMathValues, DoubleFiniteParts) { finite_parts<double>(); }
TEST(SimdMathValues, FloatSpecialValues) { special_values<float>(); }
TEST(SimdMathValues, DoubleSpecialValues) { special_values<double>(); }
} // namespace
