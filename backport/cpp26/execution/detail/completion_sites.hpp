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

#include "../concepts.hpp"

// [exec.snd.general] Scope each answer to a possible completion. In
// particular, an inline completion describes the receiver's execution agent,
// not a request to reschedule on its start scheduler.
namespace std::execution::__forge_sites {

template<class Tag, class CS>
struct __has;
template<class Tag, class... Sigs>
struct __has<Tag, completion_signatures<Sigs...>> {
    template<class T, class... As>
    static consteval bool __match(T (*)(As...)) { return std::same_as<Tag, T>; }

    static constexpr bool value = (__match(static_cast<Sigs*>(nullptr)) || ...);
};

// Query the factory member directly. Its public alias would first consult
// these same attributes to select a transformation.
template<class Factory, class Tag, class Env>
concept __inline_channel =
    __forge_env_detail::__completion_tag<Tag> &&
    requires {
        requires __has<Tag, decltype(
            Factory::template get_completion_signatures<Factory, Env>())>::value;
    };

template<class Factory>
struct __inline_attrs {
    template<class Tag, class Env>
        requires __inline_channel<Factory, Tag, Env> &&
                 requires(Env&& e) { std::execution::get_scheduler(static_cast<Env&&>(e)); }
    constexpr decltype(auto) query(get_completion_scheduler_t<Tag>, Env&& e) const noexcept {
        return std::execution::get_scheduler(static_cast<Env&&>(e));
    }

    template<class Tag, class Env>
        requires __inline_channel<Factory, Tag, Env>
    constexpr auto query(get_completion_domain_t<Tag>, Env&& e) const noexcept
        -> decltype(std::execution::get_domain(static_cast<Env&&>(e))) {
        return std::execution::get_domain(static_cast<Env&&>(e));
    }
};

// Keep the source of each individual signature as it flows through a
// single-input adaptor. In particular, two overloads of a recovered value
// can have different exception specifications.
template<class Sig>
struct __signature;
template<class Tag, class... Args>
struct __signature<Tag(Args...)> {
    using tag = Tag;
};

template<class Origin, class Sig>
struct __row {
    using origin = Origin;
    using signature = Sig;
};

template<class Origin, class CS>
struct __at;
template<class Origin, class... Sigs>
struct __at<Origin, completion_signatures<Sigs...>> {
    using type = __forge_meta::type_list<__row<Origin, Sigs>...>;
};

template<class... Lists>
struct __merge;
template<class... Ts>
struct __merge<__forge_meta::type_list<Ts...>> {
    using type = __forge_meta::type_list<Ts...>;
};
template<class List, class... Ts, class... Rest>
struct __merge<List, __forge_meta::type_list<Ts...>, Rest...>
    : __merge<__forge_meta::list_push_unique_all_t<List, Ts...>, Rest...> {};

template<class... Lists>
using __merge_t = typename __merge<__forge_meta::type_list<>, Lists...>::type;

template<class Tag, class Row>
using __contributor = std::conditional_t<
    std::same_as<Tag, typename __signature<typename Row::signature>::tag>,
    __forge_meta::type_list<typename Row::origin>, __forge_meta::type_list<>>;

template<class Tag, class... Rows>
auto __origins(__forge_meta::type_list<Rows...>) -> __merge_t<__contributor<Tag, Rows>...>;

template<class Policy, class CS, class Row>
using __output = typename __at<typename Row::origin,
    typename Policy::template result<typename Row::signature, CS>>::type;

template<class Policy, class... Rows>
auto __apply(__forge_meta::type_list<Rows...>)
    -> __merge_t<__output<Policy, __forge_meta::__concat_unique_cs_t<
        completion_signatures<typename Rows::signature>...>, Rows>...>;

// A few library senders can rule out channels in an intentionally broad
// signature set. Absence of a public attribute alone proves nothing about
// a user sender. In that case retain all declared channels.
template<class Tag, class S, class... Envs>
consteval bool __possible() {
    using attrs = std::remove_cvref_t<env_of_t<S>>;
    if constexpr (requires { attrs::template __possible<Tag, Envs...>(); }) {
        return attrs::template __possible<Tag, Envs...>();
    } else if constexpr (sender_in<S, Envs...>) {
        return __has<Tag, completion_signatures_of_t<S, Envs...>>::value;
    } else {
        return false;
    }
}

template<class S, class... Envs>
struct __initial {
    template<class Sig, class Tag = typename __signature<Sig>::tag>
    using entry = std::conditional_t<__possible<Tag, S, Envs...>(),
        __forge_meta::type_list<__row<Tag, Sig>>, __forge_meta::type_list<>>;

