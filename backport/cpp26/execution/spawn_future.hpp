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
#include "detail/producer_attrs.hpp"
#include "counting_scope.hpp"
#include "env.hpp"
#include "write_env.hpp"

#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace std::execution {

namespace __forge_spawn_future {

template<class Tuple>
struct __value_result {
    Tuple __values;
};

template<class Error>
struct __error_result {
    Error __error;
};

struct __stopped_result {};

template<class Sig>
struct __result_alt;

template<class... Vs>
struct __result_alt<set_value_t(Vs...)> {
    using type = __value_result<std::tuple<std::decay_t<Vs>...>>;
};

template<class Error>
struct __result_alt<set_error_t(Error)> {
    using type = __error_result<std::decay_t<Error>>;
};

template<>
struct __result_alt<set_stopped_t()> {
    using type = __stopped_result;
};

template<class Sig>
using __result_alt_t = typename __result_alt<Sig>::type;

template<class CS>
struct __result_variant;

template<class... Sigs>
struct __result_variant<completion_signatures<Sigs...>> {
private:
    using completion_list = __forge_meta::list_push_unique_all_t<
        __forge_meta::type_list<std::monostate>,
        __result_alt_t<Sigs>...>;
    using with_exception = __forge_meta::list_push_unique_t<
        completion_list,
        __error_result<std::exception_ptr>>;

public:
    using type = __forge_meta::list_to_variant_t<std::variant, with_exception>;
};

template<class CS>
using __result_variant_t = typename __result_variant<CS>::type;

template<class Sig>
struct __future_completion_signature;

template<class... Vs>
struct __future_completion_signature<set_value_t(Vs...)> {
    using type = completion_signatures<set_value_t(std::decay_t<Vs>...)>;
};

template<class Error>
struct __future_completion_signature<set_error_t(Error)> {
    using type = completion_signatures<set_error_t(std::decay_t<Error>)>;
};

template<>
struct __future_completion_signature<set_stopped_t()> {
    using type = completion_signatures<set_stopped_t()>;
};

template<class CS>
struct __future_completion_signatures;

template<class... Sigs>
struct __future_completion_signatures<completion_signatures<Sigs...>> {
    using type = __forge_meta::__concat_unique_cs_t<
        typename __future_completion_signature<Sigs>::type...,
        completion_signatures<
            set_error_t(std::exception_ptr),
            set_stopped_t()>>;
};

template<class CS>
using __future_completion_signatures_t =
    typename __future_completion_signatures<CS>::type;

// The stop-when boundary forwards only FWD-ENV queries from write_env's
// overlay and replaces its stop token with the fused token.
template<class Env>
using __spawn_env = __forge_counting_scope::__stop_env<Env>;

template<class State>
struct __inner_recv {
    using receiver_concept = receiver_tag;

    // Shared ownership is established before start. Pin the state at each
    // completion entry so delivery may destroy the consumer operation.
    State* __state;

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        auto state = __state->shared_from_this();
        using tuple_t = std::tuple<std::decay_t<Vs>...>;
        using alt_t = __value_result<tuple_t>;
        try {
            state->__complete_with(alt_t{tuple_t{static_cast<Vs&&>(vs)...}});
        } catch (...) {
            state->__complete_with(__error_result<std::exception_ptr>{std::current_exception()});
        }
    }

    template<class Error>
    void set_error(Error&& error) && noexcept {
        auto state = __state->shared_from_this();
        using alt_t = __error_result<std::decay_t<Error>>;
        try {
            state->__complete_with(alt_t{static_cast<Error&&>(error)});
        } catch (...) {
            state->__complete_with(__error_result<std::exception_ptr>{std::current_exception()});
        }
    }

    void set_stopped() && noexcept {
        auto state = __state->shared_from_this();
        state->__complete_with(__stopped_result{});
    }

    auto get_env() const noexcept -> __empty_env {
        return {};
    }
};

