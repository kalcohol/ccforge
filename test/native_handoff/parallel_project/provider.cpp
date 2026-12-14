// Built as the vendor library before probing. Either symbol can be absent
// independently, so a link test must keep both references alive.
#include <execution>

namespace {
namespace spi = std::execution::parallel_scheduler_replacement;
using storage = std::span<std::byte>;

struct vendor final : spi::parallel_scheduler_backend {
    void schedule(spi::receiver_proxy&, storage) noexcept override {}
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy&, storage) noexcept override {}
#if defined(FIXTURE_OLD_SPI)
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&, std::span<const std::byte>) noexcept override {}
#else
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&, storage) noexcept override {}
#endif
};

auto native_backend() {
    static const auto instance = std::make_shared<vendor>();
    return instance;
}
} // namespace

#if !defined(FIXTURE_MISSING_GETTER)
std::execution::parallel_scheduler std::execution::get_parallel_scheduler() {
    return {native_backend()};
}
#endif

#if !defined(FIXTURE_MISSING_QUERY)
namespace std::execution::parallel_scheduler_replacement {
shared_ptr<parallel_scheduler_backend> query_parallel_scheduler_backend() {
    return native_backend();
}
} // namespace std::execution::parallel_scheduler_replacement
#endif
