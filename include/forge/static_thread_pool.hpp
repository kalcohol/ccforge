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

#include "resource_policy.hpp"

#include <execution>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace forge {

// Forward declarations
class static_thread_pool;

struct static_thread_pool_options {
    std::size_t thread_count = std::thread::hardware_concurrency();
    std::optional<std::size_t> queue_capacity = std::nullopt;
    std::pmr::memory_resource* memory = default_memory_resource();
};

namespace __pool_detail {

#if defined(FORGE_STATIC_THREAD_POOL_ENABLE_TEST_HOOKS)
inline std::optional<std::size_t> __test_thread_launch_failure_after;

inline void test_fail_thread_launch_after(std::size_t successful_launches) noexcept {
    __test_thread_launch_failure_after = successful_launches;
}

inline void test_reset_thread_launch_failure() noexcept {
    __test_thread_launch_failure_after.reset();
}
#endif

template<class Env>
concept __has_current_scheduler = requires(Env&& e) {
    { auto(std::execution::get_scheduler(static_cast<Env&&>(e))) } noexcept;
};

struct __env {
    static_thread_pool* pool;

    template<class Tag>
        requires std::same_as<Tag, std::execution::set_value_t>
    auto query(std::execution::get_completion_scheduler_t<Tag>) const noexcept;

    template<__has_current_scheduler Env, class... Envs>
    auto query(std::execution::get_completion_scheduler_t<std::execution::set_stopped_t>,
               Env&& env, Envs&&...) const noexcept {
        return std::execution::get_scheduler(static_cast<Env&&>(env));
    }

    template<class Tag, class Env, class... Envs>
        requires (std::same_as<Tag, void> || std::same_as<Tag, std::execution::set_value_t> || std::same_as<Tag, std::execution::set_stopped_t>)
    auto query(std::execution::get_completion_domain_t<Tag>, Env&& env, Envs&&... envs) const noexcept;
};

class __task {
public:
    __task() noexcept = default;

    template<class F>
    static auto make(F&& f, std::pmr::memory_resource* memory) -> __task {
        using model_t = __model<std::decay_t<F>>;
        memory = normalize_memory_resource(memory);
        void* storage = memory->allocate(sizeof(model_t), alignof(model_t));
        try {
            ::new (storage) model_t(static_cast<F&&>(f));
        } catch (...) {
            memory->deallocate(storage, sizeof(model_t), alignof(model_t));
            throw;
        }
        return __task{storage, memory, &__model_ops<std::decay_t<F>>};
    }

    ~__task() noexcept {
        reset();
    }

    __task(__task&& other) noexcept
        : ptr_(std::exchange(other.ptr_, nullptr))
        , memory_(std::exchange(other.memory_, nullptr))
        , ops_(std::exchange(other.ops_, nullptr))
    {}

    auto operator=(__task&& other) noexcept -> __task& {
        if (this == &other) {
            return *this;
        }
        reset();
        ptr_ = std::exchange(other.ptr_, nullptr);
        memory_ = std::exchange(other.memory_, nullptr);
        ops_ = std::exchange(other.ops_, nullptr);
        return *this;
    }

    __task(const __task&) = delete;
    auto operator=(const __task&) -> __task& = delete;

    explicit operator bool() const noexcept {
        return ptr_ != nullptr;
    }

    void operator()() {
        ops_->invoke(ptr_);
    }

    void reset() noexcept {
        if (!ptr_) {
            return;
        }
        ops_->destroy(ptr_, memory_);
        ptr_ = nullptr;
        memory_ = nullptr;
        ops_ = nullptr;
    }

private:
    struct __ops {
        void (*invoke)(void*);
        void (*destroy)(void*, std::pmr::memory_resource*) noexcept;
    };

    template<class F>
    struct __model {
        explicit __model(F&& f)
            : callable(static_cast<F&&>(f)) {}

        F callable;
    };

    template<class F>
    static inline const __ops __model_ops{
        [](void* ptr) {
            std::invoke(static_cast<__model<F>*>(ptr)->callable);
        },
        [](void* ptr, std::pmr::memory_resource* memory) noexcept {
            auto* model = static_cast<__model<F>*>(ptr);
            std::destroy_at(model);
            memory->deallocate(model, sizeof(__model<F>), alignof(__model<F>));
        }};

    __task(void* ptr, std::pmr::memory_resource* memory, const __ops* ops) noexcept
        : ptr_(ptr)
        , memory_(memory)
        , ops_(ops)
    {}

