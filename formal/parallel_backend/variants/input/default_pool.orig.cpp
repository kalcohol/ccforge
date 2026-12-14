#include <execution>

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)

#include <atomic>
#include <algorithm>
#include <limits>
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
unsigned int __worker_count() noexcept;

namespace {

using __proxy = parallel_scheduler_replacement::receiver_proxy;

enum class __phase_t : unsigned char { __idle, __attempting, __ready };

struct __reentry final : std::exception {};
struct __header;
using __items = parallel_scheduler_replacement::bulk_item_receiver_proxy;

// Only a test policy records transitions. The production policy is stateless.
enum class __point {
    __election, __elected, __published, __unlocked, __taken, __polling, __polled,
    __read_cursor, __read_cancel, __claim, __claimed, __cancel, __cancelled, __mark, __marked,
    __release_credit, __released, __final, __value, __stopped, __error
};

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
    __items* __items_ = nullptr;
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
    template <class _Policy>
    void __run_claim_free() noexcept {
        _Policy::__observe(__point::__polling);
        const bool __stop = __poll();
        _Policy::__observe(__point::__polled, __stop);
        if (__stop) {
            _Policy::__observe(__point::__mark);
            __set_stopped();
            _Policy::__observe(__point::__marked);
        }
    }

    template <class _Policy>
    void __cancel() noexcept {
        std::size_t __b = __cursor_.load(std::memory_order_acquire);
        _Policy::__observe(__point::__read_cancel, __b);
        while (__b != __n_) {
            _Policy::__observe(__point::__cancel, __b, __n_);
            const bool __won = __cursor_.compare_exchange_strong(__b, __n_, std::memory_order_acq_rel, std::memory_order_acquire);
            _Policy::__observe(__point::__cancelled, __b, __won);
            if (__won) {
                _Policy::__observe(__point::__mark);
                __set_stopped();
                _Policy::__observe(__point::__marked);
                return;
            }
        }
    }

    template <class _Policy>
    void __run_bulk() noexcept {
        for (;;) {
            _Policy::__observe(__point::__polling);
            const bool __stop = __poll();
            _Policy::__observe(__point::__polled, __stop);
            if (__stop) {
                __cancel<_Policy>();
                return;
            }
            std::size_t __b = __cursor_.load(std::memory_order_acquire);
            _Policy::__observe(__point::__read_cursor, __b);
            if (__b == __n_) {
                return;
            }
            // Subtract first so the last claim also fits at SIZE_MAX.
            const std::size_t __e = __b + (std::min)(__chunk_, __n_ - __b);
            _Policy::__observe(__point::__claim, __b, __e);
            const bool __won = __cursor_.compare_exchange_strong(__b, __e, std::memory_order_acq_rel, std::memory_order_acquire);
            _Policy::__observe(__point::__claimed, __b, __won);
            if (__won) {
                __items_->execute(__b, __e);
            }
        }
    }

    template <class _Policy>
    bool __retire() noexcept {
        _Policy::__observe(__point::__release_credit);
        const auto __old = __credits_.fetch_sub(1, std::memory_order_acq_rel);
        // A peer can already have freed the block. Only use the saved value.
        _Policy::__observe(__point::__released, __old);
        return __old == 1;
    }

    template <class _Policy>
    void __finish() noexcept;

    template <class _Policy>
    void __activate() noexcept {
        if (__n_ == 0) {
            __run_claim_free<_Policy>();
        } else {
            __run_bulk<_Policy>();
        }
        if (__retire<_Policy>()) {
            _Policy::__observe(__point::__final);
            __finish<_Policy>();
        }
    }
};

// Single-record layout witness for fit and alignment. Both paths start a
// header and a separate contiguous array in the same allocation.
struct __op_block {
    __header __hdr_;
    __record __rec_;
    static std::size_t __size(std::size_t);
};
static_assert(sizeof(__header) % alignof(__record) == 0);
static_assert(sizeof(__op_block) == sizeof(__header) + sizeof(__record));

std::size_t __op_block::__size(std::size_t __k) {
    constexpr auto __limit = (std::numeric_limits<std::size_t>::max)();
    if (__k > (__limit - sizeof(__header)) / sizeof(__record)) {
        throw std::bad_alloc{};
    }
    return sizeof(__header) + __k * sizeof(__record);
}

