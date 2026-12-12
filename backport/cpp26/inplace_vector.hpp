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

#if !defined(FORGE_HAS_NATIVE_INPLACE_VECTOR) && !defined(__cpp_lib_inplace_vector)
#define FORGE_BACKPORT_INPLACE_VECTOR_HPP_INCLUDED 1

#include <algorithm>
#include <compare>
#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace std {
namespace __forge_inplace_vector {

// An array, not an array of independent slots: iterators are ordinary T*.
template<class T, size_t N>
struct __storage {
  union __buffer {
    T __values[N];

    constexpr __buffer() noexcept {
      // C++23 constant evaluation cannot construct an element of an inactive
      // array member. Start the array first for simple value types.
      if consteval {
        if constexpr (is_trivially_default_constructible_v<T> &&
                      is_trivially_copyable_v<T> && is_trivially_copy_assignable_v<T>) {
          const T init{};
          for (size_t i = 0; i < N; ++i)
            __values[i] = init;
        }
      }
    }
    constexpr __buffer(const __buffer&) = default;
    constexpr __buffer(__buffer&&) = default;
    constexpr __buffer& operator=(const __buffer&) = default;
    constexpr __buffer& operator=(__buffer&&) = default;
    constexpr ~__buffer() requires is_trivially_destructible_v<T> = default;
    constexpr ~__buffer() {}
  } __buf;
  size_t __count = 0;

  constexpr T* __ptr() noexcept { return __buf.__values; }
  constexpr const T* __ptr() const noexcept { return __buf.__values; }
  constexpr size_t __length() const noexcept { return __count; }
  constexpr void __set_length(size_t n) noexcept { __count = n; }
};

template<class T>
struct __storage<T, 0> {
  constexpr T* __ptr() noexcept { return nullptr; }
  constexpr const T* __ptr() const noexcept { return nullptr; }
  constexpr size_t __length() const noexcept { return 0; }
  constexpr void __set_length(size_t) noexcept {}
};

template<class R, class T>
concept __compatible_range = ranges::input_range<R> &&
    convertible_to<ranges::range_reference_t<R>, T>;

template<class I>
concept __input_iterator = requires {
  typename iterator_traits<I>::iterator_category;
  requires derived_from<typename iterator_traits<I>::iterator_category,
                        input_iterator_tag>;
} || input_iterator<I>;

template<class R>
concept __boolean_testable = convertible_to<R, bool> && requires(R&& r) {
  { !std::forward<R>(r) } -> convertible_to<bool>;
};

template<class T>
constexpr auto __compare(const T& a, const T& b)
    requires requires { { a < b } -> __boolean_testable; } {
  if constexpr (three_way_comparable<T>) {
    return a <=> b;
  } else {
    if (a < b) return weak_ordering::less;
    if (b < a) return weak_ordering::greater;
    return weak_ordering::equivalent;
  }
}

} // namespace __forge_inplace_vector

template<class T, size_t N>
class inplace_vector : private __forge_inplace_vector::__storage<T, N> {
  static constexpr bool __trivial_copy = N == 0 || is_trivially_copy_constructible_v<T>;
  static constexpr bool __trivial_move = N == 0 || is_trivially_move_constructible_v<T>;
  static constexpr bool __trivial_dtor = N == 0 || is_trivially_destructible_v<T>;
  static constexpr bool __trivial_copy_assign = N == 0 ||
      (__trivial_copy && __trivial_dtor && is_trivially_copy_assignable_v<T>);
  static constexpr bool __trivial_move_assign = N == 0 ||
      (__trivial_move && __trivial_dtor && is_trivially_move_assignable_v<T>);

public:
  using value_type = T;
  using pointer = T*;
  using const_pointer = const T*;
  using reference = T&;
  using const_reference = const T&;
  using size_type = size_t;
  using difference_type = ptrdiff_t;
  using iterator = T*;
  using const_iterator = const T*;
  using reverse_iterator = std::reverse_iterator<iterator>;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  constexpr inplace_vector() noexcept requires (N == 0) = default;
  constexpr inplace_vector() noexcept {}

  constexpr explicit inplace_vector(size_type n) : inplace_vector() { resize(n); }
  constexpr inplace_vector(size_type n, const T& value) : inplace_vector() {
    resize(n, value);
  }

