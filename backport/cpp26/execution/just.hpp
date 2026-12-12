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
#include "detail/adaptor.hpp"
#include "detail/completion_sites.hpp"

namespace std::execution {

namespace __forge_just {

using __forge_detail::__movable_value;

template<class R, class... Vs>
struct operation : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    [[no_unique_address]] R rcvr_;
    std::tuple<Vs...> values_;

    template<class Tuple>
    operation(R rcvr, Tuple&& vals)
        noexcept(std::is_nothrow_move_constructible_v<R> && noexcept(std::tuple<Vs...>(
            __forge_detail::__allocator_aware_product(
                static_cast<Tuple&&>(vals), rcvr, std::index_sequence_for<Vs...>{}))))
        : rcvr_(std::move(rcvr)), values_(__forge_detail::__allocator_aware_product(
              static_cast<Tuple&&>(vals), rcvr_, std::index_sequence_for<Vs...>{})) {}

    void start() & noexcept {
        std::apply(
            [&](Vs&&... vs) noexcept {
                std::execution::set_value(std::move(rcvr_), static_cast<Vs&&>(vs)...);
            },
            std::move(values_));
    }
};

template<class... Vs>
struct sender {
    using sender_concept = sender_tag;
    std::tuple<Vs...> values_;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept
        -> completion_signatures<set_value_t(Vs...)> {
        return {};
    }

    template<receiver R>
    auto connect(R rcvr) &&
        noexcept(noexcept(operation<R, Vs...>(std::move(rcvr), std::move(values_)))) -> operation<R, Vs...> {
        return operation<R, Vs...>(std::move(rcvr), std::move(values_));
    }

    template<receiver R>
        requires (std::copy_constructible<Vs> && ...)
    auto connect(R rcvr) const&
        noexcept(noexcept(operation<R, Vs...>(std::move(rcvr), values_))) -> operation<R, Vs...> {
        return operation<R, Vs...>(std::move(rcvr), values_);
    }

    // Completion is inline. Only the receiver environment can identify its scheduler.
    auto get_env() const noexcept -> __forge_sites::__inline_attrs<sender> { return {}; }
};

} // namespace __forge_just

struct just_t {
    template<class... Vs>
        requires (__forge_just::__movable_value<Vs> && ...)
    [[nodiscard]] auto operator()(Vs&&... vs) const {
        return __forge_just::sender<std::decay_t<Vs>...>{
            std::tuple<std::decay_t<Vs>...>{std::forward<Vs>(vs)...}};
    }
};

inline constexpr just_t just{};

namespace __forge_just_error {

template<class R, class E>
struct operation : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    [[no_unique_address]] R rcvr_;
    E error_;

    template<class Error>
    operation(R rcvr, Error&& err)
        noexcept(std::is_nothrow_move_constructible_v<R> && noexcept(E(
            __forge_detail::__allocator_aware_forward(static_cast<Error&&>(err), rcvr))))
        : rcvr_(std::move(rcvr)), error_(__forge_detail::__allocator_aware_forward(
              static_cast<Error&&>(err), rcvr_)) {}

    void start() & noexcept {
        std::execution::set_error(std::move(rcvr_), std::move(error_));
    }
};

template<class E>
struct sender {
    using sender_concept = sender_tag;
    E error_;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept
        -> completion_signatures<set_error_t(E)> {
        return {};
    }

    template<receiver R>
    auto connect(R rcvr) &&
        noexcept(noexcept(operation<R, E>(std::move(rcvr), std::move(error_)))) -> operation<R, E> {
        return operation<R, E>(std::move(rcvr), std::move(error_));
    }

    template<receiver R>
        requires std::copy_constructible<E>
    auto connect(R rcvr) const&
        noexcept(noexcept(operation<R, E>(std::move(rcvr), error_))) -> operation<R, E> {
        return operation<R, E>(std::move(rcvr), error_);
    }

    // Completion is inline. Only the receiver environment can identify its scheduler.
    auto get_env() const noexcept -> __forge_sites::__inline_attrs<sender> { return {}; }
};

} // namespace __forge_just_error

struct just_error_t {
    template<class E>
        requires __forge_just::__movable_value<E>
    [[nodiscard]] auto operator()(E&& e) const {
        return __forge_just_error::sender<std::decay_t<E>>{
            std::decay_t<E>(std::forward<E>(e))};
    }
};

inline constexpr just_error_t just_error{};

namespace __forge_just_stopped {

template<class R>
struct operation : __forge_detail::__immovable {
    using operation_state_concept = operation_state_tag;
    [[no_unique_address]] R rcvr_;

    explicit operation(R rcvr) noexcept(std::is_nothrow_move_constructible_v<R>) : rcvr_(std::move(rcvr)) {}

    void start() & noexcept { std::execution::set_stopped(std::move(rcvr_)); }
};

struct sender {
    using sender_concept = sender_tag;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept
        -> completion_signatures<set_stopped_t()> {
        return {};
    }

    template<receiver R>
    auto connect(R rcvr) &&
        noexcept(std::is_nothrow_move_constructible_v<sender> &&
                 noexcept(operation<R>(std::move(rcvr)))) -> operation<R> {
        return operation<R>(std::move(rcvr));
    }

    template<receiver R>
    auto connect(R rcvr) const&
        noexcept(noexcept(operation<R>(std::move(rcvr)))) -> operation<R> {
        return operation<R>(std::move(rcvr));
    }

    // Completion is inline. Only the receiver environment can identify its scheduler.
    auto get_env() const noexcept -> __forge_sites::__inline_attrs<sender> { return {}; }
};

} // namespace __forge_just_stopped

struct just_stopped_t {
    [[nodiscard]] auto operator()() const noexcept {
        return __forge_just_stopped::sender{};
    }
};

inline constexpr just_stopped_t just_stopped{};

} // namespace std::execution
