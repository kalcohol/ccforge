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
#include "just.hpp"
#include "let.hpp"

#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <exception>

namespace std::execution {

namespace __forge_stopped {

template<class Sig>
struct __optional_value_shape {
    static constexpr int count = 0;
    static constexpr bool nonempty = false;
};

template<class... Vs>
struct __optional_value_shape<set_value_t(Vs...)> {
    static constexpr int count = 1;
    static constexpr bool nonempty = sizeof...(Vs) != 0 &&
        (std::is_constructible_v<std::decay_t<Vs>, Vs> && ...);
};

template<class CS>
struct __valid_optional_cs : std::false_type {};

template<class... Sigs>
struct __valid_optional_cs<completion_signatures<Sigs...>>
    : std::bool_constant<
          (0 + ... + __optional_value_shape<Sigs>::count) == 1 &&
          (__optional_value_shape<Sigs>::nonempty || ...)> {};

template<class S, class... Env>
concept __optional_source_in = requires {
    requires __valid_optional_cs<completion_signatures_of_t<S, Env...>>::value;
};

template<class... Vs>
struct __optional_value_type {
    using type = std::optional<std::tuple<std::decay_t<Vs>...>>;
};

template<class V>
struct __optional_value_type<V> {
    using type = std::optional<std::decay_t<V>>;
};

template<class... Vs>
using __optional_value_t = typename __optional_value_type<Vs...>::type;

inline auto __make_optional_value() noexcept -> std::optional<std::tuple<>> {
    return std::optional<std::tuple<>>{std::in_place};
}

template<class V>
auto __make_optional_value(V&& v)
    noexcept(std::is_nothrow_constructible_v<std::decay_t<V>, V>)
    -> std::optional<std::decay_t<V>> {
    return std::optional<std::decay_t<V>>{
        std::in_place, static_cast<V&&>(v)};
}

template<class V1, class V2, class... Vs>
auto __make_optional_value(V1&& v1, V2&& v2, Vs&&... vs)
    noexcept(std::is_nothrow_constructible_v<
        std::tuple<std::decay_t<V1>, std::decay_t<V2>, std::decay_t<Vs>...>,
        V1, V2, Vs...>)
    -> std::optional<std::tuple<std::decay_t<V1>, std::decay_t<V2>, std::decay_t<Vs>...>> {
    using tuple_t = std::tuple<std::decay_t<V1>, std::decay_t<V2>, std::decay_t<Vs>...>;
    return std::optional<tuple_t>{
        std::in_place,
        static_cast<V1&&>(v1), static_cast<V2&&>(v2), static_cast<Vs&&>(vs)...};
}

template<class CS>
struct __first_optional_type {
    using type = std::optional<std::tuple<>>;
};

template<class... Vs, class... Rest>
struct __first_optional_type<completion_signatures<set_value_t(Vs...), Rest...>> {
    using type = __optional_value_t<Vs...>;
};

template<class Other, class... Rest>
struct __first_optional_type<completion_signatures<Other, Rest...>>
    : __first_optional_type<completion_signatures<Rest...>> {};

template<class Sig>
struct __optional_sig {
    using type = completion_signatures<Sig>;
    static constexpr bool may_throw = false;
};

template<class... Vs>
struct __optional_sig<set_value_t(Vs...)> {
    using type = completion_signatures<set_value_t(__optional_value_t<Vs...>)>;
    static constexpr bool may_throw =
        !noexcept(__make_optional_value(std::declval<Vs>()...));
};

template<>
struct __optional_sig<set_stopped_t()> {
    using type = completion_signatures<>;
    static constexpr bool may_throw = false;
};

template<class OptionalT, bool SendsStopped>
struct __optional_stopped_sig {
    using type = completion_signatures<>;
};

template<class OptionalT>
struct __optional_stopped_sig<OptionalT, true> {
    using type = completion_signatures<set_value_t(OptionalT)>;
};

template<class CS>
struct __optional_cs {};

template<class... Sigs>
    requires __valid_optional_cs<completion_signatures<Sigs...>>::value
struct __optional_cs<completion_signatures<Sigs...>> {
    using optional_t = typename __first_optional_type<completion_signatures<Sigs...>>::type;
    static constexpr bool may_throw = (__optional_sig<Sigs>::may_throw || ...);
    using eptr_cs = std::conditional_t<
        may_throw,
        completion_signatures<set_error_t(std::exception_ptr)>,
        completion_signatures<>>;
    using type = __forge_meta::__concat_unique_cs_t<
        typename __optional_sig<Sigs>::type...,
        typename __optional_stopped_sig<optional_t, __forge_meta::has_stopped_v<Sigs...>>::type,
        eptr_cs>;
};

template<class Err, bool SendsStopped>
struct __error_stopped_sig {
    using type = completion_signatures<>;
};

template<class Err>
struct __error_stopped_sig<Err, true> {
    using type = completion_signatures<set_error_t(Err)>;
};

template<class Sig>
struct __drop_stopped_sig {
    using type = completion_signatures<Sig>;
};

template<>
struct __drop_stopped_sig<set_stopped_t()> {
    using type = completion_signatures<>;
};

template<class CS, class Err>
struct __error_cs;

template<class Err, class... Sigs>
struct __error_cs<completion_signatures<Sigs...>, Err> {
    using type = __forge_meta::__concat_unique_cs_t<
        typename __drop_stopped_sig<Sigs>::type...,
        typename __error_stopped_sig<std::decay_t<Err>, __forge_meta::has_stopped_v<Sigs...>>::type>;
};

template<class R, class OptionalT>
struct __optional_recv {
    using receiver_concept = receiver_tag;
    R* __rcvr;
    // The environment that the operation state keeps for this receiver.
    const __forge_env_detail::__receiver_env<R>* __env = nullptr;

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        if constexpr (noexcept(
                          __make_optional_value(static_cast<Vs&&>(vs)...))) {
            auto value = __make_optional_value(static_cast<Vs&&>(vs)...);
            std::execution::set_value(std::move(*__rcvr), std::move(value));
        } else {
            try {
                auto value = __make_optional_value(static_cast<Vs&&>(vs)...);
                std::execution::set_value(
                    std::move(*__rcvr), std::move(value));
            } catch (...) {
                std::execution::set_error(
                    std::move(*__rcvr), std::current_exception());
            }
        }
    }
    template<class E>
    void set_error(E&& e) && noexcept {
        std::execution::set_error(std::move(*__rcvr), static_cast<E&&>(e));
    }
    void set_stopped() && noexcept {
        std::execution::set_value(std::move(*__rcvr), OptionalT{std::nullopt});
    }
    auto get_env() const noexcept -> __forge_detail::__fwd_env_t<env_of_t<R>> {
        return __env->__view();
    }
};

template<class S, class R, class OptionalT>
struct __optional_op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;

