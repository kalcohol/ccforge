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

#include <concepts>
#include <functional>
#include <mutex>
#include <type_traits>
#include <utility>

namespace forge {

// Each invocation owns the lock through construction of its return value.
// Pointers, views and other aliases must not escape the critical section.
template<class T, class Mutex = std::mutex>
    requires (std::is_object_v<T> && !std::is_array_v<T> &&
              std::default_initializable<Mutex>)
class synchronized final {
    mutable Mutex mutex_{};
    T value_;

public:
    using value_type = T;
    using mutex_type = Mutex;

    synchronized() requires std::default_initializable<T> : value_{} {}

    explicit synchronized(const T& value) requires std::is_copy_constructible_v<T>
        : value_(value) {}

    explicit synchronized(T&& value) requires std::is_move_constructible_v<T>
        : value_(std::move(value)) {}

    template<class... Args>
        requires std::constructible_from<T, Args...>
    explicit synchronized(std::in_place_t, Args&&... args)
        : value_(std::forward<Args>(args)...) {}

    synchronized(const synchronized&) = delete;
    synchronized& operator=(const synchronized&) = delete;
    synchronized(synchronized&&) = delete;
    synchronized& operator=(synchronized&&) = delete;

    // Deduce cv-qualification before checking the callback. A generic
    // writer need only be invocable for this particular object's value.
    template<class Self, class F>
    decltype(auto) with_lock(this Self&& self, F&& fn)
        requires (std::is_lvalue_reference_v<Self> &&
                  !std::is_volatile_v<std::remove_reference_t<Self>> &&
                  std::invocable<F, decltype((self.value_))> &&
                  !std::is_reference_v<std::invoke_result_t<F, decltype((self.value_))>>) {
        std::lock_guard<Mutex> lock(self.mutex_);
        return std::invoke(std::forward<F>(fn), self.value_);
    }
};

} // namespace forge
