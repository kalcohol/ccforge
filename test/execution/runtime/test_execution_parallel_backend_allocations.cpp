#include "test_execution_parallel_backend_fixture.hpp"

#if FORGE_I1A_TEST_REPLACE_NEW

#include <cstdint>
#include <new>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace parallel_backend_test {

namespace allocation {

namespace {
using thread_id = std::atomic<std::thread::id>;
constinit std::atomic<thread_id*> observed_submitter{nullptr};
constinit unsigned ordinary_fault = 0;
constinit unsigned aligned_fault = 0;
constinit std::size_t total = 0;
struct array_range {
    std::uintptr_t base;
    std::size_t size;
};
constinit std::array<array_range, 16> arrays{};
constinit std::size_t array_count = 0;
constinit probe_kind observed_kind = probe_kind::all;
constinit std::new_handler previous_handler = nullptr;
constinit std::atomic<unsigned> handler_calls{0};

void returning_handler() noexcept {
    handler_calls.fetch_add(1, std::memory_order_relaxed);
}

void observe_array(void* ptr, std::size_t size) noexcept {
    require(array_count < arrays.size(), "allocation probe ran out of array ranges");
    arrays[array_count++] = {reinterpret_cast<std::uintptr_t>(ptr), size};
}

thread_id& submitter() noexcept {
    // thread::id need not be constexpr. Publish a live object only after
    // placement construction, and never register a destructor for it.
    alignas(thread_id) static unsigned char storage[sizeof(thread_id)];
    static auto* const id = ::new (storage) thread_id{};
    return *id;
}

bool observing_this_thread() noexcept {
    auto* id = observed_submitter.load(std::memory_order_acquire);
    const auto observed = id ? id->load(std::memory_order_relaxed) : std::thread::id{};
    return observed != std::thread::id{} && observed == std::this_thread::get_id();
}

bool before_allocate(bool aligned, bool array = false) {
    if (observing_this_thread()) {
        // Only the observing thread touches these fields.
        if ((observed_kind == probe_kind::slot_array && !array) ||
            (observed_kind == probe_kind::spill_one_shot && !aligned)) {
            return false;
        }
        ++total;
        if (observed_kind == probe_kind::spill_one_shot && total != 1) {
            // Preserve the immediate assertion without leaving the test handler
            // installed on the abort path (which does not unwind the probe).
            std::set_new_handler(previous_handler);
            require(false, "spill allocation attempted more than once");
        }
        if (auto fault = std::exchange(aligned ? aligned_fault : ordinary_fault, 0)) {
            throw allocation_fault(fault);
        }
        return true;
    }
    return false;
}
}

constinit std::atomic<std::size_t> aligned_calls{0};
constinit std::atomic<std::size_t> aligned_frees{0};

probe::probe(unsigned fail, unsigned fail_aligned, probe_kind kind) noexcept {
    auto& id = submitter();
    require(id.load(std::memory_order_relaxed) == std::thread::id{}, "overlapping allocation probes");
    total = 0;
    array_count = 0;
    ordinary_fault = fail;
    aligned_fault = fail_aligned;
    observed_kind = kind;
    if (kind == probe_kind::spill_one_shot) {
        handler_calls.store(0, std::memory_order_relaxed);
        previous_handler = std::set_new_handler(returning_handler);
    }
    id.store(std::this_thread::get_id(), std::memory_order_relaxed);
    observed_submitter.store(&id, std::memory_order_release);
}

probe::~probe() {
    if (observed_kind == probe_kind::spill_one_shot) {
        std::set_new_handler(previous_handler);
    }
    submitter().store({}, std::memory_order_relaxed);
}
std::size_t probe::calls() const noexcept { return total; }
bool probe::saw_slot_block(const void* slot_block) noexcept {
    // Compare addresses without dereferencing the retained pointer or assuming
    // an ABI-specific array cookie size.
    if (!slot_block || !observing_this_thread()) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(slot_block);
    for (std::size_t i = 0; i < array_count; ++i) {
        const auto [base, size] = arrays[i];
        if (address >= base && address - base < size) return true;
    }
    return false;
}
unsigned probe::new_handler_calls() noexcept { return handler_calls.load(std::memory_order_relaxed); }
unsigned probe::remaining_fault() const noexcept { return ordinary_fault; }

} // namespace allocation

} // namespace parallel_backend_test

namespace {

namespace alloc = parallel_backend_test::allocation;

void* allocate(std::size_t n, bool array = false) {
    const bool observed = alloc::before_allocate(false, array);
    if (auto* ptr = std::malloc(n == 0 ? 1 : n)) {
        if (array && observed) alloc::observe_array(ptr, n);
        return ptr;
    }
    throw std::bad_alloc{};
}

void* allocate_aligned(std::size_t n, std::align_val_t alignment, bool array = false) {
    alloc::aligned_calls.fetch_add(1, std::memory_order_relaxed);
    const bool observed = alloc::before_allocate(true, array);
    auto align = static_cast<std::size_t>(alignment);
    n = n == 0 ? 1 : n;
#ifdef _WIN32
    void* ptr = _aligned_malloc(n, align);
#else
    void* ptr = nullptr;
    if (posix_memalign(&ptr, align < sizeof(void*) ? sizeof(void*) : align, n) != 0) ptr = nullptr;
#endif
    if (ptr) {
        if (array && observed) alloc::observe_array(ptr, n);
        return ptr;
    }
    throw std::bad_alloc{};
}

void free_aligned(void* ptr) noexcept {
    if (ptr) {
        alloc::aligned_frees.fetch_add(1, std::memory_order_relaxed);
    }
#ifdef _WIN32
    _aligned_free(ptr);
#else
    std::free(ptr);
#endif
}

} // namespace

void* operator new(std::size_t n) { return allocate(n); }
void* operator new[](std::size_t n) { return allocate(n, true); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete[](void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
void operator delete[](void* ptr, std::size_t) noexcept { std::free(ptr); }
void* operator new(std::size_t n, std::align_val_t align) { return allocate_aligned(n, align); }
void* operator new[](std::size_t n, std::align_val_t align) { return allocate_aligned(n, align, true); }
void operator delete(void* ptr, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete[](void* ptr, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept { free_aligned(ptr); }

#endif
