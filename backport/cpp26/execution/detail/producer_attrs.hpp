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

#include "completion_sites.hpp"
#include "value_result.hpp"

#include <memory>
#include <tuple>

namespace std::execution::__forge_producer {

template<class Tag, class CS>
consteval bool __present(CS) {
    return __forge_sites::__has<Tag, CS>::value;
}

template<class Tag, class Attrs, class... Env>
concept __can_copy = requires {
    typename std::enable_if_t<!std::is_void_v<typename decltype(
        __forge_sites::__leaf<Attrs, Env...>::scheduler_type(
            __forge_meta::type_list<Tag>{}))::type>>;
};

template<class Tag, class S, class... Envs>
concept __sends = __forge_env_detail::__completion_tag<Tag> &&
    (__forge_sites::__possible<Tag, S, Envs...>());

// Library site maps can answer a stopped query without instantiating a
// value callback. Other sources still have to provide their signatures.
template<class S, class... Envs>
concept __structural = requires {
    std::remove_cvref_t<env_of_t<S>>::template __possible<set_stopped_t, Envs...>();
};

template<class S, class... Envs>
concept __source_available = __structural<S, Envs...> || sender_in<S, Envs...>;

template<class Env>
using __inline_domain_t = decltype(std::execution::get_domain(std::declval<Env>()));

// A prvalue attribute is owned directly, even if immovable. Only the
// completion queries need a new answer. In particular an explicitly
// customized void domain still participates in transform_sender.
template<class Query, class S, class... Args>
concept __ordinary = !__forge_sites::__channel_query<std::remove_cvref_t<Query>> &&
    __forge_env_detail::__raw_queryable<Query, env_of_t<S>, Args...>;

// Association may be denied, including for a subsequent copy. A denial
// completes stopped in start(), irrespective of the wrapped sender's site.
template<class S>
struct __associate_attrs {
    __forge_env_detail::__attrs_operand<env_of_t<S>> __child;
    explicit __associate_attrs(const S& s) noexcept : __child(s) {}

    template<class Tag, class... Envs>
    static consteval bool __possible() {
        if constexpr (std::same_as<Tag, set_stopped_t>) {
            return __source_available<S, Envs...>;
        } else {
            return __sends<Tag, S, Envs...>;
        }
    }

    template<class Query, class... Args>
        requires __ordinary<Query, S, Args...>
    decltype(auto) query(Query&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, env_of_t<S>, Args...>) {
        return __child.__call(static_cast<Query&&>(q), static_cast<Args&&>(args)...);
    }

    template<class Tag, class... Envs>
        requires (!std::same_as<Tag, set_stopped_t>) &&
                 __sends<Tag, S, Envs...> &&
                 requires { typename __forge_domain::__compl_domain_t<Tag, S, Envs...>; }
    auto query(get_completion_domain_t<Tag>, Envs&&...) const noexcept {
        return __forge_domain::__compl_domain_t<Tag, S, Envs...>{};
    }

    template<class Tag, class... Envs>
        requires (!std::same_as<Tag, set_stopped_t>) &&
                 __sends<Tag, S, Envs...> &&
                 __can_copy<Tag, env_of_t<S>, Envs...>
    auto query(get_completion_scheduler_t<Tag>, Envs&&... envs) const noexcept {
        return std::execution::get_completion_scheduler<Tag>(
            __child.__env, static_cast<Envs&&>(envs)...);
    }

    template<class Env>
        requires __source_available<S, Env>
    auto query(get_completion_domain_t<set_stopped_t>, Env&&) const noexcept {
        if constexpr (__sends<set_stopped_t, S, Env>) {
            return __forge_domain::__common_domain_t<
                __forge_domain::__compl_domain_t<set_stopped_t, S, Env>, __inline_domain_t<Env>>{};
        } else {
            return __inline_domain_t<Env>{};
        }
    }

    template<class Env>
        requires __source_available<S, Env> && (!__sends<set_stopped_t, S, Env>) &&
                 requires(Env&& e) {
                     { auto(std::execution::get_scheduler(static_cast<Env&&>(e))) } noexcept;
                 }
    auto query(get_completion_scheduler_t<set_stopped_t>, Env&& e) const noexcept {
        return std::execution::get_scheduler(static_cast<Env&&>(e));
    }
};

// The schedule operation is built at join.connect but may be started by
// an arbitrary thread releasing the last association. Preserve receiver
// properties (including its stop token) without attributing the submitter's
// scheduler or domain to the original join caller.
template<class Env>
struct __release_env {
    const std::remove_reference_t<Env>* __base;