template<class State>
struct __consumer_base;

template<class Env>
struct __allocator_for_env {
    using type = std::allocator<void>;

    static type get(Env&) noexcept {
        return {};
    }
};

template<class Env>
    requires requires(Env& env) { std::get_allocator(env); }
struct __allocator_for_env<Env> {
    using type = std::decay_t<decltype(std::get_allocator(std::declval<Env&>()))>;

    static type get(Env& env) {
        return std::get_allocator(env);
    }
};

template<class Env>
using __allocator_for_env_t = typename __allocator_for_env<Env>::type;

// Every allocator copy pins this resource, including copies in shared-pointer
// control blocks. The final copy releases the association only after freeing
// the resource itself, so allocator access cannot escape the scope's lifetime.
template<class Alloc, class Association>
struct __allocation_resource {
    using self_t = __allocation_resource;
    std::atomic<unsigned> __refs{1};
    Alloc __alloc;
    Association __association{};

    explicit __allocation_resource(Alloc alloc) : __alloc(std::move(alloc)) {}
    void __retain() noexcept { __refs.fetch_add(1, std::memory_order_relaxed); }
    void __release() noexcept {
        if (__refs.fetch_sub(1, std::memory_order_acq_rel) != 1) return;
        auto association = std::move(__association);
        {
            using alloc_t = typename std::allocator_traits<Alloc>::template rebind_alloc<self_t>;
            using traits_t = std::allocator_traits<alloc_t>;
            alloc_t alloc{__alloc};
            traits_t::destroy(alloc, this);
            traits_t::deallocate(alloc, this, 1);
        }
    }
};

template<class T, class Alloc, class Association>
struct __resource_allocator {
    using value_type = T;
    using resource_t = __allocation_resource<Alloc, Association>;
    resource_t* __resource;

    template<class U> struct rebind { using other = __resource_allocator<U, Alloc, Association>; };
    explicit __resource_allocator(resource_t* resource) noexcept : __resource(resource) {
        __resource->__retain();
    }
    __resource_allocator(const __resource_allocator& other) noexcept
        : __resource_allocator(other.__resource) {}
    template<class U>
    __resource_allocator(const __resource_allocator<U, Alloc, Association>& other) noexcept
        : __resource_allocator(other.__resource) {}
    __resource_allocator& operator=(const __resource_allocator& other) noexcept {
        other.__resource->__retain();
        auto* old = std::exchange(__resource, other.__resource);
        old->__release();
        return *this;
    }
    ~__resource_allocator() { __resource->__release(); }

    T* allocate(std::size_t n) {
        using alloc_t = typename std::allocator_traits<Alloc>::template rebind_alloc<T>;
        alloc_t alloc{__resource->__alloc};
        return std::allocator_traits<alloc_t>::allocate(alloc, n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        using alloc_t = typename std::allocator_traits<Alloc>::template rebind_alloc<T>;
        alloc_t alloc{__resource->__alloc};
        std::allocator_traits<alloc_t>::deallocate(alloc, p, n);
    }
    template<class U>
    bool operator==(const __resource_allocator<U, Alloc, Association>& other) const noexcept {
        return __resource == other.__resource;
    }
};

// Protocol model: formal/spawn_future; every edit, comments included, requires a source-lock refresh.
template<class S, class Env, class Association>
struct __shared_state : std::enable_shared_from_this<__shared_state<S, Env, Association>> {
    using source_t = S;
    using env_t = Env;
    using association_t = Association;
    using spawn_env_t = __spawn_env<Env>;
    using started_sender_t = decltype(std::execution::write_env(
        std::declval<__forge_counting_scope::__stop_sender<S>>(), std::declval<Env>()));
    using upstream_cs_t = completion_signatures_of_t<started_sender_t, __empty_env>;
    using output_cs_t = __future_completion_signatures_t<upstream_cs_t>;
    using result_t = __result_variant_t<output_cs_t>;
    using inner_recv_t = __inner_recv<__shared_state>;
    using inner_op_t = connect_result_t<started_sender_t, inner_recv_t>;
    using consumer_base_t = __consumer_base<__shared_state>;
    using allocator_t = __allocator_for_env_t<Env>;
    using storage_allocator_t = __resource_allocator<std::byte, allocator_t, Association>;

