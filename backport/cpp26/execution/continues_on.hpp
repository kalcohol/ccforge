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

#include "concepts.hpp"
#include "env.hpp"
#include "detail/completion_sites.hpp"
#include "inline_scheduler.hpp"
#include "just.hpp"
#include "run_loop.hpp"
#include "schedule_from.hpp"

#include <cstddef>
#include <exception>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace std::execution {

namespace __forge_continues_on {

template<class Env>
using __fwd_env_t = __forge_env_detail::__fwd_env_view<Env>;

// Each completion alternative owns its decayed datums until the hop completes.
template<class Sig>
struct __result_sig;

template<class Tag, class... As>
struct __result_sig<Tag(As...)> {
    using tuple = std::tuple<Tag, std::decay_t<As>...>;
    using completion = completion_signatures<Tag(std::decay_t<As>...)>;
    static constexpr bool nothrow =
        (std::is_nothrow_constructible_v<std::decay_t<As>, As> && ...);
};

template<class List>
struct __as_variant;

template<class... Ts>
struct __as_variant<__forge_meta::type_list<Ts...>> {
    using type = __forge_meta::list_to_variant_t<std::variant,
        __forge_meta::list_push_unique_all_t<__forge_meta::type_list<>, Ts...>>;
};

template<class CS>
struct __results;

template<class... Sigs>
struct __results<completion_signatures<Sigs...>> {
    static constexpr bool nothrow = (__result_sig<Sigs>::nothrow && ...);
    using exception_completion = std::conditional_t<nothrow,
        completion_signatures<>, completion_signatures<set_error_t(std::exception_ptr)>>;
    using source_completions = __forge_meta::__concat_unique_cs_t<
        typename __result_sig<Sigs>::completion...>;
    using alternatives = __forge_meta::list_push_unique_all_t<
        __forge_meta::type_list<std::monostate>, typename __result_sig<Sigs>::tuple...>;
    using with_exception = std::conditional_t<nothrow, alternatives,
        __forge_meta::list_push_unique_t<alternatives, std::tuple<set_error_t, std::exception_ptr>>>;
    using variant = typename __as_variant<with_exception>::type;
};

template<class Scheduler, class S, class Env, class = void>
struct __completion_sigs {};

template<class Scheduler, class S, class Env>
    requires sender_in<S, __fwd_env_t<Env>> &&
             sender_in<schedule_result_t<Scheduler&>, __fwd_env_t<Env>> &&
             __forge_detail::__decay_copyable_cs<
                 completion_signatures_of_t<S, __fwd_env_t<Env>>>::value
struct __completion_sigs<Scheduler, S, Env, void> {
    using source = __results<completion_signatures_of_t<S, __fwd_env_t<Env>>>;
    using scheduled = completion_signatures_of_t<schedule_result_t<Scheduler&>, __fwd_env_t<Env>>;
    using type = __forge_meta::__concat_unique_cs_t<typename source::source_completions,
        __forge_meta::__non_value_completion_signatures_t<scheduled>, typename source::exception_completion>;
};

template<class... Envs>
struct __first_env { using type = env<>; };

template<class Env, class... Rest>
struct __first_env<Env, Rest...> { using type = Env; };

template<class Scheduler, class S, class R>
struct __op;

template<class Scheduler, class S, class R>
struct __sched_recv {
    using receiver_concept = receiver_tag;
    __op<Scheduler, S, R>* __self;
    R* __outer;
    // The environment that the operation state keeps for this receiver. A
    // direct pointer: get_env must not need the complete operation type.
    const __forge_env_detail::__receiver_env<R>* __env = nullptr;