__header* __construct_block(void* __base, std::size_t __k) noexcept {
    auto* const __tail = static_cast<std::byte*>(__base) + sizeof(__header);
    auto* const __hdr = ::new (__base) __header{};
    __hdr->__records_ = ::new (static_cast<void*>(__tail)) __record[__k]{};
    return __hdr;
}

// T10-31: keep the receiver and spill descriptor off the operation block.
template <class _Policy>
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
    _Policy::__observe(__stopped ? __point::__stopped : __point::__value);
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
    typename _Policy::__condition __cv_;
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
            _Policy::__observe(__point::__taken, __index);
            __lk.unlock();
            __rec->__hdr_->template __activate<_Policy>();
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
    using __condition = std::condition_variable;
    static void __observe(__point, std::size_t = 0, std::size_t = 0) noexcept {}

    unsigned int __hc() noexcept { return __worker_count(); }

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
                _Policy::__observe(__point::__election);
                const bool __won = __phase_.compare_exchange_strong(__seen, __phase_t::__attempting, std::memory_order_acq_rel, std::memory_order_acquire);
                _Policy::__observe(__point::__elected, static_cast<std::size_t>(__seen), __won);
                if (__won) {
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
                        std::size_t& __records, std::size_t __n, __items* __work, bool __chunked) {
        const std::size_t __chunk = __chunked ? (std::max)(std::size_t{1}, (__n / __workers) / 4) : 1;
        const std::size_t __quota = __n == 0 ? 1 : __n / __chunk + (__n % __chunk != 0);
        const std::size_t __k = __quota < __workers ? __quota : __workers;
        const std::size_t __bytes = __op_block::__size(__k);
        void* __base = __fit(__s, __bytes);
        const bool __spilled = __base == nullptr;
        if (__spilled) {
            __base = ::operator new(__bytes, std::align_val_t{alignof(__op_block)});
        }
        __header* const __hdr = __construct_block(__base, __k);
        __record* const __rec = __hdr->__records_;
        __hdr->__r_ = &__r;
        __hdr->__items_ = __work;
        __hdr->__n_ = __n;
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
        _Policy::__observe(__point::__published);
        __lk.unlock();
        _Policy::__observe(__point::__unlocked);
        __core.__cv_.notify_all();
    }

    void __submit(__proxy& __r, std::span<std::byte> __s) noexcept {
        __enqueue(__r, __s, 0, nullptr, false);
    }

    void __submit_bulk(std::size_t __n, __items& __r, std::span<std::byte> __s, bool __chunked) noexcept {
        __enqueue(__r, __s, __n, &__r, __chunked);
    }

    void __enqueue(__proxy& __r, std::span<std::byte> __s, std::size_t __n, __items* __work, bool __chunked) noexcept {
        __record* __first = nullptr;
        __record* __last = nullptr;
        try {
            const std::size_t __workers = __admit();
            std::size_t __records = 0;
            __header* const __hdr = __prepare(__r, __s, __workers, __records, __n, __work, __chunked);
            __first = __hdr->__records_;
            __last = __first + (__records - 1);
        } catch (...) {
            _Policy::__observe(__point::__error);
            __r.set_error(std::current_exception());
            return;
        }
        // From the unlock in __publish onward only immortal pool state is used.
        __publish(*__core_, __first, __last);
    }
};

template <class _Policy>
struct __backend final : parallel_scheduler_replacement::parallel_scheduler_backend {
    __engine<_Policy> engine;

    void schedule(__proxy& __r, std::span<std::byte> __s) noexcept override {
        engine.__submit(__r, __s);
    }

    void schedule_bulk_chunked(std::size_t __n, __items& __r, std::span<std::byte> __s) noexcept override {
        engine.__submit_bulk(__n, __r, __s, true);
    }

    void schedule_bulk_unchunked(std::size_t __n, __items& __r, std::span<std::byte> __s) noexcept override {
        engine.__submit_bulk(__n, __r, __s, false);
    }
};

} // namespace

std::shared_ptr<parallel_scheduler_replacement::parallel_scheduler_backend> __instance() noexcept {
    using __type = __backend<__production_policy>;
    alignas(__type) static unsigned char __storage[sizeof(__type)];
    static auto* const __identity = ::new (__storage) __type{};
    return {std::shared_ptr<void>{}, __identity};
}

} // namespace std::execution::__forge_parallel_default

#endif