    enum class __phase_t { running, done };
    enum class __consume_result { registered, deliver_now, already_consumed };

    template<class Token>
    __shared_state(S sndr, Env env, Token token, storage_allocator_t allocator)
        : __state_allocator(std::move(allocator))
        , __op(std::execution::connect(
              std::execution::write_env(
                  __forge_counting_scope::__stop_sender<S>{
                      __stop_source.get_token(), std::move(sndr)},
                  std::move(env)),
              inner_recv_t{this}))
    { __state_allocator.__resource->__association = token.try_associate(); }

    template<class T, class... Args>
    [[nodiscard]] auto __allocate_shared_aux(Args&&... args) {
        using alloc_t = typename std::allocator_traits<storage_allocator_t>
            ::template rebind_alloc<T>;
        return std::allocate_shared<T>(
            alloc_t{__state_allocator}, std::forward<Args>(args)...);
    }

    [[nodiscard]] bool __has_association() const noexcept {
        return static_cast<bool>(__state_allocator.__resource->__association);
    }

    void __start() noexcept {
        __keepalive = this->shared_from_this();
        std::execution::start(__op);
    }

    void __complete_not_started() noexcept {
        __complete_with(__stopped_result{});
    }

    template<class Alt>
    void __complete_with(Alt alt) noexcept {
        std::shared_ptr<consumer_base_t> consumer_cb;
        {
            std::lock_guard lk{__mtx};
            if (__phase != __phase_t::done) {
                try {
                    __result.template emplace<std::decay_t<Alt>>(std::move(alt));
                } catch (...) {
                    __result.template emplace<__error_result<std::exception_ptr>>(
                    std::current_exception());
                }
                __phase = __phase_t::done;
                consumer_cb = std::move(__consumer_cb);
            }
        }

        if (consumer_cb) {
            consumer_cb->__deliver(*this);
        }

        std::shared_ptr<__shared_state> keepalive;
        {
            std::lock_guard lk{__mtx};
            keepalive = std::move(__keepalive);
        }
    }

    void __request_stop() noexcept {
        // Completion can release both the producer and the last consumer owner.
        auto keepalive = this->shared_from_this();
        __stop_source.request_stop();
    }

    void __try_cancel() noexcept {
        __request_stop();

        std::shared_ptr<consumer_base_t> consumer_cb;
        {
            std::lock_guard lk{__mtx};
            if (__phase == __phase_t::done) {
                return;
            }
            __result.template emplace<__stopped_result>();
            __phase = __phase_t::done;
            consumer_cb = std::move(__consumer_cb);
        }

        if (consumer_cb) {
            consumer_cb->__deliver(*this);
        }
    }

    void __abandon_unconsumed() noexcept {
        bool should_cancel = false;
        {
            std::lock_guard lk{__mtx};
            if (!__consumer_taken) {
                __consumer_taken = true;
                should_cancel = (__phase != __phase_t::done);
            }
        }
        if (should_cancel) {
            __request_stop();
        }
    }

    __consume_result __consume(std::shared_ptr<consumer_base_t> cb) {
        std::lock_guard lk{__mtx};
        if (__consumer_taken) {
            return __consume_result::already_consumed;
        }
        __consumer_taken = true;
        if (__phase == __phase_t::done) {
            return __consume_result::deliver_now;
        }
        __consumer_cb = std::move(cb);
        return __consume_result::registered;
    }

