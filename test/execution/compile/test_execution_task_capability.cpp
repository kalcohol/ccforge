#if defined(FORGE_FORCE_SENDERS_BACKPORT)
// Forced injection may start with vendor macros from either native header.
#include <forge_native_execution.hpp>
#include <version>

#ifdef __cpp_lib_senders
#define FORGE_TEST_VENDOR_SENDERS
constexpr long vendor_senders = __cpp_lib_senders;
#endif
#ifdef __cpp_lib_task
#define FORGE_TEST_VENDOR_TASK
constexpr long vendor_task = __cpp_lib_task;
#endif
#ifdef __cpp_lib_parallel_scheduler
#define FORGE_TEST_VENDOR_PARALLEL_SCHEDULER
constexpr long vendor_parallel_scheduler = __cpp_lib_parallel_scheduler;
#endif
#endif

#include <execution>

#if !defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
#error This control must use the execution backport.
#endif

// Outside forced mode the baseline is empty: all three macros must be absent.
#if defined(__cpp_lib_senders) != defined(FORGE_TEST_VENDOR_SENDERS)
#error Forge must not add or remove the standard senders feature macro.
#elif defined(__cpp_lib_senders)
static_assert(__cpp_lib_senders == vendor_senders);
#endif
#if defined(__cpp_lib_task) != defined(FORGE_TEST_VENDOR_TASK)
#error Forge must not add or remove the standard task feature macro.
#elif defined(__cpp_lib_task)
static_assert(__cpp_lib_task == vendor_task);
#endif
#if defined(__cpp_lib_parallel_scheduler) != defined(FORGE_TEST_VENDOR_PARALLEL_SCHEDULER)
#error Forge must not add or remove the standard parallel scheduler feature macro.
#elif defined(__cpp_lib_parallel_scheduler)
static_assert(__cpp_lib_parallel_scheduler == vendor_parallel_scheduler);
#endif

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L
#if defined(FORGE_TEST_TASK_NO_COROUTINES)
#error This control must compile without coroutine support.
#endif
#if !defined(FORGE_HAS_STD_TASK) || FORGE_HAS_STD_TASK != 1
#error The injected coroutine task must publish FORGE_HAS_STD_TASK as 1.
#endif
#else
#if !defined(FORGE_TEST_TASK_NO_COROUTINES) && !defined(FORGE_FORCE_SENDERS_BACKPORT)
#error This control must compile with coroutine support.
#endif
#if defined(FORGE_HAS_STD_TASK)
#error Forge must not publish the task capability without coroutines.
#endif
#endif

int main() {}
