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

// [indirect]. The shadow header has already loaded <memory>, including hash.
#if !defined(FORGE_HAS_NATIVE_INDIRECT) && !defined(__cpp_lib_indirect)
#define FORGE_BACKPORT_INDIRECT_HPP_INCLUDED 1

#include <compare>
#include <concepts>
#include <cstddef>
#include <initializer_list>
#include <type_traits>
#include <utility>

namespace std {
namespace __forge_indirect {

template<class T>
inline constexpr bool is_in_place_type = false;

template<class T>
inline constexpr bool is_in_place_type<in_place_type_t<T>> = true;

template<class T, class U, class Self>
concept value_source =
    !is_same_v<remove_cvref_t<U>, Self> &&
    !is_same_v<remove_cvref_t<U>, in_place_t> && is_constructible_v<T, U>;

template<class R>
concept boolean_testable = convertible_to<R, bool> && requires(R&& r) {
  { !std::forward<R>(r) } -> convertible_to<bool>;
};

// U may itself be an indirect during overload resolution. Check this
// prerequisite in a constraint before considering U's own ordering.
template<class T, class U>
concept use_three_way = common_reference_with<const T&, const U&> &&
                        three_way_comparable_with<T, U>;

// [expos.only.entity] synth-three-way, including the less-only fallback.
template<class T, class U>
constexpr auto compare(const T& a, const U& b)
    requires requires {
      { a < b } -> boolean_testable;
      { b < a } -> boolean_testable;
    } {
  if constexpr (use_three_way<T, U>) {
    return a <=> b;
  } else {
    if (a < b) return weak_ordering::less;
    if (b < a) return weak_ordering::greater;
    return weak_ordering::equivalent;
  }
}

template<class T, class U>
using comparison_result = decltype(__forge_indirect::compare(
    std::declval<T&>(), std::declval<U&>()));

} // namespace __forge_indirect

template<class T, class Allocator = allocator<T>>
class indirect {
  using __traits = allocator_traits<Allocator>;
  static_assert(is_same_v<typename __traits::value_type, T>);
  static_assert(is_object_v<T> && !is_array_v<T> && is_same_v<T, remove_cv_t<T>> &&
                !is_same_v<T, in_place_t> && !__forge_indirect::is_in_place_type<T>);

public:
  using value_type = T;
  using allocator_type = Allocator;
  using pointer = typename __traits::pointer;
  using const_pointer = typename __traits::const_pointer;

private:
  static constexpr bool __always_equal = __traits::is_always_equal::value;
  static constexpr bool __propagate_move =
      __traits::propagate_on_container_move_assignment::value;

  [[no_unique_address]] Allocator __alloc = Allocator();
  pointer __ptr{};

  template<class... Args>
  static constexpr pointer __create(Allocator& a, Args&&... args) {
    // Preserve the allocator's pointer for deallocation. Only the element
    // construction and destruction hooks take raw addresses.
    struct guard {
      Allocator& alloc;
      pointer p;

      constexpr ~guard() {
        if (p != nullptr) __traits::deallocate(alloc, p, 1);
      }
    } storage{a, __traits::allocate(a, 1)};
    __traits::construct(a, std::to_address(storage.p), std::forward<Args>(args)...);
    return std::exchange(storage.p, pointer{});
  }

  constexpr void __reset(pointer replacement = pointer{}) noexcept {
    if (!valueless_after_move()) {
      __traits::destroy(__alloc, std::to_address(__ptr));
      __traits::deallocate(__alloc, __ptr, 1);
    }
    __ptr = replacement;
  }

  constexpr void __copy_from(const indirect& other) {
    static_assert(is_copy_constructible_v<T>);
    if (!other.valueless_after_move()) __ptr = __create(__alloc, *other);
  }

  constexpr void __assign_from(const indirect& other, Allocator& a) {
    if (other.valueless_after_move()) {
      __reset();
    } else if (!valueless_after_move() && __alloc == other.__alloc) {
      **this = *other;
    } else {
      __reset(__create(a, *other));
    }
  }