    void set_value() && noexcept {
        // The receiver can destroy the entire operation during this call.
        // Neither visitor nor caller may inspect the state afterwards.
        std::visit([outer = std::addressof(__self->__outer)](auto& result) noexcept {
            using tuple_t = std::remove_cvref_t<decltype(result)>;
            if constexpr (!std::same_as<tuple_t, std::monostate>) {
                std::apply([outer](auto tag, auto&... args) noexcept {
                    tag(std::move(*outer), std::move(args)...);
                }, result);
            }
        }, __self->__result);
    }
    template<class E>
    void set_error(E&& error) && noexcept {
        std::execution::set_error(std::move(__self->__outer), static_cast<E&&>(error));
    }
    void set_stopped() && noexcept {
        std::execution::set_stopped(std::move(__self->__outer));
    }
    auto get_env() const noexcept -> __fwd_env_t<env_of_t<R>> {
        return __env->__view();
    }
};

template<class Scheduler, class S, class R>
struct __up_recv {
    using receiver_concept = receiver_tag;
    __op<Scheduler, S, R>* __self;
    R* __outer;
    // The environment that the operation state keeps for this receiver. A
    // direct pointer: get_env must not need the complete operation type.
    const __forge_env_detail::__receiver_env<R>* __env = nullptr;

    template<class... As>
    void set_value(As&&... args) && noexcept {
        __self->__save_and_schedule(set_value_t{}, static_cast<As&&>(args)...);
    }
    template<class E>
    void set_error(E&& error) && noexcept {
        __self->__save_and_schedule(set_error_t{}, static_cast<E&&>(error));
    }
    void set_stopped() && noexcept {
        __self->__save_and_schedule(set_stopped_t{});
    }
    auto get_env() const noexcept -> __fwd_env_t<env_of_t<R>> {
        return __env->__view();
    }
};

template<class Scheduler, class S, class R>
concept __connectable = requires {
    typename connect_result_t<S, __up_recv<Scheduler, S, R>>;
    typename connect_result_t<decltype(std::execution::schedule(std::declval<Scheduler&>())),
        __sched_recv<Scheduler, S, R>>;
};

template<class Scheduler, class S, class R>
struct __op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    using __env_t = __fwd_env_t<env_of_t<R>>;
    using __results_t = __results<completion_signatures_of_t<S, __env_t>>;

    using __sched_recv = __forge_continues_on::__sched_recv<Scheduler, S, R>;

    template<class Tag, class... As>
    void __save_and_schedule(Tag tag, As&&... args) noexcept {
        using result_t = std::tuple<Tag, std::decay_t<As>...>;
        constexpr bool nothrow =
            (std::is_nothrow_constructible_v<std::decay_t<As>, As> && ...);
        if constexpr (nothrow) {
            __result.template emplace<result_t>(tag, static_cast<As&&>(args)...);
        } else {
            try {
                __result.template emplace<result_t>(tag, static_cast<As&&>(args)...);
            } catch (...) {
                __result.template emplace<std::tuple<set_error_t, std::exception_ptr>>(
                    set_error_t{}, std::current_exception());
            }
        }
        std::execution::start(__sched_op);
    }

    using __up_recv = __forge_continues_on::__up_recv<Scheduler, S, R>;

    using __sched_op_t = connect_result_t<decltype(
        std::execution::schedule(std::declval<Scheduler&>())), __sched_recv>;
    using __up_op_t = connect_result_t<S, __up_recv>;

    R __outer;
    // Outlives every view of the receivers that this operation creates.
    __forge_env_detail::__receiver_env<R> __env;
    typename __results_t::variant __result;
    // Destroy both operations before their borrowed result and receiver.
    __sched_op_t __sched_op;
    __up_op_t __up_op;

    __op(Scheduler sch, S sndr, R recv)
        : __outer(std::move(recv))
        , __env(__outer)
        , __sched_op(std::execution::connect(std::execution::schedule(sch), __sched_recv{
              this, std::addressof(__outer), std::addressof(__env)}))
        , __up_op(std::execution::connect(std::move(sndr), __up_recv{
              this, std::addressof(__outer), std::addressof(__env)}))
    {}

    void start() & noexcept {
        std::execution::start(__up_op);
    }
};

