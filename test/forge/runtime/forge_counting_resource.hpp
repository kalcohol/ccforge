#pragma once

#include <atomic>
#include <cstddef>
#include <memory_resource>
#include <new>

namespace forge_test {

class counting_resource final : public std::pmr::memory_resource {
public:
    [[nodiscard]] auto allocations() const noexcept -> std::size_t {
        return allocations_.load(std::memory_order_acquire);
    }

    [[nodiscard]] auto deallocations() const noexcept -> std::size_t {
        return deallocations_.load(std::memory_order_acquire);
    }

    [[nodiscard]] auto outstanding() const noexcept -> std::size_t {
        return allocations() - deallocations();
    }

private:
    auto do_allocate(std::size_t bytes, std::size_t alignment) -> void* override {
        allocations_.fetch_add(1, std::memory_order_release);
        return std::pmr::new_delete_resource()->allocate(bytes, alignment);
    }

    // The upstream release happens before the release-increment, so a thread
    // that observes outstanding() == 0 with an acquire load happens-after
    // every access this resource performed for the freed blocks (including
    // the virtual dispatch reads). Tests use that to poll for the end of
    // detached drain tails before tearing the resource down.
    void do_deallocate(
        void* p,
        std::size_t bytes,
        std::size_t alignment) override {
        std::pmr::new_delete_resource()->deallocate(p, bytes, alignment);
        deallocations_.fetch_add(1, std::memory_order_release);
    }

    [[nodiscard]] bool do_is_equal(
        const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

    std::atomic<std::size_t> allocations_{0};
    std::atomic<std::size_t> deallocations_{0};
};

class fail_next_resource final : public std::pmr::memory_resource {
public:
    // One-based relative to this call. Zero disables injection.
    void fail_on_allocation(std::size_t n) noexcept {
        remaining_.store(n);
    }

    void fail_next_allocation() noexcept { fail_on_allocation(1); }

    [[nodiscard]] auto allocations() const noexcept -> std::size_t {
        return upstream_.allocations();
    }

    [[nodiscard]] auto outstanding() const noexcept -> std::size_t {
        return upstream_.outstanding();
    }

private:
    auto do_allocate(std::size_t bytes, std::size_t alignment) -> void* override {
        auto left = remaining_.load();
        while (left != 0) {
            if (remaining_.compare_exchange_weak(left, left - 1)) {
                if (left == 1) throw std::bad_alloc{};
                break;
            }
        }
        return upstream_.allocate(bytes, alignment);
    }

    void do_deallocate(
        void* p,
        std::size_t bytes,
        std::size_t alignment) override {
        upstream_.deallocate(p, bytes, alignment);
    }

    [[nodiscard]] bool do_is_equal(
        const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

    counting_resource upstream_;
    std::atomic<std::size_t> remaining_{0};
};

} // namespace forge_test
