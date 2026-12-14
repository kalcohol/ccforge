#include "fixture.hpp"

#include <cstdlib>
#include <span>

namespace {
namespace spi = fixture::spi;

struct replacement final : fixture::program_backend {
    void schedule(spi::receiver_proxy& receiver, std::span<std::byte>) noexcept override {
        // The replacement TU is itself a caller.
        auto here = std::execution::get_parallel_scheduler();
        if (here != std::execution::get_parallel_scheduler() ||
            spi::query_parallel_scheduler_backend().get() != this) std::abort();
        ++calls;
        receiver.set_value();
    }
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy&,
                               std::span<std::byte>) noexcept override { std::abort(); }
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&,
                                 std::span<std::byte>) noexcept override { std::abort(); }
};
} // namespace

std::shared_ptr<spi::parallel_scheduler_backend>
std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    static auto owner = std::make_shared<replacement>();
    return owner;
}
