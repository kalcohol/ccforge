#include <execution>

#include <memory>

namespace spi = std::execution::parallel_scheduler_replacement;

namespace {
struct inline_backend final : spi::parallel_scheduler_backend {
    void schedule(spi::receiver_proxy& receiver, std::span<std::byte>) noexcept override {
        receiver.set_value();
    }

    void schedule_bulk_chunked(std::size_t n, spi::bulk_item_receiver_proxy& receiver,
                               std::span<std::byte>) noexcept override {
        if (n) receiver.execute(0, n);
        receiver.set_value();
    }

    void schedule_bulk_unchunked(std::size_t n, spi::bulk_item_receiver_proxy& receiver,
                                 std::span<std::byte> s) noexcept override {
        schedule_bulk_chunked(n, receiver, s);
    }
};
} // namespace

std::shared_ptr<spi::parallel_scheduler_backend> spi::query_parallel_scheduler_backend() {
    static auto backend = std::make_shared<inline_backend>();
    return backend;
}
