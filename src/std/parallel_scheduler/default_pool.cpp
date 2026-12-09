#include <execution>

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <thread>

namespace std::execution::__forge_parallel_default {
namespace {

using __proxy = parallel_scheduler_replacement::receiver_proxy;

enum class __phase_t : unsigned char { __idle, __attempting, __ready };

struct __reentry final : std::exception {};
struct __header;

struct __record {
    __record* __next_ = nullptr;
    __header* __hdr_ = nullptr;
};

struct __queue {
    __record* __head_ = nullptr;
    __record* __tail_ = nullptr;

    bool __empty() const noexcept { return __head_ == nullptr; }

    void __append(__record* __first, __record* __last) noexcept {
        (__tail_ ? __tail_->__next_ : __head_) = __first;
        __tail_ = __last;
    }

    __record* __pop_front() noexcept {
        __record* const __rec = __head_;
        __head_ = __rec->__next_;
        if (!__head_) {
            __tail_ = nullptr;
        }
        return __rec;
    }
};

struct __header {
    std::atomic<std::size_t> __cursor_{0};
    std::atomic<std::size_t> __credits_{0};
    bool __stopped_ = false;
    bool __spilled_ = false;
    __proxy* __r_ = nullptr;
    std::size_t __n_ = 0;
    std::size_t __chunk_ = 1;
    std::size_t __k_ = 1;
    __record* __records_ = nullptr;
    void* __base_ = nullptr;

    bool __poll() const noexcept {
        const auto __tok = __r_->template try_query<std::inplace_stop_token>(std::get_stop_token);
        return __tok && __tok->stop_requested();
    }

    void __set_stopped() noexcept { __stopped_ = true; }

    // T10-16: the ordinary operation has one dequeue decision and no claims.
    void __run_claim_free() noexcept {
        if (__poll()) {
            __set_stopped();
        }
    }

    bool __retire() noexcept { return __credits_.fetch_sub(1, std::memory_order_acq_rel) == 1; }

    void __finish() noexcept;

    void __activate() noexcept {
        __run_claim_free();
        if (__retire()) {
            __finish();
        }
    }
};

// The ordinary operation always has exactly one record. sizeof and alignof
// account for header padding and the record without dynamic size arithmetic.
struct __op_block {
    __header __hdr_;
    __record __rec_;
};

__header* __construct_block(void* __base, std::size_t) noexcept {
    auto* const __operation = ::new (__base) __op_block{};
    __operation->__hdr_.__records_ = &__operation->__rec_;
    return &__operation->__hdr_;
}

// T10-31: keep the receiver and spill descriptor off the operation block.
void __header::__finish() noexcept {
    const bool __stopped = __stopped_;
    __proxy* const __r = __r_;
    const bool __spilled = __spilled_;
    void* const __base = __base_;
    const std::size_t __k = __k_;
    __record* const __rec = __records_;
    std::destroy_n(__rec, __k);
    std::destroy_at(this);
    if (__spilled) {
        ::operator delete(__base, std::align_val_t{alignof(__op_block)});
    }
    __stopped ? __r->set_stopped() : __r->set_value();
}

void* __fit(std::span<std::byte> __s, std::size_t __bytes) noexcept {
    auto __space = __s.size();
    if (__space < __bytes) {
        return nullptr;
    }
    void* __base = __s.data();
    return std::align(alignof(__op_block), __bytes, __base, __space);
}

template <class _Policy>
struct __core {
    std::mutex __mtx_;
    std::condition_variable __cv_;
    __queue __queue_;

    [[noreturn]] void __run(std::size_t __index) noexcept {
        for (;;) {
            std::unique_lock __lk{__mtx_};
            while (__queue_.__empty()) {
                _Policy::__observe_park(__index, true);
                __cv_.wait(__lk);
                _Policy::__observe_park(__index, false);
            }
            __record* const __rec = __queue_.__pop_front();
            __lk.unlock();
            __rec->__hdr_->__activate();
        }
    }
};

// Starting a slot constructs its handle in place. Neither a live handle nor
// the raw slot array is ever destroyed, including when detach itself fails.
struct __slot {
    alignas(std::thread) unsigned char __storage_[sizeof(std::thread)];
    std::thread* __handle() noexcept {
        return std::launder(reinterpret_cast<std::thread*>(__storage_));
    }
};

__slot* __allocate_slots(std::size_t __target) {
    return new __slot[__target];
}

template <class _Policy>
struct __thread_policy {
    using __pool_type = __core<_Policy>;

    unsigned int __hc() noexcept { return std::thread::hardware_concurrency(); }

    __pool_type* __make_core(void* __storage) { return ::new (__storage) __pool_type{}; }

    void __launch(__slot& __where, __pool_type& __pool, std::size_t __index,
                  void (*__entry)(__pool_type&, std::size_t) noexcept) {
        ::new (__where.__storage_) std::thread(__entry, std::ref(__pool), __index);
    }

    void __detach(__slot& __where) { __where.__handle()->detach(); }

