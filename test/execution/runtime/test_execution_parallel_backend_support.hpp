#ifndef TEST_EXECUTION_PARALLEL_BACKEND_SUPPORT_HPP
#define TEST_EXECUTION_PARALLEL_BACKEND_SUPPORT_HPP

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <execution>
#include <memory>
#include <source_location>
#include <string_view>

namespace parallel_backend_test {

namespace spi = std::execution::parallel_scheduler_replacement;
using backend = spi::parallel_scheduler_backend;
using proxy = spi::receiver_proxy;

inline void require(bool test, std::string_view why,
                    std::source_location at = std::source_location::current()) noexcept {
    if (!test) {
        std::fprintf(stderr, "%s:%u: %.*s\n", at.file_name(), at.line(),
                     static_cast<int>(why.size()), why.data());
        std::abort();
    }
}

enum class phase { idle, attempting, ready };

struct policy {
    unsigned int (*hc)() noexcept = nullptr;
    void (*make_core)(std::size_t call) = nullptr;
    void (*launch)(std::size_t slot, std::size_t call) = nullptr;
    void (*detach)(std::size_t call) = nullptr;
    void (*before_wait)() noexcept = nullptr;
    backend* frontend = nullptr;
};

struct counters {
    std::size_t identities;
    std::size_t samples;
    std::size_t core_attempts;
    std::size_t cores;
    std::size_t launches;
    std::size_t started;
    std::size_t detach_attempts;
    std::size_t publications;
    phase current_phase;
    std::size_t workers;
    unsigned sampled_count;
};

// Each CTest child has its own identity. Install a policy before any submission.
void configure(policy) noexcept;
std::shared_ptr<backend> query() noexcept;
counters inspect() noexcept;
bool is_reentry(const std::exception_ptr&) noexcept;
bool on_worker() noexcept;
bool idle_and_parked(std::size_t) noexcept;
std::size_t queued_records() noexcept;
std::size_t block_size() noexcept;
std::size_t bulk_block_size(std::size_t) noexcept;
std::size_t block_alignment() noexcept;
const void* slot_zero_address(std::size_t attempt) noexcept;
const void* retained_slot_block() noexcept;
void seed_slots_for_retry_control();
void discard_slots_for_retry_control() noexcept;

} // namespace parallel_backend_test

#endif
