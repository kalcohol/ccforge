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

// [polymorphic]. The shadow header has already loaded <memory>.
#if !defined(FORGE_HAS_NATIVE_POLYMORPHIC) && !defined(__cpp_lib_polymorphic)
#define FORGE_BACKPORT_POLYMORPHIC_HPP_INCLUDED 1

#include <concepts>
#include <initializer_list>
#include <type_traits>
#include <utility>

namespace std {
namespace __forge_polymorphic {

template<class T>
inline constexpr bool is_in_place_type = false;

template<class U>
inline constexpr bool is_in_place_type<in_place_type_t<U>> = true;

template<class U, class T, class... Args>
concept constructible =
    is_same_v<remove_cvref_t<U>, U> && derived_from<U, T> &&
    is_constructible_v<U, Args...> && is_copy_constructible_v<U>;

template<class U, class T, class Self>
concept value_source =
    !is_same_v<remove_cvref_t<U>, Self> && !is_in_place_type<remove_cvref_t<U>> &&
    constructible<remove_cvref_t<U>, T, U>;

// Save the adjusted base address after construction. Only the concrete node
// knows U, so copying and destruction never need a downcast from T.
template<class T, class A>
struct control {
  T* object = nullptr;
  virtual constexpr control* clone(A&) const = 0;
  virtual constexpr control* move_clone(A&) = 0;
  virtual constexpr void dispose(A&) noexcept = 0;

protected:
  constexpr ~control() = default;
};

template<class U, class T, class A>
struct node final : control<T, A> {
  using traits = allocator_traits<A>;
  using node_alloc = typename traits::template rebind_alloc<node>;
  using node_traits = allocator_traits<node_alloc>;

  // One allocation, with the lifetime of U managed through A's own hooks.
  union { U value; };

  template<class... Args>
  constexpr explicit node(A& a, Args&&... args) {
    traits::construct(a, std::addressof(value), std::forward<Args>(args)...);
    this->object = std::addressof(value);
  }

  constexpr ~node() {}

  template<class... Args>
  static constexpr node* create(A& a, Args&&... args) {
    node_alloc storage(a);
    struct guard {
      node_alloc& alloc;
      typename node_traits::pointer ptr;
      constexpr ~guard() {
        if (ptr != nullptr) node_traits::deallocate(alloc, ptr, 1);
      }
    } pending{storage, node_traits::allocate(storage, 1)};
    auto* result = std::construct_at(std::to_address(pending.ptr), a,
                                     std::forward<Args>(args)...);
    pending.ptr = nullptr;
    return result;
  }

  constexpr control<T, A>* clone(A& a) const override {
    return node::create(a, value);
  }

  constexpr control<T, A>* move_clone(A& a) override {
    // Only an allocator's construct hook can supply the allocator argument.
    // The allocator_traits fallback calls construct_at with just the value.
    if constexpr (is_move_constructible_v<U> ||
                  (!traits::is_always_equal::value && uses_allocator_v<U, A> &&
                   requires(U* p) { a.construct(p, std::move(value)); } &&
                   (is_constructible_v<U, allocator_arg_t, const A&, U&&> ||
                    is_constructible_v<U, U&&, const A&>)))
      return node::create(a, std::move(value));
    else
      return clone(a);
  }

  constexpr void dispose(A& a) noexcept override {
    node_alloc storage(a);
    auto ptr = pointer_traits<typename node_traits::pointer>::pointer_to(*this);
    traits::destroy(a, std::addressof(value));
    std::destroy_at(this);
    node_traits::deallocate(storage, ptr, 1);
  }
};

} // namespace __forge_polymorphic

template<class T, class Allocator = allocator<T>>
class polymorphic {
  using __traits = allocator_traits<Allocator>;
  using __control = __forge_polymorphic::control<T, Allocator>;
  template<class U>
  using __node = __forge_polymorphic::node<U, T, Allocator>;

  static_assert(is_same_v<typename __traits::value_type, T>);
  static_assert(is_object_v<T> && !is_array_v<T> && is_same_v<remove_cv_t<T>, T> &&
                !is_same_v<T, in_place_t> && !__forge_polymorphic::is_in_place_type<T>);

  [[no_unique_address]] Allocator __alloc = Allocator();
  __control* __ptr = nullptr;

  constexpr __control* __make_default() {
    static_assert(is_default_constructible_v<T> && is_copy_constructible_v<T>);
    return __node<T>::create(__alloc);
  }

  constexpr __control* __copy(Allocator& a) const {
    return __ptr ? __ptr->clone(a) : nullptr;
  }

  constexpr __control* __move_to(Allocator& a) {
    if constexpr (!__traits::is_always_equal::value) {
      if (__ptr && !(__alloc == a)) return __ptr->move_clone(a);
    }
    return std::exchange(__ptr, nullptr);
  }

  constexpr void __reset(__control* replacement = nullptr) noexcept {
    if (__ptr) __ptr->dispose(__alloc);
    __ptr = replacement;
  }

public:
  using value_type = T;
  using allocator_type = Allocator;
  using pointer = typename __traits::pointer;
  using const_pointer = typename __traits::const_pointer;

  constexpr explicit polymorphic() requires is_default_constructible_v<Allocator>
      : __ptr(__make_default()) {}

