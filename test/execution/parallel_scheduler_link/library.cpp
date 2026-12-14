#include "fixture.hpp"

fixture::snapshot fixture::from_library() {
    auto* volatile query = &spi::query_parallel_scheduler_backend;
    return {ex::get_parallel_scheduler(), spi::query_parallel_scheduler_backend(), query()};
}