    using __recv = __optional_recv<R, OptionalT>;

    using inner_op_t = connect_result_t<S, __recv>;

    R __rcvr;
    __forge_env_detail::__receiver_env<R> __env;
    inner_op_t __op;

    __optional_op(S sndr, R r)
        : __rcvr(std::move(r))
        , __env(__rcvr)
        , __op(std::execution::connect(
              std::move(sndr), __recv{std::addressof(__rcvr), std::addressof(__env)}))
    {}

    void start() & noexcept {
        std::execution::start(__op);
    }
};

template<class S>
struct __optional_sender {
    using sender_concept = sender_tag;
    using source_t = S;

    S __sndr;

    template<receiver R>
        requires __optional_source_in<S, __forge_detail::__fwd_env_t<env_of_t<R>>> &&
                 requires { typename connect_result_t<S, __optional_recv<R,
                     typename __optional_cs<completion_signatures_of_t<S,
                         __forge_detail::__fwd_env_t<env_of_t<R>>>>::optional_t>>; }
    auto connect(R r) &&
        -> __optional_op<S, R,
            typename __optional_cs<completion_signatures_of_t<S, __forge_detail::__fwd_env_t<env_of_t<R>>>>::optional_t>
    {
        using cs_t = completion_signatures_of_t<S, __forge_detail::__fwd_env_t<env_of_t<R>>>;
        using optional_t = typename __optional_cs<cs_t>::optional_t;
        return __optional_op<S, R, optional_t>(std::move(__sndr), std::move(r));
    }

