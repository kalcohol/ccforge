#include <execution>

bool has_default_backend() {
    const auto backend = std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend();
    return backend && backend.use_count() == 0;
}
