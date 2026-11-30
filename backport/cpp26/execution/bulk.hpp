// MIT License
//
// Copyright (c) 2026 CC Forge Project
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

#include "sender_adaptor_closure.hpp"
#include "concepts.hpp"
#include "env.hpp"
#include "detail/adaptor.hpp"

#include <cstddef>
#include <exception>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace std::execution {

namespace __forge_bulk {

struct bulk_t;
struct bulk_chunked_t;
struct bulk_unchunked_t;

struct __serial_policy {};

template<class Policy>
using __policy_t = std::conditional_t<
    std::copy_constructible<std::remove_cvref_t<Policy>>,
    std::remove_cvref_t<Policy>, const std::remove_cvref_t<Policy>&>;

template<bool Chunked, class Shape, class Fn, class Sig>
struct __value_may_throw : std::false_type {};

template<class Shape, class Fn, class... Vs>
struct __value_may_throw<false, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<
          !std::is_nothrow_invocable_v<Fn&, Shape, Vs&...>> {};

template<class Shape, class Fn, class... Vs>
struct __value_may_throw<true, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<
          !std::is_nothrow_invocable_v<Fn&, Shape, Shape, Vs&...>> {};

template<bool Chunked, class Shape, class Fn, class Sig>
struct __valid_sig : std::true_type {};

template<class Shape, class Fn, class... Vs>
struct __valid_sig<false, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<std::is_invocable_v<Fn&, Shape, Vs&...>> {};

template<class Shape, class Fn, class... Vs>
struct __valid_sig<true, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<std::is_invocable_v<Fn&, Shape, Shape, Vs&...>> {};

template<bool Chunked, class Shape, class Fn, class CS>
struct __completion_signatures {};

template<bool Chunked, class Shape, class Fn, class... Sigs>
    requires (__valid_sig<Chunked, Shape, Fn, Sigs>::value && ...)
struct __completion_signatures<
    Chunked, Shape, Fn, completion_signatures<Sigs...>> {
    static constexpr bool may_throw =
        (__value_may_throw<Chunked, Shape, Fn, Sigs>::value || ...);
    using type = std::conditional_t<
        may_throw,
        __forge_meta::__concat_unique_cs_t<
            completion_signatures<Sigs...>,
            completion_signatures<set_error_t(std::exception_ptr)>>,
        completion_signatures<Sigs...>>;
};

// Aggregate initialization deliberately copy-initializes the owned elements.
template<class Policy, class Shape, class Fn>
struct __data {
    using __policy_type = Policy;
    using __shape_type = Shape;
    using __fn_type = Fn;

    Policy __policy;
    Shape __shape;
    [[no_unique_address]] Fn __fn;

    template<std::size_t I, class Self>
    static constexpr decltype(auto) __get(Self&& self) noexcept {
        static_assert(I < 3);
        if constexpr (I == 0) {
            // A reference member is an lvalue even through an rvalue product.
            return (static_cast<Self&&>(self).__policy);
        } else if constexpr (I == 1) {
            return (static_cast<Self&&>(self).__shape);
        } else {
            return (static_cast<Self&&>(self).__fn);
        }
    }

    template<std::size_t I> constexpr decltype(auto) get() & noexcept {
        return __get<I>(*this);
    }
    template<std::size_t I> constexpr decltype(auto) get() const& noexcept {
        return __get<I>(*this);
    }
    template<std::size_t I> constexpr decltype(auto) get() && noexcept {
        return __get<I>(std::move(*this));
    }
    template<std::size_t I> constexpr decltype(auto) get() const&& noexcept {
        return __get<I>(std::move(*this));
    }
};

template<bool Chunked, class Shape, class Fn, class R>
struct __recv {
    using receiver_concept = receiver_tag;
    R* __outer;
    Shape __shape;
    Fn* __fn;
    // The environment that the operation state keeps for this receiver.
    const __forge_env_detail::__receiver_env<R>* __env = nullptr;

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        constexpr bool nothrow = Chunked
            ? std::is_nothrow_invocable_v<Fn&, Shape, Shape, Vs&...>
            : std::is_nothrow_invocable_v<Fn&, Shape, Vs&...>;
        auto run = [&]() noexcept(nothrow) {
            if constexpr (Chunked) {
                if (Shape{} < __shape) {
                    (*__fn)(Shape{}, Shape(__shape), vs...);
                }
            } else {
                for (Shape i = Shape{}; i < __shape; ++i) {
                    (*__fn)(Shape(i), vs...);
                }
            }
            std::execution::set_value(std::move(*__outer), static_cast<Vs&&>(vs)...);
        };
        if constexpr (nothrow) {
            run();
        } else {
            try {
                run();
            } catch (...) {
                std::execution::set_error(
                    std::move(*__outer), std::current_exception());
            }
        }
    }
    template<class E>
    void set_error(E&& e) && noexcept {
        std::execution::set_error(std::move(*__outer), static_cast<E&&>(e));
    }
    void set_stopped() && noexcept {
        std::execution::set_stopped(std::move(*__outer));
    }
    auto get_env() const noexcept -> __forge_detail::__fwd_env_t<env_of_t<R>> {
        return __env->__view();
    }
};

