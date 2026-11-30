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

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <new>
#include <span>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <variant>

#include "../bulk.hpp"
#include "../inline_scheduler.hpp"
#include "../parallel_scheduler_replacement.hpp"

namespace std::execution::__forge_task_scheduler {

struct __chunk_item {
    parallel_scheduler_replacement::bulk_item_receiver_proxy* __target;
    std::size_t __shape;
    std::size_t __grain;

    void operator()(std::size_t __i) const noexcept {
        const auto __begin = __i * __grain;
        __target->execute(__begin, __begin + (std::min)(__grain, __shape - __begin));
    }
};

struct __unchunk_item {
    parallel_scheduler_replacement::bulk_item_receiver_proxy* __target;

    void operator()(std::size_t __i) const noexcept { __target->execute(__i, __i + 1); }
};

template<class Sch, class... Envs>
concept __bulk_value_scheduler =
    (scheduler<Sch> || __forge_env_detail::__try_queryable<
        get_completion_scheduler_t<set_value_t>, Sch&, Envs...>) &&
    requires(Sch& __sch, Envs&&... __env) {
        std::execution::get_completion_scheduler<set_value_t>(__sch, static_cast<Envs&&>(__env)...);
    };

template<class Sch>
struct __bulk_just {
    using sender_concept = sender_tag;
    Sch* __scheduler;

    struct __attrs {
        Sch* __scheduler;

        template<class... Envs>
            requires __bulk_value_scheduler<Sch, Envs...>
        constexpr decltype(auto) query(get_completion_scheduler_t<set_value_t>, Envs&&... __env) const
            noexcept(noexcept(std::execution::get_completion_scheduler<set_value_t>(
                *__scheduler, static_cast<Envs&&>(__env)...))) {
            // The public CPO on these attributes resolves the scheduler chain.
            // Forward the first step so the last query is not made twice.
            if constexpr (__forge_env_detail::__try_queryable<
                              get_completion_scheduler_t<set_value_t>, Sch&, Envs...>) {
                return __forge_env_detail::__try_query<std::execution::get_completion_scheduler<set_value_t>>(
                    *__scheduler, static_cast<Envs&&>(__env)...);
            } else {
                // Construct the contextual fallback directly as a prvalue.
                // The outer CPO still applies its shared scheduler resolver.
                return auto(*__scheduler);
            }
        }
    };

    constexpr __attrs get_env() const noexcept { return {__scheduler}; }

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> completion_signatures<set_value_t()> { return {}; }

    template<receiver R>
    auto connect(R __rcvr) const -> __forge_inline::operation<R> {
        return __forge_inline::operation<R>(std::move(__rcvr));
    }
};

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<class S>
struct __bulk_request_scheduler {};

template<class Tag, class Sch, class Data>
    requires (std::same_as<Tag, bulk_t> || std::same_as<Tag, bulk_chunked_t>)
struct __bulk_request_scheduler<__forge_bulk::__sender<Tag, __bulk_just<Sch>, Data>>
    : std::type_identity<Sch> {};

template<class S>
using __bulk_request_scheduler_t = typename __bulk_request_scheduler<std::remove_cvref_t<S>>::type;

// Found by ADL in the private domain selector for the SPI request and its
// default lowering. Honor an lvalue-only scheduler's explicit value domain
// only when it cannot answer the contextual value-scheduler query. This
// keeps the fallback out of the child's attributes.
template<class S, class Env>
    requires requires { typename __bulk_request_scheduler_t<S>; } &&
             (!__bulk_value_scheduler<__bulk_request_scheduler_t<S>, const Env&>) &&
             __forge_env_detail::__try_queryable<
                 get_completion_domain_t<set_value_t>, __bulk_request_scheduler_t<S>&, const Env&>
constexpr auto __completion_domain_for(S&& __sender, const Env& __env) noexcept {
    return std::execution::get_completion_domain<set_value_t>(
        *__sender.template get<2>().__scheduler, __env);
}
#endif

// The backend's private configuration is also the seam for fixed grains and
// for injecting a failure at request formation (before any storage is chosen).
struct __bulk_config {
    static std::size_t __chunk_size(std::size_t __n) noexcept {
        // Aim for no more than 32 items without an overflowing round-up.
        return __n / 32 + (__n % 32 != 0);
    }

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    template<class Sch, class Item>
    static auto __make_request(Sch& __sch, std::size_t __count, Item __item) {
        return std::execution::bulk(__bulk_just<Sch>{std::addressof(__sch)},
                                    std::execution::par, __count, __item);
    }
#endif
};

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
// Erased cleanup keeps the receiver independent of its own connect_result_t.
// Inline storage only holds the operation, including this receiver.
struct __bulk_receiver {
    using receiver_concept = receiver_tag;
    using __proxy = parallel_scheduler_replacement::bulk_item_receiver_proxy;
    __proxy* __target;
    void* __address;
    void (*__destroy)(void*) noexcept;

