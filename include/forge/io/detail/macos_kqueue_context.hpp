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

#if !defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
#error "forge::io macOS context requires FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND"
#endif

#include <AvailabilityMacros.h>
#include <TargetConditionals.h>
#include <fcntl.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <unistd.h>

#if !TARGET_OS_OSX || TARGET_OS_MACCATALYST || TARGET_OS_SIMULATOR || \
    !defined(__arm64__) || defined(__arm64e__) || __MAC_OS_X_VERSION_MIN_REQUIRED < 120000
#error "forge::io kqueue requires native arm64 macOS with deployment target 12.0 or newer"
#endif
#if !defined(MSG_NOSIGNAL) || !defined(MSG_DONTWAIT)
#error "forge::io kqueue requires the Darwin socket flags MSG_NOSIGNAL and MSG_DONTWAIT"
#endif

#include "../error.hpp"
#include "../../resource_policy.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <climits>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <execution>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace forge::io {

struct context_options {
    std::pmr::memory_resource* memory = forge::default_memory_resource();
    std::size_t max_events = 64;
};

namespace kqueue_detail {

// Internal substitution point for tests. No process-wide hooks.
struct system_calls {
    decltype(&::kqueue) create = &::kqueue;
    decltype(&::kevent64) events = &::kevent64;
    decltype(&::recv) receive = &::recv;
    decltype(&::send) send = &::send;
    std::optional<timespec> fallback = timespec{0, 100'000'000};
};

inline int validate(int fd) noexcept {
    const int flags = ::fcntl(fd, F_GETFL);
    if (flags < 0) return errno;
    if (!(flags & O_NONBLOCK)) return EINVAL;

    int type = 0;
    socklen_t length = sizeof(type);
    if (::getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &length) < 0) return errno;
    if (type != SOCK_STREAM) return EOPNOTSUPP;

    sockaddr_storage address{};
    length = sizeof(address);
    int error = 0;
    if (::getpeername(fd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
        error = errno;
        length = sizeof(address);
        if (::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &length) < 0) {
            return errno;
        }
    }
    // An unnamed socketpair has no full pathname. After a peer close,
    // getpeername may report EINVAL even while tail bytes are readable.
    if (length < offsetof(sockaddr, sa_family) + sizeof(sa_family_t) ||
        address.ss_family != AF_UNIX) {
        return EOPNOTSUPP;
    }
    return error == EINVAL ? 0 : error;
}

struct transfer {
    int fd;
    std::int16_t filter;
    std::span<std::byte> input;
    std::span<const std::byte> output;

    [[nodiscard]] bool empty() const noexcept {
        return input.empty() && output.empty();
    }

    [[nodiscard]] auto perform(const system_calls& calls) const noexcept -> ssize_t {
        if (filter == EVFILT_READ) {
            return calls.receive(fd, input.data(),
                std::min<std::size_t>(input.size(), INT_MAX), MSG_DONTWAIT);
        }
        return calls.send(fd, output.data(),
            std::min<std::size_t>(output.size(), INT_MAX), MSG_DONTWAIT | MSG_NOSIGNAL);
    }
};

struct result {
    // No error and no byte count denotes stopped. Zero bytes is a value.
    std::optional<std::size_t> count;
    int error = 0;
};

struct state;
struct record;

struct request_stop {
    state* owner;
    record* item;
    void operator()() const noexcept;
};

using record_ptr = std::shared_ptr<record>;

enum class phase { idle, waiting, transferring, queued, delivering, finished };

struct record {
    explicit record(transfer op) noexcept : io(op) {}
    virtual ~record() = default;
    virtual void unregister_stop() noexcept = 0;
    virtual void deliver(result outcome, std::exception_ptr exception = {}) noexcept = 0;

    const transfer io;
    std::atomic<bool> stop{false};

    // The mutex protects the fields below. A queued item no longer owns
    // a direction slot. A transferring item still owns one.
    phase status = phase::idle;
    std::uint64_t ticket = 0;
    bool abandoned = false;
    record_ptr next;
    int queued_error = 0;
};

template<class R>
struct receiver_record final : record {
    receiver_record(transfer op, R receiver)
        : record(op), rcvr(std::move(receiver)) {}

    void unregister_stop() noexcept override {
        callback.reset();
    }

    void deliver(result outcome, std::exception_ptr exception = {}) noexcept override {
        unregister_stop();
        if (outcome.error) {
            try {
                throw std::system_error{outcome.error, std::generic_category(), "forge::io kqueue"};
            } catch (...) {
                exception = std::current_exception();
            }
        }
        if (exception) {
            std::execution::set_error(std::move(rcvr), std::move(exception));
        } else if (outcome.count) {
            std::execution::set_value(std::move(rcvr), std::move(*outcome.count));
        } else {
            std::execution::set_stopped(std::move(rcvr));
        }
    }

