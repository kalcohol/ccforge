#include "fixture.hpp"

namespace q2i {
namespace {

// A dynamic initializer that calls the getter before main.
const auto initialized_early = [] {
    const auto before = provider_calls();
    auto scheduler = ex::get_parallel_scheduler();
    return std::pair{std::move(scheduler), provider_calls() - before};
}();

} // namespace

ex::parallel_scheduler other_unit_scheduler() { return ex::get_parallel_scheduler(); }
const ex::parallel_scheduler& before_main_scheduler() { return initialized_early.first; }
int before_main_provider_delta() noexcept { return initialized_early.second; }

} // namespace q2i
