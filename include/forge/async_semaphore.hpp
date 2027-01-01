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

#include <cstddef>
#include <exception>
#include <execution>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <utility>

namespace forge {

// A weighted FIFO admission queue. A grant owns its quota until released.
// Completions run inline, outside the lock, on the thread draining the queue.
class async_semaphore {
    enum class phase { initial, waiting, cancelled, selected };

    struct waiter {
        std::size_t weight;
        void (*complete)(waiter*, bool) noexcept;
        phase status = phase::initial;
        waiter* prev = nullptr;
        waiter* next = nullptr;
    };

    struct queue {
        waiter* head = nullptr;
        waiter* tail = nullptr;

        void push(waiter& item) noexcept {
            item.prev = tail;
            item.next = nullptr;
            if (tail) tail->next = &item;
            else head = &item;
            tail = &item;
        }

        void unlink(waiter& item) noexcept {
            if (item.prev) item.prev->next = item.next;
            else head = item.next;
            if (item.next) item.next->prev = item.prev;
            else tail = item.prev;
        }
    };

    struct state {
        explicit state(std::size_t capacity) : limit(capacity), available(capacity) {}
        const std::size_t limit;
        std::size_t available;
        std::mutex mutex;
        bool closed = false;
        bool draining = false;
        queue pending;
        queue cancelled;

        // Each caller holds a strong reference throughout the drain. A
        // completion can destroy its operation, release a grant, or close us.
        void drain(std::unique_lock<std::mutex> lock) noexcept {
            if (draining) return;
            draining = true;
            for (;;) {
                auto& ready = cancelled.head ? cancelled : pending;
                auto* item = ready.head;
                if (!item) break;
                const bool grant = !closed && item->status == phase::waiting;
                if (grant && item->weight > available) break;
                ready.unlink(*item);
                if (grant) available -= item->weight;
                item->status = phase::selected;
                lock.unlock();
                item->complete(item, grant);
                lock.lock();
            }
            draining = false;
        }

        void submit(waiter& item) noexcept {
            std::unique_lock lock{mutex};
            if (item.status == phase::cancelled) {
                cancelled.push(item);
            } else {
                item.status = phase::waiting;
                pending.push(item);
            }
            drain(std::move(lock));
        }

        void cancel(waiter& item) noexcept {
            std::unique_lock lock{mutex};
            // Registration can invoke this callback before submit().
            if (item.status == phase::initial) {
                item.status = phase::cancelled;
            } else if (item.status == phase::waiting) {
                pending.unlink(item);
                item.status = phase::cancelled;
                cancelled.push(item);
                drain(std::move(lock));
            }
        }

        void give_back(std::size_t weight) noexcept {
            std::unique_lock lock{mutex};
            available += weight;
            drain(std::move(lock));
        }

        void close() noexcept {
            std::unique_lock lock{mutex};
            closed = true;
            drain(std::move(lock));
        }
    };

    template<class R>
    struct operation;

public:
    class [[nodiscard]] permit {
        template<class R>
        friend struct operation;

        std::shared_ptr<state> owner_;
        std::size_t weight_;

        permit(std::shared_ptr<state> owner, std::size_t weight) noexcept
            : owner_(std::move(owner)), weight_(weight) {}

    public:
        permit(permit&& other) noexcept
            : owner_(std::move(other.owner_)), weight_(std::exchange(other.weight_, 0)) {}

        permit& operator=(permit&& other) noexcept {
            if (this == &other) return *this;
            permit old{std::move(*this)};
            owner_ = std::move(other.owner_);
            weight_ = std::exchange(other.weight_, 0);
            return *this;
        }

        ~permit() { release(); }

        [[nodiscard]] auto weight() const noexcept -> std::size_t { return weight_; }

        void release() noexcept {
            if (auto owner = std::move(owner_)) {
                owner->give_back(std::exchange(weight_, 0));
            }
        }
    };

private:
    template<class R>
    struct operation : waiter {
        using operation_state_concept = std::execution::operation_state_tag;

        struct cancel_fn {
            operation* op;
            void operator()() const noexcept {
                auto pin = op->owner;
                pin->cancel(*op);
            }
        };

        using token_type = std::stop_token_of_t<std::execution::env_of_t<R>>;
        std::shared_ptr<state> owner;
        R receiver;
        std::optional<std::stop_callback_for_t<token_type, cancel_fn>> callback;

        operation(std::shared_ptr<state> shared, std::size_t amount, R rcvr)
            : waiter{amount, &finish}, owner(std::move(shared)), receiver(std::move(rcvr)) {}

        operation(const operation&) = delete;
        operation& operator=(const operation&) = delete;

        static void finish(waiter* item, bool grant) noexcept {
            auto& op = *static_cast<operation*>(item);
            op.callback.reset();
            if (grant) {
                std::execution::set_value(std::move(op.receiver), permit{op.owner, op.weight});
            } else {
                std::execution::set_stopped(std::move(op.receiver));
            }
        }

        void start() & noexcept {
            auto pin = owner;
            try {
                auto token = std::get_stop_token(std::execution::get_env(receiver));
                if (token.stop_possible()) callback.emplace(std::move(token), cancel_fn{this});
            } catch (...) {
                std::execution::set_error(std::move(receiver), std::current_exception());
                return;
            }
            pin->submit(*this);
        }
    };

    struct sender {
        using sender_concept = std::execution::sender_tag;
        std::shared_ptr<state> owner;
        std::size_t weight;

        template<class Self, class Env = std::execution::env<> >
        static constexpr auto get_completion_signatures() noexcept
            -> std::execution::completion_signatures<
                std::execution::set_value_t(permit),
                std::execution::set_error_t(std::exception_ptr),
                std::execution::set_stopped_t()> { return {}; }

        template<std::execution::receiver R>
        auto connect(R rcvr) const -> operation<R> {
            return {owner, weight, std::move(rcvr)};
        }
    };

    std::shared_ptr<state> state_;

public:
    explicit async_semaphore(std::size_t capacity) {
        if (!capacity) throw std::invalid_argument("async_semaphore requires positive capacity");
        state_ = std::make_shared<state>(capacity);
    }

    async_semaphore(const async_semaphore&) = delete;
    async_semaphore& operator=(const async_semaphore&) = delete;
    ~async_semaphore() { close(); }

    [[nodiscard]] auto acquire(std::size_t weight) const -> sender {
        if (!weight || weight > state_->limit) {
            throw std::invalid_argument("async_semaphore weight outside [1, capacity]");
        }
        return {state_, weight};
    }

    void close() noexcept {
        auto pin = state_;
        pin->close();
    }
};

} // namespace forge