    void __before_phase_wait() noexcept {}
    void __on_publish() noexcept {}
};

struct __production_policy : __thread_policy<__production_policy> {
    static void __observe_park(std::size_t, bool) noexcept {}
};

template <class _Policy>
std::size_t __sample_target(_Policy& __policy) noexcept {
    const auto __hc = __policy.__hc();
    return __hc < 2 ? 2 : __hc;
}

template <class _Policy>
struct __engine {
    using __pool_type = __core<_Policy>;
    std::atomic<__phase_t> __phase_{__phase_t::__idle};
    std::atomic<std::thread::id> __owner_{};
    _Policy __policy_;
    std::size_t __target_ = 0;
    std::size_t __workers_ = 0;
    __slot* __slots_ = nullptr;
    __pool_type* __core_ = nullptr;
    alignas(__pool_type) unsigned char __core_storage_[sizeof(__pool_type)];

    static void __worker_main(__pool_type& __core, std::size_t __slot) noexcept { __core.__run(__slot); }

    void __publish_ready(std::size_t __private) noexcept {
        __workers_ = __private;
        __phase_.store(__phase_t::__ready, std::memory_order_release);
        __phase_.notify_all();
        __clear_owner();
    }

    void __publish_idle() noexcept {
        __phase_.store(__phase_t::__idle, std::memory_order_release);
        __phase_.notify_all();
        __clear_owner();
    }

    void __clear_owner() noexcept {
        std::thread::id __mine = std::this_thread::get_id();
        const std::thread::id __no_owner{};
        __owner_.compare_exchange_strong(__mine, __no_owner, std::memory_order_relaxed);
    }

    std::size_t __attempt() {
        const std::thread::id __self = std::this_thread::get_id();
        __owner_.store(__self, std::memory_order_relaxed);
        std::size_t __private = 0;
        try {
            if (__target_ == 0) {
                __target_ = __sample_target(__policy_);
            }
            if (__slots_ == nullptr) {
                __slots_ = __allocate_slots(__target_);
            }
            if (__core_ == nullptr) {
                __core_ = __policy_.__make_core(__core_storage_);
            }
            while (__private != __target_) {
                __policy_.__launch(__slots_[__private], *__core_, __private, __worker_main);
                try {
                    __policy_.__detach(__slots_[__private]);
                } catch (...) {
                    // The slot owns the joinable handle until process termination.
                }
                ++__private;
            }
        } catch (...) {
            if (__private != 0) {
                __publish_ready(__private);
            } else {
                __publish_idle();
            }
            throw;
        }
        __publish_ready(__private);
        return __private;
    }

    std::size_t __admit() {
        const std::thread::id __self = std::this_thread::get_id();
        for (;;) {
            __phase_t __seen = __phase_.load(std::memory_order_acquire);
            if (__seen == __phase_t::__idle) {
                if (__phase_.compare_exchange_strong(__seen, __phase_t::__attempting, std::memory_order_acq_rel, std::memory_order_acquire)) {
                    return __attempt();
                }
            }
            if (__seen == __phase_t::__ready) {
                return __workers_;
            }
            if (__seen == __phase_t::__attempting) {
                // Ordered identity reuse is a platform reliance: the old thread's
                // completion precedes every operation of a thread reusing its id.
                if (__owner_.load(std::memory_order_relaxed) == __self) {
                    throw __reentry{};
                }
                __policy_.__before_phase_wait();
                __phase_.wait(__phase_t::__attempting, std::memory_order_acquire);
            }
        }
    }

    __header* __prepare(__proxy& __r, std::span<std::byte> __s, std::size_t __workers,
                        std::size_t& __records) {
        const std::size_t __chunk = 1;
        const std::size_t __quota = 1;
        const std::size_t __k = __quota < __workers ? __quota : __workers;
        const std::size_t __bytes = sizeof(__op_block);
        void* __base = __fit(__s, __bytes);
        const bool __spilled = __base == nullptr;
        if (__spilled) {
            __base = ::operator new(__bytes, std::align_val_t{alignof(__op_block)});
        }
        __header* const __hdr = __construct_block(__base, __k);
        __record* const __rec = __hdr->__records_;
        __hdr->__r_ = &__r;
        __hdr->__n_ = 0;
        __hdr->__chunk_ = __chunk;
        __hdr->__k_ = __k;
        __hdr->__spilled_ = __spilled;
        __hdr->__base_ = __base;
        __hdr->__credits_.store(__k, std::memory_order_relaxed);
        for (std::size_t __i = 0; __i != __k; ++__i) {
            __rec[__i].__hdr_ = __hdr;
            __rec[__i].__next_ = __i + 1 != __k ? __rec + (__i + 1) : nullptr;
        }
        __records = __k;
        return __hdr;
    }

    void __publish(__pool_type& __core, __record* __first, __record* __last) noexcept {
        std::unique_lock __lk{__core.__mtx_};
        __core.__queue_.__append(__first, __last);
        __policy_.__on_publish();
        __lk.unlock();
        __core.__cv_.notify_all();
    }

    void __submit(__proxy& __r, std::span<std::byte> __s) noexcept {
        __record* __first = nullptr;
        __record* __last = nullptr;
        try {
            const std::size_t __workers = __admit();
            std::size_t __records = 0;
            __header* const __hdr = __prepare(__r, __s, __workers, __records);
            __first = __hdr->__records_;
            __last = __first + (__records - 1);
        } catch (...) {
            __r.set_error(std::current_exception());
            return;
        }
        // From the unlock in __publish onward only immortal pool state is used.
        __publish(*__core_, __first, __last);
    }
};

} // namespace
} // namespace std::execution::__forge_parallel_default

#endif