  template<__forge_inplace_vector::__input_iterator I>
  constexpr inplace_vector(I first, I last) : inplace_vector() {
    __append(std::move(first), std::move(last));
  }

  template<__forge_inplace_vector::__compatible_range<T> R>
  constexpr inplace_vector(from_range_t, R&& rg) : inplace_vector() {
    if constexpr (requires { typename integral_constant<size_t, ranges::size(rg)>; })
      static_assert(ranges::size(rg) <= N);
    append_range(std::forward<R>(rg));
  }

  constexpr inplace_vector(const inplace_vector&) requires __trivial_copy = default;
  constexpr inplace_vector(const inplace_vector& other)
      requires (!__trivial_copy && is_copy_constructible_v<T>) : inplace_vector() {
    for (const T& value : other) unchecked_emplace_back(value);
  }

  constexpr inplace_vector(inplace_vector&&) requires __trivial_move = default;
  constexpr inplace_vector(inplace_vector&& other)
      noexcept(N == 0 || is_nothrow_move_constructible_v<T>)
      requires (!__trivial_move && is_move_constructible_v<T>) : inplace_vector() {
    for (T& value : other) unchecked_emplace_back(std::move(value));
  }

  constexpr inplace_vector(initializer_list<T> il)
      : inplace_vector(il.begin(), il.end()) {}

  constexpr ~inplace_vector() requires __trivial_dtor = default;
  constexpr ~inplace_vector() { clear(); }

  constexpr inplace_vector& operator=(const inplace_vector&)
      requires __trivial_copy_assign = default;
  constexpr inplace_vector& operator=(const inplace_vector& other)
      requires (!__trivial_copy_assign && is_copy_assignable_v<T> && is_copy_constructible_v<T>) {
    if (this != std::addressof(other)) assign(other.begin(), other.end());
    return *this;
  }

  constexpr inplace_vector& operator=(inplace_vector&&)
      requires __trivial_move_assign = default;
  constexpr inplace_vector& operator=(inplace_vector&& other)
      noexcept(N == 0 || (is_nothrow_move_assignable_v<T> &&
                          is_nothrow_move_constructible_v<T>))
      requires (!__trivial_move_assign && is_move_assignable_v<T> && is_move_constructible_v<T>) {
    if (this != std::addressof(other))
      assign(std::make_move_iterator(other.begin()), std::make_move_iterator(other.end()));
    return *this;
  }

  constexpr inplace_vector& operator=(initializer_list<T> il) {
    assign(il);
    return *this;
  }

  template<__forge_inplace_vector::__input_iterator I>
  constexpr void assign(I first, I last) {
    __assign(std::move(first), std::move(last));
  }

  template<__forge_inplace_vector::__compatible_range<T> R>
  constexpr void assign_range(R&& rg) {
    static_assert(assignable_from<T&, ranges::range_reference_t<R>>);
    if constexpr (requires { typename integral_constant<size_t, ranges::size(rg)>; })
      static_assert(ranges::size(rg) <= N);
    if constexpr (ranges::sized_range<R>) __check_room(0, ranges::size(rg));
    __assign(ranges::begin(rg), ranges::end(rg));
  }

  constexpr void assign(size_type n, const T& value) {
    reserve(n);
    const size_type common = std::min(n, size());
    for (size_type i = 0; i < common; ++i) (*this)[i] = value;
    resize(n, value);
  }

  constexpr void assign(initializer_list<T> il) { assign(il.begin(), il.end()); }

  constexpr iterator begin() noexcept { return data(); }
  constexpr const_iterator begin() const noexcept { return data(); }
  constexpr iterator end() noexcept { return data() + size(); }
  constexpr const_iterator end() const noexcept { return data() + size(); }
  constexpr reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
  constexpr const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
  constexpr reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
  constexpr const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
  constexpr const_iterator cbegin() const noexcept { return begin(); }
  constexpr const_iterator cend() const noexcept { return end(); }
  constexpr const_reverse_iterator crbegin() const noexcept { return rbegin(); }
  constexpr const_reverse_iterator crend() const noexcept { return rend(); }

  constexpr bool empty() const noexcept { return size() == 0; }
  constexpr size_type size() const noexcept { return this->__length(); }
  static constexpr size_type max_size() noexcept { return N; }
  static constexpr size_type capacity() noexcept { return N; }