    void* ptr_ = nullptr;
    std::pmr::memory_resource* memory_ = nullptr;
    const __ops* ops_ = nullptr;
};

// Intrusive one-shot registration. All links and keepalive are protected by
// the pool mutex. Extraction transfers keepalive before unlocking; callbacks
// may reuse/destroy the node, so dispatch never touches it after unlocking.
struct __capacity_waiter {
    __capacity_waiter* previous = nullptr;
    __capacity_waiter* next = nullptr;
    std::shared_ptr<void> keepalive;
    void (*notify)(std::shared_ptr<void>, bool) noexcept = nullptr;
};

struct __capacity_notification {
    std::shared_ptr<void> keepalive;
    void (*notify)(std::shared_ptr<void>, bool) noexcept = nullptr;

    void operator()(bool closed) noexcept {
        if (notify) notify(std::move(keepalive), closed);
    }
};

// Mutable pool state shared between the pool handle and its workers. The
// workers capture the owning shared_ptr, so destroying the pool object from
// one of its own worker threads can detach the workers (mirroring
// timer_context) without leaving them referencing freed memory.
struct __pool_state {
    __pool_state(
        std::pmr::memory_resource* memory,
        std::optional<std::size_t> queue_capacity)
        : __memory_(memory)
        , __queue_(memory)
        , __queue_capacity_(queue_capacity)
    {}

    void __shutdown() noexcept {
        {
            std::lock_guard lk{__mtx_};
            // Only the first shutdown caller drains waiters. A stopped
            // completion may reenter shutdown while that drain is in progress.
            if (__stop_) return;
            __stop_ = true;
            __cv_.notify_all();
        }
        for (;;) {
            __capacity_notification notification;
            {
                std::lock_guard lk{__mtx_};
                if (!__waiters_head_) break;
                notification = __take_waiter_locked();
            }
            // Never call strand code while holding the pool mutex.
            notification(true);
        }
    }

    bool __has_capacity_locked() const noexcept {
        return !__queue_capacity_ || __queue_.size() < *__queue_capacity_;
    }

    // Caller may hold the strand mutex: lock ordering is strand -> pool.
    // Even if capacity was released before registration, wake a worker to
    // dispatch the callback; registration never invokes it inline.
    bool __park(__capacity_waiter& node, std::shared_ptr<void> keepalive) noexcept {
        std::lock_guard lk{__mtx_};
        if (__stop_) return false;
        node.keepalive = std::move(keepalive);
        node.previous = __waiters_tail_;
        node.next = nullptr;
        if (__waiters_tail_) __waiters_tail_->next = &node;
        else __waiters_head_ = &node;
        __waiters_tail_ = &node;
        __cv_.notify_one();
        return true;
    }

    // Empty means dispatch already owns this registration (or none exists).
    // The caller releases the returned keepalive outside its strand mutex.
    auto __cancel(__capacity_waiter& node) noexcept -> std::shared_ptr<void> {
        std::lock_guard lk{__mtx_};
        if (!node.keepalive) return {};
        __unlink_waiter_locked(node);
        return std::move(node.keepalive);
    }

    void __unlink_waiter_locked(__capacity_waiter& node) noexcept {
        if (node.previous) node.previous->next = node.next;
        else __waiters_head_ = node.next;
        if (node.next) node.next->previous = node.previous;
        else __waiters_tail_ = node.previous;
        node.previous = node.next = nullptr;
    }

    auto __take_waiter_locked() noexcept -> __capacity_notification {
        auto& node = *__waiters_head_;
        __unlink_waiter_locked(node);
        return {std::move(node.keepalive), node.notify};
    }

    bool __closed() noexcept {
        std::lock_guard lk{__mtx_};
        return __stop_;
    }

    void __wait_idle() noexcept {
        std::unique_lock lk{__mtx_};
        __cv_wait_.wait(lk, [this] {
            return __queue_.empty() && __active_ == 0;
        });
    }

    template<class F>
    bool __submit(F&& task, bool* full = nullptr) {
        std::lock_guard lk{__mtx_};
        if (__stop_) {
            return false;
        }
        if (__queue_capacity_ && __queue_.size() >= *__queue_capacity_) {
            if (full) *full = true;
            return false;
        }
        __queue_.push_back(__task::make(
            static_cast<F&&>(task),
            __memory_));
        ++__active_;
        __cv_.notify_one();
        return true;
    }

