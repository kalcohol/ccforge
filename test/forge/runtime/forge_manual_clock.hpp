#pragma once

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <execution>
#include <optional>
#include <stop_token>
#include <utility>

namespace forge_test {

// The driver owns this clock and every stop request. Receivers may enqueue
// timers, but only the driver advances time, never from inside a completion.
// Equal deadlines keep registration order. The clock outlives all operations.
class manual_clock {
public:
    using duration = std::chrono::milliseconds;
    using time_point = std::chrono::time_point<std::chrono::steady_clock, duration>;

private:
    struct event {
        void (*complete)(event&, bool) noexcept;
        time_point deadline{};
        event* next = nullptr;
        event** link = nullptr;
        bool cancelled = false;

        void unlink() noexcept {
            if (!link) return;
            *link = next;
            if (next) next->link = link;
            link = nullptr;
        }
    };

    time_point now_{};
    event* pending_ = nullptr;
    bool closed_ = false;

    time_point after(duration d) const noexcept {
        return now_ + std::clamp(d, duration::zero(), time_point::max() - now_);
    }

    void enqueue(event& item) noexcept {
        auto** p = &pending_;
        while (*p && (*p)->deadline <= item.deadline) p = &(*p)->next;
        item.link = p;
        item.next = *p;
        if (*p) (*p)->link = &item.next;
        *p = &item;
    }

    struct cancel {
        event* item;
        void operator()() const noexcept { item->cancelled = true; }
    };

    template<class R>
    struct operation : event {
        using operation_state_concept = std::execution::operation_state_tag;
        using token_type = std::stop_token_of_t<std::execution::env_of_t<R>>;
        manual_clock* clock;
        duration when;
        bool absolute;
        R receiver;
        std::optional<std::stop_callback_for_t<token_type, cancel>> callback;

        operation(manual_clock* owner, duration d, bool at, R r)
            : event{&finish}, clock(owner), when(d), absolute(at), receiver(std::move(r)) {}
        operation(const operation&) = delete;
        operation& operator=(const operation&) = delete;
        ~operation() { unlink(); }

        static void finish(event& item, bool stopped) noexcept {
            auto& op = static_cast<operation&>(item);
            op.callback.reset();
            // The completion may destroy this operation and the receiver's stop source.
            if (stopped) std::execution::set_stopped(std::move(op.receiver));
            else std::execution::set_value(std::move(op.receiver));
        }

        void start() & noexcept {
            deadline = absolute ? time_point(when) : clock->after(when);
            if (!clock->closed_) {
                try {
                    auto token = std::get_stop_token(std::execution::get_env(receiver));
                    if (token.stop_possible()) callback.emplace(std::move(token), cancel{this});
                } catch (...) {
                    cancelled = true; // Same completion set as timer_context.
                }
                if (!cancelled) return clock->enqueue(*this);
            }
            finish(*this, true);
        }
    };

    struct timer_sender {
        using sender_concept = std::execution::sender_tag;
        manual_clock* clock;
        duration when;
        bool absolute = false;

        template<class Self, class Env = std::execution::env<>>
        static constexpr auto get_completion_signatures() noexcept
            -> std::execution::completion_signatures<
                std::execution::set_value_t(), std::execution::set_stopped_t()> {
            return {};
        }

        auto get_env() const noexcept -> std::execution::env<> { return {}; }

        template<std::execution::receiver R>
        auto connect(R r) const -> operation<R> {
            return {clock, when, absolute, std::move(r)};
        }
    };

public:
    manual_clock() = default;
    manual_clock(const manual_clock&) = delete;
    manual_clock& operator=(const manual_clock&) = delete;
    ~manual_clock() { assert(!pending_); }

    auto schedule_after(duration delay) noexcept -> timer_sender {
        return {this, delay};
    }
    auto schedule_at(time_point when) noexcept -> timer_sender {
        return {this, std::max(now_, when).time_since_epoch(), true};
    }
    void request_stop() noexcept { closed_ = true; }
    bool empty() const noexcept { return !pending_; }
    time_point now() const noexcept { return now_; }
    // Advance the observation time without running completions.
    void elapse(duration d) noexcept { now_ = after(d); }

    // Observe pending stops before due values, including stops on distant timers.
    bool step() noexcept {
        auto* item = pending_;
        while (item && !closed_ && !item->cancelled) item = item->next;
        const bool stopped = item != nullptr;
        if (!stopped) {
            if (!pending_ || pending_->deadline > now_) return false;
            item = pending_;
        }
        item->unlink();
        item->complete(*item, stopped);
        return true;
    }

    std::size_t run_ready() noexcept {
        std::size_t count = 0;
        while (step()) ++count;
        return count;
    }

    // Visit each deadline so work scheduled by a completion sees the right time.
    void advance(duration elapsed) noexcept {
        const auto target = after(elapsed);
        while (pending_) {
            if (step()) continue;
            if (pending_->deadline > target) break;
            now_ = pending_->deadline;
        }
        now_ = target;
    }
};

} // namespace forge_test