template<bool Chunked, class S, class Shape, class Fn, class R>
struct __op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;

    using __recv = __forge_bulk::__recv<Chunked, Shape, Fn, R>;

    using __inner_op_t = connect_result_t<S, __recv>;

    R __outer;
    Fn __fn;
    // Captured after the callable; outlives every view of the receiver.
    __forge_env_detail::__receiver_env<R> __env;
    // Destroy the inner operation before the state borrowed by its receiver.
    __inner_op_t __inner;

    template<class Data>
    __op(S&& sndr, Shape shape, Data&& fn, R recv)
        noexcept(std::is_nothrow_move_constructible_v<R> && noexcept(Fn(
            __forge_detail::__allocator_aware_forward(static_cast<Data&&>(fn), recv))) &&
            noexcept(std::execution::connect(static_cast<S&&>(sndr),
                __recv{nullptr, Shape{}, nullptr})))
        : __outer(std::move(recv))
        , __fn(__forge_detail::__allocator_aware_forward(static_cast<Data&&>(fn), __outer))
        , __env(__outer)
        , __inner(std::execution::connect(
            static_cast<S&&>(sndr), __recv{
                std::addressof(__outer), std::move(shape), std::addressof(__fn),
                std::addressof(__env)}))
    {}

    void start() & noexcept {
        std::execution::start(__inner);
    }
};

// Only the bulk family needs this tagged, single-child product.
template<class Tag, class S, class Data>
struct __sender : Data {
    using sender_concept = sender_tag;
    using source_t = S;

    [[no_unique_address]] Tag __tag;
    [[no_unique_address]] S __sndr;

    using __shape_t = typename Data::__shape_type;
    using __fn_t = typename Data::__fn_type;
    static constexpr bool __chunked = std::same_as<Tag, bulk_chunked_t>;

    template<class Child, class Env>
    using __cs = typename __completion_signatures<__chunked, __shape_t, __fn_t,
        completion_signatures_of_t<Child, __forge_detail::__fwd_env_t<Env>>>::type;

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> __cs<__forge_detail::__child_category_t<Self, S>, Env> { return {}; }

    template<class Child, class R>
    using __operation = __op<__chunked, Child, __shape_t, __fn_t, R>;

    template<class R>
    using __receiver = __recv<__chunked, __shape_t, __fn_t, R>;

    template<receiver R>
        requires requires {
            typename __cs<S, env_of_t<R>>;
            typename connect_result_t<S, __receiver<R>>;
        }
    auto connect(R r) &&
        noexcept(!std::same_as<Tag, bulk_t> &&
            noexcept(__operation<S, R>(std::move(__sndr),
                this->__shape, std::move(this->__fn), std::move(r))))
        -> __operation<S, R> {
        return __operation<S, R>(
            std::move(__sndr), this->__shape, std::move(this->__fn), std::move(r));
    }

    template<receiver R>
        requires std::copy_constructible<S> && std::copy_constructible<Data> &&
            requires {
                typename __cs<const S&, env_of_t<R>>;
                typename connect_result_t<const S&, __receiver<R>>;
            }
    auto connect(R r) const&
        noexcept(!std::same_as<Tag, bulk_t> &&
            noexcept(__operation<const S&, R>(
                __sndr, this->__shape, this->__fn, std::move(r))))
        -> __operation<const S&, R> {
        return __operation<const S&, R>(
            __sndr, this->__shape, this->__fn, std::move(r));
    }