    void __run() noexcept {
        while (true) {
            __task task;
            __capacity_notification notification;
            bool notification_closed = false;
            {
                std::unique_lock lk{__mtx_};
                __cv_.wait(lk, [this] {
                    return !__queue_.empty() || __stop_ ||
                        (__waiters_head_ && __has_capacity_locked());
                });
                if (!__queue_.empty()) {
                    task = std::move(__queue_.front());
                    __queue_.pop_front();
                }
                if (__waiters_head_ && (__stop_ || __has_capacity_locked())) {
                    notification = __take_waiter_locked();
                    notification_closed = __stop_;
                    ++__active_;
                }
                if (!task && !notification.notify) break;
            }
            // Callback only enqueues a runner; strand work is never run inline.
            // A concurrent shutdown is observed by that enqueue or by __park.
            notification(notification_closed);
            if (task) {
                try { task(); } catch (...) {}
            }
            {
                std::lock_guard lk{__mtx_};
                __active_ -= (task ? 1 : 0) + (notification.notify ? 1 : 0);
                if (__queue_.empty() && __active_ == 0)
                    __cv_wait_.notify_all();
            }
        }
    }

    std::mutex __mtx_;
    std::condition_variable __cv_;
    std::condition_variable __cv_wait_;
    std::pmr::memory_resource* __memory_;
    std::pmr::deque<__task> __queue_;
    std::optional<std::size_t> __queue_capacity_;
    bool __stop_ = false;
    std::size_t __active_ = 0;
    __capacity_waiter* __waiters_head_ = nullptr;
    __capacity_waiter* __waiters_tail_ = nullptr;
};

template<class R>
struct __op;

struct __sender {
    using sender_concept = std::execution::sender_tag;
    static_thread_pool* pool;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(),
            std::execution::set_stopped_t()> {
        return {};
    }

    auto get_env() const noexcept -> __env {
        return __env{pool};
    }

    template<std::execution::receiver R>
    auto connect(R r) && -> __op<R>;

    template<std::execution::receiver R>
    auto connect(R r) const& -> __op<R>;
};

template<class R>
struct __op {
    using operation_state_concept = std::execution::operation_state_tag;
    __op(__op&&) = delete;
    __op& operator=(__op&&) = delete;
    __op(const __op&) = delete;
    __op& operator=(const __op&) = delete;
    __op(R r, static_thread_pool* p) : __rcvr(std::move(r)), __pool(p) {}

    void start() & noexcept;

    R __rcvr;
    static_thread_pool* __pool;
};

} // namespace __pool_detail

class static_thread_pool {
public:
    using scheduler_concept_tag = std::execution::scheduler_tag;

    struct scheduler {
        using scheduler_concept = std::execution::scheduler_tag;
        template<class Tag>
            requires std::same_as<Tag, std::execution::set_value_t>
        auto query(std::execution::get_completion_scheduler_t<Tag>) const noexcept -> static_thread_pool::scheduler {
            return *this;
        }

        // Pre-stop, rejection and submission failure all deliver in start().
        // Only a value runs on a worker.
        template<__pool_detail::__has_current_scheduler Env, class... Envs>
        auto query(std::execution::get_completion_scheduler_t<std::execution::set_stopped_t>,
                   Env&& env, Envs&&...) const noexcept {
            return std::execution::get_scheduler(static_cast<Env&&>(env));
        }

        template<class Env, class... Envs>
        auto query(std::execution::get_completion_domain_t<std::execution::set_stopped_t>,
                   Env&& env, Envs&&...) const noexcept {
            return std::execution::get_domain(static_cast<Env&&>(env));
        }

        bool operator==(const scheduler&) const noexcept = default;

        auto query(std::execution::get_forward_progress_guarantee_t) const noexcept
            -> std::execution::forward_progress_guarantee {
            return std::execution::forward_progress_guarantee::parallel;
        }

        auto schedule() const noexcept -> __pool_detail::__sender {
            return __pool_detail::__sender{__pool};
        }

        static_thread_pool* __pool; // public for simplicity

        [[nodiscard]] bool closed() const noexcept {
            return __pool->closed();
        }

        auto __capacity_state() const noexcept
            -> std::shared_ptr<__pool_detail::__pool_state> {
            return __pool->__state_;
        }
    };

    explicit static_thread_pool(
        std::size_t thread_count = std::thread::hardware_concurrency())
        : static_thread_pool(static_thread_pool_options{thread_count, std::nullopt})
    {}

    explicit static_thread_pool(static_thread_pool_options options)
        : __state_(std::allocate_shared<__pool_detail::__pool_state>(
              std::pmr::polymorphic_allocator<__pool_detail::__pool_state>{
                  normalize_memory_resource(options.memory)},
              normalize_memory_resource(options.memory),
              options.queue_capacity))
    {
        auto thread_count = options.thread_count;
        if (thread_count == 0) thread_count = 1;
        __threads_.reserve(thread_count);
        try {
            for (std::size_t i = 0; i < thread_count; ++i) {
#if defined(FORGE_STATIC_THREAD_POOL_ENABLE_TEST_HOOKS)
                if (__pool_detail::__test_thread_launch_failure_after == i) {
                    throw std::bad_alloc{};
                }
#endif
                __threads_.emplace_back(
                    [state = __state_] { state->__run(); });
            }
        } catch (...) {
            shutdown();
            for (auto& thread : __threads_) {
                if (thread.joinable()) {
                    thread.join();
                }
            }
            throw;
        }
    }

