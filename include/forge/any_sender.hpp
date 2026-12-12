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

#include <forge/execution_extensions.hpp>
#include "detail/completion_meta.hpp"

#include <forge/detail/execution_concepts.hpp>

#include <execution>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <type_traits>
#include <utility>
#include <variant>

namespace forge {

// ──────────────────────────────────────────────────────────────────────────
// any_sender_of<CompletionSignatures>
//
// Narrow type-erased sender extension (forge:: namespace, not std::execution).
// Stores any sender with SBO (64B) + heap fallback for the common "run it now"
// path.
//
// LIMITATION: this is not a general connectable any_sender. It supports a
// single set_value shape, uses sync_wait's error-to-exception mapping,
// and intentionally exposes sync_wait() instead of a receiver-type-erased
// connect().
// ──────────────────────────────────────────────────────────────────────────

// Helper: the value tuple type of a given CompletionSignatures.
template<class CS>
using value_tuple_of_t =
    forge::__detail::meta::single_value_tuple_t<CS>;

template<class CompletionSignatures>
class any_sender_of {
    static constexpr std::size_t kSBOSize  = 64;
    static constexpr std::size_t kSBOAlign = alignof(std::max_align_t);
    using __value_t = value_tuple_of_t<CompletionSignatures>;

    struct __vtable {
        void (*destroy)(void* p) noexcept;
        void (*destroy_heap)(void* p) noexcept;
        void (*move_to)(void* src, void* dst) noexcept;
        // sync_wait path: run the sender, get the value tuple
        std::optional<__value_t> (*do_sync_wait)(void* p);
        bool consuming;
    };

    template<class S>
    struct __stored_sender_ref {
        using sender_concept = std::execution::sender_tag;
        using source_t = std::conditional_t<std::is_copy_constructible_v<S>, S&, S>;

        S* sender;

        template<class Self, class... Envs>
        static constexpr auto get_completion_signatures() noexcept
            -> std::execution::completion_signatures_of_t<source_t, Envs...> {
            return {};
        }

        template<std::execution::receiver R>
        auto connect(R receiver) &&
            -> std::execution::connect_result_t<source_t, R> {
            return std::execution::connect(
                static_cast<source_t&&>(*sender),
                std::move(receiver));
        }
    };

    // Model the public queries of the standard's exposition-only wait environment.
    struct __wait_env {
        std::execution::run_loop* loop;

        auto query(std::execution::get_scheduler_t) const noexcept {
            return loop->get_scheduler();
        }
        auto query(std::execution::get_start_scheduler_t) const noexcept {
            return loop->get_scheduler();
        }
        auto query(std::execution::get_delegation_scheduler_t) const noexcept {
            return loop->get_scheduler();
        }
    };

    struct __wait_state {
        std::execution::run_loop loop;
        std::exception_ptr error;
        std::optional<__value_t> result;
    };

    // Both admission and execution use this receiver, including its environment type.
    struct __wait_receiver {
        using receiver_concept = std::execution::receiver_tag;

        __wait_state* state;

        template<class... Vs>
            requires std::constructible_from<__value_t, Vs...>
        void set_value(Vs&&... values) && noexcept {
            try {
                state->result.emplace(std::forward<Vs>(values)...);
            } catch (...) {
                state->error = std::current_exception();
            }
            state->loop.finish();
        }

        // make_exception_ptr takes the error by value and can copy from its mutable parameter;
        // the exception object must also be copy-initializable from a const lvalue.
        template<class E>
            requires (std::is_convertible_v<E, std::decay_t<E>> &&
                      std::is_convertible_v<std::decay_t<E>&, std::decay_t<E>> &&
                      std::is_convertible_v<const std::decay_t<E>&, std::decay_t<E>>)
        void set_error(E&& error) && noexcept {
            if constexpr (std::same_as<std::decay_t<E>, std::exception_ptr>) {
                state->error = std::forward<E>(error);
            } else if constexpr (std::same_as<std::decay_t<E>, std::error_code>) {
                state->error = std::make_exception_ptr(std::system_error(std::forward<E>(error)));
            } else {
                state->error = std::make_exception_ptr(std::forward<E>(error));
            }
            state->loop.finish();
        }

        void set_stopped() && noexcept { state->loop.finish(); }

        auto get_env() const noexcept -> __wait_env { return {&state->loop}; }
    };

    template<class... Vs>
    using __decayed_tuple = std::tuple<std::decay_t<Vs>...>;

    template<class S>
    static consteval bool __has_exact_sync_wait_result() {
        using stored_ref_t = __stored_sender_ref<S>;
        if constexpr (std::execution::sender_in<stored_ref_t, __wait_env>) {
            using values = std::execution::value_types_of_t<stored_ref_t, __wait_env,
                __decayed_tuple, forge::__detail::meta::type_list>;
            if constexpr (std::same_as<values,
                              forge::__detail::meta::type_list<__value_t>>) {
                return forge::__detail::__sender_to<stored_ref_t, __wait_receiver>;
            }
        }
        return false;
    }