    // An invalid rvalue child connection must not retry the const-lvalue path.
    template<class R> void connect(R) && = delete;

    auto get_env() const noexcept {
        return __forge_env_detail::__fwd_attrs_view<env_of_t<S>>::__of(__sndr);
    }

    template<std::size_t I, class Self>
    static constexpr decltype(auto) __get(Self&& self) noexcept {
        static_assert(I < 3);
        if constexpr (I == 0) {
            return (static_cast<Self&&>(self).__tag);
        } else if constexpr (I == 1) {
            using D = std::conditional_t<std::is_const_v<std::remove_reference_t<Self>>,
                const Data, Data>;
            return std::forward_like<Self>(static_cast<D&>(self));
        } else {
            return (static_cast<Self&&>(self).__sndr);
        }
    }

    template<std::size_t I> constexpr decltype(auto) get() & noexcept {
        return __get<I>(*this);
    }
    template<std::size_t I> constexpr decltype(auto) get() const& noexcept {
        return __get<I>(*this);
    }
    template<std::size_t I> constexpr decltype(auto) get() && noexcept {
        return __get<I>(std::move(*this));
    }
    template<std::size_t I> constexpr decltype(auto) get() const&& noexcept {
        return __get<I>(std::move(*this));
    }
};

template<class Policy, class Shape, class Fn>
using __capture_t = __data<__policy_t<Policy>, Shape, std::decay_t<Fn>>;

template<class Policy, class Shape, class Fn>
concept __capturable =
    std::copy_constructible<std::decay_t<Fn>> &&
    (!std::is_reference_v<__policy_t<Policy>> ||
     !std::is_volatile_v<std::remove_reference_t<Policy>>) &&
    requires {
        __capture_t<Policy, Shape, Fn>{std::declval<Policy>(),
            std::declval<Shape>(), std::declval<Fn>()};
    };

template<class Tag, sender S, class Policy, std::integral Shape, class Fn>
    requires __capturable<Policy, Shape, Fn>
[[nodiscard]] constexpr auto __make_bulk(S&& s, Policy&& policy, Shape shape, Fn&& fn) {
    using Data = __capture_t<Policy, Shape, Fn>;
    Data data{std::forward<Policy>(policy), shape, std::forward<Fn>(fn)};
    return __sender<Tag, std::decay_t<S>, Data>{
        std::move(data), {}, std::decay_t<S>(std::forward<S>(s))};
}

template<class Tag, class Fn>
struct __bulk_closure {
    template<class Policy, class Shape>
    struct __with_shape : sender_adaptor_closure<__with_shape<Policy, Shape>> {
        using policy_t = std::decay_t<Policy>;
        using fn_t = Fn;

        policy_t __policy_;
        Shape __shape_;
        fn_t __fn_;

        template<sender S> requires __capturable<policy_t&, Shape, fn_t&>
        [[nodiscard]] auto operator()(S&& s) & {
            return __make_bulk<Tag>(std::forward<S>(s), __policy_, __shape_, __fn_);
        }

        template<sender S> requires __capturable<const policy_t&, Shape, const fn_t&>
        [[nodiscard]] auto operator()(S&& s) const& {
            return __make_bulk<Tag>(std::forward<S>(s), __policy_, __shape_, __fn_);
        }

        template<sender S> requires __capturable<policy_t, Shape, fn_t>
        [[nodiscard]] auto operator()(S&& s) && {
            return __make_bulk<Tag>(std::forward<S>(s), std::move(__policy_),
                __shape_, std::move(__fn_));
        }

        template<sender S> requires __capturable<const policy_t, Shape, const fn_t>
        [[nodiscard]] auto operator()(S&& s) const&& {
            return __make_bulk<Tag>(std::forward<S>(s), std::move(__policy_),
                __shape_, std::move(__fn_));
        }

        // An invalid cvref must not fall back to a different capture category.
        template<class S> void operator()(S&&) & = delete;
        template<class S> void operator()(S&&) const& = delete;
        template<class S> void operator()(S&&) && = delete;
        template<class S> void operator()(S&&) const&& = delete;
    };
};

