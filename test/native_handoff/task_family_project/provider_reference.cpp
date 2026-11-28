// A program that asks for the default parallel scheduler backend through the
// replacement query. Forge declares the interface and supplies no definition
// of the query, so this links only where the application defines it.

#include <execution>

#include <memory>

namespace std::execution::parallel_scheduler_replacement {

std::shared_ptr<parallel_scheduler_backend> query_parallel_scheduler_backend();

} // namespace std::execution::parallel_scheduler_replacement

int main() {
    return std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() ? 1 : 0;
}