    template<class S>
    static const __vtable* __make_vtable() {
        static const __vtable vt{
            .destroy  = [](void* p) noexcept { static_cast<S*>(p)->~S(); },
            .destroy_heap = [](void* p) noexcept { delete static_cast<S*>(p); },
            .move_to  = [](void* src, void* dst) noexcept {
                ::new(dst) S(std::move(*static_cast<S*>(src)));
            },
            .do_sync_wait = [](void* p) -> std::optional<__value_t> {
                __wait_state state;
                auto op = std::execution::connect(
                    __stored_sender_ref<S>{static_cast<S*>(p)}, __wait_receiver{&state});
                std::execution::start(op);
                state.loop.run();
                if (state.error) {
                    std::rethrow_exception(std::move(state.error));
                }
                return std::move(state.result);
            },
            .consuming = !std::is_copy_constructible_v<S>,
        };
        return &vt;
    }

    alignas(kSBOAlign) unsigned char __buf[kSBOSize]{};
    bool __on_heap = false;
    void* __ptr = nullptr;
    const __vtable* __vt = nullptr;

    void __move_from(any_sender_of&& other) noexcept {
        if (!other.__ptr) return;
        __vt = other.__vt;
        if (!other.__on_heap) {
            other.__vt->move_to(other.__ptr, static_cast<void*>(__buf));
            other.__vt->destroy(other.__ptr);
            __ptr = static_cast<void*>(__buf);
            __on_heap = false;
        } else {
            __ptr = other.__ptr;
            __on_heap = true;
        }
        other.__ptr = nullptr;
        other.__vt = nullptr;
        other.__on_heap = false;
    }

public:
    using sender_concept = std::execution::sender_tag;
    using value_tuple_t  = __value_t;

    any_sender_of() = default;

    // The self-exclusion guard MUST come before the sender<S> check: associated
    // constraints are evaluated left-to-right with short-circuiting, and checking
    // sender<any_sender_of> recurses (sender -> move_constructible -> is_constructible
    // -> this very constructor -> sender ...). Putting the cheap !is_same_v guard
    // first prunes the self type before sender<S> is ever evaluated. (libstdc++
    // tolerated the recursion; libc++/clang-19 diagnoses it as a hard error.)
    template<class S>
        requires (!std::is_same_v<std::remove_cvref_t<S>, any_sender_of>)
              && std::constructible_from<std::remove_cvref_t<S>, S>
              && std::execution::sender<std::remove_cvref_t<S>>
              && (__has_exact_sync_wait_result<std::remove_cvref_t<S>>())
    any_sender_of(S&& sndr) {
        using D = std::remove_cvref_t<S>;
        if constexpr (sizeof(D) <= kSBOSize &&
                      alignof(D) <= kSBOAlign &&
                      std::is_nothrow_move_constructible_v<D>) {
            __ptr = ::new(static_cast<void*>(__buf)) D(std::forward<S>(sndr));
            __on_heap = false;
        } else {
            __ptr = new D(std::forward<S>(sndr));
            __on_heap = true;
        }
        __vt = __make_vtable<D>();
    }

    any_sender_of(any_sender_of&& other) noexcept {
        __move_from(std::move(other));
    }

    any_sender_of& operator=(any_sender_of&& other) noexcept {
        if (this == &other) return *this;
        reset();
        __move_from(std::move(other));
        return *this;
    }

    any_sender_of(const any_sender_of&) = delete;
    any_sender_of& operator=(const any_sender_of&) = delete;

    ~any_sender_of() { reset(); }

    void reset() noexcept {
        if (__ptr && __vt) {
            if (__on_heap) {
                __vt->destroy_heap(__ptr);
            } else {
                __vt->destroy(__ptr);
            }
        }
        __ptr = nullptr;
        __vt  = nullptr;
        __on_heap = false;
    }

    explicit operator bool() const noexcept { return __ptr != nullptr; }

    // Convenience: run sync_wait on the stored sender
    [[nodiscard]] std::optional<value_tuple_t> sync_wait() {
        if (!__ptr) throw std::runtime_error("any_sender_of: empty");
        // A consuming attempt empties storage even if connect or wait throws.
        struct reset_after_wait {
            any_sender_of* self;
            ~reset_after_wait() { if (self) self->reset(); }
        } guard{__vt->consuming ? this : nullptr};
        return __vt->do_sync_wait(__ptr);
    }

    // forge:: extension sender interface
    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept -> CompletionSignatures {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }
};

} // namespace forge