  constexpr explicit polymorphic(allocator_arg_t, const Allocator& a)
      : __alloc(a), __ptr(__make_default()) {}

  constexpr polymorphic(const polymorphic& other)
      : __alloc(__traits::select_on_container_copy_construction(other.__alloc)),
        __ptr(other.__copy(__alloc)) {}

  constexpr polymorphic(allocator_arg_t, const Allocator& a, const polymorphic& other)
      : __alloc(a), __ptr(other.__copy(__alloc)) {}

  constexpr polymorphic(polymorphic&& other) noexcept
      : __alloc(std::move(other.__alloc)), __ptr(std::exchange(other.__ptr, nullptr)) {}

  constexpr polymorphic(allocator_arg_t, const Allocator& a, polymorphic&& other)
      noexcept(__traits::is_always_equal::value)
      : __alloc(a), __ptr(other.__move_to(__alloc)) {}

  template<class U = T>
    requires (__forge_polymorphic::value_source<U, T, polymorphic> &&
              is_default_constructible_v<Allocator>)
  constexpr explicit polymorphic(U&& u)
      : __ptr(__node<remove_cvref_t<U>>::create(__alloc, std::forward<U>(u))) {}

  template<class U = T>
    requires __forge_polymorphic::value_source<U, T, polymorphic>
  constexpr explicit polymorphic(allocator_arg_t, const Allocator& a, U&& u)
      : __alloc(a), __ptr(__node<remove_cvref_t<U>>::create(__alloc, std::forward<U>(u))) {}

  template<class U, class... Ts>
    requires (__forge_polymorphic::constructible<U, T, Ts...> &&
              is_default_constructible_v<Allocator>)
  constexpr explicit polymorphic(in_place_type_t<U>, Ts&&... ts)
      : __ptr(__node<U>::create(__alloc, std::forward<Ts>(ts)...)) {}

  template<class U, class... Ts>
    requires __forge_polymorphic::constructible<U, T, Ts...>
  constexpr explicit polymorphic(allocator_arg_t, const Allocator& a,
                                 in_place_type_t<U>, Ts&&... ts)
      : __alloc(a), __ptr(__node<U>::create(__alloc, std::forward<Ts>(ts)...)) {}

  template<class U, class I, class... Us>
    requires (__forge_polymorphic::constructible<U, T, initializer_list<I>&, Us...> &&
              is_default_constructible_v<Allocator>)
  constexpr explicit polymorphic(in_place_type_t<U>, initializer_list<I> ilist, Us&&... us)
      : __ptr(__node<U>::create(__alloc, ilist, std::forward<Us>(us)...)) {}

  template<class U, class I, class... Us>
    requires __forge_polymorphic::constructible<U, T, initializer_list<I>&, Us...>
  constexpr explicit polymorphic(allocator_arg_t, const Allocator& a, in_place_type_t<U>,
                                 initializer_list<I> ilist, Us&&... us)
      : __alloc(a), __ptr(__node<U>::create(__alloc, ilist, std::forward<Us>(us)...)) {}

  constexpr ~polymorphic() {
    static_assert(sizeof(T) > 0);
    __reset();
  }

  constexpr polymorphic& operator=(const polymorphic& other) {
    static_assert(sizeof(T) > 0);
    if (std::addressof(other) == this) return *this;
    if constexpr (__traits::propagate_on_container_copy_assignment::value) {
      Allocator next(other.__alloc);
      __reset(other.__copy(next));
      __alloc = next;
    } else {
      __reset(other.__copy(__alloc));
    }
    return *this;
  }

  constexpr polymorphic& operator=(polymorphic&& other)
      noexcept(__traits::propagate_on_container_move_assignment::value ||
               __traits::is_always_equal::value) {
    if (std::addressof(other) == this) return *this;
    if constexpr (__traits::propagate_on_container_move_assignment::value) {
      Allocator next(other.__alloc);
      __reset(std::exchange(other.__ptr, nullptr));
      __alloc = std::move(next);
    } else {
      if constexpr (!__traits::is_always_equal::value) static_assert(sizeof(T) > 0);
      __reset(other.__move_to(__alloc));
    }
    return *this;
  }

  constexpr const T& operator*() const noexcept { return *__ptr->object; }
  constexpr T& operator*() noexcept { return *__ptr->object; }

  constexpr const_pointer operator->() const noexcept {
    return pointer_traits<pointer>::pointer_to(*__ptr->object);
  }

  constexpr pointer operator->() noexcept {
    return pointer_traits<pointer>::pointer_to(*__ptr->object);
  }

  constexpr bool valueless_after_move() const noexcept { return __ptr == nullptr; }
  constexpr allocator_type get_allocator() const noexcept { return __alloc; }

  constexpr void swap(polymorphic& other)
      noexcept(__traits::propagate_on_container_swap::value ||
               __traits::is_always_equal::value) {
    if constexpr (__traits::propagate_on_container_swap::value) {
      using std::swap;
      swap(__alloc, other.__alloc);
    }
    std::swap(__ptr, other.__ptr);
  }

  friend constexpr void swap(polymorphic& lhs, polymorphic& rhs)
      noexcept(noexcept(lhs.swap(rhs))) {
    lhs.swap(rhs);
  }
};

} // namespace std

#define __cpp_lib_polymorphic 202502L
#endif
