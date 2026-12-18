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

#include "integer_like.hpp"

#include <type_traits>
#include <utility>
#include <version>

#if !defined(FORGE_HAS_NATIVE_RANGES_INDICES) && !defined(__cpp_lib_ranges_indices)

#define FORGE_BACKPORT_RANGES_INDICES_HPP_INCLUDED 1
#define __cpp_lib_ranges_indices 202506L

namespace std::ranges {

namespace __forge_ranges {

struct __indices_fn {
    template<class T>
        requires __integer_like<remove_cvref_t<T>> && requires(T&& bound) {
            views::iota(remove_cvref_t<T>(0), std::forward<T>(bound));
        }
    constexpr auto operator()(T&& end) const
        noexcept(noexcept(views::iota(remove_cvref_t<T>(0), std::forward<T>(end)))) {
        return views::iota(remove_cvref_t<T>(0), std::forward<T>(end));
    }
};

} // namespace __forge_ranges

namespace views {
inline constexpr __forge_ranges::__indices_fn indices{};
} // namespace views

} // namespace std::ranges

#endif
