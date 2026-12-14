#include "test_execution_parallel_backend_support.hpp"
#include "test_execution_parallel_backend_worker_identity.hpp"

// The fixture target alone adds this include directory. No other runtime test
// TU sees the engine definitions or creates a backend identity.
#include "default_pool.cpp"
#include "test_execution_parallel_backend_protocol.hpp"

namespace parallel_backend_test {
namespace {

using namespace std::execution::__forge_parallel_default;

constinit policy controls{};
constinit std::atomic<std::size_t> identities{0};
constinit std::atomic<std::size_t> samples{0};
constinit std::atomic<unsigned> sampled_count{0};
constinit std::atomic<std::size_t> core_attempts{0};
constinit std::atomic<std::size_t> cores{0};
constinit std::atomic<std::size_t> launches{0};
constinit std::atomic<std::size_t> started{0};
constinit std::atomic<std::size_t> detach_attempts{0};
constinit std::atomic<std::size_t> publications{0};
constinit std::atomic<const void*> slot_zero[2]{};
constinit std::size_t parked = 0; // protected by the fixture core's queue mutex

constexpr auto relaxed = std::memory_order_relaxed;
struct test_policy;
using test_core = __core<test_policy>;
using entry_point = void (*)(test_core&, std::size_t) noexcept;
constinit std::atomic<entry_point> worker_entry{nullptr};

void run_worker(test_core& pool, std::size_t index) noexcept {
    // The engine worker never returns, so this record stays live, including
    // during exit. A synchronous error in an exit handler must not read TLS.
    worker_identity current;
    publish_worker(current);
    worker_entry.load(relaxed)(pool, index);
}

struct test_policy : __thread_policy<test_policy> {
    using base = __thread_policy<test_policy>;

    // The attempt owner launches and detaches one slot at a time.
    std::atomic<const __slot*> detach_eligible{nullptr};

    unsigned int __hc() noexcept {
        samples.fetch_add(1, relaxed);
        const auto count = controls.hc ? controls.hc() : base::__hc();
        sampled_count.store(count, relaxed);
        return count;
    }

    test_core* __make_core(void* storage) {
        const auto call = core_attempts.fetch_add(1, relaxed);
        if (controls.make_core) {
            controls.make_core(call);
        }
        auto* result = base::__make_core(storage);
        cores.fetch_add(1, relaxed);
        return result;
    }

    void __launch(__slot& where, test_core& pool, std::size_t index, entry_point entry) {
        const auto call = launches.fetch_add(1, relaxed);
        if (index == 0 && call < 2) {
            slot_zero[call].store(&where, relaxed);
        }
        if (controls.launch) {
            controls.launch(index, call);
        }
        worker_entry.store(entry, relaxed);
        base::__launch(where, pool, index, run_worker);
        detach_eligible.store(&where, relaxed);
        started.fetch_add(1, relaxed);
    }

    void __detach(__slot& where) {
        require(detach_eligible.exchange(nullptr, relaxed) == &where,
                "detach on a slot that was not launched or was already detached");
        const auto call = detach_attempts.fetch_add(1, relaxed);
        if (controls.detach) {
            controls.detach(call);
        }
        base::__detach(where);
    }

    void __before_phase_wait() noexcept {
        if (controls.before_wait) {
            controls.before_wait();
        }
    }

    void __on_publish() noexcept {
        publications.fetch_add(1, relaxed);
    }

    static void __observe_park(std::size_t, bool parking) noexcept {
        if (parking) {
            ++parked;
        } else {
            --parked;
        }
    }
};

using fixture_backend = __backend<test_policy>;

constinit std::atomic<fixture_backend*> observed_identity{nullptr};

fixture_backend* instance() noexcept {
    alignas(fixture_backend) static unsigned char storage[sizeof(fixture_backend)];
    static auto* const identity = [] {
        auto* result = ::new (storage) fixture_backend{};
        identities.fetch_add(1, relaxed);
        observed_identity.store(result, std::memory_order_release);
        return result;
    }();
    return identity;
}

} // namespace

void configure(policy value) noexcept {
    controls = value;
}

std::shared_ptr<backend> query() noexcept {
    return {std::shared_ptr<void>{}, instance()};
}

std::shared_ptr<backend> frontend_query() noexcept {
    if (controls.frontend) {
        return {std::shared_ptr<void>{}, controls.frontend};
    }
    return query();
}

counters inspect() noexcept {
    auto current = phase::idle;
    std::size_t workers = 0;
    if (const auto* identity = observed_identity.load(std::memory_order_acquire)) {
        switch (identity->engine.__phase_.load(std::memory_order_acquire)) {
        case __phase_t::__idle:
            break;
        case __phase_t::__attempting:
            current = phase::attempting;
            break;
        case __phase_t::__ready:
            current = phase::ready;
            workers = identity->engine.__workers_;
            break;
        }
    }
    return {identities.load(relaxed), samples.load(relaxed), core_attempts.load(relaxed),
            cores.load(relaxed), launches.load(relaxed), started.load(relaxed),
            detach_attempts.load(relaxed), publications.load(relaxed), current, workers, sampled_count.load(relaxed)};
}

bool is_reentry(const std::exception_ptr& error) noexcept {
    if (error) {
        try {
            std::rethrow_exception(error);
        } catch (const __reentry&) {
            return true;
        } catch (...) {
        }
    }
    return false;
}

bool idle_and_parked(std::size_t count) noexcept {
    auto* const identity = observed_identity.load(std::memory_order_acquire);
    if (!identity || identity->engine.__phase_.load(std::memory_order_acquire) != __phase_t::__ready) {
        return false;
    }
    auto& pool = *identity->engine.__core_;
    const std::lock_guard lock{pool.__mtx_};
    return pool.__queue_.__empty() && parked == count;
}

std::size_t queued_records() noexcept {
    const auto* identity = observed_identity.load(std::memory_order_acquire);
    if (!identity || identity->engine.__phase_.load(std::memory_order_acquire) != __phase_t::__ready) {
        std::terminate();
    }
    auto& pool = *identity->engine.__core_;
    const std::lock_guard lock{pool.__mtx_};
    std::size_t count = 0;
    for (auto* rec = pool.__queue_.__head_; rec; rec = rec->__next_) {
        ++count;
    }
    return count;
}

std::size_t block_size() noexcept { return sizeof(__op_block); }

std::size_t bulk_block_size(std::size_t records) noexcept { return __op_block::__size(records); }

std::size_t block_alignment() noexcept { return alignof(__op_block); }

const void* slot_zero_address(std::size_t attempt) noexcept { return slot_zero[attempt].load(relaxed); }

const void* retained_slot_block() noexcept {
    // The retry owner calls this from make_core, before forming any slot reference.
    return instance()->engine.__slots_;
}

void seed_slots_for_retry_control() {
    // Install a valid block between attempts, outside the retry's allocation probe.
    auto& engine = instance()->engine;
    engine.__slots_ = __allocate_slots(engine.__target_);
}

void discard_slots_for_retry_control() noexcept {
    // Called only by the first slot-zero launcher, before it throws. There
    // is no constructed handle, and this attempt alone owns the slot block.
    instance()->engine.__slots_ = nullptr;
}

} // namespace parallel_backend_test

// This image supplies an ordinary SPI replacement, just like the frontend
// fixtures. It is not the shipped Q member or a production factory.
std::shared_ptr<parallel_backend_test::backend>
std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    return parallel_backend_test::frontend_query();
}
