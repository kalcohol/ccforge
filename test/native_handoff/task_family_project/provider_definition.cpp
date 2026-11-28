// The application's own definition of the replacement query.

#include <execution>

#include <memory>

namespace std::execution::parallel_scheduler_replacement {

std::shared_ptr<parallel_scheduler_backend> query_parallel_scheduler_backend() {
    return nullptr;
}

} // namespace std::execution::parallel_scheduler_replacement