template<class Query>
inline constexpr bool __completion_query_v = false;

template<class CPO>
inline constexpr bool __completion_query_v<get_completion_scheduler_t<CPO>> = true;

template<class CPO>
inline constexpr bool __completion_query_v<get_completion_domain_t<CPO>> = true;

// Borrow query arguments without copying their state, and expose the same
// forwarding queries as the connected receivers.
template<class Env>
using __query_env_t = __fwd_env_t<Env>;

// Recognize inline factories through the site-preserving adaptors. This
// describes where start() runs, not get_scheduler of an outer environment.
template<class Attrs>
inline constexpr bool __inline_sites = false;
template<>
inline constexpr bool __inline_sites<__forge_inline::env> = true;
template<class Factory>
inline constexpr bool __inline_sites<__forge_sites::__inline_attrs<Factory>> = true;
template<class S, class Policy, class View>
inline constexpr bool __inline_sites<__forge_sites::__attrs<S, Policy, View>> =
    __inline_sites<std::remove_cvref_t<env_of_t<S>>>;

// A single-child adaptor retains its child's ordinary forwarding queries.
// Completion queries belong exclusively to the adaptor's own routing rules.
struct __no_sites {};
template<class ChildEnv, class Routes = __no_sites>
struct __ordinary_attrs {
    __forge_env_detail::__attrs_operand<ChildEnv> __child;

    // Keep both query overloads together. Importing query via using next
    // to another overload with deduced return type fails on MSVC.
    template<class Query, class Env>
        requires __forge_sites::__channel_query<std::remove_cvref_t<Query>> &&
                 requires(const Routes& routes, Query q, Env&& e) {
                     routes.__query(q, static_cast<Env&&>(e));
                 }
    constexpr auto query(Query q, Env&& env) const noexcept {
        return static_cast<const Routes&>(*this).__query(q, static_cast<Env&&>(env));
    }

    template<class Query, class... As>
        requires (!__forge_sites::__channel_query<std::remove_cvref_t<Query>>) &&
                 __forge_env_detail::__qualified_fwd_env_query<Query> &&
                 __forge_env_detail::__raw_queryable<Query, ChildEnv, As...>
    constexpr decltype(auto) query(Query&& q, As&&... as) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, ChildEnv, As...>) {
        return __child.__call(static_cast<Query&&>(q), static_cast<As&&>(as)...);
    }
};

// A transferred result is posted by the child completion, not necessarily
// by the receiver's original agent. Keep the channels separate until we know
// which of them can reach an inline delivery or a refused submission.
template<class Source, class Env>
struct __departures {
    using context = __fwd_env_t<Env>;

    template<class Tag>
    static constexpr bool reaches = __forge_sites::__possible<Tag, Source, context>();

    template<class... Sigs>
    static consteval bool __throwing_value(completion_signatures<Sigs...>) {
        return ((std::same_as<typename __forge_sites::__signature<Sigs>::tag, set_value_t> &&
                 !__result_sig<Sigs>::nothrow) || ...);
    }

    // A throwing save of a value is the only conversion between channels.
    // In particular, inspecting stopped does not require a value callback.
    template<class Tag>
    static consteval bool saves_error() {
        if constexpr (!std::same_as<Tag, set_error_t> || !reaches<set_value_t>) return false;
        else if constexpr (sender_in<Source, context>) {
            return __throwing_value(completion_signatures_of_t<Source, context>{});
        } else return false;
    }

    template<class Tag>
    using input = std::conditional_t<reaches<Tag>,
        __forge_meta::type_list<Tag>, __forge_meta::type_list<>>;

    template<class Tag>
    static consteval auto origins() {
        if constexpr (std::same_as<Tag, void>) {
            // Any submission can be rejected.
            return __forge_sites::__merge_t<input<set_value_t>, input<set_error_t>, input<set_stopped_t>>{};
        } else if constexpr (saves_error<Tag>()) {
            return __forge_sites::__merge_t<input<set_value_t>, input<set_error_t>>{};
        } else return input<Tag>{};
    }
};