  // Called only when keeping the destination allocator. Discard the source
  // allocation only after construction with the new allocator succeeds.
  constexpr pointer __take(indirect& other) {
    if constexpr (!__always_equal) {
      static_assert(sizeof(T) > 0);
      if (!other.valueless_after_move() && !(__alloc == other.__alloc)) {
        pointer p = __create(__alloc, *std::move(other));
        other.__reset();
        return p;
      }
    }
    return std::exchange(other.__ptr, pointer{});
  }

public:
  // T may be incomplete at class instantiation. The default and copy
  // construction requirements on T are mandates, not overload constraints.
  constexpr explicit indirect() requires is_default_constructible_v<Allocator> {
    static_assert(is_default_constructible_v<T>);
    __ptr = __create(__alloc);
  }

  constexpr explicit indirect(allocator_arg_t, const Allocator& a) : __alloc(a) {
    static_assert(is_default_constructible_v<T>);
    __ptr = __create(__alloc);
  }

  constexpr indirect(const indirect& other)
      : __alloc(__traits::select_on_container_copy_construction(other.__alloc)) {
    __copy_from(other);
  }

  constexpr indirect(allocator_arg_t, const Allocator& a, const indirect& other)
      : __alloc(a) {
    __copy_from(other);
  }

  constexpr indirect(indirect&& other) noexcept
      : __alloc(std::move(other.__alloc)),
        __ptr(std::exchange(other.__ptr, pointer{})) {}

  constexpr indirect(allocator_arg_t, const Allocator& a, indirect&& other)
      noexcept(__always_equal)
      : __alloc(a), __ptr(__take(other)) {}

  template<class U = T>
    requires (__forge_indirect::value_source<T, U, indirect> &&
              is_default_constructible_v<Allocator>)
  constexpr explicit indirect(U&& u)
      : __ptr(__create(__alloc, std::forward<U>(u))) {}

  template<class U = T>
    requires __forge_indirect::value_source<T, U, indirect>
  constexpr explicit indirect(allocator_arg_t, const Allocator& a, U&& u)
      : __alloc(a), __ptr(__create(__alloc, std::forward<U>(u))) {}

  template<class... Us>
    requires (is_constructible_v<T, Us...> && is_default_constructible_v<Allocator>)
  constexpr explicit indirect(in_place_t, Us&&... us)
      : __ptr(__create(__alloc, std::forward<Us>(us)...)) {}

  template<class... Us>
    requires is_constructible_v<T, Us...>
  constexpr explicit indirect(allocator_arg_t, const Allocator& a, in_place_t, Us&&... us)
      : __alloc(a), __ptr(__create(__alloc, std::forward<Us>(us)...)) {}

  template<class I, class... Us>
    requires (is_constructible_v<T, initializer_list<I>&, Us...> &&
              is_default_constructible_v<Allocator>)
  constexpr explicit indirect(in_place_t, initializer_list<I> ilist, Us&&... us)
      : __ptr(__create(__alloc, ilist, std::forward<Us>(us)...)) {}

  template<class I, class... Us>
    requires is_constructible_v<T, initializer_list<I>&, Us...>
  constexpr explicit indirect(allocator_arg_t, const Allocator& a, in_place_t,
                              initializer_list<I> ilist, Us&&... us)
      : __alloc(a), __ptr(__create(__alloc, ilist, std::forward<Us>(us)...)) {}

  constexpr ~indirect() {
    static_assert(sizeof(T) > 0);
    __reset();
  }

  constexpr indirect& operator=(const indirect& other) {
    static_assert(is_copy_assignable_v<T> && is_copy_constructible_v<T>);
    if (this == std::addressof(other)) return *this;

    // Capture a propagating allocator before releasing the old value,
    // which can itself contain other.
    if constexpr (__traits::propagate_on_container_copy_assignment::value) {
      Allocator next(other.__alloc);
      __assign_from(other, next);
      __alloc = std::as_const(next);
    } else {
      __assign_from(other, __alloc);
    }
    return *this;
  }