    using token_type = std::remove_cvref_t<decltype(
        std::get_stop_token(std::execution::get_env(std::declval<const R&>())))>;
    R rcvr;
    std::optional<std::stop_callback_for_t<token_type, request_stop>> callback;
};

struct state {
    explicit state(context_options options, system_calls calls = {})
        : memory(forge::normalize_memory_resource(options.memory))
        , calls_(calls), slots_(memory), events_(memory) {
        if (options.max_events > INT_MAX) {
            throw std::length_error{"forge::io max_events exceeds INT_MAX"};
        }
        events_.resize(std::max<std::size_t>(1, options.max_events));
        queue_ = calls_.create();
        if (queue_ < 0) {
            throw std::system_error{errno, std::generic_category(), "kqueue"};
        }
        const int error = ::fcntl(queue_, F_SETFD, FD_CLOEXEC) < 0
            ? errno : change(0, EVFILT_USER, EV_ADD | EV_CLEAR);
        if (error) {
            ::close(queue_);
            throw std::system_error{error, std::generic_category(), "kqueue setup"};
        }
    }

    ~state() { ::close(queue_); }

    state(const state&) = delete;
    auto operator=(const state&) -> state& = delete;

    std::pmr::memory_resource* const memory;

    [[nodiscard]] bool closed() noexcept {
        std::lock_guard lock{mutex_};
        return closed_;
    }

    // Empty optional transfers completion responsibility to the worker.
    auto submit(const record_ptr& item) -> std::optional<result> {
        const auto& io = item->io;
        const int error = validate(io.fd);
        std::lock_guard lock{mutex_};
        if (closed_ || item->stop.load()) return result{};
        if (error) return result{{}, error};
        if (!next_ticket_) return result{{}, EOVERFLOW};
        const auto [it, inserted] = slots_.try_emplace(key{io.fd, io.filter}, item);
        if (!inserted) return result{{}, EINPROGRESS};
        item->ticket = next_ticket_++;
        if (int err = change(io.fd, io.filter, EV_ADD, item->ticket)) {
            slots_.erase(it);
            // An interrupted change may already have been applied.
            if (err == EINTR) remove_watch(io);
            return result{{}, err};
        }
        item->status = phase::waiting;
        return {};
    }

    void cancel(int fd) noexcept {
        std::lock_guard lock{mutex_};
        // Select both directions at the same point. A deletion failure
        // closes admission but cannot change the second selected outcome.
        const int selected_error = stopping_ ? 0 : failure_;
        for (auto filter : {EVFILT_READ, EVFILT_WRITE}) {
            auto it = slots_.find(key{fd, filter});
            if (it == slots_.end()) continue;
            if (it->second->status == phase::transferring) {
                // A completed syscall wins. This affects only an EINTR retry.
                it->second->stop.store(true);
            } else {
                enqueue(it, selected_error);
            }
        }
        wake();
    }

    void close(bool stop) noexcept {
        std::lock_guard lock{mutex_};
        closed_ = true;
        if (stop && !failure_) stopping_ = true;
        wake();
    }

    void notify_stop() noexcept {
        stop_pending_.store(true);
        wake();
    }

    void abandon(record& item) noexcept {
        std::unique_lock lock{mutex_};
        switch (item.status) {
        case phase::idle:
        case phase::finished:
            return;
        case phase::waiting:
            remove_watch(item.io);
            slots_.erase(key{item.io.fd, item.io.filter});
            if (closed_) wake();
            break;
        case phase::queued: {
            // Do not wait for a sibling later in the worker's own queue.
            auto* link = &pending_;
            record* previous = nullptr;
            while (link->get() != &item) {
                previous = link->get();
                link = &previous->next;
            }
            *link = std::move(item.next);
            if (tail_ == &item) tail_ = previous;
            break;
        }
        case phase::transferring:
            item.abandoned = true;
            item.stop.store(true);
            [[fallthrough]];
        case phase::delivering:
            if (!on_worker()) {
                finished_.wait(lock, [&] { return item.status == phase::finished; });
            }
            return;
        }
        item.status = phase::finished;
        lock.unlock();
        item.unregister_stop();
    }

    [[nodiscard]] bool on_worker() const noexcept { return worker_ == this; }

