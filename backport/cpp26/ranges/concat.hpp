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

#include <compare>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <limits>
#include <ranges>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#if !defined(FORGE_HAS_NATIVE_RANGES_CONCAT) && !defined(__cpp_lib_ranges_concat)

#define FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED 1
#define __cpp_lib_ranges_concat 202403L

namespace std::ranges {
namespace __forge_concat {

template<class... Rs> using __ref_t = common_reference_t<range_reference_t<Rs>...>;
template<class... Rs> using __rref_t = common_reference_t<range_rvalue_reference_t<Rs>...>;
template<class... Rs> using __value_t = common_type_t<range_value_t<Rs>...>;

template<class Ref, class RRef, class It>
concept __readable = requires(const It it) {
    { *it } -> convertible_to<Ref>;
    { ranges::iter_move(it) } -> convertible_to<RRef>;
};

template<class... Rs>
concept __concatable = requires {
    typename __ref_t<Rs...>;
    typename __rref_t<Rs...>;
    typename __value_t<Rs...>;
} && common_reference_with<__ref_t<Rs...>&&, __value_t<Rs...>&>
  && common_reference_with<__ref_t<Rs...>&&, __rref_t<Rs...>&&>
  && common_reference_with<__rref_t<Rs...>&&, const __value_t<Rs...>&>
  && (__readable<__ref_t<Rs...>, __rref_t<Rs...>, iterator_t<Rs>> && ...);

template<class... Rs>
struct __properties {
    using __tuple = tuple<Rs...>;
    static constexpr auto __prefix = make_index_sequence<sizeof...(Rs) - 1>{};
    static constexpr bool __bidi = (bidirectional_range<Rs> && ...) &&
        []<size_t... I>(index_sequence<I...>) {
            return (common_range<tuple_element_t<I, __tuple>> && ...);
        }(__prefix);
    static constexpr bool __random = __bidi && (random_access_range<Rs> && ...) &&
        []<size_t... I>(index_sequence<I...>) {
            return (sized_range<tuple_element_t<I, __tuple>> && ...);
        }(__prefix);
    static constexpr bool __sized_end = (sized_sentinel_for<sentinel_t<Rs>, iterator_t<Rs>> && ...) &&
        []<size_t... I>(index_sequence<I...>) {
            return (sized_range<tuple_element_t<I + 1, __tuple>> && ...);
        }(__prefix);

    using __concept = conditional_t<__random, random_access_iterator_tag,
        conditional_t<__bidi, bidirectional_iterator_tag,
        conditional_t<(forward_range<Rs> && ...), forward_iterator_tag, input_iterator_tag>>>;
};

// The legacy category is irrelevant for a by-value reference. A C++20
// forward iterator may specialize iterator_traits without defining one.
template<class Ref, class Tag, class... Rs>
concept __legacy = is_reference_v<Ref>
    && (derived_from<typename iterator_traits<iterator_t<Rs>>::iterator_category, Tag> && ...);

template<class... Rs>
struct __category {};

template<class... Rs> requires (forward_range<Rs> && ...)
struct __category<Rs...> {
private:
    template<class Tag>
    static constexpr bool __all = __legacy<__ref_t<Rs...>, Tag, Rs...>;
    using __props = __properties<Rs...>;
public:
    using iterator_category = conditional_t<__props::__random && __all<random_access_iterator_tag>,
        random_access_iterator_tag,
        conditional_t<__props::__bidi && __all<bidirectional_iterator_tag>, bidirectional_iterator_tag,
        conditional_t<__all<forward_iterator_tag>, forward_iterator_tag, input_iterator_tag>>>;
};

// Ask subrange for the unsigned counterpart of a signed integer-like
// difference type, including implementation-defined extended types.
template<class D>
struct __cursor {
    using difference_type = D;
    int& operator*() const;
    __cursor& operator++();
    void operator++(int);
};

template<class... Sizes>
constexpr auto __sum(Sizes... sizes) {
    using T = common_type_t<Sizes...>;
    if constexpr (numeric_limits<T>::is_signed) {
        using U = range_size_t<subrange<__cursor<T>, unreachable_sentinel_t, subrange_kind::sized>>;
        return (U(sizes) + ...);
    } else {
        return (T(sizes) + ...);
    }
}

template<bool Const, class T>
using __maybe_const = conditional_t<Const, const T, T>;

} // namespace __forge_concat

template<input_range... Views>
    requires (view<Views> && ...) && (sizeof...(Views) > 0)
          && __forge_concat::__concatable<Views...>
class concat_view : public view_interface<concat_view<Views...>> {
    tuple<Views...> __views;
    static constexpr size_t __last = sizeof...(Views) - 1;

