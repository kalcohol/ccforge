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
#include "detail/completion_sites.hpp"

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

// The private just-like request of [exec.task.scheduler] asks its stored
// scheduler in the eraser's context before the bulk operation is lowered.
template<class S>
struct __site_view : std::type_identity<__forge_sites::__forward> {};

template<class Policy>
using __policy_t = std::conditional_t<
    std::copy_constructible<std::remove_cvref_t<Policy>>,
    std::remove_cvref_t<Policy>, const std::remove_cvref_t<Policy>&>;

template<bool Chunked, class Shape, class Fn, class... Args>
inline constexpr bool __nothrow_value_invocable = std::conditional_t<Chunked,
    std::is_nothrow_invocable<Fn&, Shape, Shape, Args...>,
    std::is_nothrow_invocable<Fn&, Shape, Args...>>::value;

template<bool Chunked, class Shape, class Fn, class Sig>
struct __valid_sig : std::true_type {};

template<class Shape, class Fn, class... Vs>
struct __valid_sig<false, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<std::is_invocable_v<Fn&, Shape, Vs&...>> {};

template<class Shape, class Fn, class... Vs>
struct __valid_sig<true, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<std::is_invocable_v<Fn&, Shape, Shape, Vs&...>> {};

template<bool Chunked, class Shape, class Fn, class Sig>
struct __value_may_throw : std::false_type {};

template<bool Chunked, class Shape, class Fn, class... Vs>
    requires __valid_sig<Chunked, Shape, Fn, set_value_t(Vs...)>::value
struct __value_may_throw<Chunked, Shape, Fn, set_value_t(Vs...)>
    : std::bool_constant<!__nothrow_value_invocable<Chunked, Shape, Fn, Vs&...>> {};

template<class Tag, class Shape, class Fn, class CS>
struct __completion_signatures {};

// Only the final tags check arity. A domain can replace plain bulk before
// lowering, so its raw query accounts for calls that could actually throw.
template<class Tag, class Shape, class Fn, class... Sigs>
    requires (std::same_as<Tag, bulk_t> ||
              (__valid_sig<std::same_as<Tag, bulk_chunked_t>, Shape, Fn, Sigs>::value && ...))
