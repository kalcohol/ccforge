#include "test_execution_parallel_backend_fixture.hpp"

namespace parallel_backend_test {

void job::finish(channel selected, std::exception_ptr error) noexcept {
    auto& result = *out;
    require(!result.completing.test_and_set(std::memory_order_relaxed), "duplicate terminal");
    result.freed_at_entry = allocation::aligned_frees.load(std::memory_order_relaxed);
    result.agent = std::this_thread::get_id();
    result.worker = on_worker();
    result.error = std::move(error);
    auto action = at_terminal;
    if (destroy) {
        delete this;
    }
    if (action) {
        action(result);
    }
    // This is the terminal's last access to application state. The waiter may
    // release that state as soon as it observes the completed channel.
    result.terminal.store(selected, std::memory_order_release);
}

} // namespace parallel_backend_test
