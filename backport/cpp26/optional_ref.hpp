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

// [optional.optional.ref]. The shadow header loads the vendor primary first.
#if !defined(FORGE_BACKPORT_OPTIONAL_REF_HPP_INCLUDED) && \
    !defined(FORGE_HAS_NATIVE_OPTIONAL_REF) && \
    (!defined(__cpp_lib_optional) || __cpp_lib_optional < 202506L)
#define FORGE_BACKPORT_OPTIONAL_REF_HPP_INCLUDED 1

#include <concepts>
#include <span> // Both range customization points, without recursing through <ranges>.
#include <tuple>
#include <type_traits>
#include <utility>

namespace std {
namespace __forge_optional_ref {

template<class T>
concept iterable = is_object_v<T> && !is_unbounded_array_v<T>;

template<class T>
struct iterator_types {};

template<iterable T>
struct iterator_types<T> {
  using iterator = T*;
};

template<class T>
inline constexpr bool is_optional = false;

template<class T>
inline constexpr bool is_optional<optional<T>> = true;

template<class T, class U>
concept direct_lvalue =
    is_lvalue_reference_v<U> && is_convertible_v<remove_reference_t<U>*, T*>;

#if defined(__has_builtin)
#  if __has_builtin(__reference_constructs_from_temporary)
#    define FORGE_OPTIONAL_REF_HAS_BUILTIN 1
#  endif
#endif

template<class T, class U>
inline constexpr bool binds_temporary =
#if defined(__cpp_lib_reference_from_temporary) && __cpp_lib_reference_from_temporary >= 202202L
    reference_constructs_from_temporary_v<T&, U>;
#elif defined(FORGE_OPTIONAL_REF_HAS_BUILTIN)
    __reference_constructs_from_temporary(T&, U);
#else
    // Only accept const-reference bindings we can prove direct, including
    // the known conversion from reference_wrapper.
    is_const_v<T> && !is_volatile_v<T> && !direct_lvalue<T, U> &&
    !direct_lvalue<T, unwrap_reference_t<remove_cvref_t<U>>>;
#endif
#undef FORGE_OPTIONAL_REF_HAS_BUILTIN

template<class T, class U>
concept value_source =
    !is_same_v<remove_cvref_t<U>, optional<T&>> &&
    !is_same_v<remove_cvref_t<U>, in_place_t> &&
    is_constructible_v<T&, U>;

template<class T, class U, class Arg>
concept optional_source =
    !is_same_v<remove_cv_t<T>, optional<U>> &&
    !is_same_v<T&, U> && is_constructible_v<T&, Arg>;

} // namespace __forge_optional_ref

template<class T>
class optional<T&> : public __forge_optional_ref::iterator_types<T> {
  static_assert(!is_same_v<remove_cv_t<T>, in_place_t> &&
                !is_same_v<remove_cv_t<T>, nullopt_t>);

  T* __ptr = nullptr;

  template<class U>
  constexpr void __bind_ref(U&& u) {
    T& ref(std::forward<U>(u));
    __ptr = std::addressof(ref);
  }

public:
  using value_type = T;

  constexpr optional() noexcept = default;
  constexpr optional(nullopt_t) noexcept : optional() {}
  constexpr optional(const optional&) noexcept = default;

  template<class Arg>
    requires (is_constructible_v<T&, Arg> &&
              !__forge_optional_ref::binds_temporary<T, Arg>)
  constexpr explicit optional(in_place_t, Arg&& arg) {
    __bind_ref(std::forward<Arg>(arg));
  }

  // The converting constructors must participate even for a temporary:
  // deleting the selected overload prevents fallback to another cvref form.
  template<class U>
    requires __forge_optional_ref::value_source<T, U>
  constexpr explicit(!is_convertible_v<U, T&>) optional(U&& u)
      noexcept(is_nothrow_constructible_v<T&, U>) {
    __bind_ref(std::forward<U>(u));
  }

  template<class U>
    requires (__forge_optional_ref::value_source<T, U> &&
              __forge_optional_ref::binds_temporary<T, U>)
  constexpr explicit(!is_convertible_v<U, T&>) optional(U&&) = delete;

  template<class U>
    requires __forge_optional_ref::optional_source<T, U, U&>
  constexpr explicit(!is_convertible_v<U&, T&>) optional(optional<U>& rhs)
      noexcept(is_nothrow_constructible_v<T&, U&>) {
    if (rhs.has_value())
      __bind_ref(rhs.operator*());
  }

  template<class U>
    requires (__forge_optional_ref::optional_source<T, U, U&> &&
              __forge_optional_ref::binds_temporary<T, U&>)
  constexpr explicit(!is_convertible_v<U&, T&>) optional(optional<U>&) = delete;

  template<class U>
    requires __forge_optional_ref::optional_source<T, U, const U&>
  constexpr explicit(!is_convertible_v<const U&, T&>) optional(const optional<U>& rhs)
      noexcept(is_nothrow_constructible_v<T&, const U&>) {
    if (rhs.has_value())
      __bind_ref(rhs.operator*());
  }

