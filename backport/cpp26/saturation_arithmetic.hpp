// MIT License
//
// Copyright (c) 2026 Forge Project
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <limits>
#include <type_traits>
#include <version>

#if !defined(FORGE_HAS_NATIVE_SATURATION_ARITHMETIC) && \
    (!defined(__cpp_lib_saturation_arithmetic) || __cpp_lib_saturation_arithmetic == 202311L)

#define FORGE_BACKPORT_SATURATION_ARITHMETIC_HPP_INCLUDED 1
#undef __cpp_lib_saturation_arithmetic
#define __cpp_lib_saturation_arithmetic 202603L

namespace std {
namespace __forge_saturation {

// [basic.fundamental] excludes bool and the distinct character types.
// Some libraries do not classify the extended types in strict modes.
#if defined(__SIZEOF_INT128__)
__extension__ using __wide_signed = __int128;
__extension__ using __wide_unsigned = unsigned __int128;
#endif

template<class T>
concept __integer =
    (is_integral_v<T> && is_same_v<T, remove_cv_t<T>> &&
     !is_same_v<T, bool> && !is_same_v<T, char> && !is_same_v<T, wchar_t> &&
     !is_same_v<T, char8_t> && !is_same_v<T, char16_t> && !is_same_v<T, char32_t>)
#if defined(__SIZEOF_INT128__)
    || is_same_v<T, __wide_signed> || is_same_v<T, __wide_unsigned>
#endif
    ;

} // namespace __forge_saturation

template<__forge_saturation::__integer T>
constexpr T saturating_add(T x, T y) noexcept {
  constexpr T hi = (numeric_limits<T>::max)();
  if (y > 0 && x > hi - y) return hi;
  if constexpr (numeric_limits<T>::is_signed) {
    constexpr T lo = (numeric_limits<T>::min)();
    if (y < 0 && x < lo - y) return lo;
  }
  return static_cast<T>(x + y);
}

template<__forge_saturation::__integer T>
constexpr T saturating_sub(T x, T y) noexcept {
  constexpr T lo = (numeric_limits<T>::min)();
  if (y > 0 && x < lo + y) return lo;
  if constexpr (numeric_limits<T>::is_signed) {
    constexpr T hi = (numeric_limits<T>::max)();
    if (y < 0 && x > hi + y) return hi;
  }
  return static_cast<T>(x - y);
}

template<__forge_saturation::__integer T>
constexpr T saturating_mul(T x, T y) noexcept {
  constexpr T hi = (numeric_limits<T>::max)();
#if defined(__has_builtin)
#  if __has_builtin(__builtin_mul_overflow)
  if (!is_constant_evaluated()) {
    T product;
    if (!__builtin_mul_overflow(x, y, &product)) return product;
    if constexpr (numeric_limits<T>::is_signed) {
      if ((x < 0) != (y < 0)) return (numeric_limits<T>::min)();
    }
    return hi;
  }
#  endif
#endif
  // Bound the product before multiplication, including after integral
  // promotion. The lower limit is only ever divided by a positive operand.
  if constexpr (numeric_limits<T>::is_signed) {
    constexpr T lo = (numeric_limits<T>::min)();
    if (x < 0 && y < 0 && x < hi / y) return hi;
    if (x > 0 && y < lo / x) return lo;
    if (y > 0 && x < lo / y) return lo;
  }
  if (y > 0 && x > hi / y) return hi;
  return static_cast<T>(x * y);
}

template<__forge_saturation::__integer T>
constexpr T saturating_div(T x, T y) noexcept {
  if constexpr (numeric_limits<T>::is_signed) {
    if (x == (numeric_limits<T>::min)() && y == -1) return (numeric_limits<T>::max)();
  }
  return static_cast<T>(x / y);
}

template<__forge_saturation::__integer R, __forge_saturation::__integer T>
constexpr R saturating_cast(T x) noexcept {
  using Source = numeric_limits<T>;
  using Target = numeric_limits<R>;
  if constexpr (Source::is_signed && !Target::is_signed) {
    if (x < 0) return R{0};
  }
  // With fewer value bits in the destination, compare in the source type.
  if constexpr (Target::digits < Source::digits) {
    if constexpr (Source::is_signed && Target::is_signed) {
      if (x < static_cast<T>((Target::min)())) return (Target::min)();
    }
    if (x > static_cast<T>((Target::max)())) return (Target::max)();
  }
  return static_cast<R>(x);
}

} // namespace std

#endif