template<class Source, class Tag, class Env>
struct __submission {
    using paths = __departures<Source, Env>;
    using context = typename paths::context;
    using leaf = __forge_sites::__leaf<std::remove_reference_t<env_of_t<Source>>, context>;
    using origins = decltype(paths::template origins<Tag>());
    using domain = typename decltype(leaf::domains(origins{}))::type;
    using location = decltype(leaf::__one_site(origins{}));
    using current = typename decltype(leaf::scheduler_type(location{}))::type;

    const current* __scheduler;
    context __outer;

    constexpr auto query(get_scheduler_t) const noexcept -> current
        requires (!std::is_void_v<current>) {
        return *__scheduler;
    }
    constexpr auto query(get_domain_t) const noexcept -> domain { return {}; }

    template<class Query, class... As>
        requires (!std::same_as<std::remove_cvref_t<Query>, get_scheduler_t>) &&
                 (!std::same_as<std::remove_cvref_t<Query>, get_domain_t>) &&
                 __forge_env_detail::__raw_queryable<Query, context, As...>
    constexpr decltype(auto) query(Query&& q, As&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, context, As...>) {
        return __outer.query(static_cast<Query&&>(q), static_cast<As&&>(args)...);
    }
};

template<class Scheduler, class ChildEnv, class Source>
struct __completion_attrs;

} // namespace __forge_continues_on

namespace __forge_domain {

// An unavailable domain member must not let the public CPO retry the
// destination scheduler with queries hidden from the schedule receiver.
template<class Scheduler, class ChildEnv, class Source, class Env>
struct __completion_domain_env<
    __forge_continues_on::__completion_attrs<Scheduler, ChildEnv, Source>, Env>
    : std::type_identity<__forge_continues_on::__query_env_t<Env>> {};

} // namespace __forge_domain

namespace __forge_continues_on {

template<class Scheduler, class ChildEnv, class Source>
struct __completion_attrs {
    using __schedule_sender_t = decltype(
        std::execution::schedule(std::declval<Scheduler&>()));
    using __schedule_attrs_t = env_of_t<__schedule_sender_t>;

    template<class CPO, class... Envs>
    static consteval bool __domain_query_nothrow() {
        if constexpr (__forge_env_detail::__queryable<
                          get_completion_domain_t<CPO>,
                          const __schedule_attrs_t&,
                          __query_env_t<Envs>...>) {
            return noexcept(std::execution::schedule(
                       std::declval<Scheduler&>())) &&
                std::is_nothrow_copy_constructible_v<Scheduler> &&
                noexcept(std::execution::get_env(
                    std::declval<const __schedule_sender_t&>())) &&
                __forge_env_detail::__nothrow_query<
                    get_completion_domain_t<CPO>,
                    const __schedule_attrs_t&,
                    __query_env_t<Envs>...>;
        } else {
            return __forge_env_detail::__nothrow_query<
                get_completion_domain_t<CPO>,
                const Scheduler&,
                __query_env_t<Envs>...>;
        }
    }

    [[no_unique_address]] Scheduler __sch;
    __forge_env_detail::__attrs_operand<ChildEnv> __child;

    // The operation saves every child result (including a storage failure)
    // and delivers it from the schedule sender's *value* completion. A
    // stopped/error schedule instead completes the operation directly.
    template<class... Envs>
    using __signatures = __completion_sigs<Scheduler, Source, typename __first_env<Envs...>::type>;

    static constexpr bool __inline_hop = __inline_sites<std::remove_cvref_t<__schedule_attrs_t>>;

    template<class... Envs>
    using __outer = typename __first_env<Envs...>::type;

    template<class... Envs>
    using __paths = __departures<Source, __outer<Envs...>>;