  template<class U>
    requires (__forge_optional_ref::optional_source<T, U, const U&> &&
              __forge_optional_ref::binds_temporary<T, const U&>)
  constexpr explicit(!is_convertible_v<const U&, T&>) optional(const optional<U>&) = delete;

  template<class U>
    requires __forge_optional_ref::optional_source<T, U, U>
  constexpr explicit(!is_convertible_v<U, T&>) optional(optional<U>&& rhs)
      noexcept(is_nothrow_constructible_v<T&, U>) {
    if (rhs.has_value())
      __bind_ref(std::move(rhs).operator*());
  }

  template<class U>
    requires (__forge_optional_ref::optional_source<T, U, U> &&
              __forge_optional_ref::binds_temporary<T, U>)
  constexpr explicit(!is_convertible_v<U, T&>) optional(optional<U>&&) = delete;

  template<class U>
    requires __forge_optional_ref::optional_source<T, U, const U>
  constexpr explicit(!is_convertible_v<const U, T&>) optional(const optional<U>&& rhs)
      noexcept(is_nothrow_constructible_v<T&, const U>) {
    if (rhs.has_value())
      __bind_ref(std::move(rhs).operator*());
  }

  template<class U>
    requires (__forge_optional_ref::optional_source<T, U, const U> &&
              __forge_optional_ref::binds_temporary<T, const U>)
  constexpr explicit(!is_convertible_v<const U, T&>) optional(const optional<U>&&) = delete;

  constexpr ~optional() = default;

  constexpr optional& operator=(nullopt_t) noexcept {
    reset();
    return *this;
  }

  constexpr optional& operator=(const optional&) noexcept = default;

  template<class U>
    requires (is_constructible_v<T&, U> &&
              !__forge_optional_ref::binds_temporary<T, U>)
  constexpr T& emplace(U&& u) noexcept(is_nothrow_constructible_v<T&, U>) {
    __bind_ref(std::forward<U>(u));
    return *__ptr;
  }

  constexpr void swap(optional& rhs) noexcept { std::swap(__ptr, rhs.__ptr); }

  constexpr auto begin() const noexcept requires __forge_optional_ref::iterable<T> {
    return __ptr;
  }

  constexpr auto end() const noexcept requires __forge_optional_ref::iterable<T> {
    return __ptr + has_value();
  }

  constexpr T* operator->() const noexcept { return __ptr; }
  constexpr T& operator*() const noexcept { return *__ptr; }
  constexpr explicit operator bool() const noexcept { return has_value(); }
  constexpr bool has_value() const noexcept { return __ptr != nullptr; }

  constexpr T& value() const {
    if (has_value()) return *__ptr;
    throw bad_optional_access();
  }

  template<class U = remove_cv_t<T>>
    requires (is_object_v<T> && !is_array_v<T>)
  constexpr conditional_t<is_object_v<T> && !is_array_v<T>, remove_cv_t<T>, void>
  value_or(U&& u) const {
    using X = remove_cv_t<T>;
    static_assert(is_convertible_v<T&, X> && is_convertible_v<U, X>);
    if (has_value()) return *__ptr;
    return std::forward<U>(u);
  }

  // apply with a tied argument gives INVOKE semantics (including member
  // pointers) without pulling <functional> into every includer of <optional>.
  template<class F>
  constexpr auto and_then(F&& f) const {
    using R = remove_cvref_t<invoke_result_t<F, T&>>;
    static_assert(__forge_optional_ref::is_optional<R>);
    if (has_value())
      return std::apply(std::forward<F>(f), std::tie(*__ptr));
    return R();
  }

  template<class F>
  constexpr optional<remove_cv_t<invoke_result_t<F, T&>>> transform(F&& f) const {
    using U = remove_cv_t<invoke_result_t<F, T&>>;
    if (!has_value())
      return nullopt;
    if constexpr (is_lvalue_reference_v<U>) {
      return optional<U>(in_place, std::apply(std::forward<F>(f), std::tie(*__ptr)));
    } else {
      // Let the primary template construct its value directly from the call,
      // even when U has neither copy nor move construction.
      return optional<T*>(__ptr).transform([&](T* ptr) -> decltype(auto) {
        return std::apply(std::forward<F>(f), std::tie(*ptr));
      });
    }
  }

  template<invocable F>
  constexpr optional or_else(F&& f) const {
    static_assert(is_same_v<remove_cvref_t<invoke_result_t<F>>, optional>);
    if (has_value())
      return *this;
    return std::forward<F>(f)();
  }

  constexpr void reset() noexcept { __ptr = nullptr; }
};

// Older vendor overloads constrain swap on the referent's swappability.
template<class T>
constexpr void swap(optional<T&>& x, optional<T&>& y) noexcept {
  x.swap(y);
}

} // namespace std

namespace std::ranges {

template<class T>
inline constexpr bool enable_view<optional<T&>> = true;

template<class T>
inline constexpr bool enable_borrowed_range<optional<T&>> = true;

} // namespace std::ranges

#endif // Forge optional reference injection guard