  constexpr indirect& operator=(indirect&& other) noexcept(__propagate_move || __always_equal) {
    if (this == std::addressof(other)) return *this;

    if constexpr (__propagate_move) {
      Allocator next(other.__alloc);
      __reset(std::exchange(other.__ptr, pointer{}));
      __alloc = std::move(next);
    } else {
      if constexpr (!__always_equal) static_assert(is_move_constructible_v<T>);
      __reset(__take(other));
    }
    return *this;
  }

  template<class U = T>
    requires (!is_same_v<remove_cvref_t<U>, indirect> &&
              is_constructible_v<T, U> && is_assignable_v<T&, U>)
  constexpr indirect& operator=(U&& u) {
    if (valueless_after_move()) __ptr = __create(__alloc, std::forward<U>(u));
    else **this = std::forward<U>(u);
    return *this;
  }

  constexpr const T& operator*() const & noexcept { return *__ptr; }
  constexpr T& operator*() & noexcept { return *__ptr; }
  constexpr const T&& operator*() const && noexcept { return std::move(*__ptr); }
  constexpr T&& operator*() && noexcept { return std::move(*__ptr); }
  constexpr const_pointer operator->() const noexcept { return __ptr; }
  constexpr pointer operator->() noexcept { return __ptr; }
  constexpr bool valueless_after_move() const noexcept { return __ptr == nullptr; }
  constexpr allocator_type get_allocator() const noexcept { return __alloc; }

  constexpr void swap(indirect& other)
      noexcept(__traits::propagate_on_container_swap::value || __always_equal) {
    using std::swap;
    if constexpr (__traits::propagate_on_container_swap::value)
      swap(__alloc, other.__alloc);
    swap(__ptr, other.__ptr);
  }

  friend constexpr void swap(indirect& lhs, indirect& rhs) noexcept(noexcept(lhs.swap(rhs))) {
    lhs.swap(rhs);
  }

  template<class U, class AA>
  friend constexpr bool operator==(const indirect& lhs, const indirect<U, AA>& rhs)
      noexcept(noexcept(bool(*lhs == *rhs))) {
    if (lhs.valueless_after_move() || rhs.valueless_after_move())
      return lhs.valueless_after_move() == rhs.valueless_after_move();
    return *lhs == *rhs;
  }

  template<class U, class AA>
  friend constexpr auto operator<=>(const indirect& lhs, const indirect<U, AA>& rhs)
      -> __forge_indirect::comparison_result<T, U> {
    if (lhs.valueless_after_move() || rhs.valueless_after_move())
      return !lhs.valueless_after_move() <=> !rhs.valueless_after_move();
    return __forge_indirect::compare(*lhs, *rhs);
  }

  template<class U>
  friend constexpr bool operator==(const indirect& lhs, const U& rhs)
      noexcept(noexcept(bool(*lhs == rhs))) {
    if (lhs.valueless_after_move()) return false;
    return *lhs == rhs;
  }

  template<class U>
  friend constexpr auto operator<=>(const indirect& lhs, const U& rhs)
      -> __forge_indirect::comparison_result<T, U> {
    if (lhs.valueless_after_move()) return strong_ordering::less;
    return __forge_indirect::compare(*lhs, rhs);
  }
};

template<class Value>
indirect(Value) -> indirect<Value>;

template<class Allocator, class Value>
indirect(allocator_arg_t, Allocator, Value)
    -> indirect<Value, typename allocator_traits<Allocator>::template rebind_alloc<Value>>;

template<class T, class Allocator>
struct hash<indirect<T, Allocator>> {
  hash() = delete;
  hash(const hash&) = delete;
  hash& operator=(const hash&) = delete;
};

template<class T, class Allocator>
  requires is_default_constructible_v<hash<T>>
struct hash<indirect<T, Allocator>> {
  size_t operator()(const indirect<T, Allocator>& i) const noexcept(noexcept(hash<T>()(*i))) {
    if (i.valueless_after_move()) return 0;
    return hash<T>()(*i);
  }
};

} // namespace std

#define __cpp_lib_indirect 202502L
#endif