    template<receiver R>
        requires std::copy_constructible<S> && __optional_source_in<S, __forge_detail::__fwd_env_t<env_of_t<R>>> &&
                 requires { typename connect_result_t<S, __optional_recv<R,
                     typename __optional_cs<completion_signatures_of_t<S,
                         __forge_detail::__fwd_env_t<env_of_t<R>>>>::optional_t>>; }
    auto connect(R r) const&
        -> __optional_op<S, R,
            typename __optional_cs<completion_signatures_of_t<S, __forge_detail::__fwd_env_t<env_of_t<R>>>>::optional_t>
    {
        using cs_t = completion_signatures_of_t<S, __forge_detail::__fwd_env_t<env_of_t<R>>>;
        using optional_t = typename __optional_cs<cs_t>::optional_t;
        return __optional_op<S, R, optional_t>(__sndr, std::move(r));
    }

    template<class Self, class... Env>
        requires __optional_source_in<typename std::remove_cvref_t<Self>::source_t, __forge_detail::__fwd_env_t<Env>...>
    static constexpr auto get_completion_signatures() noexcept
        -> typename __optional_cs<completion_signatures_of_t<
            typename std::remove_cvref_t<Self>::source_t, __forge_detail::__fwd_env_t<Env>...>>::type {
        return {};
    }

    struct __site_map : __forge_sites::__mapping<set_stopped_t, true> {
        template<class Sig, class CS>
        using result = std::conditional_t<
            std::same_as<Sig, set_stopped_t()>,
            completion_signatures<set_value_t(typename __first_optional_type<CS>::type)>,
            __forge_meta::__concat_unique_cs_t<typename __optional_sig<Sig>::type,
                std::conditional_t<__optional_sig<Sig>::may_throw,
                    completion_signatures<set_error_t(std::exception_ptr)>,
                    completion_signatures<>>>>;
    };

    auto get_env() const noexcept {
        return __forge_sites::__attrs<S, __site_map>::__of(__sndr);
    }
};

template<class Err, class R>
struct __error_recv {
    using receiver_concept = receiver_tag;
    R* __rcvr;
    Err* __err;

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        std::execution::set_value(std::move(*__rcvr), static_cast<Vs&&>(vs)...);
    }
    template<class E>
    void set_error(E&& e) && noexcept {
        std::execution::set_error(std::move(*__rcvr), static_cast<E&&>(e));
    }
    void set_stopped() && noexcept {
        std::execution::set_error(std::move(*__rcvr), std::move(*__err));
    }
    auto get_env() const noexcept -> env_of_t<R> {
        return std::execution::get_env(*__rcvr);
    }
};

template<class S, class Err, class R>
struct __error_op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;

    using __recv = __error_recv<Err, R>;

    using inner_op_t = connect_result_t<S, __recv>;

    R __rcvr;
    Err __err;
    // Destroy the inner operation before the state borrowed by its receiver.
    inner_op_t __op;

    __error_op(S sndr, Err err, R r)
        : __rcvr(std::move(r))
        , __err(std::move(err))
        , __op(std::execution::connect(
            std::move(sndr), __recv{std::addressof(__rcvr), std::addressof(__err)}))
    {}

    void start() & noexcept {
        std::execution::start(__op);
    }
};

template<class S, class Err>
struct __error_sender {
    using sender_concept = sender_tag;
    using source_t = S;
    using err_t = Err;

    S __sndr;
    Err __err;

    template<class Child, class Error>
    explicit __error_sender(std::in_place_t, Child&& s, Error&& err)
        : __sndr(std::forward<Child>(s)), __err(std::forward<Error>(err)) {}

