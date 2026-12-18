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
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <version>

#if !defined(FORGE_HAS_NATIVE_RANGES_CACHE_LATEST) && !defined(FORGE_NO_RANGES_CACHE_LATEST_BACKPORT) && \
    !defined(__cpp_lib_ranges_cache_latest)

#define FORGE_BACKPORT_RANGES_CACHE_LATEST_HPP_INCLUDED 1
#define __cpp_lib_ranges_cache_latest 202411L

namespace std::ranges {

template<input_range V> requires view<V>
class cache_latest_view;

namespace __forge_ranges {

// Initialize the object directly from *i, including immovable prvalues.
// Storing a reference instead requires the address of the original object,
// even when the iterator yields an xvalue.
template<class Ref>
struct __latest_element {
    Ref value;

    template<class I>
    constexpr explicit __latest_element(const I& i) : value(*i) {}
    constexpr Ref& get() noexcept { return value; }
};

template<class Ref> requires is_reference_v<Ref>
struct __latest_element<Ref> {
    add_pointer_t<Ref> ptr;

    template<class I>
    constexpr explicit __latest_element(const I& i) {
        auto&& referent = *i;
        ptr = std::addressof(referent);
    }
    constexpr Ref& get() noexcept { return *ptr; }
};

// [range.nonprop.cache] A cached reference may point into the view itself.
template<class Ref>
struct __latest_cache {
    optional<__latest_element<Ref>> data;

    constexpr __latest_cache() = default;
    constexpr __latest_cache(const __latest_cache&) noexcept {}
    constexpr __latest_cache(__latest_cache&& other) noexcept { other.data.reset(); }

    constexpr __latest_cache& operator=(const __latest_cache& other) noexcept {
        if (this != std::addressof(other)) data.reset();
        return *this;
    }

    constexpr __latest_cache& operator=(__latest_cache&& other) noexcept {
        data.reset();
        other.data.reset();
        return *this;
    }
};

template<input_range V> requires view<V>
class __latest_iterator {
    cache_latest_view<V>* parent_;
    iterator_t<V> current_;

    friend class cache_latest_view<V>;
    constexpr explicit __latest_iterator(cache_latest_view<V>& parent)
        : parent_(std::addressof(parent)), current_(ranges::begin(parent.base_)) {}

public:
    using difference_type = range_difference_t<V>;
    using value_type = range_value_t<V>;
    using iterator_concept = input_iterator_tag;

    __latest_iterator(__latest_iterator&&) = default;
    __latest_iterator& operator=(__latest_iterator&&) = default;

    constexpr iterator_t<V> base() && { return std::move(current_); }
    constexpr const iterator_t<V>& base() const & noexcept { return current_; }

    constexpr range_reference_t<V>& operator*() const {
        auto& data = parent_->cache_.data;
        if (!data) data.emplace(current_);
        return data->get();
    }

    constexpr __latest_iterator& operator++() {
        parent_->cache_.data.reset();
        ++current_;
        return *this;
    }
    constexpr void operator++(int) { ++*this; }

    friend constexpr range_rvalue_reference_t<V> iter_move(const __latest_iterator& i)
        noexcept(noexcept(ranges::iter_move(i.current_))) {
        return ranges::iter_move(i.current_);
    }

    friend constexpr void iter_swap(const __latest_iterator& x, const __latest_iterator& y)
        noexcept(noexcept(ranges::iter_swap(x.current_, y.current_)))
        requires indirectly_swappable<iterator_t<V>> {
        ranges::iter_swap(x.current_, y.current_);
    }
};

template<input_range V> requires view<V>
class __latest_sentinel {
    sentinel_t<V> end_ = sentinel_t<V>();

    friend class cache_latest_view<V>;
    constexpr explicit __latest_sentinel(cache_latest_view<V>& parent)
        : end_(ranges::end(parent.base_)) {}

public:
    __latest_sentinel() = default;
    constexpr sentinel_t<V> base() const { return end_; }

    friend constexpr bool operator==(const __latest_iterator<V>& x, const __latest_sentinel& y) {
        return x.base() == y.end_;
    }

    friend constexpr range_difference_t<V> operator-(const __latest_iterator<V>& x, const __latest_sentinel& y)
        requires sized_sentinel_for<sentinel_t<V>, iterator_t<V>> {
        return x.base() - y.end_;
    }

    friend constexpr range_difference_t<V> operator-(const __latest_sentinel& x, const __latest_iterator<V>& y)
        requires sized_sentinel_for<sentinel_t<V>, iterator_t<V>> {
        return x.end_ - y.base();
    }
};

} // namespace __forge_ranges

template<input_range V> requires view<V>
class cache_latest_view : public view_interface<cache_latest_view<V>> {
    V base_ = V();
    __forge_ranges::__latest_cache<range_reference_t<V>> cache_;

    friend class __forge_ranges::__latest_iterator<V>;
    friend class __forge_ranges::__latest_sentinel<V>;

public:
    cache_latest_view() requires default_initializable<V> = default;
    constexpr explicit cache_latest_view(V base) : base_(std::move(base)) {}

    constexpr V base() const & requires copy_constructible<V> { return base_; }
    constexpr V base() && { return std::move(base_); }

    constexpr auto begin() { return __forge_ranges::__latest_iterator<V>(*this); }
    constexpr auto end() { return __forge_ranges::__latest_sentinel<V>(*this); }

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
cache_latest_view(R&&) -> cache_latest_view<views::all_t<R>>;

namespace __forge_ranges {

struct __cache_latest_fn : range_adaptor_closure<__cache_latest_fn> {
    template<class R> requires requires(R&& r) { cache_latest_view(std::forward<R>(r)); }
    constexpr auto operator()(R&& r) const
        noexcept(noexcept(cache_latest_view(std::forward<R>(r)))) {
        return cache_latest_view(std::forward<R>(r));
    }
};

} // namespace __forge_ranges

namespace views {
inline constexpr __forge_ranges::__cache_latest_fn cache_latest{};
} // namespace views

} // namespace std::ranges

#endif