  constexpr void resize(size_type sz) { __resize(sz); }
  constexpr void resize(size_type sz, const T& value) { __resize(sz, value); }
  static constexpr void reserve(size_type n) {
    if (n > N) throw bad_alloc();
  }
  static constexpr void shrink_to_fit() noexcept {}

  constexpr reference operator[](size_type n) { return data()[n]; }
  constexpr const_reference operator[](size_type n) const { return data()[n]; }
  constexpr reference at(size_type n) {
    if (n >= size()) throw out_of_range("inplace_vector::at");
    return (*this)[n];
  }
  constexpr const_reference at(size_type n) const {
    if (n >= size()) throw out_of_range("inplace_vector::at");
    return (*this)[n];
  }
  constexpr reference front() { return *begin(); }
  constexpr const_reference front() const { return *begin(); }
  constexpr reference back() { return *(end() - 1); }
  constexpr const_reference back() const { return *(end() - 1); }
  constexpr T* data() noexcept { return this->__ptr(); }
  constexpr const T* data() const noexcept { return this->__ptr(); }

  template<class... Args>
  constexpr reference emplace_back(Args&&... args) {
    if (size() == N) throw bad_alloc();
    return unchecked_emplace_back(std::forward<Args>(args)...);
  }

  constexpr reference push_back(const T& value) { return emplace_back(value); }
  constexpr reference push_back(T&& value) { return emplace_back(std::move(value)); }

  template<__forge_inplace_vector::__compatible_range<T> R>
  constexpr void append_range(R&& rg) {
    if constexpr (ranges::sized_range<R>) __check_room(size(), ranges::size(rg));
    __append(ranges::begin(rg), ranges::end(rg));
  }

  constexpr void pop_back() {
    std::destroy_at(end() - 1);
    this->__set_length(size() - 1);
  }

  template<class... Args>
  constexpr optional<reference> try_emplace_back(Args&&... args) {
    if (size() == N) return nullopt;
    return optional<reference>(in_place, unchecked_emplace_back(std::forward<Args>(args)...));
  }

  constexpr optional<reference> try_push_back(const T& value) {
    return try_emplace_back(value);
  }
  constexpr optional<reference> try_push_back(T&& value) {
    return try_emplace_back(std::move(value));
  }

  template<class... Args>
  constexpr reference unchecked_emplace_back(Args&&... args) {
    T* p = std::construct_at(end(), std::forward<Args>(args)...);
    this->__set_length(size() + 1);
    return *p;
  }
  constexpr reference unchecked_push_back(const T& value) {
    return unchecked_emplace_back(value);
  }
  constexpr reference unchecked_push_back(T&& value) {
    return unchecked_emplace_back(std::move(value));
  }

  template<class... Args>
  constexpr iterator emplace(const_iterator position, Args&&... args) {
    const auto old_size = size();
    // Consume aliased arguments before moving any existing element.
    emplace_back(std::forward<Args>(args)...);
    return __insert_tail(position, old_size);
  }
  constexpr iterator insert(const_iterator position, const T& value) {
    return emplace(position, value);
  }
  constexpr iterator insert(const_iterator position, T&& value) {
    return emplace(position, std::move(value));
  }
  constexpr iterator insert(const_iterator position, size_type n, const T& value) {
    const auto old_size = size();
    __check_room(old_size, n);
    resize(old_size + n, value);
    return __insert_tail(position, old_size);
  }
  template<__forge_inplace_vector::__input_iterator I>
  constexpr iterator insert(const_iterator position, I first, I last) {
    const auto old_size = size();
    __append(std::move(first), std::move(last));
    return __insert_tail(position, old_size);
  }
  template<__forge_inplace_vector::__compatible_range<T> R>
  constexpr iterator insert_range(const_iterator position, R&& rg) {
    const auto old_size = size();
    append_range(std::forward<R>(rg));
    return __insert_tail(position, old_size);
  }
  constexpr iterator insert(const_iterator position, initializer_list<T> il) {
    return insert(position, il.begin(), il.end());
  }

  constexpr iterator erase(const_iterator position) { return erase(position, position + 1); }
  constexpr iterator erase(const_iterator first, const_iterator last) {
    const auto dest = begin() + (first - cbegin());
    if (first != last) {
      const auto src = begin() + (last - cbegin());
      std::move(src, end(), dest);
      __truncate(size() - static_cast<size_type>(last - first));
    }
    return dest;
  }