    template<class... Sigs>
    static auto rows(completion_signatures<Sigs...>) -> __merge_t<entry<Sigs>...>;
};

struct __forward {
    template<class Env>
    using context = __forge_env_detail::__fwd_env_view<Env>;

    template<class Env>
    constexpr auto operator()(Env&& e) const noexcept {
        return context<Env>::__borrow(e);
    }
};
struct __direct {
    template<class Env>
    using context = Env;

    template<class Env>
    constexpr decltype(auto) operator()(Env&& e) const noexcept { return static_cast<Env&&>(e); }
};

// Query value and stopped paths structurally. Only a channel whose
// membership depends on throwing or storage needs the typed row transform.
template<class Recovered = void, bool Copies = false, bool StopsAsError = false>
struct __mapping {
    using recovered = Recovered;
    static constexpr bool copies = Copies;
    static constexpr bool may_borrow = true;
    static constexpr bool stops_as_error = StopsAsError;
};

struct __keep : __mapping<> {
    template<class Sig, class>
    using result = completion_signatures<Sig>;
};

template<class T>
inline constexpr bool __channel_query = false;
template<class T>
inline constexpr bool __channel_query<get_completion_domain_t<T>> =
    __forge_env_detail::__completion_tag<T>;
template<class T>
inline constexpr bool __channel_query<get_completion_scheduler_t<T>> = true;

template<class Attrs, class... Envs>
struct __leaf {
    template<class Origin>
    static consteval auto __domain() {
        if constexpr (requires {
            std::execution::get_completion_domain<Origin>(
                std::declval<const Attrs&>(), std::declval<Envs>()...);
        }) {
            return std::type_identity<decltype(std::execution::get_completion_domain<Origin>(
                std::declval<const Attrs&>(), std::declval<Envs>()...))>{};
        } else if constexpr (sizeof...(Envs)) {
            // [exec.snd.expos] COMPL-DOMAIN for a reachable child tag.
            return std::type_identity<indeterminate_domain<>>{};
        } else {
            return std::type_identity<void>{};
        }
    }

    template<class... Origins>
    static consteval auto domains(__forge_meta::type_list<Origins...>) {
        if constexpr (sizeof...(Origins) != 0 &&
                      (!std::is_void_v<typename decltype(__domain<Origins>())::type> && ...)) {
            return std::type_identity<__forge_domain::__common_domain_t<
                typename decltype(__domain<Origins>())::type...>>{};
        } else {
            return std::type_identity<void>{};
        }
    }

    // The resolver can decay a borrowed xvalue into a local scheduler.
    // Exclude such chains before issuing the first runtime query.
    template<class Result>
    static consteval bool __safe_chain() {
        using namespace __forge_env_detail;
        using query = get_completion_scheduler_t<set_value_t>;
        if constexpr (std::is_rvalue_reference_v<Result>) {
            return false;
        } else if constexpr (!__try_queryable<query, Result&, Envs...>) {
            return true;
        } else {
            using next = decltype(__try_query<std::execution::get_completion_scheduler<set_value_t>>(
                std::declval<Result&>(), std::declval<Envs>()...));
            if constexpr (!std::same_as<std::decay_t<Result>, std::decay_t<next>>) {
                return __safe_chain<next>();
            } else if constexpr (std::is_rvalue_reference_v<next>) {
                return false;
            } else if constexpr (std::is_lvalue_reference_v<Result> && std::same_as<Result, next>) {
                return true;
            } else {
                using local = std::decay_t<Result>;
                return !std::is_rvalue_reference_v<decltype(
                    __try_query<std::execution::get_completion_scheduler<set_value_t>>(
                        std::declval<local&>(), std::declval<Envs>()...))>;
            }
        }
    }

    template<class Tag>
    static consteval bool __safe_source() {
        using namespace __forge_env_detail;
        if constexpr (__try_queryable<get_completion_scheduler_t<Tag>, const Attrs&, Envs...>) {
            using first = decltype(__try_query<std::execution::get_completion_scheduler<Tag>>(
                std::declval<const Attrs&>(), std::declval<Envs>()...));
            return __safe_chain<first>();
        } else {
            return true;
        }
    }