    void __detach_consumer(consumer_base_t* consumer) noexcept {
        std::lock_guard lk{__mtx};
        if (__consumer_cb.get() == consumer) {
            __consumer_cb.reset();
        }
    }

    template<class R>
    void __deliver_to(R& rcvr) noexcept {
        std::visit([&](auto& result) noexcept {
            using result_type = std::decay_t<decltype(result)>;
            if constexpr (std::is_same_v<result_type, std::monostate>) {
                std::execution::set_stopped(std::move(rcvr));
            } else if constexpr (std::is_same_v<result_type, __stopped_result>) {
                std::execution::set_stopped(std::move(rcvr));
            } else if constexpr (requires { result.__values; }) {
                std::apply([&](auto&... vs) noexcept {
                    std::execution::set_value(std::move(rcvr), std::move(vs)...);
                }, result.__values);
            } else {
                std::execution::set_error(std::move(rcvr), std::move(result.__error));
            }
        }, __result);
    }

    std::mutex __mtx{};
    __phase_t __phase = __phase_t::running;
    bool __consumer_taken = false;
    result_t __result{};
    std::shared_ptr<consumer_base_t> __consumer_cb{};
    std::inplace_stop_source __stop_source{};
    storage_allocator_t __state_allocator;
    inner_op_t __op;
    std::shared_ptr<__shared_state> __keepalive{};
};

template<class State>
struct __consumer_base {
    virtual ~__consumer_base() = default;
    virtual void __deliver(State& state) noexcept = 0;
};

template<class State, class R>
struct __op;

template<class State, class R>
struct __consumer : __consumer_base<State> {
    struct __stop_callback_fn {
        std::weak_ptr<State> __state;

        void operator()() noexcept {
            if (auto state = __state.lock()) {
                state->__try_cancel();
            }
        }
    };

    using stop_token_t = std::remove_cvref_t<decltype(
        std::get_stop_token(
            std::execution::get_env(std::declval<const R&>())))>;
    using callback_t =
        std::stop_callback_for_t<stop_token_t, __stop_callback_fn>;

    explicit __consumer(R rcvr)
        : __rcvr(std::move(rcvr))
    {}

    [[nodiscard]] bool __install_stop_callback(const std::shared_ptr<State>& state) noexcept {
        __state = state;
        try {
            auto token = std::get_stop_token(
                std::execution::get_env(__rcvr));
            if (token.stop_requested()) {
                state->__try_cancel();
            }
            if (token.stop_possible()) {
                __stop_callback.emplace(
                    std::move(token),
                    __stop_callback_fn{state});
            }
            return true;
        } catch (...) {
            __deliver_error(std::current_exception());
            state->__abandon_unconsumed();
            return false;
        }
    }

    void __deliver(State& state) noexcept override {
        if (__active.exchange(false, std::memory_order_acq_rel)) {
            auto keepalive = std::move(__state);
            __stop_callback.reset();
            __release_owner();
            state.__deliver_to(__rcvr);
        }
    }

    void __abandon() noexcept {
        __release_owner();
        if (__active.exchange(false, std::memory_order_acq_rel)) {
            auto state = std::move(__state);
            if (state) {
                state->__detach_consumer(this);
            }
            __stop_callback.reset();
            if (state) {
                state->__request_stop();
            }
        }
    }

    void __deliver_stopped() noexcept {
        if (__active.exchange(false, std::memory_order_acq_rel)) {
            auto keepalive = std::move(__state);
            __stop_callback.reset();
            __release_owner();
            std::execution::set_stopped(std::move(__rcvr));
        }
    }

    void __deliver_error(std::exception_ptr error) noexcept {
        if (__active.exchange(false, std::memory_order_acq_rel)) {
            auto keepalive = std::move(__state);
            __stop_callback.reset();
            __release_owner();
            std::execution::set_error(std::move(__rcvr), std::move(error));
        }
    }

