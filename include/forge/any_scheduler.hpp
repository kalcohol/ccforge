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

#include "any_receiver.hpp"

#include <concepts>
#include <forge/detail/execution_concepts.hpp>

#include <execution>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace forge {

class any_scheduler;

namespace __any_scheduler_detail {

using __schedule_completions = std::execution::completion_signatures<
    std::execution::set_value_t(),
    std::execution::set_error_t(std::exception_ptr),
    std::execution::set_stopped_t()>;

using __receiver = forge::any_receiver_of<__schedule_completions>;

struct __operation_base {
    virtual ~__operation_base() = default;
    virtual void start() noexcept = 0;
};

template<class Op>
struct __operation_model final : __operation_base {
    template<class Sender>
    __operation_model(Sender&& sndr, __receiver rcvr)
        : op_(std::execution::connect(static_cast<Sender&&>(sndr), std::move(rcvr))) {}

    void start() noexcept override {
        std::execution::start(op_);
    }

    Op op_;
};

struct __state_base {
    virtual ~__state_base() = default;
    virtual auto connect(__receiver rcvr) -> std::shared_ptr<__operation_base> = 0;
};

struct __scheduler_access;

template<class Scheduler>
concept __scheduler_candidate =
    requires { typename std::remove_cvref_t<Scheduler>::scheduler_concept; } &&
    std::derived_from<
        typename std::remove_cvref_t<Scheduler>::scheduler_concept,
        std::execution::scheduler_tag>;

template<class Scheduler>
struct __state_model final : __state_base {
    template<class S>
    explicit __state_model(S&& scheduler)
        : scheduler_(static_cast<S&&>(scheduler)) {}

    auto connect(__receiver rcvr) -> std::shared_ptr<__operation_base> override {
        using sender_t = decltype(std::execution::schedule(scheduler_));
        using op_t = decltype(std::execution::connect(
            std::declval<sender_t>(),
            std::declval<__receiver>()));
        return std::make_shared<__operation_model<op_t>>(
            std::execution::schedule(scheduler_),
            std::move(rcvr));
    }

    Scheduler scheduler_;
};

template<class R>
struct __op {
    using operation_state_concept = std::execution::operation_state_tag;

    __op(__op&&) = delete;
    __op& operator=(__op&&) = delete;
    __op(const __op&) = delete;
    __op& operator=(const __op&) = delete;

    __op(std::shared_ptr<__state_base> state, R rcvr)
        : state_(std::move(state)) {
        if (!state_) {
            rcvr_.emplace(std::move(rcvr));
            error_ = std::make_exception_ptr(
                std::runtime_error("any_scheduler: empty"));
            return;
        }

        op_ = state_->connect(__receiver{std::move(rcvr)});
    }

    void start() & noexcept {
        if (op_) {
            auto op = op_;
            op->start();
            return;
        }

        auto rcvr = std::move(*rcvr_);
        auto error = error_;
        rcvr_.reset();
        std::execution::set_error(std::move(rcvr), std::move(error));
    }

    std::shared_ptr<__state_base> state_;
    std::shared_ptr<__operation_base> op_;
    std::optional<R> rcvr_;
    std::exception_ptr error_;
};

struct __sender {
    using sender_concept = std::execution::sender_tag;

    std::shared_ptr<__state_base> state;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> __schedule_completions {
        return {};
    }

    struct __env {
        std::shared_ptr<__state_base> state;

        template<class Tag>
            requires std::same_as<Tag, std::execution::set_value_t>
        auto query(std::execution::get_completion_scheduler_t<Tag>) const noexcept -> forge::any_scheduler;

        template<class Tag, class Env, class... Envs>
            requires (std::same_as<Tag, void> || std::same_as<Tag, std::execution::set_value_t> ||
                      std::same_as<Tag, std::execution::set_stopped_t> ||
                      std::same_as<Tag, std::execution::set_error_t>)
        auto query(std::execution::get_completion_domain_t<Tag>, Env&& env, Envs&&... envs) const noexcept
            -> decltype(std::execution::get_completion_domain<Tag>(
                std::declval<forge::any_scheduler>(), static_cast<Env&&>(env), static_cast<Envs&&>(envs)...));
    };

    auto get_env() const noexcept -> __env {
        return __env{state};
    }