    template<bool Const, class T>
    using __cv = __forge_concat::__maybe_const<Const, T>;

    template<bool Const>
    class __iterator : public __forge_concat::__category<__cv<Const, Views>...> {
        template<bool> friend class __iterator;
        using __parent_t = __cv<Const, concat_view>;
        using __props = __forge_concat::__properties<__cv<Const, Views>...>;
        using __storage = variant<iterator_t<__cv<Const, Views>>...>;
        using __reference_t = __forge_concat::__ref_t<__cv<Const, Views>...>;
        using __rvalue_t = __forge_concat::__rref_t<__cv<Const, Views>...>;

    public:
        using value_type = __forge_concat::__value_t<__cv<Const, Views>...>;
        using difference_type = common_type_t<range_difference_t<__cv<Const, Views>>...>;
        using iterator_concept = typename __props::__concept;

    private:
        __parent_t* __parent = nullptr;
        __storage __it;

        // Keep construction internal even on compilers that check access
        // at the call site of a constexpr factory.
        struct __key { explicit __key() = default; };

    public:
        template<size_t I, class It>
        constexpr __iterator(__key, __parent_t* parent, in_place_index_t<I> tag, It&& pos)
            : __parent(parent), __it(tag, std::forward<It>(pos)) {}

    private:
        // Dispatch by index, since adjacent ranges can use identical iterators.
        template<size_t I = 0, class F>
        constexpr decltype(auto) __dispatch(F&& f) const {
            if constexpr (I < __last) {
                if (__it.index() != I) return __dispatch<I + 1>(f);
            }
            return f(integral_constant<size_t, I>{});
        }

        template<size_t I>
        constexpr auto& __base() const { return std::get<I>(__parent->__views); }

        template<size_t I>
        constexpr void __satisfy() {
            if constexpr (I < __last) {
                if (std::get<I>(__it) == ranges::end(__base<I>())) {
                    __it.template emplace<I + 1>(ranges::begin(__base<I + 1>()));
                    __satisfy<I + 1>();
                }
            }
        }

        template<size_t I>
        constexpr void __prev() {
            if constexpr (I > 0) {
                if (std::get<I>(__it) == ranges::begin(__base<I>())) {
                    __it.template emplace<I - 1>(ranges::end(__base<I - 1>()));
                    return __prev<I - 1>();
                }
            }
            --std::get<I>(__it);
        }

        template<size_t I>
        constexpr void __advance(difference_type n) {
            auto& pos = std::get<I>(__it);
            if constexpr (I > 0) {
                if (n < 0) {
                    const difference_type offset = pos - ranges::begin(__base<I>());
                    if (n < -offset) {
                        __it.template emplace<I - 1>(ranges::end(__base<I - 1>()));
                        return __advance<I - 1>(offset + n);
                    }
                }
            }
            if constexpr (I < __last) {
                if (n >= 0) {
                    const difference_type left = ranges::end(__base<I>()) - pos;
                    if (n >= left) {
                        __it.template emplace<I + 1>(ranges::begin(__base<I + 1>()));
                        return __advance<I + 1>(n - left);
                    }
                }
            }
            pos += static_cast<iter_difference_t<variant_alternative_t<I, __storage>>>(n);
        }

        // The range at the current position need not be sized. In particular
        // the last range can be infinite even for a random-access iterator.
        template<size_t I>
        constexpr difference_type __segment(size_t end_index) const {
            if (I < __it.index() || I >= end_index) return 0;
            if (I == __it.index())
                return ranges::end(__base<I>()) - std::get<I>(__it);
            if constexpr (I != 0) return static_cast<difference_type>(ranges::size(__base<I>()));
            return 0;
        }

        template<size_t... I>
        constexpr difference_type __until(index_sequence<I...>, size_t end_index) const {
            return (difference_type{} + ... + __segment<I>(end_index));
        }

    public:
        static constexpr auto __first(__parent_t& self) {
            __iterator it(__key{}, &self, in_place_index<0>, ranges::begin(std::get<0>(self.__views)));
            it.template __satisfy<0>();
            return it;
        }

