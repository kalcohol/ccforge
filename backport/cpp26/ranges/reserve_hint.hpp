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

#include <concepts>
#include <ranges>
#include <type_traits>

namespace std::ranges::__forge_ranges {

template<class V>
concept simple_view = view<V> && range<const V>
    && same_as<iterator_t<V>, iterator_t<const V>>
    && same_as<sentinel_t<V>, sentinel_t<const V>>;

#if defined(__cpp_lib_ranges_reserve_hint) && __cpp_lib_ranges_reserve_hint >= 202502L

using ranges::reserve_hint;

#else

// Private lvalue subset of [range.prim.size.hint] for adaptor members.
// Do not introduce a public customization point on pre-C++26 libraries.
namespace __hint {

// Delegate recognition of implementation-defined integer-like types to
// ranges::size. Its member candidate needs the same result type category.
template<class T>
struct __size_result {
    T size() const;
};

template<class T>
concept __integer_like = requires(__size_result<T>& value) { ranges::size(value); };

template<class R>
concept __member_hint = requires(R& r) {
    { auto(r.reserve_hint()) } -> __integer_like;
};

void reserve_hint() = delete;

template<class R>
concept __adl_hint = (is_class_v<R> || is_union_v<R> || is_enum_v<R>) && requires(R& r) {
    { auto(reserve_hint(r)) } -> __integer_like;
};

struct __hint_fn {
    template<class R>
        requires (sized_range<R> || __member_hint<R> || __adl_hint<R>)
    constexpr auto operator()(R& r) const {
        if constexpr (sized_range<R>) return ranges::size(r);
        else if constexpr (__member_hint<R>) return auto(r.reserve_hint());
        else return auto(reserve_hint(r));
    }
};

} // namespace __hint

inline constexpr __hint::__hint_fn reserve_hint{};

#endif

template<class R>
concept approximately_sized_range = range<R> && requires(R& r) {
    __forge_ranges::reserve_hint(r);
};

} // namespace std::ranges::__forge_ranges