  constexpr void swap(inplace_vector& other)
      noexcept(N == 0 || (is_nothrow_swappable_v<T> && is_nothrow_move_constructible_v<T>)) {
    if constexpr (N != 0) {
      if (this == std::addressof(other)) return;
      auto* smaller = this;
      auto* larger = std::addressof(other);
      if (size() > other.size()) std::swap(smaller, larger);
      const auto common = smaller->size();
      std::swap_ranges(smaller->begin(), smaller->end(), larger->begin());
      for (auto i = common; i < larger->size(); ++i)
        smaller->unchecked_emplace_back(std::move((*larger)[i]));
      larger->__truncate(common);
    }
  }

  constexpr void clear() noexcept { __truncate(0); }

  friend constexpr bool operator==(const inplace_vector& x, const inplace_vector& y) {
    return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin());
  }
  friend constexpr auto operator<=>(const inplace_vector& x, const inplace_vector& y)
      requires requires (const T& a) { __forge_inplace_vector::__compare(a, a); } {
    return std::lexicographical_compare_three_way(
        x.begin(), x.end(), y.begin(), y.end(), __forge_inplace_vector::__compare<T>);
  }
  friend constexpr void swap(inplace_vector& x, inplace_vector& y)
      noexcept(noexcept(x.swap(y))) { x.swap(y); }

private:
  template<class Size>
  static constexpr void __check_room(size_type used, Size requested) {
    if (requested > N - used) throw bad_alloc();
  }

  constexpr void __truncate(size_type n) noexcept {
    while (size() > n) pop_back();
  }

  // The length always counts exactly the live prefix. On a failed append
  // remove just the newly constructed suffix, including for single-pass input.
  struct __tail_guard {
    inplace_vector& __owner;
    size_type __old_size;
    bool __committed = false;

    constexpr ~__tail_guard() {
      if (!__committed) __owner.__truncate(__old_size);
    }
  };

  template<class... Args>
  constexpr void __resize(size_type n, const Args&... args) {
    reserve(n);
    __truncate(n);
    __tail_guard guard{*this, size()};
    while (size() < n) unchecked_emplace_back(args...);
    guard.__committed = true;
  }

  template<class I, class S>
  constexpr void __append(I first, S last) {
    if constexpr (sized_sentinel_for<S, I>)
      __check_room(size(), static_cast<size_type>(last - first));
    __tail_guard guard{*this, size()};
    for (; first != last; ++first) {
      if (size() == N) throw bad_alloc();
      unchecked_emplace_back(*first);
    }
    guard.__committed = true;
  }

  template<class I, class S>
  constexpr void __assign(I first, S last) {
    if constexpr (sized_sentinel_for<S, I>)
      __check_room(0, static_cast<size_type>(last - first));
    size_type i = 0;
    for (; first != last && i < size(); ++i, ++first) (*this)[i] = *first;
    __truncate(i);
    __append(std::move(first), std::move(last));
  }

  constexpr iterator __insert_tail(const_iterator position, size_type old_size) {
    const auto first = begin() + (position - cbegin());
    const auto middle = begin() + old_size;
    if (first == middle || middle == end()) return first;

    // Rotate by move cycles. Single-element insertion must also work for
    // movable types that do not support ADL swap.
    const auto left = middle - first;
    const auto right = end() - middle;
    const auto cycles = std::gcd(left, right);
    for (difference_type i = 0; i < cycles; ++i) {
      T saved(std::move(first[i]));
      auto hole = i;
      for (;;) {
        const auto next = hole < right ? hole + left : hole - right;
        if (next == i) break;
        first[hole] = std::move(first[next]);
        hole = next;
      }
      first[hole] = std::move(saved);
    }
    return first;
  }
};

template<class T, size_t N, class U = T>
constexpr size_t erase(inplace_vector<T, N>& c, const U& value) {
  auto it = std::remove(c.begin(), c.end(), value);
  auto n = c.end() - it;
  c.erase(it, c.end());
  return static_cast<size_t>(n);
}

template<class T, size_t N, class Predicate>
constexpr size_t erase_if(inplace_vector<T, N>& c, Predicate pred) {
  auto it = std::remove_if(c.begin(), c.end(), pred);
  auto n = c.end() - it;
  c.erase(it, c.end());
  return static_cast<size_t>(n);
}

} // namespace std

#define __cpp_lib_inplace_vector 202603L
#endif