        static constexpr auto __end(__parent_t& self) {
            using Last = tuple_element_t<__last, tuple<Views...>>;
            if constexpr ((forward_range<__cv<Const, Views>> && ...) && common_range<__cv<Const, Last>>) {
                return __iterator(__key{}, &self, in_place_index<__last>,
                                  ranges::end(std::get<__last>(self.__views)));
            } else {
                return default_sentinel;
            }
        }

        __iterator() = default;
        constexpr __iterator(__iterator<!Const> other)
            requires Const && (convertible_to<iterator_t<Views>, iterator_t<const Views>> && ...)
            : __parent(other.__parent)
            , __it(other.__dispatch([&]<size_t I>(integral_constant<size_t, I>) {
                return __storage(in_place_index<I>, std::get<I>(std::move(other.__it)));
            })) {}

        constexpr decltype(auto) operator*() const {
            return std::visit([](const auto& pos) -> __reference_t { return *pos; }, __it);
        }

        constexpr __iterator& operator++() {
            __dispatch([this]<size_t I>(integral_constant<size_t, I>) {
                ++std::get<I>(__it);
                __satisfy<I>();
            });
            return *this;
        }

        constexpr void operator++(int) { ++*this; }
        constexpr __iterator operator++(int) requires (forward_range<__cv<Const, Views>> && ...) {
            auto prev = *this;
            ++*this;
            return prev;
        }

        constexpr __iterator& operator--() requires __props::__bidi {
            __dispatch([this]<size_t I>(integral_constant<size_t, I>) { __prev<I>(); });
            return *this;
        }

        constexpr __iterator operator--(int) requires __props::__bidi {
            auto prev = *this;
            --*this;
            return prev;
        }

        constexpr __iterator& operator+=(difference_type n) requires __props::__random {
            if (n) __dispatch([this, n]<size_t I>(integral_constant<size_t, I>) { __advance<I>(n); });
            return *this;
        }
        constexpr __iterator& operator-=(difference_type n) requires __props::__random {
            return *this += -n;
        }
        constexpr decltype(auto) operator[](difference_type n) const requires __props::__random {
            return *(*this + n);
        }

        friend constexpr bool operator==(const __iterator& x, const __iterator& y)
            requires (equality_comparable<iterator_t<__cv<Const, Views>>> && ...) {
            return x.__it == y.__it;
        }
        friend constexpr bool operator==(const __iterator& x, default_sentinel_t) {
            constexpr auto last = sizeof...(Views) - 1;
            return x.__it.index() == last
                && std::get<last>(x.__it) == ranges::end(x.template __base<last>());
        }

        friend constexpr bool operator<(const __iterator& x, const __iterator& y)
            requires (random_access_range<__cv<Const, Views>> && ...) { return x.__it < y.__it; }
        friend constexpr bool operator>(const __iterator& x, const __iterator& y)
            requires (random_access_range<__cv<Const, Views>> && ...) { return x.__it > y.__it; }
        friend constexpr bool operator<=(const __iterator& x, const __iterator& y)
            requires (random_access_range<__cv<Const, Views>> && ...) { return x.__it <= y.__it; }
        friend constexpr bool operator>=(const __iterator& x, const __iterator& y)
            requires (random_access_range<__cv<Const, Views>> && ...) { return x.__it >= y.__it; }
        friend constexpr auto operator<=>(const __iterator& x, const __iterator& y)
            requires (random_access_range<__cv<Const, Views>> && ...)
                  && (three_way_comparable<iterator_t<__cv<Const, Views>>> && ...) {
            return x.__it <=> y.__it;
        }

        friend constexpr __iterator operator+(const __iterator& x, difference_type n)
            requires __props::__random { auto tmp = x; tmp += n; return tmp; }
        friend constexpr __iterator operator+(difference_type n, const __iterator& x)
            requires __props::__random { return x + n; }
        friend constexpr __iterator operator-(const __iterator& x, difference_type n)
            requires __props::__random { auto tmp = x; tmp -= n; return tmp; }