    auto query(get_domain_t) const noexcept -> indeterminate_domain<> { return {}; }

    template<class Q, class... Args>
        requires (!std::same_as<std::remove_cvref_t<Q>, get_scheduler_t> &&
                  !std::same_as<std::remove_cvref_t<Q>, get_domain_t>) &&
                 __forge_env_detail::__raw_queryable<Q, Env, Args...>
    decltype(auto) query(Q&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Q, Env, Args...>) {
        return __base->query(static_cast<Q&&>(q), static_cast<Args&&>(args)...);
    }
};

template<template<class> class Scheduled>
struct __join_attrs {
    template<class Tag, class Env>
        requires __sends<Tag, Scheduled<Env>, Env>
    auto query(get_completion_domain_t<Tag>, Env&&) const noexcept {
        using D = __forge_domain::__compl_domain_t<Tag, Scheduled<Env>, __release_env<Env>>;
        if constexpr (std::same_as<Tag, set_value_t>) {
            return __forge_domain::__common_domain_t<__inline_domain_t<Env>, D>{};
        } else {
            return D{};
        }
    }

    // Never schedule just to ask an attribute. Check for direct evidence
    // on both objects before using the start scheduler's query. The public
    // scheduler-as-self fallback alone does not identify a delivery site.
    template<class Tag, class Env>
    static consteval bool __located() {
        using query_t = get_completion_scheduler_t<Tag>;
        using attrs = std::remove_cvref_t<env_of_t<Scheduled<Env>>>;
        using sch = std::remove_cvref_t<decltype(
            std::execution::get_start_scheduler(std::declval<Env>()))>;
        using submit = __release_env<Env>;
        using namespace __forge_env_detail;
        if constexpr (__try_queryable<query_t, const attrs&, Env> &&
                      __try_queryable<query_t, const attrs&, submit> &&
                      __try_queryable<query_t, const sch&, submit> &&
                      __can_copy<Tag, attrs, Env> && __can_copy<Tag, attrs, submit> &&
                      __can_copy<Tag, sch, submit>) {
            using result = std::decay_t<std::invoke_result_t<query_t, const sch&, submit>>;
            return std::same_as<result, std::decay_t<std::invoke_result_t<query_t, const attrs&, Env>>> &&
                   std::same_as<result, std::decay_t<std::invoke_result_t<query_t, const attrs&, submit>>> &&
                   __forge_sites::__leaf<sch, submit>::template __stable<result, Env>();
        } else {
            return false;
        }
    }

    template<class Tag, class Env>
        requires (!std::same_as<Tag, set_value_t>) && __sends<Tag, Scheduled<Env>, Env> &&
                 (__located<Tag, Env>())
    auto query(get_completion_scheduler_t<Tag>, Env&& e) const noexcept {
        const auto& start = std::execution::get_start_scheduler(static_cast<Env&&>(e));
        return std::execution::get_completion_scheduler<Tag>(
            start, __release_env<Env>{std::addressof(e)});
    }
};

// S is wrapped with a scope token. Compute the actual child environment,
// including its downstream token if applicable, without moving from the
// caller's environment. Copy the result out of the temporary overlay.
template<class S, template<class> class Child>
struct __stop_attrs {
    __forge_env_detail::__attrs_operand<env_of_t<S>> __child;
    std::inplace_stop_token __scope;

    __stop_attrs(const S& s, std::inplace_stop_token scope) noexcept
        : __child(s), __scope(scope) {}

    template<class Tag, class... Envs>
    static consteval bool __possible() {
        return __sends<Tag, S&&, Child<Envs>...>;
    }

    template<class Query, class... Args>
        requires __ordinary<Query, S, Args...>
    decltype(auto) query(Query&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, env_of_t<S>, Args...>) {
        return __child.__call(static_cast<Query&&>(q), static_cast<Args&&>(args)...);
    }

    template<class Tag, class... Envs>
        requires __sends<Tag, S&&, Child<Envs>...> &&
                 requires { typename __forge_domain::__compl_domain_t<Tag, S&&, Child<Envs>...>; }
    auto query(get_completion_domain_t<Tag>, Envs&&...) const noexcept {
        return __forge_domain::__compl_domain_t<Tag, S&&, Child<Envs>...>{};
    }

