#include "fixture.hpp"
#include "../../support/execution/global_allocation_probe.hpp"

#include <condition_variable>
#include <cstdlib>
#include <mutex>

#if defined(_WIN32)
#include <windows.h>
#include <tlhelp32.h>
#elif defined(__APPLE__)
#include <libproc.h>
#include <unistd.h>
#else
#include <dirent.h>
#endif

namespace {
namespace spi = fixture::spi;
using handle = std::shared_ptr<spi::parallel_scheduler_backend>;

// In this isolated child all pool workers remain alive until process exit.
// Measure live threads outside the allocation probes themselves.
unsigned live_threads() {
#if defined(_WIN32)
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snapshot == INVALID_HANDLE_VALUE) std::abort();
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    unsigned count = 0;
    if (!Thread32First(snapshot, &entry)) std::abort();
    do {
        if (entry.th32OwnerProcessID == GetCurrentProcessId()) ++count;
        entry.dwSize = sizeof(entry);
    } while (Thread32Next(snapshot, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES) std::abort();
    CloseHandle(snapshot);
    return count;
#elif defined(__APPLE__)
    proc_taskinfo info{};
    if (proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &info, sizeof(info)) != sizeof(info)) std::abort();
    return info.pti_threadnum;
#else
    DIR* tasks = opendir("/proc/self/task");
    if (!tasks) std::abort();
    unsigned count = 0;
    while (const auto* entry = readdir(tasks)) {
        if (entry->d_name[0] != '.') ++count;
    }
    closedir(tasks);
    return count;
#endif
}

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
    const auto before = live_threads();
    if (warm && !spi::query_parallel_scheduler_backend()) std::abort();

    handle first, second;
    const auto allocations = allocation_probe::measure([&] {
        allocation_probe::fail_allocations = true;
        first = spi::query_parallel_scheduler_backend();
        second = warm ? spi::query_parallel_scheduler_backend() : first;
        allocation_probe::fail_allocations = false;
    });
    const auto queried = live_threads();
    if (!before || before != queried) std::abort();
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
    const auto submitted = live_threads();
    if (!submission || submitted <= queried || spi::query_parallel_scheduler_backend().get() != identity)
        std::abort();
    std::printf("%s query allocations=%zu, first submission allocations=%zu, "
                "live threads before/query/submission=%u/%u/%u\n",
                warm ? "warm" : "cold", allocations, submission, before, queried, submitted);
}
