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

void check_public_query(bool warm);

int main(int argc, char** argv) {
    if (argc == 1) return 0; // First use is in the destructor.
    if (std::strcmp(argv[1], "default") == 0) check();
    else if (std::strcmp(argv[1], "cold") == 0) check_public_query(false);
    else if (std::strcmp(argv[1], "warm") == 0) check_public_query(true);
    else return 1;
}