    void run() noexcept {
        worker_ = this;
        for (;;) {
            // Bound the number of queued completions before polling for IO.
            for (std::size_t n = 0; n != events_.size(); ++n) {
                record_ptr item;
                {
                    std::lock_guard lock{mutex_};
                    if (stopping_ || failure_ || stop_pending_.exchange(false)) {
                        collect_stops();
                    }
                    if (!pending_) break;
                    item = std::move(pending_);
                    pending_ = std::move(item->next);
                    if (!pending_) tail_ = nullptr;
                    item->status = phase::delivering;
                }
                finish(item, result{{}, item->queued_error});
            }

            constexpr timespec immediate{};
            const auto* timeout = calls_.fallback ? &*calls_.fallback : nullptr;
            {
                std::lock_guard lock{mutex_};
                if (closed_ && slots_.empty() && !pending_) break;
                if (failure_) continue;
                if (pending_) timeout = &immediate;
            }
            const int count = calls_.events(queue_, nullptr, 0, events_.data(),
                static_cast<int>(events_.size()), 0, timeout);
            if (count < 0) {
                const int error = errno;
                if (error != EINTR) {
                    std::lock_guard lock{mutex_};
                    fail(error);
                }
                continue;
            }
            for (int i = 0; i < count; ++i) process(events_[i]);
        }
        worker_ = nullptr;
    }

private:
    using key = std::pair<int, std::int16_t>;
    using registry = std::pmr::map<key, record_ptr>;
    inline static thread_local const state* worker_ = nullptr;
    const system_calls calls_;
    int queue_ = -1;
    std::mutex mutex_;
    std::condition_variable finished_;
    registry slots_;
    std::pmr::vector<kevent64_s> events_;
    std::uint64_t next_ticket_ = 1;
    std::atomic<bool> stop_pending_{false};
    bool closed_ = false;
    bool stopping_ = false;
    int failure_ = 0;
    record_ptr pending_;
    record* tail_ = nullptr;

    int change(int fd, std::int16_t filter, std::uint16_t flags,
               std::uint64_t ticket = 0, std::uint32_t fflags = 0) const noexcept {
        kevent64_s event{};
        event.ident = fd;
        event.filter = filter;
        event.flags = flags;
        event.udata = ticket;
        event.fflags = fflags;
        return calls_.events(queue_, &event, 1, nullptr, 0, 0, nullptr) < 0 ? errno : 0;
    }

    void wake() const noexcept {
        // User notifications coalesce. State persists even on notification
        // failure, in which case the finite wait is the fallback.
        (void)change(0, EVFILT_USER, 0, 0, NOTE_TRIGGER);
    }

    void fail(int error) noexcept {
        if (!failure_) {
            failure_ = error;
            closed_ = true;
            wake();
        }
    }

    void remove_watch(const transfer& io) noexcept {
        const int err = change(io.fd, io.filter, EV_DELETE);
        if (err && err != ENOENT) fail(err);
    }

    // Transfer ownership from the registry without allocating on stop.
    void enqueue(registry::iterator it, int error) noexcept {
        auto item = std::move(it->second);
        slots_.erase(it);
        remove_watch(item->io);
        item->status = phase::queued;
        item->queued_error = error;
        auto* raw = item.get();
        (tail_ ? tail_->next : pending_) = std::move(item);
        tail_ = raw;
    }

    void collect_stops() noexcept {
        for (auto it = slots_.begin(); it != slots_.end();) {
            auto current = it++;
            if (stopping_ || failure_ || current->second->stop.load()) {
                enqueue(current, stopping_ || current->second->stop.load() ? 0 : failure_);
            }
        }
    }

    void process(const kevent64_s& event) noexcept {
        if (event.filter == EVFILT_USER && !(event.flags & EV_ERROR)) return;
        record_ptr item;
        int watch_error = 0;
        {
            std::lock_guard lock{mutex_};
            if ((event.flags & EV_ERROR) ||
                (event.filter != EVFILT_READ && event.filter != EVFILT_WRITE)) {
                fail(event.data > 0 && event.data <= INT_MAX ? static_cast<int>(event.data) : EIO);
                return;
            }
            if (failure_ || event.ident > INT_MAX) return;
            auto it = slots_.find(key{static_cast<int>(event.ident), event.filter});
            if (it == slots_.end() || it->second->ticket != event.udata) return;
            item = it->second;
            if (stopping_ || item->stop.load()) {
                enqueue(it, 0);
                return;
            }
            remove_watch(item->io);
            if (failure_) {
                watch_error = failure_;
                item->status = phase::delivering;
                slots_.erase(it);
            } else {
                item->status = phase::transferring;
            }
        }
        if (watch_error) {
            finish(item, result{{}, watch_error});
            return;
        }

        result outcome;
        for (;;) {
            const auto n = item->io.perform(calls_);
            if (n >= 0) {
                outcome.count = static_cast<std::size_t>(n);
                break;
            }
            const int error = errno;
            if (error != EINTR) {
                outcome.error = error;
                break;
            }
            std::lock_guard lock{mutex_};
            if (stopping_ || item->stop.load()) break;
            if (failure_) {
                outcome.error = failure_;
                break;
            }
        }
        {
            std::lock_guard lock{mutex_};
            slots_.erase(key{item->io.fd, item->io.filter});
            item->status = phase::delivering;
        }
        finish(item, outcome);
    }