    R __rcvr;
    // Registration temporarily forms state <-> consumer ownership. Completion
    // moves the state-to-consumer edge out before delivery; abandonment
    // detaches it before requesting stop.
    std::shared_ptr<State> __state{};
    std::optional<callback_t> __stop_callback{};
    std::atomic<bool> __active{true};
    std::mutex __owner_mtx;
    __op<State, R>* __owner = nullptr;
    void __release_owner() noexcept;
};

template<class State, class R>
struct __op : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    using consumer_t = __consumer<State, R>;

    std::shared_ptr<State> __state;
    std::shared_ptr<consumer_t> __consumer_state;
    std::mutex __consumer_mtx;

    __op(
        std::shared_ptr<State> state,
        std::shared_ptr<consumer_t> consumer) noexcept
        : __state(std::move(state))
        , __consumer_state(std::move(consumer))
    { __consumer_state->__owner = this; }

    ~__op() noexcept {
        if (__state) {
            __state->__abandon_unconsumed();
        }
        std::shared_ptr<consumer_t> consumer;
        {
            std::lock_guard lk{__consumer_mtx};
            consumer = std::move(__consumer_state);
        }
        if (consumer) consumer->__abandon();
    }

    void start() & noexcept {
        auto state = std::move(__state);
        auto consumer = [&] {
            std::lock_guard lk{__consumer_mtx};
            return __consumer_state;
        }();
        if (!consumer->__install_stop_callback(state)) {
            return;
        }
        typename State::__consume_result consume_result;
        try {
            consume_result = state->__consume(consumer);
        } catch (...) {
            consumer->__deliver_error(std::current_exception());
            state->__request_stop();
            return;
        }

        using consume_result_t = typename State::__consume_result;
        if (consume_result == consume_result_t::deliver_now) {
            consumer->__deliver(*state);
        } else if (consume_result == consume_result_t::already_consumed) {
            consumer->__deliver_stopped();
        }
    }
};

template<class State, class R>
void __consumer<State, R>::__release_owner() noexcept {
    // The operation destructor takes a local pin before entering this lock.
    // Detach before receiver completion, which may destroy the operation.
    std::lock_guard lk{__owner_mtx};
    if (auto* owner = std::exchange(__owner, nullptr)) {
        std::lock_guard owner_lk{owner->__consumer_mtx};
        owner->__consumer_state.reset();
    }
}

template<class State>
struct __sender {
    using sender_concept = sender_tag;
    using state_t = State;

    explicit __sender(std::shared_ptr<State> state) noexcept
        : __state(std::move(state))
    {}

    __sender(__sender&& other) noexcept
        : __state(std::exchange(other.__state, nullptr))
    {}

    __sender& operator=(__sender&& other) noexcept {
        if (this != &other) {
            if (__state) {
                __state->__abandon_unconsumed();
            }
            __state = std::exchange(other.__state, nullptr);
        }
        return *this;
    }

    __sender(const __sender&) = delete;
    __sender& operator=(const __sender&) = delete;

    ~__sender() noexcept {
        if (__state) {
            __state->__abandon_unconsumed();
        }
    }

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept
        -> typename std::remove_cvref_t<Self>::state_t::output_cs_t {
        return {};
    }

    template<receiver R>
    auto connect(R rcvr) && -> __op<State, R> {
        auto state = std::exchange(__state, nullptr);
        try {
            auto consumer =
                state->template __allocate_shared_aux<__consumer<State, R>>(
                    std::move(rcvr));
            return __op<State, R>{
                std::move(state),
                std::move(consumer)};
        } catch (...) {
            state->__abandon_unconsumed();
            throw;
        }
    }

    auto get_env() const noexcept -> __forge_producer::__future_attrs<State> {
        return {};
    }

    std::shared_ptr<State> __state;
};

