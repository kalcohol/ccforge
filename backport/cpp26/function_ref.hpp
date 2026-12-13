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

#define FORGE_BACKPORT_FUNCTION_REF_HPP_INCLUDED
#define __cpp_lib_function_ref 202604L

#include <memory>
#include <type_traits>

namespace std {

template<class>
class function_ref;

namespace __forge_function_ref {

// A function pointer need not fit in a void*. Only round-trip it through
// another function pointer, and recover the exact type before invocation.
union __entity {
    const volatile void* __object;
    void (*__function)();

    template<class T>
    static constexpr __entity __bind(T* p) noexcept {
        if constexpr (is_function_v<T>)
            return {.__function = reinterpret_cast<void (*)()>(p)};
        else
            return {.__object = p};
    }

    template<class T>
    T* __get() const noexcept {
        if constexpr (is_function_v<T>)
            return reinterpret_cast<T*>(__function);
        else
            return static_cast<T*>(const_cast<void*>(__object));
    }
};

template<class T>
inline constexpr bool __wrapper = false;
template<auto V, class F>
inline constexpr bool __wrapper<constant_wrapper<V, F>> = true;

template<class T>
concept __constexpr_param = requires { typename constant_wrapper<T::value>; };

template<bool Const, bool Nothrow, class R, class... A>
class __impl {
    using Self = conditional_t<Const, function_ref<R(A...) const noexcept(Nothrow)>,
                               function_ref<R(A...) noexcept(Nothrow)>>;
    using __thunk_type = R (*)(__entity, A&&...) noexcept(Nothrow);
    __thunk_type __thunk;
    __entity __bound;

    template<bool, bool, class, class...>
    friend class __impl;

    template<class T>
    using __qualify = conditional_t<Const, const T, T>;

    template<class... T>
    static constexpr bool __invocable_using = Nothrow
        ? is_nothrow_invocable_r_v<R, T..., A...>
        : is_invocable_r_v<R, T..., A...>;

    template<auto V, class F>
    static constexpr void __check_target() noexcept {
        if constexpr (is_pointer_v<F> || is_member_pointer_v<F>) {
            if constexpr (requires { typename bool_constant<(constant_wrapper<V, F>::value != nullptr)>; }) {
                static_assert(constant_wrapper<V, F>::value != nullptr);
            } else {
                // Instrumentation can prevent constant evaluation of a function
                // address comparison. Template argument equivalence still works.
                static_assert(!is_same_v<integral_constant<F, V>, integral_constant<F, static_cast<F>(nullptr)>>);
            }
        }
    }

    template<auto V, class F, class T>
    static R __invoke_pointer(__entity entity, A&&... args) noexcept(Nothrow) {
        return std::invoke_r<R>(constant_wrapper<V, F>::value, entity.__get<T>(),
                                std::forward<A>(args)...);
    }

protected:
    // [func.wrap.ref.ctor] permits dropping noexcept and/or const. Copy the
    // target in this case, so rebinding the source does not change the view.
    template<class T>
    static constexpr bool __compatible =
        is_same_v<T, function_ref<R(A...) const noexcept>> ||
        (!Const && is_same_v<T, function_ref<R(A...) noexcept>>) ||
        (!Nothrow && is_same_v<T, function_ref<R(A...) const>>) ||
        (!Const && !Nothrow && is_same_v<T, function_ref<R(A...)>>);

    R __call(A&&... args) const noexcept(Nothrow) {
        return __thunk(__bound, std::forward<A>(args)...);
    }

public:
    template<class F>
        requires (is_function_v<F> && __invocable_using<F>)
    __impl(F* f) noexcept
        : __thunk([](__entity entity, A&&... args) noexcept(Nothrow) -> R {
              return std::invoke_r<R>(entity.__get<F>(), std::forward<A>(args)...);
          }), __bound(__entity::__bind(f)) {}

    template<class F>
        requires (!is_same_v<remove_cvref_t<F>, Self> &&
                  !is_member_pointer_v<remove_reference_t<F>> &&
                  __invocable_using<__qualify<remove_reference_t<F>>&>)
    constexpr __impl(F&& f) noexcept {
        if constexpr (__compatible<remove_cvref_t<F>>) {
            __thunk = f.__thunk;
            __bound = f.__bound;
        } else {
            using T = __qualify<remove_reference_t<F>>;
            __thunk = [](__entity entity, A&&... args) noexcept(Nothrow) -> R {
                return std::invoke_r<R>(*entity.__get<T>(), std::forward<A>(args)...);
            };
            __bound = __entity::__bind(std::addressof(f));
        }
    }

