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

#include <forge/async_scope.hpp>
#include <forge/task.hpp>

#include <condition_variable>
#include <cstddef>
#include <exception>
#include <execution>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace forge::recipes {

template<class T>
struct task_completion {
    std::size_t index;
    std::optional<T> value;
    std::exception_ptr error;

    [[nodiscard]] bool stopped() const noexcept { return !value && !error; }
};

namespace unordered_detail {

// Reserve one result slot per admission. A producer links its completed slot
// without allocating or waiting for the consumer to make room.
template<class T>
class arrivals {
public:
    struct slot {
        task_completion<T> result{};
        slot* next = nullptr;
    };

    void publish(slot& item) noexcept {
        {
            std::lock_guard lock{mutex_};
            *tail_ = &item;
            tail_ = &item.next;
        }
        ready_.notify_one();
    }

    auto take() -> slot& {
        std::unique_lock lock{mutex_};
        ready_.wait(lock, [this] { return head_ != nullptr; });
        auto* item = head_;
        head_ = std::exchange(item->next, nullptr);
        if (!head_) tail_ = &head_;
        return *item;
    }

private:
    std::mutex mutex_;
    std::condition_variable ready_;
    slot* head_ = nullptr;
    slot** tail_ = &head_;
};

template<class T>
auto observe(forge::task<T> work, arrivals<T>& ready, typename arrivals<T>::slot& item)
    -> forge::task<void> {
    try {
        auto value = co_await std::execution::stopped_as_optional(std::move(work));
        if (value) item.result.value.emplace(std::move(*value));
    } catch (...) {
        item.result.error = std::current_exception();
    }
    ready.publish(item);
}

} // namespace unordered_detail

// Call from an external thread. next() returns optional<forge::task<T>>.
// consume(task_completion<T>) returns false to stop taking results. In that
// case request stop and return all remaining admissions to the caller.
template<class T, class Next, class Consume>
[[nodiscard]] auto run_bounded_unordered(std::size_t limit, Next next, Consume consume)
    -> std::vector<task_completion<T>> {
    if (!limit) throw std::invalid_argument{"run_bounded_unordered: zero limit"};

    using queue = unordered_detail::arrivals<T>;
    std::vector<typename queue::slot> slots(limit);
    queue ready;
    // On unwinding the scope stops and joins before the slots are released.
    forge::async_scope scope;
    std::size_t admitted = 0;
    std::size_t outstanding = 0;
    bool exhausted = false;
    auto admit = [&](typename queue::slot& item) {
        auto work = std::invoke(next);
        if (!work) {
            exhausted = true;
            return;
        }
        item.result.index = admitted++;
        if (!scope.spawn(unordered_detail::observe(std::move(*work), ready, item))) {
            scope.rethrow_if_error();
            throw std::runtime_error{"run_bounded_unordered: admission failed"};
        }
        ++outstanding;
    };

    for (auto& item : slots) {
        admit(item);
        if (exhausted) break;
    }
    while (outstanding) {
        auto& item = ready.take();
        --outstanding;
        if (!std::invoke(consume, std::move(item.result))) {
            scope.shutdown();
            scope.wait();
            std::vector<task_completion<T>> remaining;
            remaining.reserve(outstanding);
            while (remaining.size() < outstanding)
                remaining.push_back(std::move(ready.take().result));
            return remaining;
        }
        item.result.value.reset();
        item.result.error = {};
        if (!exhausted) admit(item);
    }
    scope.wait();
    scope.rethrow_if_error();
    return {};
}

} // namespace forge::recipes