    template<class Tag, class... Envs>
    static constexpr bool __rejected = !std::same_as<Tag, set_value_t> &&
        !std::same_as<Tag, void> &&
        __forge_sites::__possible<Tag, __schedule_sender_t, __query_env_t<__outer<Envs...>>>();

    template<class Tag, class... Envs>
    static constexpr bool __delivered = __paths<Envs...>::template reaches<Tag> ||
        __paths<Envs...>::template saves_error<Tag>();

    template<class Tag, class... Envs>
    static consteval bool __can_query() {
        if constexpr (!sender_in<__schedule_sender_t, __query_env_t<__outer<Envs...>>>) return false;
        else if constexpr (std::same_as<Tag, void>) return true;
        else if constexpr (__rejected<Tag, Envs...>) {
            using paths = __paths<Envs...>;
            if constexpr (paths::template reaches<set_value_t>) return true;
            else if constexpr (paths::template reaches<set_stopped_t>) return true;
            else return paths::template reaches<set_error_t>;
        } else return __delivered<Tag, Envs...>;
    }

    template<class Tag, class... Envs>
    static consteval bool __possible() { return __can_query<Tag, Envs...>(); }

    template<class Tag, class Sender, class Projected>
    static consteval bool __independent() {
        if constexpr (sender_in<Sender>) {
            return std::same_as<completion_signatures_of_t<Sender>, Projected>;
        } else {
            // [exec.run.loop.types] always schedules value on this queue.
            // The environment only determines whether stop is possible.
            using loop_sender = decltype(std::execution::schedule(std::declval<run_loop::scheduler>()));
            using source = std::remove_cvref_t<Sender>;
            return std::same_as<Tag, set_value_t> &&
                   (std::same_as<source, loop_sender> ||
                    std::same_as<source, __forge_schedule_from::__sender<loop_sender>>);
        }
    }

    // The direct member historically accepts a probe with env<>. A unary
    // public query needs evidence independent of that particular context.
    template<class Tag, class... Envs>
    static consteval bool __public_channel() {
        if constexpr (sizeof...(Envs) == 0 && __inline_hop) return false;
        else if constexpr (!__can_query<Tag, Envs...>()) return false;
        else if constexpr (sizeof...(Envs) == 0 && !std::same_as<Tag, void>) {
            if constexpr (!requires { typename __signatures<>::type; }) return false;
            else return __independent<Tag, Source, completion_signatures_of_t<Source, __fwd_env_t<env<>>>>() &&
                   __independent<Tag, __schedule_sender_t, typename __signatures<>::scheduled>();
        } else return true;
    }

    template<class Tag, class... Envs>
    static constexpr bool __at_destination = !__inline_hop && (!__rejected<Tag, Envs...> ||
        // run_loop tests the stop token while executing the queued item.
        (std::same_as<Scheduler, run_loop::scheduler> && std::same_as<Tag, set_stopped_t>));

    template<class Tag, class... Envs>
    using __issuer = __submission<Source,
        std::conditional_t<__inline_hop && !__rejected<Tag, Envs...>, Tag, void>, __outer<Envs...>>;

    template<class Tag, class... Envs>
    static consteval bool __contextual() {
        if constexpr (sizeof...(Envs) != 1 || __at_destination<Tag, Envs...>) return false;
        else if constexpr (__inline_hop) return true;
        // A predecessor can supply a current scheduler even when the
        // receiver supplies none. Only a fixed unary answer needs no view.
        else return !__forge_env_detail::__queryable<get_completion_scheduler_t<Tag>, const Scheduler&> ||
            __forge_env_detail::__queryable<get_completion_scheduler_t<Tag>,
                const Scheduler&, __query_env_t<Envs>...> ||
            __forge_env_detail::__queryable<get_completion_scheduler_t<Tag>,
                const Scheduler&, __issuer<Tag, Envs...>>;
    }