struct __completion_signatures<
    Tag, Shape, Fn, completion_signatures<Sigs...>> {
    static constexpr bool may_throw =
        (__value_may_throw<std::same_as<Tag, bulk_chunked_t>, Shape, Fn, Sigs>::value || ...);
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

template<class T, class Alloc, class U>
decltype(auto) __rebuild_element(const Alloc& alloc, U&& element) {
    if constexpr (std::is_reference_v<T>) {
        return static_cast<T>(element);
    } else {
        return std::make_obj_using_allocator<T>(alloc, static_cast<U&&>(element));
    }
}

template<class Data, class R>
decltype(auto) __get_state(Data&& data, const R& recv) noexcept {
    if constexpr (requires { std::get_allocator(std::execution::get_env(recv)); }) {
        auto alloc = std::get_allocator(std::execution::get_env(recv));
        using D = std::remove_cvref_t<Data>;
        return D{
            __rebuild_element<typename D::__policy_type>(alloc,
                static_cast<Data&&>(data).template get<0>()),
            __rebuild_element<typename D::__shape_type>(alloc,
                static_cast<Data&&>(data).template get<1>()),
            __rebuild_element<typename D::__fn_type>(alloc,
                static_cast<Data&&>(data).template get<2>())};
    } else {
        return static_cast<Data&&>(data);
    }
}

template<class Tag, class Data, class CS, bool Contextual>
struct __signatures : __completion_signatures<Tag,
    typename Data::__shape_type, typename Data::__fn_type, CS> {};

template<class Data, class CS>
struct __signatures<bulk_t, Data, CS, true> {
    using type = CS; // A domain retained the plain tag after transformation.
};

template<class Data, class R>
struct __state {
    R __outer;
    Data __data_;
    __forge_env_detail::__receiver_env<R> __env;

    template<class D>
    __state(D&& data, R&& recv)
        noexcept(std::is_nothrow_move_constructible_v<R> &&
            noexcept(Data(__get_state(static_cast<D&&>(data), recv))))
        : __outer(std::move(recv))
        , __data_(__get_state(static_cast<D&&>(data), __outer))
        , __env(__outer)
    {}
};

template<class Tag, class Data, class R>
struct __recv {
    using receiver_concept = receiver_tag;
    // Borrow one state, rather than passing separate pointers to its parts.
    __state<Data, R>* __state_;

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        if constexpr (std::same_as<Tag, bulk_t>) {
            std::execution::set_value(std::move(__state_->__outer), static_cast<Vs&&>(vs)...);
        } else {
            using Shape = typename Data::__shape_type;
            using Fn = typename Data::__fn_type;
            constexpr bool chunked = std::same_as<Tag, bulk_chunked_t>;
            // The named datums are lvalues and retain their cv-qualification.
            constexpr bool nothrow = __nothrow_value_invocable<chunked, Shape, Fn, Vs&...>;
            auto run = [&]() noexcept(nothrow) {
                auto& shape = __state_->__data_.__shape;
                auto& fn = __state_->__data_.__fn;
                if constexpr (chunked) {
                    if (Shape{} < shape) {
                        fn(Shape{}, Shape(shape), vs...);
                    }
                } else {
                    for (Shape i = Shape{}; i < shape; ++i) {
                        fn(Shape(i), vs...);
                    }
                }
                std::execution::set_value(std::move(__state_->__outer), static_cast<Vs&&>(vs)...);
            };
            if constexpr (nothrow) {
                run();
            } else {
                try {
                    run();
                } catch (...) {
                    std::execution::set_error(
                        std::move(__state_->__outer), std::current_exception());
                }
            }
        }
    }
    template<class E>
    void set_error(E&& e) && noexcept {
        std::execution::set_error(std::move(__state_->__outer), static_cast<E&&>(e));
    }
    void set_stopped() && noexcept {
        std::execution::set_stopped(std::move(__state_->__outer));
    }
    auto get_env() const noexcept -> __forge_detail::__fwd_env_t<env_of_t<R>> {
        return __state_->__env.__view();
    }
};

