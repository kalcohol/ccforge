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

#include <atomic>
#include <cstddef>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "../bulk.hpp"
#include "../parallel_scheduler_replacement.hpp"

namespace std::execution::__forge_scheduler_bulk {

struct __not_a_bulk_sender {
    using sender_concept = sender_tag;
};

// A frontend that only accepts one scheduler type can reject a borrowed
// foreign answer before the return type's decay would require copying it.
template<class Expected = void, class S, class Env>
constexpr auto __bulk_scheduler(const S& __child, const Env& __env) noexcept {
    auto __forwarded = __forge_env_detail::__fwd_env_view<Env>::__borrow(__env);
    if constexpr (requires {
        std::execution::get_completion_scheduler<set_value_t>(
            std::execution::get_env(__child), std::move(__forwarded));
    }) {
        using __answer = decltype(std::execution::get_completion_scheduler<set_value_t>(
            std::execution::get_env(__child), std::move(__forwarded)));
        if constexpr (!std::is_void_v<Expected> && !std::same_as<std::decay_t<__answer>, Expected>) {
            return __not_a_bulk_sender{};
        } else if constexpr (std::is_void_v<Expected> || std::is_constructible_v<Expected, __answer>) {
            return std::execution::get_completion_scheduler<set_value_t>(
                std::execution::get_env(__child), std::move(__forwarded));
        } else {
            return __not_a_bulk_sender{};
        }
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

template<class R, bool NothrowReceiver>
struct __bulk_receiver_state {
    R __outer;
    __forge_env_detail::__receiver_env<R> __env;

    explicit __bulk_receiver_state(R&& __rcvr) noexcept(NothrowReceiver)
        : __outer(std::move(__rcvr)), __env(__outer) {}
};

// Only a value-capable operation selects a concrete stop adapter. The
// terminal-only child receiver must not associate that adapter through ADL.
template<class R, class Tag, class Data, class Results, class Backend, class StopPolicy,
         bool NothrowReceiver = true, bool = Results::__has_values>
struct __bulk_state : __bulk_receiver_state<R, NothrowReceiver> {
    __bulk_state(R&& __rcvr, Data&&, const std::shared_ptr<Backend>&) noexcept(NothrowReceiver)
        : __bulk_receiver_state<R, NothrowReceiver>(std::move(__rcvr)) {}
};

template<class R, class Tag, class Data, class Results, class Backend, class StopPolicy, bool NothrowReceiver>
struct __bulk_state<R, Tag, Data, Results, Backend, StopPolicy, NothrowReceiver, true>
    : __bulk_receiver_state<R, NothrowReceiver>, parallel_scheduler_replacement::bulk_item_receiver_proxy {
    using __shape_type = typename Data::__shape_type;
    static constexpr bool __chunked = std::same_as<Tag, bulk_chunked_t>;
    static constexpr bool __parallel = __parallel_bulk_policy<typename Data::__policy_type>;

    std::shared_ptr<Backend> __backend_;
    [[no_unique_address]] Data __data_;
    typename Results::__storage __values_;
    [[no_unique_address]] typename StopPolicy::template __type<R, Backend> __stop_;
    __forge_parsched_detail::__backend_storage<> __slot_;
    std::atomic_flag __caught_{};
    std::exception_ptr __error_;
    void (*__work_)(__bulk_state&, std::size_t, std::size_t) = nullptr;
    void (*__deliver_)(__bulk_state&) noexcept = nullptr;

    __bulk_state(R&& __rcvr, Data&& __data, const std::shared_ptr<Backend>& __owner)
        : __bulk_receiver_state<R, NothrowReceiver>(std::move(__rcvr)),
          __backend_(__owner), __data_(std::move(__data)), __stop_(*__backend_) {}

    bool __query_env(std::inplace_stop_token& __token) const noexcept override {
        return __stop_.__query(this->__env, __token);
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
        __stop_.__prepare(this->__env);
        // The terminal may destroy this state, including its backend owner.
        auto __backend_pin = __backend_;
        if constexpr (__chunked) __backend_pin->schedule_bulk_chunked(__count, *this, __slot_.__span());
        else __backend_pin->schedule_bulk_unchunked(__count, *this, __slot_.__span());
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
            __stop_.__finish();
            __deliver_(*this);
        }
    }

    void set_stopped() noexcept override {
        if (__error_) {
            set_error(std::move(__error_));
        } else {
            __stop_.__finish();
            std::execution::set_stopped(std::move(this->__outer));
        }
    }

    void set_error(std::exception_ptr __error) noexcept override {
        __stop_.__finish();
        std::execution::set_error(std::move(this->__outer), std::move(__error));
    }
};

// State has no dependency on the child operation or on its connect expression.
template<class R, class State>
struct __bulk_child_receiver {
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
struct __bulk_operation_state : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    State __state;
    connect_result_t<Child, ChildReceiver> __child;

    template<class R, class Data, class Backend>
    __bulk_operation_state(Child&& __sndr, R&& __rcvr, Data&& __data,
                          const std::shared_ptr<Backend>& __owner)
        : __state(std::move(__rcvr), std::move(__data), __owner),
          __child(std::execution::connect(std::move(__sndr), ChildReceiver{std::addressof(__state)})) {}

    void start() & noexcept { std::execution::start(__child); }
};

} // namespace std::execution::__forge_scheduler_bulk
