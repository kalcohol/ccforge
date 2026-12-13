#ifndef FORGE_TEST_VALUE_ALLOCATOR_HPP
#define FORGE_TEST_VALUE_ALLOCATOR_HPP

#include <cstddef>
#include <memory_resource>
#include <type_traits>
#include <unordered_map>

namespace vocabulary_test {

class allocation_resource final : public std::pmr::memory_resource {
public:
    ~allocation_resource() override {
        for (const auto& [pointer, block] : allocations_) {
            upstream_->deallocate(pointer, block.bytes, block.alignment);
        }
    }

    std::size_t outstanding() const { return allocations_.size(); }
    bool clean() const { return matching_deallocations_ && allocations_.empty(); }

private:
    struct allocation {
        std::size_t bytes;
        std::size_t alignment;
    };

    void* do_allocate(std::size_t bytes, std::size_t alignment) override {
        void* pointer = upstream_->allocate(bytes, alignment);
        try {
            allocations_.emplace(pointer, allocation{bytes, alignment});
        } catch (...) {
            upstream_->deallocate(pointer, bytes, alignment);
            throw;
        }
        return pointer;
    }

    void do_deallocate(void* pointer, std::size_t bytes, std::size_t alignment) override {
        const auto it = allocations_.find(pointer);
        if (it == allocations_.end()) {
            matching_deallocations_ = false;
            return;
        }
        const auto block = it->second;
        if (block.bytes != bytes || block.alignment != alignment) {
            matching_deallocations_ = false;
        }
        upstream_->deallocate(pointer, block.bytes, block.alignment);
        allocations_.erase(it);
    }

    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

    std::pmr::memory_resource* upstream_ = std::pmr::new_delete_resource();
    std::unordered_map<void*, allocation> allocations_;
    bool matching_deallocations_ = true;
};

template<class T, bool Copy = false, bool Move = false, bool Swap = false>
class value_allocator {
    template<class, bool, bool, bool>
    friend class value_allocator;

public:
    using value_type = T;
    using propagate_on_container_copy_assignment = std::bool_constant<Copy>;
    using propagate_on_container_move_assignment = std::bool_constant<Move>;
    using propagate_on_container_swap = std::bool_constant<Swap>;
    using is_always_equal = std::false_type;

    template<class U>
    struct rebind {
        using other = value_allocator<U, Copy, Move, Swap>;
    };

    value_allocator() noexcept : value_allocator(std::pmr::new_delete_resource()) {}

    explicit value_allocator(std::pmr::memory_resource* resource,
                             std::pmr::memory_resource* selected_on_copy = nullptr) noexcept
        : resource_(resource), selected_on_copy_(selected_on_copy) {}

    template<class U>
    value_allocator(const value_allocator<U, Copy, Move, Swap>& other) noexcept
        : value_allocator(other.resource_, other.selected_on_copy_) {}

    T* allocate(std::size_t count) {
        return std::pmr::polymorphic_allocator<T>(resource_).allocate(count);
    }

    void deallocate(T* pointer, std::size_t count) noexcept {
        std::pmr::polymorphic_allocator<T>(resource_).deallocate(pointer, count);
    }

    value_allocator select_on_container_copy_construction() const noexcept {
        return selected_on_copy_ ? value_allocator(selected_on_copy_) : *this;
    }

    std::pmr::memory_resource* resource() const noexcept { return resource_; }

    template<class U>
    bool operator==(const value_allocator<U, Copy, Move, Swap>& other) const noexcept {
        return *resource_ == *other.resource_;
    }

private:
    std::pmr::memory_resource* resource_;
    std::pmr::memory_resource* selected_on_copy_;
};

} // namespace vocabulary_test

#endif