    template<class Tag, class... Envs>
    static consteval bool __can_locate() {
        if constexpr (!__can_query<Tag, Envs...>()) return false;
        else if constexpr (__at_destination<Tag, Envs...>) return true;
        else if constexpr (__inline_hop) {
            using issuer = __issuer<Tag, Envs...>;
            return __inline_sites<std::remove_cvref_t<ChildEnv>> ||
                   !requires { std::execution::get_scheduler(std::declval<__outer<Envs...>>()); } ||
                   issuer::leaf::template __stable<typename issuer::current, Envs...>();
        } else if constexpr (__delivered<Tag, Envs...>) return false;
        // For a refusal require direct evidence from the schedule sender.
        // The scheduler-as-self fallback cannot identify a submitting agent.
        else if constexpr (__contextual<Tag, Envs...>()) {
            using issuer = __issuer<Tag, Envs...>;
            return __forge_env_detail::__completion_scheduler_allowed<Scheduler, Tag, issuer>::value &&
                   __forge_env_detail::__queryable<get_completion_scheduler_t<Tag>, const Scheduler&, issuer> &&
                   __forge_env_detail::__try_queryable<get_completion_scheduler_t<Tag>,
                       const __schedule_attrs_t&, issuer> &&
                   requires { std::execution::get_completion_scheduler<Tag>(
                       std::declval<const __schedule_attrs_t&>(), std::declval<issuer>()); };
        } else return __forge_env_detail::__completion_scheduler_allowed<
                Scheduler, Tag, __query_env_t<Envs>...>::value &&
            __forge_env_detail::__try_queryable<get_completion_scheduler_t<Tag>,
                const Scheduler&, __query_env_t<Envs>...> &&
            __forge_env_detail::__try_queryable<get_completion_scheduler_t<Tag>,
                const __schedule_attrs_t&, __query_env_t<Envs>...> &&
            requires { std::execution::get_completion_scheduler<Tag>(
                std::declval<const __schedule_attrs_t&>(), std::declval<__query_env_t<Envs>>()...); };
    }

    // This direct answer is also used by starts_on's synthetic just()
    // predecessor. Its submitter is the environment's current agent.
    template<class Tag, class... Envs>
    static constexpr auto __destination(const Scheduler& target, Envs&&... envs) noexcept {
        if constexpr (__inline_hop || __at_destination<Tag, Envs...>) return target;
        else return std::execution::get_completion_scheduler<Tag>(
            target, __query_env_t<Envs>::__borrow(envs)...);
    }

    // schedule_from forwards the receiver environment one more time.
    template<class Env, class Attrs, class Tag>
    static constexpr auto __read(const Attrs& child, __forge_meta::type_list<Tag>, Env&& env) noexcept {
        auto outer = __query_env_t<Env>::__borrow(env);
        return std::execution::get_completion_scheduler<Tag>(child,
            __query_env_t<decltype(outer)>::__borrow(outer));
    }

    template<class Tag, class Read, class Env>
    static constexpr auto __locate(const Scheduler& target, Read read, Env&& env) noexcept {
        using issuer = __issuer<Tag, Env>;
        if constexpr (std::is_void_v<typename issuer::current>) {
            if constexpr (__inline_hop) return target;
            else return std::execution::get_completion_scheduler<Tag>(
                target, issuer{nullptr, __query_env_t<Env>::__borrow(env)});
        } else {
            auto current = read(typename issuer::location{});
            if constexpr (__inline_hop) return current;
            else return std::execution::get_completion_scheduler<Tag>(
                target, issuer{std::addressof(current), __query_env_t<Env>::__borrow(env)});
        }
    }

    template<class Tag, class... Envs>
        requires (__can_locate<Tag, Envs...>())
    constexpr auto query(get_completion_scheduler_t<Tag>, Envs&&... envs) const noexcept {
        if constexpr (__contextual<Tag, Envs...>() && __can_locate<Tag, Envs...>()) {
            auto read = [&]<class T>(__forge_meta::type_list<T>) {
                return std::execution::get_completion_scheduler<T>(
                    std::as_const(__child.__env), __query_env_t<Envs>::__borrow(envs)...);
            };
            return __locate<Tag>(__sch, read, static_cast<Envs&&>(envs)...);
        } else return __destination<Tag>(__sch, static_cast<Envs&&>(envs)...);
    }

