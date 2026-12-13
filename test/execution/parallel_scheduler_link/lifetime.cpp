#include "fixture.hpp"

#include <cstdlib>

namespace {
namespace spi = fixture::spi;
constinit spi::parallel_scheduler_backend* identity = nullptr;

void check() noexcept {
    if (identity == nullptr) identity = spi::query_parallel_scheduler_backend().get();
    // The previous temporary was the last handle.
    auto handle = spi::query_parallel_scheduler_backend();
    if (!handle || identity != handle.get() || handle.use_count() != 0) std::abort();
}

struct observer {
    ~observer() { check(); }
};
const observer at_exit;
} // namespace

int main(int argc, char**) {
    if (argc > 1) check(); // Otherwise first use is in the destructor.
}