    // sender<S&> checks construction of the wrapper itself. A deleted
    // const copy of either member must not hide its mutable copy.
    __error_sender(__error_sender&) = default;
    __error_sender(const __error_sender&) = default;
    __error_sender(__error_sender&&) = default;
    __error_sender& operator=(const __error_sender&) = default;
    __error_sender& operator=(__error_sender&&) = default;

    template<receiver R>
        requires sender_in<S, env_of_t<R>> &&
                 requires { typename connect_result_t<S, __error_recv<Err, R>>; }
    auto connect(R r) && -> __error_op<S, Err, R> {
        return __error_op<S, Err, R>(
            std::move(__sndr), std::move(__err), std::move(r));
    }

    template<receiver R>
        requires std::constructible_from<S, S&> && std::constructible_from<Err, Err&> &&
                 sender_in<S, env_of_t<R>> &&
                 requires { typename connect_result_t<S, __error_recv<Err, R>>; }
    auto connect(R r) & -> __error_op<S, Err, R> {
        return __error_op<S, Err, R>(S(__sndr), Err(__err), std::move(r));
    }

    template<receiver R>
        requires std::constructible_from<S, const S&> && std::constructible_from<Err, const Err&> &&
                 sender_in<S, env_of_t<R>> &&
                 requires { typename connect_result_t<S, __error_recv<Err, R>>; }
    auto connect(R r) const& -> __error_op<S, Err, R> {
        return __error_op<S, Err, R>(S(__sndr), Err(__err), std::move(r));
    }

    template<class R> void connect(R) & = delete;
    template<class R> void connect(R) && = delete;

    template<class... Env>
    using __cs = typename __error_cs<completion_signatures_of_t<S, Env...>, Err>::type;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept -> __cs<Env...> { return {}; }

    struct __site_map : __forge_sites::__mapping<void, true, true> {
        template<class Sig, class CS>
        using result = typename __error_cs<completion_signatures<Sig>, Err>::type;
    };

    auto get_env() const noexcept {
        return __forge_sites::__attrs<S, __site_map, __forge_sites::__direct>::__of(__sndr);
    }
};

} // namespace __forge_stopped

namespace __forge_stopped {

// Do not infer receiver-environment completion shapes while forming the adaptor.
struct __optional_t : sender_adaptor_closure<__optional_t> {
    template<sender S>
    [[nodiscard]] auto operator()(S&& sndr) const {
        return __optional_sender<std::decay_t<S>>{
            __forge_detail::__forward_as_given(std::forward<S>(sndr))};
    }
};

template<class Err>
struct __error_closure : sender_adaptor_closure<__error_closure<Err>> {
    [[no_unique_address]] Err __err;

    template<sender S>
        requires std::copy_constructible<Err>
    [[nodiscard]] auto operator()(S&& sndr) const& {
        return __error_sender<std::decay_t<S>, Err>{
            std::in_place, __forge_detail::__forward_as_given(std::forward<S>(sndr)), __err};
    }

    template<sender S>
        requires std::move_constructible<Err>
    [[nodiscard]] auto operator()(S&& sndr) && {
        return __error_sender<std::decay_t<S>, Err>{
            std::in_place, __forge_detail::__forward_as_given(std::forward<S>(sndr)),
            std::move(__err)};
    }
};

struct __error_t {
    template<sender S, class Err>
        requires __forge_detail::__movable_value<Err>
    [[nodiscard]] auto operator()(S&& sndr, Err&& err) const {
        return __error_sender<std::decay_t<S>, std::decay_t<Err>>{
            std::in_place, __forge_detail::__forward_as_given(std::forward<S>(sndr)),
            std::forward<Err>(err)};
    }

    template<class Err>
        requires std::constructible_from<std::decay_t<Err>, Err>
    [[nodiscard]] auto operator()(Err&& err) const {
        return __error_closure<std::decay_t<Err>>{{}, std::forward<Err>(err)};
    }
};

} // namespace __forge_stopped

using stopped_as_optional_t = __forge_stopped::__optional_t;
inline constexpr stopped_as_optional_t stopped_as_optional{};
using stopped_as_error_t = __forge_stopped::__error_t;
inline constexpr stopped_as_error_t stopped_as_error{};

} // namespace std::execution