    // The public CPO sees the copied answer again in the outer environment.
    // A contextual hop in either environment could select a different queue.
    template<class Sch, class... Outer>
    static consteval bool __stable() {
        using namespace __forge_env_detail;
        using query = get_completion_scheduler_t<set_value_t>;
        if constexpr (std::is_void_v<Sch>) {
            return false;
        } else if constexpr (sizeof...(Outer) && (__queryable<query, Sch&, Outer...> ||
                             (__queryable<query, Sch&, Envs...> && __queryable<query, Sch&>))) {
            return false;
        } else if constexpr (__queryable<query, Sch&>) {
            using next = decltype(__try_query<std::execution::get_completion_scheduler<set_value_t>>(
                std::declval<Sch&>()));
            return std::same_as<std::decay_t<next>, Sch> && !std::is_rvalue_reference_v<next>;
        } else {
            return true;
        }
    }

    // A terminal transfer can establish that several different channels
    // use its one stored destination. Equal scheduler types are insufficient.
    template<class Origin>
    static consteval bool __at_destination() {
        if constexpr (requires { Attrs::template __at_destination<Origin, Envs...>; }) {
            return Attrs::template __at_destination<Origin, Envs...>;
        } else {
            return false;
        }
    }

    static consteval auto __one_site(__forge_meta::type_list<>) {
        return __forge_meta::type_list<>{};
    }
    template<class First, class... Rest>
    static consteval auto __one_site(__forge_meta::type_list<First, Rest...> origins) {
        if constexpr (sizeof...(Rest) == 0) {
            return origins;
        } else if constexpr (__at_destination<First>() && (__at_destination<Rest>() && ...)) {
            return __forge_meta::type_list<First>{};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    template<class... Origins>
    static consteval auto scheduler_type(__forge_meta::type_list<Origins...>) {
        if constexpr (sizeof...(Origins) == 1) {
            using tag = std::tuple_element_t<0, std::tuple<Origins...>>;
            if constexpr (requires {
                std::execution::get_completion_scheduler<tag>(
                    std::declval<const Attrs&>(), std::declval<Envs>()...);
            }) {
                using result = decltype(std::execution::get_completion_scheduler<tag>(
                    std::declval<const Attrs&>(), std::declval<Envs>()...));
                if constexpr (std::is_nothrow_constructible_v<std::decay_t<result>, result> &&
                              !std::is_rvalue_reference_v<result> && __safe_source<tag>()) {
                    return std::type_identity<std::decay_t<result>>{};
                } else {
                    return std::type_identity<void>{};
                }
            } else {
                return std::type_identity<void>{};
            }
        } else {
            return std::type_identity<void>{};
        }
    }
};

template<class Source, class Policy = __keep, class View = __forward>
struct __attrs;

template<class T>
inline constexpr bool __mapped = false;
template<class S, class P, class V>
inline constexpr bool __mapped<__attrs<S, P, V>> = true;

template<class Source, class Policy, class View>
struct __attrs {
    using child_attrs = env_of_t<Source>;
    using nested = std::remove_cvref_t<child_attrs>;
    static constexpr bool chain = __mapped<nested> && requires { typename Source::__site_map; };
    __forge_env_detail::__attrs_operand<child_attrs> child;
    [[no_unique_address]] View view;

    static constexpr auto __of(const Source& s, View v = {}) noexcept {
        return __attrs{__forge_env_detail::__attrs_operand<child_attrs>{s}, v};
    }

    template<class... Env>
    static consteval auto __bottom() {
        if constexpr (chain) {
            return nested::template __bottom<typename View::template context<Env>...>();
        } else {
            return __leaf<std::remove_reference_t<child_attrs>,
                          typename View::template context<Env>...>{};
        }
    }

    template<class... Env>
    using __bottom_t = decltype(__bottom<Env...>());

    template<bool Borrow>
    using __source_t = std::conditional_t<Borrow && !Policy::copies, const Source&, Source>;

    template<bool Borrow, class... Env>
    static consteval auto __inputs() {
        if constexpr (chain) {
            return nested::template __rows<Borrow && !Policy::copies,
                                           typename View::template context<Env>...>();
        } else if constexpr (sender_in<__source_t<Borrow>, typename View::template context<Env>...>) {
            using cs = completion_signatures_of_t<__source_t<Borrow>,
                                                   typename View::template context<Env>...>;
            using input = __initial<__source_t<Borrow>, typename View::template context<Env>...>;
            return decltype(input::rows(cs{})){};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    // A lowering can select its result type from a qualified child
    // even though all connections use an rvalue copy of that child.
    static constexpr bool __selects = requires { typename Policy::category_mapping; };

    template<class Category, class... Env>
    static consteval bool __selected() {
        return requires {
            typename Policy::template select<Category, typename View::template context<Env>...>::type;
        };
    }

    template<class Category, class... Env>
    static consteval auto __selected_rows() {
        if constexpr (__selected<Category, Env...>()) {
            using map = typename Policy::template select<Category, typename View::template context<Env>...>;
            return decltype(__apply<map>(__inputs<false, Env...>())){};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    template<bool Borrow, class... Env>
    static consteval auto __rows() {
        if constexpr (__selects) {
            using category = std::conditional_t<Borrow, const Source&, Source>;
            return __selected_rows<category, Env...>();
        } else if constexpr (requires { Policy::template passthrough<Borrow, Env...>(); }) {
            if constexpr (Policy::template passthrough<Borrow, Env...>()) {
                return __inputs<Borrow, Env...>();
            } else {
                // The default bulk loop takes its child from a fresh product.
                constexpr bool borrow_child = Borrow && !Policy::copies_on_lowering;
                return decltype(__apply<Policy>(__inputs<borrow_child, Env...>())){};
            }
        } else if constexpr (requires { __apply<Policy>(__inputs<Borrow, Env...>()); }) {
            return decltype(__apply<Policy>(__inputs<Borrow, Env...>())){};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    template<class Tag, bool Borrow, class... Env>
    static consteval auto __incoming() {
        if constexpr (chain) {
            return nested::template __paths<Tag, Borrow && !Policy::copies,
                                            typename View::template context<Env>...>();
        } else {
            return decltype(__origins<Tag>(__inputs<Borrow, Env...>())){};
        }
    }

    template<class Tag, bool Borrow, class... Env>
    static consteval auto __paths() {
        using recovered = typename Policy::recovered;
        if constexpr (std::same_as<Tag, set_stopped_t> &&
                      (std::same_as<recovered, set_stopped_t> || Policy::stops_as_error)) {
            return __forge_meta::type_list<>{};
        } else if constexpr (std::same_as<Tag, set_value_t> &&
                             (std::same_as<recovered, set_stopped_t> || std::same_as<recovered, set_error_t>)) {
            return __merge_t<decltype(__incoming<Tag, Borrow, Env...>()),
                             decltype(__incoming<recovered, Borrow, Env...>())>{};
        } else if constexpr (std::same_as<Tag, set_error_t> && Policy::stops_as_error) {
            return __merge_t<decltype(__incoming<Tag, Borrow, Env...>()),
                             decltype(__incoming<set_stopped_t, Borrow, Env...>())>{};
        } else if constexpr (std::same_as<Tag, set_error_t> && !std::derived_from<Policy, __keep>) {
            return decltype(__origins<Tag>(__rows<Borrow, Env...>())){};
        } else {
            return __incoming<Tag, Borrow, Env...>();
        }
    }

    template<class Tag, class Category, class... Env>
    static consteval auto __candidate() {
        if constexpr (__selected<Category, Env...>()) {
            return decltype(__origins<Tag>(__selected_rows<Category, Env...>())){};
        }
    }

    template<class Tag, class... Env>
    static consteval bool __possible() {
        // Producers inspect the decayed sender. A conversion required
        // only for a borrowed wrapper cannot add a channel to its copy.
        return !std::same_as<decltype(__paths<Tag, false, Env...>()), __forge_meta::type_list<>>;
    }

    template<class A, class B>
    using __common = std::conditional_t<std::is_void_v<A>, B,
        std::conditional_t<std::is_void_v<B> || std::same_as<A, B>, A, __forge_meta::type_list<>>>;

    // Ignore categories without signatures, but require agreement
    // when a reachable origin changes or disappears on a viable path.
    template<class Tag, class... Env>
    static consteval auto __agreed() {
        using moved = decltype(__paths<Tag, false, Env...>());
        // Only the conversion error depends on the selected value type.
        // Keep the structural value and stopped queries lazy.
        if constexpr (__selects && std::same_as<Tag, set_error_t>) {
            using mut = decltype(__candidate<Tag, Source&, Env...>());
            using borrowed = decltype(__candidate<Tag, const Source&, Env...>());
            using value = decltype(__candidate<Tag, Source, Env...>());
            using common = __common<value, __common<mut, borrowed>>;
            if constexpr (std::is_void_v<common>) return __forge_meta::type_list<>{};
            else return common{};
        } else if constexpr (!Policy::copies && Policy::may_borrow && std::copy_constructible<Source> &&
                      !std::same_as<moved, __forge_meta::type_list<>>) {
            using borrowed = decltype(__paths<Tag, true, Env...>());
            if constexpr (!std::same_as<moved, borrowed>) {
                return __forge_meta::type_list<>{};
            } else {
                return moved{};
            }
        } else {
            return moved{};
        }
    }

    template<class Tag, class... Env>
    using __from = decltype(__agreed<Tag, Env...>());

    template<class Tag, class... Env>
    using __domain_t = typename decltype(__bottom_t<Env...>::domains(__from<Tag, Env...>{}))::type;

    template<class Tag, class... Env>
    using __site_t = decltype(__bottom_t<Env...>::__one_site(__from<Tag, Env...>{}));

    template<class Tag, class... Env>
    using __scheduler_t = typename decltype(__bottom_t<Env...>::scheduler_type(__site_t<Tag, Env...>{}))::type;

    template<class... Env>
    static consteval bool __stored_value() {
        if constexpr (requires { View::template reconstructs<Env...>(); }) {
            if constexpr (View::template reconstructs<Env...>()) return false;
        }
        if constexpr (chain) {
            return nested::template __stored_value<typename View::template context<Env>...>();
        }
        return true;
    }

    template<class Origin, class... Env>
    constexpr auto __scheduler(__forge_meta::type_list<Origin> from, Env&&... env) const noexcept {
        if constexpr (chain) {
            return child.__env.__scheduler(from, view(static_cast<Env&&>(env))...);
        } else {
            return std::execution::get_completion_scheduler<Origin>(
                std::as_const(child.__env), view(static_cast<Env&&>(env))...);
        }
    }

    template<class Tag, class... Env>
        requires __forge_env_detail::__completion_tag<Tag> && (sizeof...(Env) <= 1) &&
                 (__bottom_t<Env...>::template __stable<__scheduler_t<Tag, Env...>, Env...>()) &&
                 (__stored_value<Env...>())
    constexpr auto query(get_completion_scheduler_t<Tag>, Env&&... env) const noexcept {
        return __scheduler(__site_t<Tag, Env...>{}, static_cast<Env&&>(env)...);
    }

    template<class Tag, class... Env>
        requires __forge_env_detail::__completion_tag<Tag> && (sizeof...(Env) <= 1) &&
                 (!std::is_void_v<__domain_t<Tag, Env...>>)
    constexpr auto query(get_completion_domain_t<Tag>, Env&&...) const noexcept {
        return __domain_t<Tag, Env...>{};
    }

    // An untagged bulk transform can precede signature validation.
    // Give an explicit customization priority without adding a value site.
    template<class Env>
        requires requires { typename Policy::template transform_domain<Env>; } &&
                 std::is_void_v<__domain_t<set_value_t, Env>>
    constexpr auto query(get_completion_domain_t<>, Env&&) const noexcept {
        return typename Policy::template transform_domain<Env>{};
    }

    template<class Query, class... Args>
        requires (!__channel_query<std::remove_cvref_t<Query>>) &&
                 __forge_env_detail::__qualified_fwd_env_query<Query> &&
                 __forge_env_detail::__raw_queryable<Query, child_attrs, Args...>
    constexpr decltype(auto) query(Query&& q, Args&&... args) const
        noexcept(__forge_env_detail::__nothrow_raw_queryable<Query, child_attrs, Args...>) {
        return child.__call(static_cast<Query&&>(q), static_cast<Args&&>(args)...);
    }
};

} // namespace std::execution::__forge_sites

namespace std::execution::__forge_env_detail {

// A unary answer cannot fill in a contextual answer that the adaptor
// deliberately suppressed.
template<class S, class P, class V, class Tag, class Env>
    requires __completion_tag<Tag>
struct __completion_query_allowed<__forge_sites::__attrs<S, P, V>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_domain_t<Tag>,
          __forge_sites::__attrs<S, P, V>, Env>> {};

template<class S, class P, class V, class Tag, class Env>
struct __completion_scheduler_allowed<__forge_sites::__attrs<S, P, V>, Tag, Env>
    : std::bool_constant<__queryable<get_completion_scheduler_t<Tag>,
          __forge_sites::__attrs<S, P, V>, Env>> {};

} // namespace std::execution::__forge_env_detail