    struct __env {
        std::inplace_stop_token __token;
        std::inplace_stop_token query(std::get_stop_token_t) const noexcept { return __token; }
    };

    __env get_env() const noexcept {
        return {__target->try_query<std::inplace_stop_token>(std::get_stop_token)
                    .value_or(std::inplace_stop_token{})};
    }

    __proxy* __release() noexcept {
        auto* __receiver = __target;
        __destroy(__address);
        return __receiver;
    }

    void set_value() && noexcept { __release()->set_value(); }
    void set_error(std::exception_ptr __error) && noexcept {
        __release()->set_error(std::move(__error));
    }
    void set_stopped() && noexcept { __release()->set_stopped(); }
};

template<class Request>
struct __bulk_operation {
    using __signatures = completion_signatures_of_t<Request, env_of_t<__bulk_receiver>>;
    static_assert(__forge_receiver_of<__bulk_receiver, __signatures>,
                  "wrapped bulk must complete with arguments accepted by the bulk receiver");
    using type = connect_result_t<Request, __bulk_receiver>;
};

template<class Op>
void __destroy_inline_bulk(void* __address) noexcept {
    std::destroy_at(std::launder(static_cast<Op*>(__address)));
}

template<class Op>
struct __bulk_spill {
    std::shared_ptr<void> __spill;
    Op __operation;

    static void __destroy(void* __address) noexcept {
        // Move the self-owner out before releasing the block containing it.
        auto __owner = std::move(static_cast<__bulk_spill*>(__address)->__spill);
        __owner.reset();
    }

    template<class Request>
    explicit __bulk_spill(Request&& __request, __bulk_receiver::__proxy* __target)
        : __operation(std::execution::connect(static_cast<Request&&>(__request),
                                             __bulk_receiver{__target, this, &__destroy})) {}
};

template<class Config, class Sch, class Allocator, class Item>
auto __prepare_wrapped_bulk(Sch& __sch, const Allocator& __alloc, std::size_t __count,
                           Item __item, std::span<std::byte> __storage) {
    auto __request = Config::__make_request(__sch, __count, __item);
    using __op = typename __bulk_operation<decltype(__request)>::type;
    auto* __address = static_cast<void*>(__storage.data());
    auto __size = __storage.size();
    if (__size >= sizeof(__op) && std::align(alignof(__op), sizeof(__op), __address, __size)) {
        return ::new (__address) __op(std::execution::connect(std::move(__request),
            __bulk_receiver{__item.__target, __address, &__destroy_inline_bulk<__op>}));
    }

    auto __owner = std::allocate_shared<__bulk_spill<__op>>(__alloc, std::move(__request), __item.__target);
    auto* __node_ptr = __owner.get();
    __node_ptr->__spill = std::move(__owner);
    return std::addressof(__node_ptr->__operation);
}

template<class Config, class Sch, class Allocator, class Item>
void __start_wrapped_bulk(Sch& __sch, const Allocator& __alloc, std::size_t __count,
                          Item __item, std::span<std::byte> __storage) noexcept {
    decltype(__prepare_wrapped_bulk<Config>(__sch, __alloc, __count, __item, __storage)) __operation;
    try {
        __operation = __prepare_wrapped_bulk<Config>(__sch, __alloc, __count, __item, __storage);
    } catch (...) {
        __item.__target->set_error(std::current_exception());
        return;
    }
    // The terminal may destroy the operation, receiver, storage and backend.
    std::execution::start(*__operation);
}
#endif

template<class Token> class __translated_stop;
struct __no_translation;

struct __not_a_bulk_sender {
    using sender_concept = sender_tag;
};

template<class S>
inline constexpr bool __task_bulk_product = false;

template<class Tag, class S, class Data>
inline constexpr bool __task_bulk_product<__forge_bulk::__sender<Tag, S, Data>> =
    std::same_as<Tag, bulk_chunked_t> || std::same_as<Tag, bulk_unchunked_t>;

// Use a private environment only while probing the transform chain. It makes
// the task rewrite of this product an identity, including through a domain
// that inherits or forwards the task overload.
template<class Env, class Product>
struct __task_bulk_probe_env {
    const Env& __env;

