#include "fixture.hpp"

#include <atomic>
#include <cstdlib>

namespace {
struct exit_signal final : fixture::spi::receiver_proxy {
    std::atomic<bool> done{false};
    alignas(std::max_align_t) std::byte storage[1024];

    bool __query_env(std::inplace_stop_token&) const noexcept override { return false; }
    void set_value() noexcept override { done.store(true, std::memory_order_release); }
    void set_error(std::exception_ptr) noexcept override { std::abort(); }
    void set_stopped() noexcept override { std::abort(); }
};

struct teardown_handler {
    exit_signal* state;
    ~teardown_handler() {
        auto handle = fixture::spi::query_parallel_scheduler_backend();
        if (!handle) std::abort();
        handle->schedule(*state, state->storage);
        while (!state->done.load(std::memory_order_acquire)) std::this_thread::yield();
        std::fputs("resident teardown acquired completion\n", stderr);
    }
};
} // namespace

// Installed by a call from the host. Both the signal and the library
// remain live through the last application access on the worker.
int arm_teardown() {
    static exit_signal state;
    static teardown_handler handler{&state};
    return handler.state ? 0 : 1;
}
