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

#include <functional>
#include <type_traits>
#include <utility>

namespace forge {

// A synchronous, single-owner cleanup. Arming and transferring the guard
// must not introduce an exception between resource acquisition and cleanup.
template<class F>
    requires (std::is_object_v<F> && std::is_nothrow_invocable_v<F&> &&
              std::is_nothrow_destructible_v<F>)
class [[nodiscard]] scope_exit {
public:
    template<class G>
        requires (!std::is_same_v<std::remove_cvref_t<G>, scope_exit> &&
                  std::is_nothrow_constructible_v<F, G&&>)
    constexpr explicit scope_exit(G&& action) noexcept
        : action_(std::forward<G>(action)) {}

    scope_exit(const scope_exit&) = delete;
    scope_exit& operator=(const scope_exit&) = delete;
    scope_exit& operator=(scope_exit&&) = delete;

    constexpr scope_exit(scope_exit&& other) noexcept
        requires std::is_nothrow_move_constructible_v<F>
        : action_(std::move(other.action_))
        , active_(std::exchange(other.active_, false)) {}

    constexpr ~scope_exit() noexcept {
        if (active_) std::invoke(action_);
    }

    constexpr void release() noexcept { active_ = false; }

private:
    [[no_unique_address]] F action_;
    bool active_ = true;
};

template<class F>
scope_exit(F&&) -> scope_exit<std::decay_t<F>>;

} // namespace forge
