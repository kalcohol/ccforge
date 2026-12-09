#ifndef TEST_EXECUTION_PARALLEL_BACKEND_WORKER_IDENTITY_HPP
#define TEST_EXECUTION_PARALLEL_BACKEND_WORKER_IDENTITY_HPP

#include <atomic>
#include <thread>

namespace parallel_backend_test {
namespace {

// Kept in the never-returning worker frame, including during process exit.
struct worker_identity {
    const std::thread::id id = std::this_thread::get_id();
    worker_identity* next = nullptr;
};

constinit std::atomic<worker_identity*> worker_list{nullptr};

void publish_worker(worker_identity& worker) noexcept {
    worker.next = worker_list.load(std::memory_order_relaxed);
    while (!worker_list.compare_exchange_weak(worker.next, &worker,
                                             std::memory_order_acq_rel, std::memory_order_relaxed)) {}
}

} // namespace

bool on_worker() noexcept {
    const auto thread = std::this_thread::get_id();
    for (auto* worker = worker_list.load(std::memory_order_acquire); worker; worker = worker->next) {
        if (worker->id == thread) {
            return true;
        }
    }
    return false;
}

} // namespace parallel_backend_test

#endif
