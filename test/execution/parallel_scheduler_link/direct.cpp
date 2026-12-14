#include "fixture.hpp"

int main(int argc, char** argv) {
    namespace spi = fixture::spi;
    auto* volatile query = &spi::query_parallel_scheduler_backend;
    fixture::snapshot current{std::execution::get_parallel_scheduler(),
                              spi::query_parallel_scheduler_backend(), query()};
    return fixture::check(current, current, argc > 1 ? argv[1] : nullptr);
}