    template<class Tag>
        requires __sends<Tag, S&&> && __can_copy<Tag, env_of_t<S>>
    auto query(get_completion_scheduler_t<Tag>) const noexcept {
        return std::execution::get_completion_scheduler<Tag>(__child.__env);
    }

    template<class Tag, class Env>
        requires __sends<Tag, S&&, Child<Env>> &&
                 std::is_nothrow_constructible_v<Env, Env&> &&
                 __can_copy<Tag, env_of_t<S>, Child<Env>>
    auto query(get_completion_scheduler_t<Tag>, Env&& e) const noexcept {
        if constexpr (std::unstoppable_token<std::stop_token_of_t<Env>>) {
            return std::execution::get_completion_scheduler<Tag>(
                __child.__env, Child<Env>{e, __scope});
        } else {
            return std::execution::get_completion_scheduler<Tag>(
                __child.__env, Child<Env>{e, {__scope, std::get_stop_token(e)}});
        }
    }
};

// Keep the source list flat up to each producer boundary. common_type is
// not associative and two children with the same domain can use distinct
// scheduler instances.
template<class... Ds>
struct __sites {
    using type = __forge_domain::__common_domain_t<Ds...>;
};
template<class... Ds, class... Es>
consteval auto operator+(__sites<Ds...>, __sites<Es...>) {
    return __sites<Ds..., Es...>{};
}

template<bool Include, class Tag, class S, class Env>
consteval auto __site() {
    if constexpr (Include) {
        return __sites<__forge_domain::__compl_domain_t<Tag, S, Env>>{};
    } else {
        return __sites<>{};
    }
}

template<class Env>
consteval auto __stop_callback() {
    if constexpr (std::unstoppable_token<std::stop_token_of_t<Env>>) {
        return __sites<>{};
    } else {
        return __sites<indeterminate_domain<>>{};
    }
}

template<class Sig>
inline constexpr bool __storing_value_throws = false;

template<class... Vs>
inline constexpr bool __storing_value_throws<set_value_t(Vs...)> =
    !std::is_nothrow_constructible_v<std::tuple<std::decay_t<Vs>...>, Vs...>;

template<bool MoveAgain = false, class... Sigs>
consteval bool __value_throws(completion_signatures<Sigs...>) {
    return ([]<class Tag, class... Vs>(Tag (*)(Vs...)) {
        if constexpr (std::same_as<Tag, set_value_t>) {
            return __storing_value_throws<Tag(Vs...)> ||
                   (MoveAgain && !(std::is_nothrow_move_constructible_v<std::decay_t<Vs>> && ...));
        } else {
            return false;
        }
    }(static_cast<Sigs*>(nullptr)) || ...);
}

// A ready future delivers in consumer.start(). A pending consumer can be
// called from the submitted producer or a stop callback. The producer's
// submission overlay is part of its type, never the consumer environment.
template<class State>
struct __future_attrs {
    // A local refusal or callback can add stopped and error, never value.
    template<class Tag, class...>
    static consteval bool __possible() {
        if constexpr (std::same_as<Tag, set_value_t>) {
            return __sends<Tag, typename State::started_sender_t, __empty_env>;
        } else {
            return __present<Tag>(typename State::output_cs_t{});
        }
    }

    template<class Tag, class Env>
        requires __forge_env_detail::__completion_tag<Tag> && (__possible<Tag>())
    auto query(get_completion_domain_t<Tag>, Env&&) const noexcept {
        using S = typename State::started_sender_t;
        using CS = typename State::upstream_cs_t;
        constexpr bool store_error = std::same_as<Tag, set_error_t> &&
            __sends<set_value_t, S, __empty_env> && __value_throws<true>(CS{});
        constexpr auto sites = __sites<__inline_domain_t<Env>>{} +
            __site<__sends<Tag, S, __empty_env>, Tag, S, __empty_env>() +
            __site<store_error, set_value_t, S, __empty_env>();
        if constexpr (std::same_as<Tag, set_stopped_t>) {
            return typename decltype(sites + __stop_callback<Env>())::type{};
        } else {
            return typename decltype(sites)::type{};
        }
    }
};

template<class Tag, class S, class Env>
consteval bool __causes() {
    if constexpr (std::same_as<Tag, set_error_t> && __sends<set_value_t, S, Env>) {
        return __sends<Tag, S, Env> || __value_throws(completion_signatures_of_t<S, Env>{});
    } else {
        return __sends<Tag, S, Env>;
    }
}

template<template<class> class Child, class... Ss>
struct __all_domains {
    template<class Tag, class S, class Env>
    static consteval bool __valid_child() {
        if constexpr (!std::same_as<Tag, set_error_t> && __structural<S, Env>) {
            return true;
        } else if constexpr (sender_in<S, Env>) {
            return __forge_meta::__value_count<completion_signatures_of_t<S, Env>> < 2;
        } else {
            return false;
        }
    }