template<class Fn>
concept __bindable_fn = std::copy_constructible<std::decay_t<Fn>> &&
    std::constructible_from<std::decay_t<Fn>, Fn>;

template<class Tag, class Policy, std::integral Shape, class Fn>
    requires std::constructible_from<std::decay_t<Policy>, Policy> && __bindable_fn<Fn>
[[nodiscard]] constexpr auto __bind_bulk(Policy&& policy, Shape shape, Fn&& fn) {
    using Closure = typename __bulk_closure<Tag, std::decay_t<Fn>>
        ::template __with_shape<std::decay_t<Policy>, Shape>;
    return Closure{{}, std::decay_t<Policy>(std::forward<Policy>(policy)), shape,
        std::decay_t<Fn>(std::forward<Fn>(fn))};
}

// Policy-free entry points are private test seams, not additional overloads.
template<bool Chunked, bool Lowered = false>
struct __serial_bulk_t {
    using __tag = std::conditional_t<Lowered, bulk_t,
        std::conditional_t<Chunked, bulk_chunked_t, bulk_unchunked_t>>;

    template<sender S, std::integral Shape, class Fn>
        requires __capturable<__serial_policy, Shape, Fn>
    [[nodiscard]] auto operator()(S&& s, Shape shape, Fn&& fn) const {
        return __make_bulk<__tag>(std::forward<S>(s), __serial_policy{},
            shape, std::forward<Fn>(fn));
    }

    template<std::integral Shape, class Fn>
        requires __bindable_fn<Fn>
    [[nodiscard]] auto operator()(Shape shape, Fn&& fn) const {
        return __bind_bulk<__tag>(__serial_policy{}, shape, std::forward<Fn>(fn));
    }
};

template<class Tag>
struct __bulk_t {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    template<sender S, class Policy, std::integral Shape, class Fn>
        requires std::is_execution_policy_v<std::remove_cvref_t<Policy>> &&
                 __capturable<Policy, Shape, Fn>
    [[nodiscard]] auto operator()(S&& s, Policy&& policy, Shape shape, Fn&& fn) const {
        return __make_bulk<Tag>(std::forward<S>(s), std::forward<Policy>(policy),
            shape, std::forward<Fn>(fn));
    }

    template<class Policy, std::integral Shape, class Fn>
        requires std::is_execution_policy_v<std::remove_cvref_t<Policy>> &&
                 std::constructible_from<std::decay_t<Policy>, Policy> &&
                 __bindable_fn<Fn>
    [[nodiscard]] auto operator()(Policy&& policy, Shape shape, Fn&& fn) const {
        return __bind_bulk<Tag>(std::forward<Policy>(policy), shape, std::forward<Fn>(fn));
    }
#endif
};

// Keep bulk on the existing serial path while lowering hits the GCC 15/16 ICE.
struct bulk_t : __bulk_t<bulk_t> {};
struct bulk_unchunked_t : __bulk_t<bulk_unchunked_t> {};
struct bulk_chunked_t : __bulk_t<bulk_chunked_t> {};

} // namespace __forge_bulk

using bulk_t = __forge_bulk::bulk_t;
inline constexpr bulk_t bulk{};
using bulk_chunked_t = __forge_bulk::bulk_chunked_t;
inline constexpr bulk_chunked_t bulk_chunked{};
using bulk_unchunked_t = __forge_bulk::bulk_unchunked_t;
inline constexpr bulk_unchunked_t bulk_unchunked{};

} // namespace std::execution

namespace std {

template<class Policy, class Shape, class Fn>
struct tuple_size<execution::__forge_bulk::__data<Policy, Shape, Fn>>
    : integral_constant<size_t, 3> {};

template<size_t I, class Policy, class Shape, class Fn>
struct tuple_element<I, execution::__forge_bulk::__data<Policy, Shape, Fn>>
    : tuple_element<I, tuple<Policy, Shape, Fn>> {};

template<class Tag, class S, class Data>
struct tuple_size<execution::__forge_bulk::__sender<Tag, S, Data>>
    : integral_constant<size_t, 3> {};

template<size_t I, class Tag, class S, class Data>
struct tuple_element<I, execution::__forge_bulk::__sender<Tag, S, Data>>
    : tuple_element<I, tuple<Tag, Data, S>> {};

} // namespace std
