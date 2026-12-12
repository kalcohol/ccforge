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
#include "scheduler_bulk.hpp"

namespace std::execution::__forge_task_scheduler {

using __forge_scheduler_bulk::__bulk_call;
using __forge_scheduler_bulk::__bulk_child_receiver;
using __forge_scheduler_bulk::__bulk_operation_state;
using __forge_scheduler_bulk::__bulk_results;
using __forge_scheduler_bulk::__bulk_state;
using __forge_scheduler_bulk::__not_a_bulk_sender;
using __forge_scheduler_bulk::__parallel_bulk_policy;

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

    template<class Self, class Env = __empty_env>
    static constexpr auto get_completion_signatures() noexcept
        -> completion_signatures<set_value_t()> { return {}; }

    template<receiver R>
    auto connect(R __rcvr) const -> __forge_inline::operation<R> {
        return __forge_inline::operation<R>(std::move(__rcvr));
    }
};

} // namespace std::execution::__forge_task_scheduler

namespace std::execution::__forge_bulk {
template<class Sch>
struct __site_view<__forge_task_scheduler::__bulk_just<Sch>>
    : std::type_identity<__forge_sites::__direct> {};
} // namespace std::execution::__forge_bulk

namespace std::execution::__forge_task_scheduler {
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

template<class S>
inline constexpr bool __task_bulk_product = false;

template<class Tag, class S, class Data>
inline constexpr bool __task_bulk_product<__forge_bulk::__sender<Tag, S, Data>> =
    std::same_as<Tag, bulk_chunked_t> || std::same_as<Tag, bulk_unchunked_t>;

// R-TS14: the serial alias queries the child in FWD-ENV and checks every
// value invocation. A public query on the product could re-enter this transform.
template<class S, class Env, class Product = std::remove_cvref_t<S>>
using __task_bulk_raw_signatures = typename Product::template __cs<
    __forge_detail::__child_category_t<S, typename Product::source_t>, Env>;

template<class S, class Env>
concept __task_bulk_transformable =
    __task_bulk_product<std::remove_cvref_t<S>> && sender<S> && __forge_queryable<Env> &&
    std::constructible_from<std::decay_t<S>, S> &&
    requires { typename __task_bulk_raw_signatures<S, Env>; };

template<class S, class Env>
constexpr auto __task_bulk_scheduler(const S& __child, const Env& __env) noexcept {
    return __forge_scheduler_bulk::__bulk_scheduler(__child, __env);
}

// Retain E2's allocator and eager token preparation. Parallel scheduling
// instead uses the SPI's lazy stop query.
template<class R, class Backend>
class __task_bulk_stop {
    using __token_type = std::stop_token_of_t<env_of_t<R>>;
    static constexpr bool __translate = !std::unstoppable_token<__token_type> &&
        !std::same_as<__token_type, std::inplace_stop_token>;

    [[no_unique_address]] std::conditional_t<__translate, __translated_stop<__token_type>,
        __no_translation> __stop_;
    std::inplace_stop_token __token_;

public:
    explicit __task_bulk_stop(const Backend& __owner) : __stop_(__owner) {}

    void __prepare(const __forge_env_detail::__receiver_env<R>& __env) noexcept {
        if constexpr (__translate) {
            __token_ = __stop_.__prepare(std::get_stop_token(__env.__get()));
        } else if constexpr (std::same_as<__token_type, std::inplace_stop_token>) {
            __token_ = std::get_stop_token(__env.__get());
        }
    }

    bool __query(const __forge_env_detail::__receiver_env<R>&,
                 std::inplace_stop_token& __token) const noexcept {
        __token = __token_;
        return true;
    }

    void __finish() noexcept {
        if constexpr (__translate) __stop_.__finish();
    }
};

struct __task_bulk_stop_policy {
    template<class R, class Backend>
    using __type = __task_bulk_stop<R, Backend>;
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

    template<class Self, class Env = __empty_env>
    static constexpr auto get_completion_signatures() noexcept
        -> typename __results<Env>::__signatures { return {}; }

    template<class R>
    using __state = __bulk_state<R, __tag, __data, __results<env_of_t<R>>, Backend,
        __task_bulk_stop_policy>;
    template<class R>
    using __child_receiver = __bulk_child_receiver<R, __state<R>>;

    template<receiver R>
        requires __forge_receiver_of<R, typename __results<env_of_t<R>>::__signatures> &&
                 requires { typename connect_result_t<__child, __child_receiver<R>>; }
    auto connect(R __rcvr) && {
        return __bulk_operation_state<__child, __state<R>, __child_receiver<R>>{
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