    template<class Tag, class Env>
    static consteval bool __reaches() {
        if constexpr (!__forge_env_detail::__completion_tag<Tag> ||
                      !(__valid_child<Tag, Ss&&, Child<Env>>() && ...)) {
            return false;
        } else if constexpr (std::same_as<Tag, set_value_t>) {
            return (__sends<Tag, Ss&&, Child<Env>> && ...);
        } else if constexpr (std::same_as<Tag, set_stopped_t>) {
            return (__sends<Tag, Ss&&, Child<Env>> || ...) &&
                ((__sends<set_value_t, Ss&&, Child<Env>> || __sends<Tag, Ss&&, Child<Env>>) && ...);
        } else {
            return (__causes<Tag, Ss&&, Child<Env>>() || ...);
        }
    }

    // The last completion credit need not be released by the child that
    // selected the result. Only error needs to inspect value storage.
    template<class Tag, class Env, class S>
    static consteval auto __last() {
        using R = Child<Env>;
        if constexpr (std::same_as<Tag, set_value_t>) {
            return __site<true, set_value_t, S&&, R>();
        } else {
            constexpr int causes = (0 + ... + int(__causes<Tag, Ss&&, R>()));
            constexpr bool other = causes > int(__causes<Tag, S&&, R>());
            if constexpr (std::same_as<Tag, set_stopped_t>) {
                return __site<other && __sends<set_value_t, S&&, R>, set_value_t, S&&, R>() +
                       __site<__sends<set_stopped_t, S&&, R>, set_stopped_t, S&&, R>();
            } else {
                constexpr bool value = __sends<set_value_t, S&&, R> &&
                    (other || __value_throws(completion_signatures_of_t<S&&, R>{}));
                return __site<value, set_value_t, S&&, R>() +
                       __site<__sends<set_error_t, S&&, R>, set_error_t, S&&, R>() +
                       __site<other && __sends<set_stopped_t, S&&, R>, set_stopped_t, S&&, R>();
            }
        }
    }

    template<class Tag, class Env>
        requires (__reaches<Tag, Env>())
    auto query(get_completion_domain_t<Tag>, Env&&) const noexcept {
        using sites = decltype((__last<Tag, Env, Ss>() + ... + __stop_callback<Env>()));
        return typename sites::type{};
    }
};

template<template<class> class Child, class... Ss>
struct __all_attrs : __all_domains<Child, Ss...> {
    template<class Tag, class Env>
    static consteval bool __possible() {
        return __all_domains<Child, Ss...>::template __reaches<Tag, Env>();
    }

    explicit __all_attrs(const std::tuple<Ss...>&) noexcept {}
};

// The operation's private stop source does not exist when get_env is
// queried. A scheduler that inspects its token cannot be reconstructed.
// Check both the first query and the resolver's value hop, looking through
// the single-input maps used by when_all_with_variant.
template<class Attrs, class... Envs, class Tag>
consteval bool __fixed_scheduler(__forge_sites::__leaf<Attrs, Envs...>,
                                 __forge_meta::type_list<Tag>) {
    using namespace __forge_env_detail;
    using query = get_completion_scheduler_t<Tag>;
    if constexpr (__queryable<query, const Attrs&, Envs...> || !__queryable<query, const Attrs&>) {
        return false;
    } else {
        using first = decltype(__try_query<std::execution::get_completion_scheduler<Tag>>(
            std::declval<const Attrs&>()));
        using value = get_completion_scheduler_t<set_value_t>;
        if constexpr (__queryable<value, first&, Envs...> ||
                      __queryable<value, std::decay_t<first>&, Envs...>) {
            return false;
        } else if constexpr (__queryable<value, first&>) {
            using next = decltype(__try_query<std::execution::get_completion_scheduler<set_value_t>>(
                std::declval<first&>()));
            return std::same_as<std::decay_t<first>, std::decay_t<next>>;
        } else {
            return true;
        }
    }
}

template<class Tag, class Attrs, class Env>
consteval bool __without_token() {
    if constexpr (__forge_sites::__mapped<Attrs>) {
        // Inspect the same site as the scheduler query. Several channels
        // can reach a single stored destination after recovery.
        return __fixed_scheduler(typename Attrs::template __bottom_t<Env>{},
                                 typename Attrs::template __site_t<Tag, Env>{});
    } else {
        return __fixed_scheduler(__forge_sites::__leaf<Attrs, Env>{}, __forge_meta::type_list<Tag>{});
    }
}

// Only a single child with no external stop callback has a unique
// last-releaser. Do not compare or guess scheduler identities by type.
template<template<class> class Child, class S>
struct __all_attrs<Child, S> {
    __forge_env_detail::__attrs_operand<env_of_t<S>> __child;

