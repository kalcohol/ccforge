#include <execution>

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)

#include <memory>

namespace std::execution::__forge_parallel_default {
std::shared_ptr<parallel_scheduler_replacement::parallel_scheduler_backend> __instance() noexcept;
}

namespace std::execution::parallel_scheduler_replacement {

shared_ptr<parallel_scheduler_backend> query_parallel_scheduler_backend() {
    return __forge_parallel_default::__instance();
}

} // namespace std::execution::parallel_scheduler_replacement

#endif