    template<class Q, class... Args>
        requires requires(const Env& __original, Q&& __q, Args&&... __args) {
            __original.query(static_cast<Q&&>(__q), static_cast<Args&&>(__args)...);
        }
    constexpr decltype(auto) query(Q&& __q, Args&&... __args) const
        noexcept(noexcept(__env.query(static_cast<Q&&>(__q), static_cast<Args&&>(__args)...))) {
        return __env.query(static_cast<Q&&>(__q), static_cast<Args&&>(__args)...);
    }
};

template<class Env>
constexpr const Env& __task_bulk_env(const Env& __env) noexcept { return __env; }

template<class Env, class Product>
constexpr const Env& __task_bulk_env(const __task_bulk_probe_env<Env, Product>& __probe) noexcept {
    return __probe.__env;
}

template<class S, class Env>
inline constexpr bool __task_bulk_probing = false;

template<class Product, class Env>
inline constexpr bool __task_bulk_probing<Product, __task_bulk_probe_env<Env, Product>> = true;

// Domain selection still uses the real environment, even for contextual
// queries whose result depends on its type.
template<class S, class Env, class Product>
constexpr auto __completion_domain_for(S&& __sender, const __task_bulk_probe_env<Env, Product>& __probe) {
    using __forge_domain::__completion_domain_for;
    return __completion_domain_for(static_cast<S&&>(__sender), __probe.__env);
}

template<class Env, class Product>
constexpr auto __start_domain_for(const __task_bulk_probe_env<Env, Product>& __probe) {
    return __forge_domain::__start_domain_for(__probe.__env);
}

template<class S, class Env>
consteval bool __task_bulk_has_signatures() {
    using __product = std::remove_cvref_t<S>;
    using __probe = __task_bulk_probe_env<Env, __product>;
    if constexpr (requires { typename __forge_cpo_detail::__completion_transformed_sender_t<S, __probe>; }) {
        using __result = __forge_cpo_detail::__completion_transformed_sender_t<S, __probe>;
        if constexpr (std::same_as<std::remove_cvref_t<__result>, __product>) {
            // Inspect the unchanged product directly so the raw check keeps
            // volatile on the real environment and does not mark the child query.
            using __child = __forge_detail::__child_category_t<__result, typename __product::source_t>;
            return requires { typename __product::template __cs<__child, Env>; };
        } else {
            return __forge_cpo_detail::__raw_completion_signatures_available<__result, Env>;
        }
    } else {
        return false;
    }
}

template<class S, class Env>
concept __task_bulk_transformable =
    __task_bulk_product<std::remove_cvref_t<S>> && sender<S> && __forge_queryable<Env> &&
    std::constructible_from<std::decay_t<S>, S> &&
    (__task_bulk_probing<std::remove_cvref_t<S>, Env> ||
     __task_bulk_has_signatures<S, __forge_env_detail::__normalized_env_t<
         decltype(__task_bulk_env(std::declval<const Env&>()))>>());

template<class S, class Env>
constexpr auto __task_bulk_scheduler(const S& __child, const Env& __env) noexcept {
    auto __forwarded = __forge_env_detail::__fwd_env_view<Env>::__borrow(__env);
    if constexpr (requires {
        std::execution::get_completion_scheduler<set_value_t>(
            std::execution::get_env(__child), std::move(__forwarded));
    }) {
        return std::execution::get_completion_scheduler<set_value_t>(
            std::execution::get_env(__child), std::move(__forwarded));
    } else {
        return __not_a_bulk_sender{};
    }
}

template<class Policy>
inline constexpr bool __parallel_bulk_policy =
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    std::same_as<std::remove_cvref_t<Policy>, std::execution::parallel_policy> ||
    std::same_as<std::remove_cvref_t<Policy>, std::execution::parallel_unsequenced_policy>;
#else
    false;
#endif

template<bool Chunked, bool Parallel, class Shape, class Fn>
struct __bulk_call {
    template<class... Vs>
    static constexpr bool __usable = (Parallel || !std::same_as<Shape, bool>) &&
        std::is_invocable_v<Fn&, std::conditional_t<Parallel, std::size_t&, Shape&>, Vs&...>;

