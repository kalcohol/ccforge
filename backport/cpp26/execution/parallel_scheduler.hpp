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

#include <exception>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

#include "detail/scheduler_bulk.hpp"

namespace std::execution {

namespace __forge_parallel_scheduler {

using __backend = parallel_scheduler_replacement::parallel_scheduler_backend;
using __signatures = completion_signatures<set_value_t(), set_error_t(std::exception_ptr), set_stopped_t()>;

template<class R>
struct __schedule_operation {
    using operation_state_concept = operation_state_tag;
    __forge_parsched_detail::__backend_operation<__forge_parsched_detail::__receiver_proxy<R>> __operation;

    __schedule_operation(const std::shared_ptr<__backend>& __owner, R&& __rcvr)
        : __operation(__owner, std::move(__rcvr)) {}

    void start() & noexcept { __operation.__start(); }
};

template<class S, class Tag>
concept __sender_for = sender<S> && requires { typename tag_of_t<S>; } &&
    std::same_as<tag_of_t<S>, Tag>;

template<class S>
using __child = std::remove_cvref_t<decltype(std::declval<S>().template get<2>())>;

template<class S>
using __data = std::remove_cvref_t<decltype(std::declval<S>().template get<1>())>;

template<class S>
concept __bulk_parts = requires {
    typename __child<S>;
    typename __data<S>::__shape_type;
    typename __data<S>::__policy_type;
    typename __data<S>::__fn_type;
};

template<class S, class Env>
using __child_signatures =
    completion_signatures_of_t<__child<S>, __forge_env_detail::__fwd_env_view<Env>>;

template<class Sig>
inline constexpr bool __is_value = false;

template<class... Vs>
inline constexpr bool __is_value<set_value_t(Vs...)> = true;

template<class... Sigs>
constexpr bool __has_values(completion_signatures<Sigs...>) noexcept {
    return (__is_value<Sigs> || ...);
}

template<class R>
struct __read_stop {
    const __forge_env_detail::__receiver_env<R>& __env;
    auto operator()() const noexcept { return std::get_stop_token(__env.__get()); }
};

template<class R>
class __bulk_stop {
    [[no_unique_address]] __forge_parsched_detail::__proxy_stop_query<
        __read_stop<R>, __forge_parsched_detail::__no_proxy_stop_observer> __stop_{__forge_parsched_detail::__no_proxy_stop_observer{}};

public:
    explicit __bulk_stop(const __backend&) {}
    void __prepare(const __forge_env_detail::__receiver_env<R>&) noexcept {}
    bool __query(const __forge_env_detail::__receiver_env<R>& __env,
                 std::inplace_stop_token& __token) const noexcept {
        return __stop_.__query_env({__env}, __token);
    }
    void __finish() noexcept { __stop_.__finish(); }
};

struct __bulk_stop_policy {
    template<class R, class>
    using __type = __bulk_stop<R>;
};

template<class Product, class Tag, bool HasBackend>
class __bulk_sender {
    using __parts = __data<Product>;
    using __call = __forge_scheduler_bulk::__bulk_call<std::same_as<Tag, bulk_chunked_t>,
        __forge_scheduler_bulk::__parallel_bulk_policy<typename __parts::__policy_type>,
        typename __parts::__shape_type, typename __parts::__fn_type>;

    std::optional<Product> __product_;
    std::exception_ptr __formation_error_;
    std::shared_ptr<__backend> __owner_;

    // A sender formed for a terminal-only child without a backend must not
    // later advertise a value path when explicitly used in a different env.
    template<class Env>
        requires (HasBackend || !__has_values(__child_signatures<Product, Env>{}))
    using __results = __forge_scheduler_bulk::__bulk_results<__call, __child_signatures<Product, Env>>;
    template<class R>
    using __state = __forge_scheduler_bulk::__bulk_state<
        R, Tag, __parts, __results<env_of_t<R>>, __backend, __bulk_stop_policy,
        std::is_nothrow_move_constructible_v<R>>;
    template<class R>
    using __child_receiver = __forge_scheduler_bulk::__bulk_child_receiver<R, __state<R>>;

public:
    using sender_concept = sender_tag;

    template<class S>
    explicit __bulk_sender(S&& __product, std::shared_ptr<__backend> __owner) noexcept
        : __owner_(std::move(__owner)) {
        // The domain transform is unconditionally noexcept. Carry any
        // exception from decay construction to connect, before any start.
        try {
            __product_.emplace(static_cast<S&&>(__product));
        } catch (...) {
            __formation_error_ = std::current_exception();
        }
    }

    template<class Self, class Env = __empty_env>
    static constexpr auto get_completion_signatures() noexcept
        -> typename __results<Env>::__signatures { return {}; }

    template<receiver R>
        requires __forge_receiver_of<R, typename __results<env_of_t<R>>::__signatures> &&
                 requires { typename connect_result_t<__child<Product>, __child_receiver<R>>; }
    auto connect(R __rcvr) && {
        if (__formation_error_) std::rethrow_exception(__formation_error_);
        return __forge_scheduler_bulk::__bulk_operation_state<
            __child<Product>, __state<R>, __child_receiver<R>>{
                std::move(*__product_).template get<2>(), std::move(__rcvr),
                std::move(*__product_).template get<1>(), __owner_};
    }