    ~static_thread_pool() noexcept {
        shutdown();
        // Destroying the pool from one of its own workers (a task that owns
        // the pool, directly or via runtime_context) cannot join that
        // worker: join() would throw resource_deadlock_would_occur out of a
        // noexcept destructor. Detach instead; workers keep the shared
        // state alive, drain the queue, and exit. The memory resource must
        // outlive that detached drain tail, matching the timer_context and
        // io_uring_context poller-thread destruction contracts. Backlog
        // tasks drained after detach must not touch the pool object itself
        // (it no longer exists; only the shared state does). This escape
        // does not extend to resource_context, whose destructor blocks on
        // its scope wait before ever reaching this path.
        const bool from_worker = __called_from_worker();
        for (auto& t : __threads_) {
            if (!t.joinable()) {
                continue;
            }
            if (from_worker) {
                t.detach();
            } else {
                t.join();
            }
        }
    }

    static_thread_pool(const static_thread_pool&) = delete;
    static_thread_pool& operator=(const static_thread_pool&) = delete;
    static_thread_pool(static_thread_pool&&) = delete;
    static_thread_pool& operator=(static_thread_pool&&) = delete;

    void shutdown() noexcept {
        // A synchronous capacity notification can release the pool owner.
        auto state = __state_;
        state->__shutdown();
    }

    [[nodiscard]] bool closed() const noexcept {
        return __state_->__closed();
    }

    void wait() noexcept {
        if (__called_from_worker()) {
            return;
        }
        __state_->__wait_idle();
    }

    [[nodiscard]] scheduler get_scheduler() noexcept {
        return scheduler{this};
    }

    [[nodiscard]] std::size_t thread_count() const noexcept {
        return __threads_.size();
    }

    template<class F>
    bool __submit(F&& task) {
        return __state_->__submit(static_cast<F&&>(task));
    }

private:
    [[nodiscard]] bool __called_from_worker() const noexcept {
        const auto current = std::this_thread::get_id();
        for (const auto& thread : __threads_) {
            if (thread.get_id() == current) {
                return true;
            }
        }
        return false;
    }

    std::shared_ptr<__pool_detail::__pool_state> __state_;
    std::vector<std::thread> __threads_;
};

namespace __pool_detail {

template<class Tag>
    requires std::same_as<Tag, std::execution::set_value_t>
auto __env::query(std::execution::get_completion_scheduler_t<Tag>) const noexcept {
    return static_thread_pool::scheduler{pool};
}

template<class Tag, class Env, class... Envs>
    requires (std::same_as<Tag, void> || std::same_as<Tag, std::execution::set_value_t> || std::same_as<Tag, std::execution::set_stopped_t>)
auto __env::query(std::execution::get_completion_domain_t<Tag>, Env&& env, Envs&&... envs) const noexcept {
    return std::execution::get_completion_domain<Tag>(
        static_thread_pool::scheduler{pool}, static_cast<Env&&>(env), static_cast<Envs&&>(envs)...);
}

} // namespace __pool_detail

// Define __op start after static_thread_pool is complete
namespace __pool_detail {

template<class R>
bool __stop_requested(const R& rcvr) noexcept {
    if constexpr (requires {
                      std::get_stop_token(
                          std::execution::get_env(rcvr));
                  }) {
        return std::get_stop_token(
            std::execution::get_env(rcvr)).stop_requested();
    } else {
        return false;
    }
}

template<class R>
inline void __op<R>::start() & noexcept {
    if (__stop_requested(__rcvr)) {
        std::execution::set_stopped(std::move(__rcvr));
        return;
    }

    try {
        if (!__pool->__submit([this]() noexcept {
            std::execution::set_value(std::move(__rcvr));
        })) {
            std::execution::set_stopped(std::move(__rcvr));
        }
    } catch (...) {
        std::execution::set_stopped(std::move(__rcvr));
    }
}

template<std::execution::receiver R>
inline auto __sender::connect(R r) && -> __op<R> {
    return __op<R>{std::move(r), pool};
}

template<std::execution::receiver R>
inline auto __sender::connect(R r) const& -> __op<R> {
    return __op<R>{std::move(r), pool};
}

} // namespace __pool_detail

} // namespace forge