    template<class... Vs>
    void operator()(Vs&... __values) const {
        if constexpr (Parallel) {
            __fn(__begin, __values...);
        } else {
            for (Shape __i = 0; __i < __shape; __i++) __fn(__i, __values...);
        }
    }

    Shape& __shape;
    Fn& __fn;
    std::size_t& __begin;
    std::size_t& __end;
};

template<bool Parallel, class Shape, class Fn>
struct __bulk_call<true, Parallel, Shape, Fn> {
    template<class... Vs>
    static consteval bool __can_call() {
        if constexpr (Parallel) {
            return std::is_invocable_v<Fn&, std::size_t&, std::size_t&, Vs&...>;
        } else {
            return requires(Fn& __fn, Shape& __shape, Vs&... __values) {
                __fn(0, __shape, __values...);
            };
        }
    }

    template<class... Vs>
    static constexpr bool __usable = __can_call<Vs...>();

    template<class... Vs>
    void operator()(Vs&... __values) const {
        if constexpr (Parallel) __fn(__begin, __end, __values...);
        else __fn(0, __shape, __values...);
    }

    Shape& __shape;
    Fn& __fn;
    std::size_t& __begin;
    std::size_t& __end;
};

template<class Call, class Sig>
struct __bulk_result {
    static constexpr bool __usable = true;
    using __storage = std::monostate;
    using __signatures = completion_signatures<Sig>;
};

// Hide allocator_arg from every tuple constructor, including constructors of
// its internal tails. The input only carries a reference: each element
// constructs its datum directly from the original category.
template<class V>
struct __bulk_input {
    V&& __value;
};

template<class T>
struct __bulk_element {
    T __value;

    template<class V>
    explicit __bulk_element(__bulk_input<V> __input)
        noexcept(std::is_nothrow_constructible_v<T, V>)
        : __value(static_cast<V&&>(__input.__value)) {}
};

template<class... Vs>
using __bulk_tuple = std::tuple<__bulk_element<Vs>...>;

template<class V>
concept __bulk_capturable = requires { sizeof(std::decay_t<V>); } &&
    std::is_constructible_v<std::decay_t<V>, V>;

template<class Call, class... Vs>
struct __bulk_value_result {
    static constexpr bool __usable = false;
};

template<class Call, class... Vs>
    requires (__bulk_capturable<Vs> && ...) && Call::template __usable<std::decay_t<Vs>...>
struct __bulk_value_result<Call, Vs...> {
    static constexpr bool __usable = true;
    using __storage = __bulk_tuple<std::decay_t<Vs>...>;
    using __signatures = completion_signatures<set_value_t(std::decay_t<Vs>...),
        set_error_t(std::exception_ptr), set_stopped_t()>;
};

template<class Call, class... Vs>
struct __bulk_result<Call, set_value_t(Vs...)> : __bulk_value_result<Call, Vs...> {};

template<class Call, class CS>
struct __bulk_results {};

template<class Call, class... Sigs>
    requires (__bulk_result<Call, Sigs>::__usable && ...)
struct __bulk_results<Call, completion_signatures<Sigs...>> {
    using __alternatives = __forge_meta::list_push_unique_all_t<__forge_meta::type_list<std::monostate>,
        typename __bulk_result<Call, Sigs>::__storage...>;
    using __storage = __forge_meta::list_to_variant_t<std::variant, __alternatives>;
    using __signatures = __forge_meta::__concat_unique_cs_t<
        typename __bulk_result<Call, Sigs>::__signatures...>;
    static constexpr bool __has_values =
        (!std::same_as<typename __bulk_result<Call, Sigs>::__storage, std::monostate> || ...);
};

template<class R>
struct __bulk_receiver_state {
    R __outer;
    __forge_env_detail::__receiver_env<R> __env;