    template<receiver R>
        requires std::copy_constructible<Product> &&
                 __forge_receiver_of<R, typename __results<env_of_t<R>>::__signatures> &&
                 requires { typename connect_result_t<__child<Product>, __child_receiver<R>>; }
    auto connect(R __rcvr) const& {
        return __bulk_sender(*this).connect(std::move(__rcvr));
    }
};

} // namespace __forge_parallel_scheduler

class parallel_scheduler {
    using __backend = __forge_parallel_scheduler::__backend;
    std::shared_ptr<__backend> __backend_;

    struct __domain : default_domain {
        // Own these overloads without inheriting the default-domain overload:
        // unhandled tags must go through the shared default-transform path.
        template<__forge_parallel_scheduler::__sender_for<bulk_chunked_t> S, __forge_queryable Env>
        static constexpr auto transform_sender(set_value_t, S&& __sndr, const Env& __env) noexcept {
            return __transform<bulk_chunked_t>(static_cast<S&&>(__sndr), __env);
        }

        template<__forge_parallel_scheduler::__sender_for<bulk_unchunked_t> S, __forge_queryable Env>
        static constexpr auto transform_sender(set_value_t, S&& __sndr, const Env& __env) noexcept {
            return __transform<bulk_unchunked_t>(static_cast<S&&>(__sndr), __env);
        }

    private:
        template<class Tag, class S, class Env>
        static constexpr auto __transform(S&& __sndr, const Env& __env) noexcept {
            using namespace __forge_parallel_scheduler;
            using __product = std::decay_t<S>;
            using __sentinel = __forge_scheduler_bulk::__not_a_bulk_sender;
            if constexpr (!__bulk_parts<__product> || !requires {
                __sndr.template get<2>();
                typename __child_signatures<__product, Env>;
            }) {
                return __sentinel{};
            } else if constexpr (!__has_values(__child_signatures<__product, Env>{})) {
                return __bulk_sender<__product, Tag, false>{static_cast<S&&>(__sndr), {}};
            } else {
                auto __scheduler = __forge_scheduler_bulk::__bulk_scheduler<parallel_scheduler>(
                    __sndr.template get<2>(), __env);
                if constexpr (std::same_as<decltype(__scheduler), parallel_scheduler>) {
                    return __bulk_sender<__product, Tag, true>{static_cast<S&&>(__sndr), __scheduler.__backend_};
                } else {
                    return __sentinel{};
                }
            }
        }
    };

    struct __sender;

    explicit parallel_scheduler(std::shared_ptr<__backend> __owner) noexcept
        : __backend_(std::move(__owner)) {}
    friend parallel_scheduler get_parallel_scheduler();

public:
    using scheduler_concept = scheduler_tag;

    parallel_scheduler(const parallel_scheduler&) noexcept = default;
    parallel_scheduler& operator=(const parallel_scheduler&) noexcept = default;

    [[nodiscard]] __sender schedule() const noexcept;

    constexpr forward_progress_guarantee query(get_forward_progress_guarantee_t) const noexcept {
        return forward_progress_guarantee::parallel;
    }

    constexpr __domain query(get_domain_t) const noexcept { return {}; }
    constexpr __domain query(get_completion_domain_t<set_value_t>) const noexcept { return {}; }
    parallel_scheduler query(get_completion_scheduler_t<set_value_t>) const noexcept { return *this; }

    friend bool operator==(const parallel_scheduler&, const parallel_scheduler&) noexcept = default;
};

// The SPI promises backend-agent affinity only for success. Suppress the
// contextual scheduler and domain fallbacks for the other two channels,
// matching the schedule sender's attributes.
namespace __forge_env_detail {
template<class Tag, class... Envs>
    requires (std::same_as<Tag, set_error_t> || std::same_as<Tag, set_stopped_t>)
struct __completion_query_allowed<parallel_scheduler, Tag, Envs...> : std::false_type {};
} // namespace __forge_env_detail

struct parallel_scheduler::__sender {
    using sender_concept = sender_tag;
    parallel_scheduler __scheduler;

    struct __attrs {
        parallel_scheduler __scheduler;

        parallel_scheduler query(get_completion_scheduler_t<set_value_t>) const noexcept {
            return __scheduler;
        }
        constexpr __domain query(get_completion_domain_t<set_value_t>) const noexcept { return {}; }
    };

    __attrs get_env() const noexcept { return {__scheduler}; }

    template<class Self, class Env = __empty_env>
    static constexpr auto get_completion_signatures() noexcept
        -> __forge_parallel_scheduler::__signatures { return {}; }

    template<receiver R>
        requires __forge_receiver_of<R, __forge_parallel_scheduler::__signatures>
    auto connect(R __rcvr) const -> __forge_parallel_scheduler::__schedule_operation<R> {
        return {__scheduler.__backend_, std::move(__rcvr)};
    }
};

inline auto parallel_scheduler::schedule() const noexcept -> __sender { return {*this}; }

inline parallel_scheduler get_parallel_scheduler() {
    auto __backend = parallel_scheduler_replacement::query_parallel_scheduler_backend();
    if (!__backend) std::terminate();
    return parallel_scheduler(std::move(__backend));
}

} // namespace std::execution
