#include "fixture.hpp"

namespace i2a {
namespace {
const auto initialized_early = [] {
    const auto before = query_count();
    auto scheduler = ex::get_parallel_scheduler();
    return std::pair{std::move(scheduler), query_count() - before};
}();
}

const ex::parallel_scheduler& before_main() { return initialized_early.first; }
int before_main_query_delta() noexcept { return initialized_early.second; }
ex::parallel_scheduler other_caller() { return ex::get_parallel_scheduler(); }
bool other_schedule() {
    return std::this_thread::sync_wait(ex::schedule(ex::get_parallel_scheduler())).has_value();
}

} // namespace i2a
