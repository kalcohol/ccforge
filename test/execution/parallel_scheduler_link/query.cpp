#include "fixture.hpp"
#include "../../support/execution/global_allocation_probe.hpp"

#include <condition_variable>
#include <cstdlib>
#include <mutex>

namespace {
namespace spi = fixture::spi;
using handle = std::shared_ptr<spi::parallel_scheduler_backend>;

struct completion final : spi::receiver_proxy {
    std::mutex mutex;
    std::condition_variable ready;
    std::thread::id worker;
    handle last;

    bool __query_env(std::inplace_stop_token&) const noexcept override { return false; }

    void set_value() noexcept override {
        std::lock_guard lock(mutex);
        last.reset();
        worker = std::this_thread::get_id();
        ready.notify_one();
    }

    void set_error(std::exception_ptr) noexcept override { std::abort(); }
    void set_stopped() noexcept override { std::abort(); }
};
} // namespace

void check_public_query(bool warm) {
    if (warm && !spi::query_parallel_scheduler_backend()) std::abort();

    handle first, second;
    const auto allocations = allocation_probe::measure([&] {
        allocation_probe::fail_allocations = true;
        first = spi::query_parallel_scheduler_backend();
        second = warm ? spi::query_parallel_scheduler_backend() : first;
        allocation_probe::fail_allocations = false;
    });
    if (allocations || !first || first != second || first.use_count() || second.use_count() ||
        first.owner_before(second) || second.owner_before(first)) std::abort();

    // Prove both counting and failure are live in this executable, after
    // the query so the control cannot warm up the provider.
    const auto control = allocation_probe::measure([] {
        allocation_probe::fail_allocations = true;
        try {
            void* (*volatile allocate)(std::size_t) = &::operator new;
            ::operator delete(allocate(1));
            std::abort();
        } catch (const std::bad_alloc&) {
            allocation_probe::fail_allocations = false;
        }
    });
    if (control != 1) std::abort();

    completion result;
    auto* const identity = first.get();
    first.reset();
    result.last = std::move(second);
    alignas(std::max_align_t) std::byte storage[1024];
    const auto submission = allocation_probe::measure([&] {
        identity->schedule(result, storage);
    });
    {
        std::unique_lock lock(result.mutex);
        result.ready.wait(lock, [&] { return result.worker != std::thread::id{}; });
        if (result.worker == std::this_thread::get_id() || result.last) std::abort();
    }
    if (!submission || spi::query_parallel_scheduler_backend().get() != identity) std::abort();
    std::printf("%s query allocations=%zu, first submission allocations=%zu, "
                "distinct completion workers=1\n", warm ? "warm" : "cold", allocations, submission);
}
