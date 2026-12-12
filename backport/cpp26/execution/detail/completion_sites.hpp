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

template<class... Sigs>
auto __initial(completion_signatures<Sigs...>)
    -> __forge_meta::type_list<__row<typename __signature<Sigs>::tag, Sigs>...>;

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

struct __keep {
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
                              !std::is_rvalue_reference_v<result>) {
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
struct __attrs {
    using child_attrs = env_of_t<Source>;
    using nested = std::remove_cvref_t<child_attrs>;
    static constexpr bool chain = requires { typename Source::__site_map; };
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

    template<class... Env>
    static consteval auto __inputs() {
        if constexpr (chain) {
            return nested::template __rows<typename View::template context<Env>...>();
        } else if constexpr (sender_in<Source, typename View::template context<Env>...>) {
            using cs = completion_signatures_of_t<Source, typename View::template context<Env>...>;
            return decltype(__initial(cs{})){};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    template<class... Env>
    static consteval auto __rows() {
        if constexpr (requires { __apply<Policy>(__inputs<Env...>()); }) {
            return decltype(__apply<Policy>(__inputs<Env...>())){};
        } else {
            return __forge_meta::type_list<>{};
        }
    }

    template<class Tag, class... Env>
    using __from = decltype(__origins<Tag>(__rows<Env...>()));

    template<class Tag, class... Env>
    using __domain_t = typename decltype(__bottom_t<Env...>::domains(__from<Tag, Env...>{}))::type;

    template<class Tag, class... Env>
    using __scheduler_t = typename decltype(__bottom_t<Env...>::scheduler_type(__from<Tag, Env...>{}))::type;

    template<class Origin, class... Env>
    constexpr auto __scheduler(__forge_meta::type_list<Origin> from, Env&&... env) const noexcept {
        if constexpr (chain) {
            return child.__env.__scheduler(from, view(static_cast<Env&&>(env))...);
        } else {
            return std::execution::get_completion_scheduler<Origin>(
                child.__env, view(static_cast<Env&&>(env))...);
        }
    }

    template<class Tag, class... Env>
        requires __forge_env_detail::__completion_tag<Tag> && (sizeof...(Env) <= 1) &&
                 (!std::is_void_v<__scheduler_t<Tag, Env...>>)
    constexpr auto query(get_completion_scheduler_t<Tag>, Env&&... env) const noexcept {
        return __scheduler(__from<Tag, Env...>{}, static_cast<Env&&>(env)...);
    }

    template<class Tag, class... Env>
        requires __forge_env_detail::__completion_tag<Tag> && (sizeof...(Env) <= 1) &&
                 (!std::is_void_v<__domain_t<Tag, Env...>>)
    constexpr auto query(get_completion_domain_t<Tag>, Env&&...) const noexcept {
        return __domain_t<Tag, Env...>{};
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