    template<class Tag, class Env>
        requires __inline_hop && __forge_env_detail::__completion_tag<Tag> &&
                 (__can_query<Tag, Env>())
    constexpr auto query(get_completion_domain_t<Tag>, Env&&) const noexcept {
        return typename __issuer<Tag, Env>::domain{};
    }

    template<class Tag, class... Envs>
    static constexpr bool __schedule_domain =
        __forge_env_detail::__queryable<get_completion_domain_t<Tag>,
            const __schedule_attrs_t&, __query_env_t<Envs>...>;

    template<class Tag, class... Envs>
    static constexpr bool __scheduler_domain =
        __forge_env_detail::__queryable<get_completion_domain_t<Tag>,
            const Scheduler&, __query_env_t<Envs>...>;

    // Explicit void-domain customizations participate independently. A
    // scheduler offering only the value domain stays a public CPO fallback.
    template<class Tag>
    using __delivery_tag = std::conditional_t<std::same_as<Tag, void>, void, set_value_t>;

    template<class Tag, class... Envs>
        requires (!__inline_hop) && (__can_query<Tag, Envs...>()) && (!__rejected<Tag, Envs...>) &&
                 (__schedule_domain<__delivery_tag<Tag>, Envs...> ||
                  (__scheduler_domain<__delivery_tag<Tag>, Envs...> && __scheduler_domain<Tag, Envs...>))
    auto query(get_completion_domain_t<Tag>, Envs&&...) const
        noexcept(__domain_query_nothrow<__delivery_tag<Tag>, Envs...>()) {
        // Domain queries are type-only. Do not schedule, even when a caller
        // uses the attribute member directly.
        using T = __delivery_tag<Tag>;
        using attrs = std::conditional_t<__schedule_domain<T, Envs...>, __schedule_attrs_t, Scheduler>;
        return decltype(std::execution::get_completion_domain<T>(
            std::declval<const attrs&>(), std::declval<__query_env_t<Envs>>()...)){};
    }

    template<class Tag, class... Envs>
        requires (!__inline_hop) && (__can_query<Tag, Envs...>()) && __rejected<Tag, Envs...> &&
                 (sizeof...(Envs) != 0 ||
                  (requires { std::execution::get_completion_domain<Tag>(
                       std::declval<const __schedule_attrs_t&>()); } &&
                   (!__delivered<Tag, Envs...> || requires {
                       std::execution::get_completion_domain<set_value_t>(
                           std::declval<const __schedule_attrs_t&>());
                   })))
    auto query(get_completion_domain_t<Tag>, Envs&&...) const noexcept {
        using rejected = typename decltype([] {
            if constexpr (sizeof...(Envs) == 1 && !__at_destination<Tag, Envs...> &&
                          (!__forge_env_detail::__queryable<get_completion_domain_t<Tag>,
                               const __schedule_attrs_t&> ||
                           __forge_env_detail::__queryable<get_completion_domain_t<Tag>,
                               const __schedule_attrs_t&, __query_env_t<Envs>...> ||
                           __forge_env_detail::__queryable<get_completion_domain_t<Tag>,
                               const __schedule_attrs_t&, __issuer<Tag, Envs...>>)) {
                return std::type_identity<__forge_domain::__compl_domain_t<Tag, __schedule_sender_t,
                    __issuer<Tag, Envs...>>>{};
            } else {
                return std::type_identity<__forge_domain::__compl_domain_t<Tag,
                    __schedule_sender_t, __query_env_t<Envs>...>>{};
            }
        }())::type;
        if constexpr (__delivered<Tag, Envs...>) {
            using delivered = __forge_domain::__compl_domain_t<set_value_t, __schedule_sender_t,
                __query_env_t<Envs>...>;
            return __forge_domain::__common_domain_t<delivered, rejected>{};
        } else return rejected{};
    }