    void finish(const record_ptr& item, result outcome) noexcept {
        if (item->abandoned) {
            item->unregister_stop();
        } else {
            item->deliver(outcome);
        }
        {
            std::lock_guard lock{mutex_};
            item->status = phase::finished;
        }
        finished_.notify_all();
    }
};

inline void request_stop::operator()() const noexcept {
    // Delivery and abandonment both unregister before releasing the owner
    // or the record. No user completion runs from a stop callback.
    item->stop.store(true);
    owner->notify_stop();
}

template<class R>
class operation {
public:
    using operation_state_concept = std::execution::operation_state_tag;

    operation(std::shared_ptr<state> owner, transfer io, R rcvr)
        : owner_(std::move(owner))
        , item_(std::allocate_shared<receiver_record<R>>(
              std::pmr::polymorphic_allocator<receiver_record<R>>{
                  owner_ ? owner_->memory : forge::default_memory_resource()},
              io, std::move(rcvr))) {}

    operation(const operation&) = delete;
    auto operator=(const operation&) -> operation& = delete;

    ~operation() {
        if (started_ && owner_) owner_->abandon(*item_);
    }

    void start() & noexcept {
        started_ = true;
        // Completion can release this operation, even before submit returns.
        auto owner = owner_;
        auto item = item_;
        try {
            auto token = std::get_stop_token(std::execution::get_env(std::as_const(item->rcvr)));
            if (token.stop_requested()) {
                item->deliver({});
            } else if (item->io.empty()) {
                item->deliver(result{0});
            } else if (!owner || owner->closed()) {
                item->deliver({});
            } else {
                if (token.stop_possible()) {
                    item->callback.emplace(std::move(token), request_stop{owner.get(), item.get()});
                }
                if (auto outcome = owner->submit(item)) {
                    item->deliver(*outcome);
                }
            }
        } catch (...) {
            item->deliver({}, std::current_exception());
        }
    }

private:
    std::shared_ptr<state> owner_;
    std::shared_ptr<receiver_record<R>> item_;
    bool started_ = false;
};

struct sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(std::size_t),
            std::execution::set_error_t(std::exception_ptr),
            std::execution::set_stopped_t()> {
        return {};
    }

    std::shared_ptr<state> owner;
    transfer io;

    auto get_env() const noexcept -> forge::empty_env { return {}; }

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> operation<R> {
        return {std::move(owner), io, std::move(rcvr)};
    }

    template<std::execution::receiver R>
    auto connect(R rcvr) const& -> operation<R> {
        return {owner, io, std::move(rcvr)};
    }
};

} // namespace kqueue_detail

class context {
public:
    explicit context(context_options options = {})
        : state_(std::allocate_shared<kqueue_detail::state>(
              std::pmr::polymorphic_allocator<kqueue_detail::state>{
                  forge::normalize_memory_resource(options.memory)}, options))
        , worker_([owner = state_] { owner->run(); }) {}

    context(const context&) = delete;
    auto operator=(const context&) -> context& = delete;

    ~context() noexcept {
        shutdown();
        if (state_->on_worker()) {
            worker_.detach();
        } else {
            wait();
        }
    }

    [[nodiscard]] auto async_read_some(int fd, std::span<std::byte> buffer) {
        return kqueue_detail::sender{state_, {fd, EVFILT_READ, buffer, {}}};
    }

    [[nodiscard]] auto async_write_some(int fd, std::span<const std::byte> buffer) {
        return kqueue_detail::sender{state_, {fd, EVFILT_WRITE, {}, buffer}};
    }

    [[nodiscard]] auto async_read_some_typed(int fd, std::span<std::byte> buffer) {
        return typed_detail::size_sender(async_read_some(fd, buffer));
    }

    [[nodiscard]] auto async_write_some_typed(int fd, std::span<const std::byte> buffer) {
        return typed_detail::size_sender(async_write_some(fd, buffer));
    }

    void cancel(int fd) noexcept { state_->cancel(fd); }
    void close() noexcept { state_->close(false); }
    void request_stop() noexcept { state_->close(true); }
    void shutdown() noexcept { request_stop(); }

    void wait() noexcept {
        if (!state_->on_worker() && worker_.joinable()) worker_.join();
    }

private:
    std::shared_ptr<kqueue_detail::state> state_;
    std::thread worker_;
};

} // namespace forge::io