        friend constexpr difference_type operator-(const __iterator& x, const __iterator& y)
            requires __props::__random {
            if (x.__it.index() < y.__it.index()) return -(y - x);
            return x.__dispatch([&]<size_t I>(integral_constant<size_t, I>) -> difference_type {
                const auto& pos = std::get<I>(x.__it);
                if (y.__it.index() == I) return pos - std::get<I>(y.__it);
                return y.__until(make_index_sequence<I>{}, I)
                     + (pos - ranges::begin(x.template __base<I>()));
            });
        }

        friend constexpr difference_type operator-(default_sentinel_t, const __iterator& x)
            requires __props::__sized_end {
            return x.__until(index_sequence_for<Views...>{}, sizeof...(Views));
        }
        friend constexpr difference_type operator-(const __iterator& x, default_sentinel_t)
            requires __props::__sized_end { return -(default_sentinel - x); }

        friend constexpr decltype(auto) iter_move(const __iterator& x)
            noexcept(((is_nothrow_invocable_v<decltype(ranges::iter_move),
                                              const iterator_t<__cv<Const, Views>>&> &&
                       is_nothrow_convertible_v<range_rvalue_reference_t<__cv<Const, Views>>,
                                                __rvalue_t>) && ...)) {
            return std::visit([](const auto& pos) -> __rvalue_t {
                return ranges::iter_move(pos);
            }, x.__it);
        }

        friend constexpr void iter_swap(const __iterator& x, const __iterator& y)
            noexcept(noexcept(ranges::swap(*x, *y)) &&
                     (is_nothrow_invocable_v<decltype(ranges::iter_swap),
                         const iterator_t<__cv<Const, Views>>&, const iterator_t<__cv<Const, Views>>&> && ...))
            requires swappable_with<__reference_t, __reference_t> &&
                     (indirectly_swappable<iterator_t<__cv<Const, Views>>> && ...) {
            std::visit([&](const auto& a, const auto& b) {
                if constexpr (same_as<decltype(a), decltype(b)>) ranges::iter_swap(a, b);
                else ranges::swap(*x, *y);
            }, x.__it, y.__it);
        }
    };

    template<class Tuple, class Query>
    static constexpr auto __count(Tuple& bases, const Query& query) {
        return std::apply([&](auto&... v) {
            return __forge_concat::__sum(query(v)...);
        }, bases);
    }

public:
    constexpr concat_view() = default;
    constexpr explicit concat_view(Views... views) : __views(std::move(views)...) {}

    constexpr auto begin() requires (!(__forge_ranges::simple_view<Views> && ...)) {
        return __iterator<false>::__first(*this);
    }
    constexpr auto begin() const
        requires (range<const Views> && ...) && __forge_concat::__concatable<const Views...> {
        return __iterator<true>::__first(*this);
    }

    constexpr auto end() requires (!(__forge_ranges::simple_view<Views> && ...)) {
        return __iterator<false>::__end(*this);
    }
    constexpr auto end() const
        requires (range<const Views> && ...) && __forge_concat::__concatable<const Views...> {
        return __iterator<true>::__end(*this);
    }

    constexpr auto size() requires (sized_range<Views> && ...) {
        return __count(__views, ranges::size);
    }
    constexpr auto size() const requires (sized_range<const Views> && ...) {
        return __count(__views, ranges::size);
    }
    constexpr auto reserve_hint() requires (__forge_ranges::approximately_sized_range<Views> && ...) {
        return __count(__views, __forge_ranges::reserve_hint);
    }
    constexpr auto reserve_hint() const
        requires (__forge_ranges::approximately_sized_range<const Views> && ...) {
        return __count(__views, __forge_ranges::reserve_hint);
    }
};

template<class... Rs>
concat_view(Rs&&...) -> concat_view<views::all_t<Rs>...>;

namespace views {
namespace __forge_concat_cpo {
struct __fn {
    template<input_range R>
        requires viewable_range<R>
    constexpr auto operator()(R&& r) const noexcept(noexcept(views::all(std::forward<R>(r)))) {
        return views::all(std::forward<R>(r));
    }

    template<class... Rs>
        requires (sizeof...(Rs) != 1) &&
                 requires(Rs&&... r) { concat_view(std::forward<Rs>(r)...); }
    constexpr auto operator()(Rs&&... r) const {
        return concat_view(std::forward<Rs>(r)...);
    }
};
} // namespace __forge_concat_cpo

inline constexpr __forge_concat_cpo::__fn concat{};

} // namespace views
} // namespace std::ranges

#endif