    // Completion queries belong to the destination even when its answer is
    // unavailable. FWD-ENV alone would also forward the child's domain tags.
    template<class Query, class... Args>
        requires (!__completion_query_v<std::remove_cvref_t<Query>>) &&
                 __forge_env_detail::__qualified_fwd_env_query<Query> &&
                 __forge_env_detail::__raw_queryable<Query, ChildEnv, Args...>
    constexpr decltype(auto) query(Query&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, ChildEnv, Args...>) {
        return __child.__call(static_cast<Query&&>(q), static_cast<Args&&>(args)...);
    }
};

// Keep the public CPO fallback in agreement with the environment-specific
// member constraints, including through ordinary forwarding attributes.
} // namespace __forge_continues_on
namespace __forge_env_detail {
template<class Scheduler, class ChildEnv, class Source, class Tag, class... Envs>
struct __completion_query_allowed<
    __forge_continues_on::__completion_attrs<Scheduler, ChildEnv, Source>, Tag, Envs...>
    : std::bool_constant<__forge_continues_on::__completion_attrs<
          Scheduler, ChildEnv, Source>::template __public_channel<Tag, Envs...>()> {};
template<class Scheduler, class ChildEnv, class Source, class Tag, class... Envs>
struct __completion_scheduler_allowed<
    __forge_continues_on::__completion_attrs<Scheduler, ChildEnv, Source>, Tag, Envs...>
    : std::bool_constant<[] {
          using attrs = __forge_continues_on::__completion_attrs<Scheduler, ChildEnv, Source>;
          if constexpr (attrs::template __public_channel<Tag, Envs...>()) {
              return attrs::template __can_locate<Tag, Envs...>();
          } else return false;
      }()> {};
} // namespace __forge_env_detail
namespace __forge_continues_on {

template<class Scheduler, class S>
struct __sender {
    using sender_concept = sender_tag;
    using source_t = S;

    Scheduler __sch;
    S __sndr;

    template<class Env>
    using __cs = typename __completion_sigs<Scheduler, S, Env>::type;

    template<class Self, class Env = __empty_env>
    static constexpr auto get_completion_signatures() noexcept -> __cs<Env> { return {}; }

    template<receiver R>
        requires requires { typename __cs<env_of_t<R>>; } && __connectable<Scheduler, S, R>
    auto connect(R r) && -> __op<Scheduler, S, R> {
        return __op<Scheduler, S, R>(std::move(__sch), std::move(__sndr), std::move(r));
    }

    template<receiver R>
        requires std::copy_constructible<Scheduler> && std::copy_constructible<S> &&
                 requires { typename __cs<env_of_t<R>>; } && __connectable<Scheduler, S, R>
    auto connect(R r) const& -> __op<Scheduler, S, R> {
        return __op<Scheduler, S, R>(__sch, __sndr, std::move(r));
    }

    auto get_env() const noexcept {
        return __completion_attrs<Scheduler, env_of_t<S>, S>{
            __sch,
            __forge_env_detail::__attrs_operand<env_of_t<S>>(__sndr)};
    }
};

} // namespace __forge_continues_on

struct continues_on_t {
    template<sender S, class Scheduler>
        requires scheduler<Scheduler>
    [[nodiscard]] auto operator()(S&& sndr, Scheduler&& sch) const {
        auto departure = std::execution::schedule_from(
            std::forward<S>(sndr));
        return __forge_continues_on::__sender<
            std::remove_cvref_t<Scheduler>, decltype(departure)>{
            __forge_detail::__forward_as_given(std::forward<Scheduler>(sch)),
            std::move(departure)};
    }
};

inline constexpr continues_on_t continues_on{};

} // namespace std::execution
