#include <execution>

#include <cstdio>

const void* resident_identity();

int main() {
    auto here = std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend();
    // An observation only. Neither interposition nor separate identities
    // are promised across the boundary between these two final images.
    std::puts(here.get() == resident_identity() ? "same identity" : "distinct identities");
}
