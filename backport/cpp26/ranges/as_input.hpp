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

#include "reserve_hint.hpp"

#include <iterator>
#include <utility>
#include <version>

#if !defined(FORGE_HAS_NATIVE_RANGES_AS_INPUT) && !defined(FORGE_NO_RANGES_AS_INPUT_BACKPORT) && \
    !defined(__cpp_lib_ranges_as_input)

#define FORGE_BACKPORT_RANGES_AS_INPUT_HPP_INCLUDED 1
#define __cpp_lib_ranges_as_input 202502L

namespace std::ranges {

template<input_range V> requires view<V>
class as_input_view;

namespace __forge_ranges {

// Keep the iterator's ADL customization functions out of the CPO namespace.
template<class V, bool Const>
class __as_input_iterator {
    using Base = conditional_t<Const, const V, V>;
    iterator_t<Base> current_ = iterator_t<Base>();

    friend class ranges::as_input_view<V>;
    template<class, bool> friend class __as_input_iterator;

    constexpr explicit __as_input_iterator(iterator_t<Base> current)
        : current_(std::move(current)) {}

public:
    using difference_type = range_difference_t<Base>;
    using value_type = range_value_t<Base>;
    using iterator_concept = input_iterator_tag;

    __as_input_iterator() requires default_initializable<iterator_t<Base>> = default;
    __as_input_iterator(__as_input_iterator&&) = default;
    __as_input_iterator& operator=(__as_input_iterator&&) = default;

    constexpr __as_input_iterator(__as_input_iterator<V, !Const> other)
        requires Const && convertible_to<iterator_t<V>, iterator_t<Base>>
        : current_(std::move(other.current_)) {}

    constexpr iterator_t<Base> base() && { return std::move(current_); }
    constexpr const iterator_t<Base>& base() const & noexcept { return current_; }
    constexpr decltype(auto) operator*() const { return *current_; }

    constexpr __as_input_iterator& operator++() {
        ++current_;
        return *this;
    }

    constexpr void operator++(int) { ++*this; }

    friend constexpr bool operator==(const __as_input_iterator& x, const sentinel_t<Base>& y) {
        return x.current_ == y;
    }

    friend constexpr difference_type operator-(const sentinel_t<Base>& y, const __as_input_iterator& x)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
        return y - x.current_;
    }

    friend constexpr difference_type operator-(const __as_input_iterator& x, const sentinel_t<Base>& y)
        requires sized_sentinel_for<sentinel_t<Base>, iterator_t<Base>> {
        return x.current_ - y;
    }

    friend constexpr range_rvalue_reference_t<Base> iter_move(const __as_input_iterator& i)
        noexcept(noexcept(ranges::iter_move(i.current_))) {
        return ranges::iter_move(i.current_);
    }

    friend constexpr void iter_swap(const __as_input_iterator& x, const __as_input_iterator& y)
        noexcept(noexcept(ranges::iter_swap(x.current_, y.current_)))
        requires indirectly_swappable<iterator_t<Base>> {
        ranges::iter_swap(x.current_, y.current_);
    }
};

} // namespace __forge_ranges

template<input_range V> requires view<V>
class as_input_view : public view_interface<as_input_view<V>> {
    V base_ = V();

public:
    as_input_view() requires default_initializable<V> = default;
    constexpr explicit as_input_view(V base) : base_(std::move(base)) {}

    constexpr V base() const & requires copy_constructible<V> { return base_; }
    constexpr V base() && { return std::move(base_); }

    constexpr auto begin() requires (!__forge_ranges::simple_view<V>) {
        return __forge_ranges::__as_input_iterator<V, false>(ranges::begin(base_));
    }

    constexpr auto begin() const requires range<const V> {
        return __forge_ranges::__as_input_iterator<V, true>(ranges::begin(base_));
    }

    constexpr auto end() requires (!__forge_ranges::simple_view<V>) { return ranges::end(base_); }
    constexpr auto end() const requires range<const V> { return ranges::end(base_); }
    constexpr auto size() requires sized_range<V> { return ranges::size(base_); }
    constexpr auto size() const requires sized_range<const V> { return ranges::size(base_); }

    constexpr auto reserve_hint() requires __forge_ranges::approximately_sized_range<V> {
        return __forge_ranges::reserve_hint(base_);
    }

    constexpr auto reserve_hint() const requires __forge_ranges::approximately_sized_range<const V> {
        return __forge_ranges::reserve_hint(base_);
    }
};

template<class R>
as_input_view(R&&) -> as_input_view<views::all_t<R>>;

template<class V>
inline constexpr bool enable_borrowed_range<as_input_view<V>> = enable_borrowed_range<V>;

namespace __forge_ranges {

struct __as_input_fn : range_adaptor_closure<__as_input_fn> {
    template<viewable_range R> requires input_range<R>
    constexpr auto operator()(R&& r) const
        noexcept(!common_range<R> && !forward_range<R> && noexcept(views::all(std::forward<R>(r)))) {
        if constexpr (!common_range<R> && !forward_range<R>) {
            return views::all(std::forward<R>(r));
        } else {
            return as_input_view(std::forward<R>(r));
        }
    }
};

} // namespace __forge_ranges

namespace views {
inline constexpr __forge_ranges::__as_input_fn as_input{};
} // namespace views

} // namespace std::ranges

#endif