template<class State, class Alloc, class... Args>
[[nodiscard]] auto __make_state(Alloc alloc, Args&&... args) {
    using state_alloc_t = typename std::allocator_traits<decltype(alloc)>
        ::template rebind_alloc<State>;
    using state_traits_t = std::allocator_traits<state_alloc_t>;

    struct state_deleter {
        state_alloc_t alloc;

        void operator()(State* state) noexcept {
            auto local_alloc = alloc;
            state_traits_t::destroy(local_alloc, state);
            state_traits_t::deallocate(local_alloc, state, 1);
        }
    };

    state_alloc_t state_alloc{alloc};
    State* state = state_traits_t::allocate(state_alloc, 1);
    try {
        state_traits_t::construct(
            state_alloc,
            state,
            std::forward<Args>(args)...,
            std::move(alloc));
    } catch (...) {
        state_traits_t::deallocate(state_alloc, state, 1);
        throw;
    }
    // The control block must use the same selected allocator as the state.
    return std::shared_ptr<State>{state, state_deleter{state_alloc}, state_alloc};
}

template<class Association, class Alloc>
[[nodiscard]] auto __make_resource(Alloc alloc) {
    using resource_t = __allocation_resource<Alloc, Association>;
    using resource_alloc_t = typename std::allocator_traits<Alloc>
        ::template rebind_alloc<resource_t>;
    using resource_traits_t = std::allocator_traits<resource_alloc_t>;
    resource_alloc_t resource_alloc{alloc};
    auto* resource = resource_traits_t::allocate(resource_alloc, 1);
    try {
        resource_traits_t::construct(resource_alloc, resource, alloc);
    } catch (...) {
        resource_traits_t::deallocate(resource_alloc, resource, 1);
        throw;
    }
    return std::unique_ptr<resource_t, decltype([](resource_t* p) noexcept {
        p->__release();
    })>{resource};
}

template<sender S, scope_token Token, __forge_queryable Env>
[[nodiscard]] auto __spawn_future(S sndr, Token token, Env env) {
    using association_t = decltype(token.try_associate());
    using state_t = __shared_state<S, Env, association_t>;
    // Finish constructing the resource's allocator temporaries before acquiring
    // an association, including on failure to allocate the state control block.
    auto resource_owner = __make_resource<association_t>(__allocator_for_env<Env>::get(env));
    auto* resource = resource_owner.get();
    auto state = __make_state<state_t>(typename state_t::storage_allocator_t{resource},
        std::move(sndr), std::move(env), std::move(token));
    if (!state->__has_association()) {
        state->__complete_not_started();
        return __sender<state_t>{std::move(state)};
    }
    state->__start();
    return __sender<state_t>{std::move(state)};
}

} // namespace __forge_spawn_future

struct spawn_future_t {
    template<sender S, scope_token Token, __forge_queryable Env>
    [[nodiscard]] auto operator()(S&& sndr, Token token, Env env) const {
        auto wrapped = token.wrap(static_cast<S&&>(sndr));
        if constexpr (!requires(Env& e) { std::get_allocator(e); } &&
                      requires(const decltype(wrapped)& w) {
                          std::get_allocator(std::execution::get_env(w));
                      }) {
            auto alloc = std::get_allocator(std::execution::get_env(wrapped));
            // Preserve the move of the materialized allocator property into env.
            auto joined_env = std::execution::env{
                std::move(std::execution::prop(std::get_allocator_t{}, std::move(alloc))),
                std::move(env)};
            return __forge_spawn_future::__spawn_future(
                std::move(wrapped),
                std::move(token),
                std::move(joined_env));
        } else {
            return __forge_spawn_future::__spawn_future(
                std::move(wrapped),
                std::move(token),
                std::move(env));
        }
    }

    template<sender S, scope_token Token>
    [[nodiscard]] auto operator()(S&& sndr, Token token) const {
        return (*this)(static_cast<S&&>(sndr), std::move(token), __empty_env{});
    }
};

inline constexpr spawn_future_t spawn_future{};

} // namespace std::execution
