#ifndef TEST_EXECUTION_PARALLEL_BACKEND_FIXTURE_HPP
#define TEST_EXECUTION_PARALLEL_BACKEND_FIXTURE_HPP

#include "test_execution_parallel_backend_support.hpp"
#include "test_execution_parallel_backend_instrumentation.hpp"

#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <source_location>
#include <span>
#include <string_view>
#include <thread>
#include <utility>

namespace parallel_backend_test {

inline void require(bool test, std::string_view why,
                    std::source_location at = std::source_location::current()) noexcept {
    if (!test) {
        std::fprintf(stderr, "%s:%u: %.*s\n", at.file_name(), at.line(),
                     static_cast<int>(why.size()), why.data());
        std::abort();
    }
}

template<class Predicate>
void await(Predicate ready) noexcept {
    while (!ready()) {
        std::this_thread::yield();
    }
}

struct gate {
    std::atomic<bool> entered{false};
    std::atomic<bool> released{false};

    void hold() noexcept {
        entered.store(true, std::memory_order_release);
        released.wait(false, std::memory_order_acquire);
    }

    void wait() const noexcept {
        await([this] { return entered.load(std::memory_order_acquire); });
    }

    void release() noexcept {
        released.store(true, std::memory_order_release);
        released.notify_all();
    }
};

enum class channel { pending, value, stopped, error };

struct result {
    std::atomic_flag completing{};
    std::atomic<channel> terminal{channel::pending};
    std::atomic<unsigned> polls{0};
    std::size_t freed_at_entry = 0;
    std::thread::id agent;
    bool worker = false;
    std::exception_ptr error;

    channel get() const noexcept { return terminal.load(std::memory_order_acquire); }

    void wait_for(channel expected) const noexcept {
        await([this] { return get() != channel::pending; });
        require(get() == expected, "wrong terminal channel");
    }
};

struct job final : proxy {
    using action = void (*)(result&) noexcept;
    result* out;
    gate* poll_gate = nullptr;
    std::inplace_stop_source* stop = nullptr;
    action at_terminal = nullptr;
    bool present = false;
    bool destroy = false;
    std::shared_ptr<backend> handle;
    alignas(std::max_align_t) std::array<std::byte, 256> bytes{};

    explicit job(result& value) noexcept : out(&value) {}
    std::span<std::byte> fit() noexcept { return bytes; }
    void set_value() noexcept override { finish(channel::value); }
    void set_error(std::exception_ptr error) noexcept override { finish(channel::error, std::move(error)); }
    void set_stopped() noexcept override { finish(channel::stopped); }

private:
    bool __query_env(std::inplace_stop_token& token) const noexcept override {
        out->polls.fetch_add(1, std::memory_order_relaxed);
        if (poll_gate) {
            poll_gate->hold();
        }
        if (stop) {
            token = stop->get_token();
        }
        return stop || present;
    }
    void finish(channel, std::exception_ptr = {}) noexcept;
};

inline void submit(job& work) noexcept {
    query()->schedule(work, work.fit());
}

struct allocation_fault : std::bad_alloc {
    unsigned payload;
    explicit allocation_fault(unsigned code) noexcept : payload(code) {}
};

namespace allocation {

inline constexpr int skipped = 77;
inline int skip() {
    std::puts("I1a allocation skip: Clang TSan runtime owns replaceable operator new/delete");
    return skipped;
}

#if FORGE_I1A_TEST_REPLACE_NEW

// One submitting thread at a time in these isolated rows. The probe selects
// that thread and reads counters in static storage, including inside exit handlers.
class probe {
public:
    explicit probe(unsigned fail = 0, unsigned fail_aligned = 0) noexcept;
    ~probe();
    probe(const probe&) = delete;
    probe& operator=(const probe&) = delete;

    std::size_t calls() const noexcept;
    unsigned remaining_fault() const noexcept;
    bool saw_slot_block(const void*) const noexcept;
};

extern std::atomic<std::size_t> aligned_calls;
extern std::atomic<std::size_t> aligned_frees;
#else
// Allocation-independent rows share the receiver and dispatch code. The
// allocation rows are skipped explicitly before any probe is entered.
class probe {
public:
    explicit probe(unsigned = 0, unsigned = 0) noexcept { std::abort(); }
    std::size_t calls() const noexcept { return 0; }
    unsigned remaining_fault() const noexcept { return 0; }
    bool saw_slot_block(const void*) const noexcept { return false; }
};
inline constinit std::atomic<std::size_t> aligned_calls{0}, aligned_frees{0};
#endif

} // namespace allocation

void identity_during_exit();
bool exit_case(std::string_view, bool measure_allocations);

} // namespace parallel_backend_test

#endif