    template<class Tag, class Env>
    static consteval bool __possible() {
        return __all_domains<Child, S>::template __reaches<Tag, Env>();
    }

    explicit __all_attrs(const std::tuple<S>& sndrs) noexcept : __child(std::get<0>(sndrs)) {}

    template<class Query, class... Args>
        requires __ordinary<Query, S, Args...> && __forge_env_detail::__qualified_fwd_env_query<Query>
    decltype(auto) query(Query&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, env_of_t<S>, Args...>) {
        return __child.__call(static_cast<Query&&>(q), static_cast<Args&&>(args)...);
    }

    template<class Tag, class Env>
        requires (__all_domains<Child, S>::template __reaches<Tag, Env>())
    auto query(get_completion_domain_t<Tag> q, Env&& e) const noexcept {
        return __all_domains<Child, S>{}.query(q, static_cast<Env&&>(e));
    }

    template<class Tag, class Env>
    static consteval auto __source() {
        if constexpr (std::same_as<Tag, set_error_t> && __sends<set_value_t, S&&, Child<Env>>) {
            using CS = completion_signatures_of_t<S&&, Child<Env>>;
            if constexpr (__value_throws(CS{})) {
                return std::type_identity<std::conditional_t<
                    __sends<Tag, S&&, Child<Env>>, void, set_value_t>>{};
            } else {
                return std::type_identity<Tag>{};
            }
        } else {
            return std::type_identity<Tag>{};
        }
    }

    template<class Tag, class Env>
    using __source_t = typename decltype(__source<Tag, Env>())::type;

    template<class Tag, class Env>
        requires (__all_domains<Child, S>::template __reaches<Tag, Env>()) &&
                 std::unstoppable_token<std::stop_token_of_t<Env>> &&
                 (!std::is_void_v<__source_t<Tag, Env>>) &&
                 __can_copy<__source_t<Tag, Env>, env_of_t<S>, Child<Env>> &&
                 (__without_token<__source_t<Tag, Env>, std::remove_cvref_t<env_of_t<S>>, Child<Env>>()) &&
                 requires(const __all_attrs& a, Env&& e) {
                     std::execution::get_completion_scheduler<__source_t<Tag, Env>>(
                         a.__child.__env, Child<Env>{std::addressof(e), {}});
                 }
    auto query(get_completion_scheduler_t<Tag>, Env&& e) const noexcept {
        return std::execution::get_completion_scheduler<__source_t<Tag, Env>>(
            std::as_const(__child.__env), Child<Env>{std::addressof(e), {}});
    }
};

} // namespace std::execution::__forge_producer

namespace std::execution::__forge_env_detail {

// Do not let TRY-QUERY reintroduce a unary child answer when the actual
// wrapped environment rules it out.
template<class S, class Tag, class Env>
    requires __completion_tag<Tag>
struct __completion_query_allowed<__forge_producer::__associate_attrs<S>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_domain_t<Tag>,
          __forge_producer::__associate_attrs<S>, Env>> {};

template<class S, class Tag, class Env>
struct __completion_scheduler_allowed<__forge_producer::__associate_attrs<S>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_scheduler_t<Tag>,
          __forge_producer::__associate_attrs<S>, Env>> {};

template<class S, template<class> class C, class Tag, class Env>
    requires __completion_tag<Tag>
struct __completion_query_allowed<__forge_producer::__stop_attrs<S, C>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_domain_t<Tag>,
          __forge_producer::__stop_attrs<S, C>, Env>> {};

template<class S, template<class> class C, class Tag, class Env>
struct __completion_scheduler_allowed<__forge_producer::__stop_attrs<S, C>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_scheduler_t<Tag>,
          __forge_producer::__stop_attrs<S, C>, Env>> {};

} // namespace std::execution::__forge_env_detail