template<class Tag, class S, class Data, class R>
struct __op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    using __recv = __forge_bulk::__recv<Tag, Data, R>;

    __state<Data, R> __state_;
    // Destroy the inner operation before the state borrowed by its receiver.
    connect_result_t<S, __recv> __inner;

    template<class D>
    __op(S&& sndr, D&& data, R&& recv)
        noexcept(noexcept(__state<Data, R>(static_cast<D&&>(data), std::move(recv))) &&
            noexcept(std::execution::connect(static_cast<S&&>(sndr),
                __recv{nullptr})))
        : __state_(static_cast<D&&>(data), std::move(recv))
        , __inner(std::execution::connect(static_cast<S&&>(sndr), __recv{std::addressof(__state_)}))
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

    // Without an environment there is no transform. Model the default
    // index loop on the rvalue child that lowering would produce.
    template<class Child, class... Env>
    using __input = std::conditional_t<std::same_as<Tag, bulk_t> && sizeof...(Env) == 0,
        S, Child>;

    template<class Child, class... Env>
    using __cs = typename __signatures<Tag, Data,
        completion_signatures_of_t<__input<Child, Env...>, __forge_detail::__fwd_env_t<Env>...>,
        (sizeof...(Env) != 0)>::type;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept
        -> __cs<__forge_detail::__child_category_t<Self, S>, Env...> { return {}; }

    template<class Child, class R>
    using __operation = __op<Tag, Child, Data, R>;

    template<receiver R>
        requires requires {
            typename __cs<S, env_of_t<R>>;
            typename connect_result_t<S, __recv<Tag, Data, R>>;
        }
    auto connect(R r) &&
        noexcept(noexcept(__operation<S, R>(std::move(__sndr),
            static_cast<Data&&>(*this), std::move(r))))
        -> __operation<S, R> {
        return __operation<S, R>(
            std::move(__sndr), static_cast<Data&&>(*this), std::move(r));
    }

    template<receiver R>
        requires std::copy_constructible<S> && std::copy_constructible<Data> &&
            requires {
                typename __cs<const S&, env_of_t<R>>;
                typename connect_result_t<const S&, __recv<Tag, Data, R>>;
            }
    auto connect(R r) const&
        noexcept(noexcept(__operation<const S&, R>(
            __sndr, static_cast<const Data&>(*this), std::move(r))))
        -> __operation<const S&, R> {
        return __operation<const S&, R>(
            __sndr, static_cast<const Data&>(*this), std::move(r));
    }

    // An invalid rvalue child connection must not retry the const-lvalue path.
    template<class R> void connect(R) && = delete;

    struct __site_map : __forge_sites::__mapping<> {
        // A custom domain can replace even a bulk request whose child
        // has no usable value signature in the requested environment.
        template<class Env>
            requires (!__forge_env_detail::__queryable<get_completion_domain_t<>, env_of_t<S>, Env>) &&
                     (!__forge_env_detail::__queryable<get_completion_domain_t<>, env_of_t<S>>)
        using transform_domain = std::invoke_result_t<get_completion_domain_t<set_value_t>,
            const std::remove_reference_t<env_of_t<S>>&,
            typename __site_view<S>::type::template context<Env>>;

        static constexpr bool may_borrow = std::copy_constructible<Data>;
        static constexpr bool copies_on_lowering = std::same_as<Tag, bulk_t>;
        // Only a contextual query can observe a retained plain tag.
        template<bool Borrow, class... Env>
        static consteval bool passthrough() {
            using self = std::conditional_t<Borrow, const __sender&, __sender>;
            if constexpr (!std::same_as<Tag, bulk_t> || sizeof...(Env) == 0) {
                return false;
            } else if constexpr (requires {
                std::execution::transform_sender(std::declval<self>(), std::declval<Env>()...);
            }) {
                using lowered = decltype(std::execution::transform_sender(
                    std::declval<self>(), std::declval<Env>()...));
                return std::same_as<std::remove_cvref_t<lowered>, __sender>;
            } else {
                return true;
            }
        }

        template<class Sig, class CS>
        using result = std::conditional_t<__value_may_throw<std::same_as<Tag, bulk_chunked_t>,
                typename Data::__shape_type, typename Data::__fn_type, Sig>::value,
            completion_signatures<Sig, set_error_t(std::exception_ptr)>,
            completion_signatures<Sig>>;
    };

    auto get_env() const noexcept {
        return __forge_sites::__attrs<S, __site_map,
            typename __site_view<S>::type>::__of(__sndr);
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

struct bulk_t : __bulk_t<bulk_t> {
    template<sender S, class Env>
        requires requires { typename tag_of_t<S>; } &&
                 std::same_as<tag_of_t<S>, bulk_t>
    [[nodiscard]] static constexpr auto transform_sender(set_value_t, S&& sndr, const Env&);
};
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

namespace std::execution::__forge_bulk {

// A lambda here triggers a GCC 15/16 tsubst_expr internal compiler error.
template<class Shape, class Fn>
struct __bulk_index_loop {
    Fn func;

    template<class... Vs>
    constexpr void operator()(Shape begin, Shape end, Vs&&... vs)
        noexcept(std::is_nothrow_invocable_v<Fn&, Shape, Vs&...>)
        requires std::invocable<Fn&, Shape, Vs&...> {
        while (begin != end) {
            func(begin++, vs...);
        }
    }
};

template<sender S, class Env>
    requires requires { typename tag_of_t<S>; } &&
             std::same_as<tag_of_t<S>, bulk_t>
constexpr auto bulk_t::transform_sender(set_value_t, S&& sndr, const Env&) {
    auto [tag, data, child] = std::forward<S>(sndr);
    auto& [policy, shape, f] = data;
    using Shape = std::remove_cvref_t<decltype(shape)>;
    // An init-capture deduces with auto: a function reference decays.
    using Fn = std::decay_t<decltype(f)>;

    // Copy-initialize the member as the draft's init-capture would.
    __bulk_index_loop<Shape, Fn> new_f{std::move(f)};
    return __make_bulk<bulk_chunked_t>(
        std::move(child), policy, shape, std::move(new_f));
}

} // namespace std::execution::__forge_bulk