    explicit __bulk_receiver_state(R&& __rcvr) noexcept
        : __outer(std::move(__rcvr)), __env(__outer) {}
};

template<class R, class Tag, class Data, class Results, class Backend, bool = Results::__has_values>
struct __bulk_state : __bulk_receiver_state<R> {
    __bulk_state(R&& __rcvr, Data&&, const std::shared_ptr<Backend>&) noexcept
        : __bulk_receiver_state<R>(std::move(__rcvr)) {}
};

template<class R, class Tag, class Data, class Results, class Backend>
struct __bulk_state<R, Tag, Data, Results, Backend, true>
    : __bulk_receiver_state<R>, parallel_scheduler_replacement::bulk_item_receiver_proxy {
    using __shape_type = typename Data::__shape_type;
    using __token_type = std::stop_token_of_t<env_of_t<R>>;
    static constexpr bool __translate = !std::unstoppable_token<__token_type> &&
        !std::same_as<__token_type, std::inplace_stop_token>;
    static constexpr bool __chunked = std::same_as<Tag, bulk_chunked_t>;
    static constexpr bool __parallel = __parallel_bulk_policy<typename Data::__policy_type>;

    std::shared_ptr<Backend> __backend_;
    [[no_unique_address]] Data __data_;
    typename Results::__storage __values_;
    [[no_unique_address]] std::conditional_t<__translate, __translated_stop<__token_type>,
        __no_translation> __stop_;
    std::inplace_stop_token __token_;
    alignas(std::max_align_t) std::byte __slot_[64];
    std::atomic_flag __caught_{};
    std::exception_ptr __error_;
    void (*__work_)(__bulk_state&, std::size_t, std::size_t) = nullptr;
    void (*__deliver_)(__bulk_state&) noexcept = nullptr;

    __bulk_state(R&& __rcvr, Data&& __data, const std::shared_ptr<Backend>& __owner)
        : __bulk_receiver_state<R>(std::move(__rcvr)),
          __backend_(__owner), __data_(std::move(__data)), __stop_(*__backend_) {}

    bool __query_env(std::inplace_stop_token& __token) const noexcept override {
        __token = __token_;
        return true;
    }

    std::size_t __submission_count() {
        auto& __shape = __data_.__shape;
        if (__shape < __shape_type{}) __shape = __shape_type{};
        if constexpr (__parallel) {
            if constexpr (std::numeric_limits<__shape_type>::digits >
                          std::numeric_limits<std::size_t>::digits) {
                if (__shape > static_cast<__shape_type>((std::numeric_limits<std::size_t>::max)()))
                    throw std::range_error("bulk shape exceeds size_t");
            }
            return static_cast<std::size_t>(__shape);
        } else {
            return 1;
        }
    }

    template<class Tuple>
    static void __work(__bulk_state& __state, std::size_t __begin, std::size_t __end) {
        auto& __data = __state.__data_;
        using __call = __bulk_call<__chunked, __parallel, __shape_type, typename Data::__fn_type>;
        __work_values(__call{__data.__shape, __data.__fn, __begin, __end},
                      std::get<Tuple>(__state.__values_),
                      std::make_index_sequence<std::tuple_size_v<Tuple>>{});
    }

    template<class Call, class Tuple, std::size_t... Is>
    static void __work_values(const Call& __call, Tuple& __values, std::index_sequence<Is...>) {
        __call(std::get<Is>(__values).__value...);
    }

    template<class... Vs>
    static void __deliver(__bulk_state& __state) noexcept {
        auto& __values = std::get<__bulk_tuple<Vs...>>(__state.__values_);
        __deliver_values(__state.__outer, __values, std::index_sequence_for<Vs...>{});
    }

    template<class Tuple, std::size_t... Is>
    static void __deliver_values(R& __outer, Tuple& __values, std::index_sequence<Is...>) noexcept {
        std::execution::set_value(std::move(__outer), std::get<Is>(std::move(__values)).__value...);
    }

    template<class... Vs>
    void __submit(Vs&&... __values) noexcept {
        using __tuple = __bulk_tuple<std::decay_t<Vs>...>;
        std::size_t __count;
        try {
            __count = __submission_count();
            __values_.template emplace<__tuple>(__bulk_input<Vs>{static_cast<Vs&&>(__values)}...);
        } catch (...) {
            std::execution::set_error(std::move(this->__outer), std::current_exception());
            return;
        }
        __work_ = &__work<__tuple>;
        __deliver_ = &__deliver<std::decay_t<Vs>...>;
        if constexpr (__translate) {
            __token_ = __stop_.__prepare(std::get_stop_token(this->__env.__get()));
        } else if constexpr (std::same_as<__token_type, std::inplace_stop_token>) {
            __token_ = std::get_stop_token(this->__env.__get());
        }
        // The terminal may destroy this state, including its backend owner.
        auto __backend_pin = __backend_;
        if constexpr (__chunked) __backend_pin->schedule_bulk_chunked(__count, *this, __slot_);
        else __backend_pin->schedule_bulk_unchunked(__count, *this, __slot_);
    }

    void execute(std::size_t __begin, std::size_t __end) noexcept override {
        try {
            __work_(*this, __begin, __end);
        } catch (...) {
            // The backend joins all execute calls before entering a terminal.
            if (!__caught_.test_and_set(std::memory_order_relaxed)) __error_ = std::current_exception();
        }
    }

    void set_value() noexcept override {
        if (__error_) {
            set_error(std::move(__error_));
        } else {
            if constexpr (__translate) __stop_.__finish();
            __deliver_(*this);
        }
    }

    void set_stopped() noexcept override {
        if (__error_) {
            set_error(std::move(__error_));
        } else {
            if constexpr (__translate) __stop_.__finish();
            std::execution::set_stopped(std::move(this->__outer));
        }
    }

    void set_error(std::exception_ptr __error) noexcept override {
        if constexpr (__translate) __stop_.__finish();
        std::execution::set_error(std::move(this->__outer), std::move(__error));
    }
};

// State has no dependency on the child operation or on its connect expression.
template<class R, class State>
struct __task_bulk_child_receiver {
    using receiver_concept = receiver_tag;
    State* __state;

