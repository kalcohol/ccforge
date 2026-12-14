#include <version>

#if defined(FORGE_HAS_STD_PARALLEL_SCHEDULER)
#error The capability must come from execution, never version or a command-line definition.
#endif

#include <execution>

#if defined(EXPECT_INJECTED)
#if !defined(FORGE_EXECUTION_BACKPORT_ACTIVE) || !defined(FORGE_HAS_STD_PARALLEL_SCHEDULER) || FORGE_HAS_STD_PARALLEL_SCHEDULER != 1
#error The injected frontend needs its own capability regardless of the provider.
#endif
static_assert(std::execution::scheduler<std::execution::parallel_scheduler>);
#if defined(EXPECT_NO_COROUTINES)
#if (defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L) || defined(FORGE_HAS_STD_TASK)
#error The no-coroutine control must not provide coroutine task support.
#endif
#endif
#else
#if defined(FORGE_HAS_STD_PARALLEL_SCHEDULER) || defined(FORGE_EXECUTION_BACKPORT_ACTIVE) || !defined(FORGE_HAS_NATIVE_SENDERS)
#error Forge must leave this execution surface to the vendor.
#endif
#endif

#if defined(EXPECT_VENDOR_MACRO)
#if !defined(__cpp_lib_parallel_scheduler) || __cpp_lib_parallel_scheduler != EXPECT_VENDOR_MACRO
#error The vendor feature macro changed.
#endif
#elif defined(__cpp_lib_parallel_scheduler)
#error The wrapper supplied a standard feature macro.
#endif

int main() {
#if defined(EXPECT_ROUTING)
    namespace ex = std::execution;
    auto scheduler = ex::get_parallel_scheduler();
    auto selected = ex::parallel_scheduler_replacement::query_parallel_scheduler_backend();
    return selected && scheduler.provider == selected ? 0 : 1;
#else
    return 0;
#endif
}