    template<auto V, class F>
        requires __invocable_using<const F&>
    constexpr __impl(constant_wrapper<V, F>) noexcept
        : __thunk([](__entity, A&&... args) noexcept(Nothrow) -> R {
              return std::invoke_r<R>(constant_wrapper<V, F>::value, std::forward<A>(args)...);
          }), __bound{.__object = nullptr} {
        __check_target<V, F>();
        if constexpr (sizeof...(A) != 0 && (__constexpr_param<remove_cvref_t<A>> && ...)) {
            static_assert(!requires {
                typename constant_wrapper<std::invoke(constant_wrapper<V, F>::value,
                                                       remove_cvref_t<A>::value...)>;
            });
        }
    }

    template<auto V, class F, class U>
        requires (is_lvalue_reference_v<U&&> &&
                  __invocable_using<const F&, __qualify<remove_reference_t<U>>&>)
    constexpr __impl(constant_wrapper<V, F>, U&& obj) noexcept
        : __thunk([](__entity entity, A&&... args) noexcept(Nothrow) -> R {
              using T = __qualify<remove_reference_t<U>>;
              return std::invoke_r<R>(constant_wrapper<V, F>::value, *entity.__get<T>(),
                                      std::forward<A>(args)...);
          }), __bound(__entity::__bind(std::addressof(obj))) {
        __check_target<V, F>();
    }

    template<auto V, class F, class T>
        requires (!Const && __invocable_using<const F&, T*>)
    constexpr __impl(constant_wrapper<V, F>, T* obj) noexcept
        : __thunk(&__invoke_pointer<V, F, T>), __bound(__entity::__bind(obj)) {
        __check_target<V, F>();
    }

    template<auto V, class F, class T>
        requires (Const && __invocable_using<const F&, const T*>)
    constexpr __impl(constant_wrapper<V, F>, const T* obj) noexcept
        : __thunk(&__invoke_pointer<V, F, const T>), __bound(__entity::__bind(obj)) {
        __check_target<V, F>();
    }
};

} // namespace __forge_function_ref

template<class R, bool Nothrow, class... A>
class function_ref<R(A...) noexcept(Nothrow)>
    : private __forge_function_ref::__impl<false, Nothrow, R, A...> {
    using __base = __forge_function_ref::__impl<false, Nothrow, R, A...>;
    template<bool, bool, class, class...>
    friend class __forge_function_ref::__impl;

public:
    using __base::__base;
    constexpr function_ref(const function_ref&) noexcept = default;
    constexpr function_ref& operator=(const function_ref&) noexcept = default;

    template<class T>
        requires (!__base::template __compatible<T> && !is_pointer_v<T> &&
                  !__forge_function_ref::__wrapper<T>)
    function_ref& operator=(T) = delete;

    R operator()(A... args) const noexcept(Nothrow) {
        return this->__call(std::forward<A>(args)...);
    }
};

template<class R, bool Nothrow, class... A>
class function_ref<R(A...) const noexcept(Nothrow)>
    : private __forge_function_ref::__impl<true, Nothrow, R, A...> {
    using __base = __forge_function_ref::__impl<true, Nothrow, R, A...>;
    template<bool, bool, class, class...>
    friend class __forge_function_ref::__impl;

public:
    using __base::__base;
    constexpr function_ref(const function_ref&) noexcept = default;
    constexpr function_ref& operator=(const function_ref&) noexcept = default;

    template<class T>
        requires (!__base::template __compatible<T> && !is_pointer_v<T> &&
                  !__forge_function_ref::__wrapper<T>)
    function_ref& operator=(T) = delete;

    R operator()(A... args) const noexcept(Nothrow) {
        return this->__call(std::forward<A>(args)...);
    }
};

namespace __forge_function_ref {

template<class F, class T>
struct __signature {};

template<class M, class G, class T>
    requires (is_object_v<M> && is_invocable_v<M G::*, T&>)
struct __signature<M G::*, T> {
    using type = invoke_result_t<M G::*, T&>() noexcept;
};

template<class R, class G, class T, bool E, class... A>
struct __signature<R (*)(G, A...) noexcept(E), T> {
    using type = R(A...) noexcept(E);
};

#define FORGE_FUNCTION_REF_MEMBER(QUALIFIERS)                                 \
    template<class R, class G, class T, bool E, class... A>                    \
    struct __signature<R (G::*)(A...) QUALIFIERS noexcept(E), T> {            \
        using type = R(A...) noexcept(E);                                     \
    }

FORGE_FUNCTION_REF_MEMBER();
FORGE_FUNCTION_REF_MEMBER(&);
FORGE_FUNCTION_REF_MEMBER(const);
FORGE_FUNCTION_REF_MEMBER(const &);

#undef FORGE_FUNCTION_REF_MEMBER

} // namespace __forge_function_ref

template<class F>
    requires is_function_v<F>
function_ref(F*) -> function_ref<F>;

template<auto V, class F>
    requires is_function_v<remove_pointer_t<F>>
function_ref(constant_wrapper<V, F>) -> function_ref<remove_pointer_t<F>>;

template<auto V, class F, class T>
function_ref(constant_wrapper<V, F>, T&&)
    -> function_ref<typename __forge_function_ref::__signature<F, T>::type>;

} // namespace std
