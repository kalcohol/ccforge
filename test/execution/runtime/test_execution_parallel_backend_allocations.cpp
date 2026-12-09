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
constinit std::uintptr_t first_array = 0;
constinit std::size_t first_array_size = 0;

thread_id& submitter() noexcept {
    // thread::id need not be constexpr. Publish a live object only after
    // placement construction, and never register a destructor for it.
    alignas(thread_id) static unsigned char storage[sizeof(thread_id)];
    static auto* const id = ::new (storage) thread_id{};
    return *id;
}

bool before_allocate(bool aligned) {
    auto* id = observed_submitter.load(std::memory_order_acquire);
    const auto observed = id ? id->load(std::memory_order_relaxed) : std::thread::id{};
    if (observed != std::thread::id{} && observed == std::this_thread::get_id()) {
        // Only the observing thread touches these fields.
        ++total;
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

probe::probe(unsigned fail, unsigned fail_aligned) noexcept {
    auto& id = submitter();
    require(id.load(std::memory_order_relaxed) == std::thread::id{}, "overlapping allocation probes");
    total = 0;
    first_array = 0;
    first_array_size = 0;
    ordinary_fault = fail;
    aligned_fault = fail_aligned;
    id.store(std::this_thread::get_id(), std::memory_order_relaxed);
    observed_submitter.store(&id, std::memory_order_release);
}

probe::~probe() { submitter().store({}, std::memory_order_relaxed); }
std::size_t probe::calls() const noexcept { return total; }
bool probe::saw_slot_block(const void* slot_zero) const noexcept {
    // The first array allocation in a cold submission is the slot block.
    // Allow the ABI to put an array cookie before the first element.
    const auto address = reinterpret_cast<std::uintptr_t>(slot_zero);
    return first_array && address >= first_array && address - first_array < first_array_size;
}
unsigned probe::remaining_fault() const noexcept { return ordinary_fault; }

} // namespace allocation

} // namespace parallel_backend_test

namespace {

namespace alloc = parallel_backend_test::allocation;

void* allocate(std::size_t n, bool array = false) {
    const bool observed = alloc::before_allocate(false);
    if (auto* ptr = std::malloc(n == 0 ? 1 : n)) {
        if (array && observed && !alloc::first_array) {
            alloc::first_array = reinterpret_cast<std::uintptr_t>(ptr);
            alloc::first_array_size = n;
        }
        return ptr;
    }
    throw std::bad_alloc{};
}

void* allocate_aligned(std::size_t n, std::align_val_t alignment) {
    alloc::aligned_calls.fetch_add(1, std::memory_order_relaxed);
    alloc::before_allocate(true);
    auto align = static_cast<std::size_t>(alignment);
    n = n == 0 ? 1 : n;
#ifdef _WIN32
    if (auto* ptr = _aligned_malloc(n, align)) {
        return ptr;
    }
#else
    void* ptr = nullptr;
    if (posix_memalign(&ptr, align < sizeof(void*) ? sizeof(void*) : align, n) == 0) {
        return ptr;
    }
#endif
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
void* operator new[](std::size_t n, std::align_val_t align) { return allocate_aligned(n, align); }
void operator delete(void* ptr, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete[](void* ptr, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept { free_aligned(ptr); }
void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept { free_aligned(ptr); }

#endif