    auto get_env() const noexcept -> __forge_env_detail::__fwd_env_view<env_of_t<R>> {
        return __state->__env.__view();
    }

    template<class... Vs>
    void set_value(Vs&&... __values) && noexcept {
        __state->__submit(static_cast<Vs&&>(__values)...);
    }
    template<class E>
    void set_error(E&& __error) && noexcept {
        std::execution::set_error(std::move(__state->__outer), static_cast<E&&>(__error));
    }
    void set_stopped() && noexcept {
        std::execution::set_stopped(std::move(__state->__outer));
    }
};

template<class Child, class State, class ChildReceiver>
struct __task_bulk_operation : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    State __state;
    connect_result_t<Child, ChildReceiver> __child;

    template<class R, class Data, class Backend>
    __task_bulk_operation(Child&& __sndr, R&& __rcvr, Data&& __data,
                          const std::shared_ptr<Backend>& __owner)
        : __state(std::move(__rcvr), std::move(__data), __owner),
          __child(std::execution::connect(std::move(__sndr), ChildReceiver{std::addressof(__state)})) {}

    void start() & noexcept { std::execution::start(__child); }
};

template<class Bulk, class Backend>
struct __task_bulk_sender {
    using sender_concept = sender_tag;
    using __tag = tag_of_t<Bulk>;
    using __child = typename Bulk::source_t;
    using __data = std::remove_cvref_t<decltype(std::declval<Bulk>().template get<1>())>;
    using __shape = typename __data::__shape_type;
    using __call = __bulk_call<std::same_as<__tag, bulk_chunked_t>,
        __parallel_bulk_policy<typename __data::__policy_type>, __shape, typename __data::__fn_type>;

    Bulk __product;
    std::shared_ptr<Backend> __owner;

    template<class Env>
    using __results = __bulk_results<__call,
        completion_signatures_of_t<__child, __forge_env_detail::__fwd_env_view<Env>>>;

    template<class Env>
    constexpr auto get_completion_signatures(Env&&) const noexcept
        -> typename __results<Env>::__signatures { return {}; }

    template<class R>
    using __state = __bulk_state<R, __tag, __data, __results<env_of_t<R>>, Backend>;
    template<class R>
    using __child_receiver = __task_bulk_child_receiver<R, __state<R>>;

    template<receiver R>
        requires __forge_receiver_of<R, typename __results<env_of_t<R>>::__signatures> &&
                 requires { typename connect_result_t<__child, __child_receiver<R>>; }
    auto connect(R __rcvr) && {
        return __task_bulk_operation<__child, __state<R>, __child_receiver<R>>{
            std::move(__product).template get<2>(), std::move(__rcvr),
            std::move(__product).template get<1>(), __owner};
    }

    template<receiver R>
        requires std::copy_constructible<Bulk> &&
                 __forge_receiver_of<R, typename __results<env_of_t<R>>::__signatures> &&
                 requires { typename connect_result_t<__child, __child_receiver<R>>; }
    auto connect(R __rcvr) const& {
        return __task_bulk_sender(*this).connect(std::move(__rcvr));
    }
};

} // namespace std::execution::__forge_task_scheduler