    template<class R>
        requires forge::__detail::__receiver_of<R, __schedule_completions>
    auto connect(R rcvr) && -> __op<R> {
        return __op<R>{std::move(state), std::move(rcvr)};
    }

    template<class R>
        requires forge::__detail::__receiver_of<R, __schedule_completions>
    auto connect(R rcvr) const& -> __op<R> {
        return __op<R>{state, std::move(rcvr)};
    }
};

} // namespace __any_scheduler_detail

class any_scheduler {
public:
    using scheduler_concept = std::execution::scheduler_tag;
    template<class Tag>
        requires std::same_as<Tag, std::execution::set_value_t>
    auto query(std::execution::get_completion_scheduler_t<Tag>) const noexcept -> forge::any_scheduler {
        return *this;
    }

    // The empty handle reports an inline error. A wrapped scheduler can
    // deliver an error or stop elsewhere, and erasure retains no such site.
    template<class Tag, class Env, class... Envs>
        requires (std::same_as<Tag, std::execution::set_error_t> ||
                  std::same_as<Tag, std::execution::set_stopped_t>)
    auto query(std::execution::get_completion_domain_t<Tag>, Env&&, Envs&&...) const noexcept
        -> std::execution::indeterminate_domain<> {
        return {};
    }

    constexpr auto query(std::execution::get_forward_progress_guarantee_t) const noexcept
        -> std::execution::forward_progress_guarantee {
        return std::execution::forward_progress_guarantee::weakly_parallel;
    }

    any_scheduler() = default;

    template<class Scheduler>
        requires (!std::is_same_v<std::remove_cvref_t<Scheduler>, any_scheduler>)
              && __any_scheduler_detail::__scheduler_candidate<Scheduler>
              && std::execution::scheduler<Scheduler>
    any_scheduler(Scheduler&& scheduler)
        : state_(std::make_shared<
              __any_scheduler_detail::__state_model<std::remove_cvref_t<Scheduler>>>(
              static_cast<Scheduler&&>(scheduler))) {}

    any_scheduler(any_scheduler&&) noexcept = default;
    any_scheduler& operator=(any_scheduler&&) noexcept = default;
    any_scheduler(const any_scheduler&) noexcept = default;
    any_scheduler& operator=(const any_scheduler&) noexcept = default;
    ~any_scheduler() = default;

    [[nodiscard]] auto schedule() const noexcept
        -> __any_scheduler_detail::__sender {
        return __any_scheduler_detail::__sender{state_};
    }

    explicit operator bool() const noexcept {
        return static_cast<bool>(state_);
    }

    friend bool operator==(const any_scheduler& lhs, const any_scheduler& rhs) noexcept {
        return lhs.state_ == rhs.state_;
    }

private:
    friend struct __any_scheduler_detail::__scheduler_access;

    explicit any_scheduler(
        std::shared_ptr<__any_scheduler_detail::__state_base> state) noexcept
        : state_(std::move(state)) {}

    std::shared_ptr<__any_scheduler_detail::__state_base> state_;
};

namespace __any_scheduler_detail {

struct __scheduler_access {
    static auto make(std::shared_ptr<__state_base> state) noexcept -> forge::any_scheduler {
        return forge::any_scheduler{std::move(state)};
    }
};

template<class Tag>
    requires std::same_as<Tag, std::execution::set_value_t>
auto __sender::__env::query(std::execution::get_completion_scheduler_t<Tag>) const noexcept -> forge::any_scheduler {
    return __scheduler_access::make(state);
}

template<class Tag, class Env, class... Envs>
    requires (std::same_as<Tag, void> || std::same_as<Tag, std::execution::set_value_t> || std::same_as<Tag, std::execution::set_stopped_t> || std::same_as<Tag, std::execution::set_error_t>)
auto __sender::__env::query(std::execution::get_completion_domain_t<Tag>, Env&& env, Envs&&... envs) const noexcept
    -> decltype(std::execution::get_completion_domain<Tag>(
        std::declval<forge::any_scheduler>(), static_cast<Env&&>(env), static_cast<Envs&&>(envs)...)) {
    return std::execution::get_completion_domain<Tag>(
        __scheduler_access::make(state), static_cast<Env&&>(env), static_cast<Envs&&>(envs)...);
}

} // namespace __any_scheduler_detail

} // namespace forge
