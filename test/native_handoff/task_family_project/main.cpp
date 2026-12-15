// The consumer of the task-family handoff fixtures. It includes <execution>
// through forge::std, which alone supplies the wrapper, and checks, for the
// fixture it is built for, who owns the declarations and that Forge supplies
// the corresponding capability macros only on injection.

#include <execution>

#if defined(TASK_FIXTURE_PARALLEL_MACRO)
#if !defined(__cpp_lib_parallel_scheduler) || __cpp_lib_parallel_scheduler != 202506L
#error The parallel scheduler feature macro of the vendor must be left as it is.
#endif
#elif defined(__cpp_lib_parallel_scheduler)
#error Forge must not supply the parallel scheduler feature macro.
#endif

#if defined(TASK_FIXTURE_NONE) || defined(TASK_FIXTURE_NO_COROUTINES) || \
    defined(TASK_FIXTURE_NO_COROUTINES_RELEASE)

#if !defined(FORGE_EXECUTION_BACKPORT_ACTIVE) || defined(FORGE_HAS_NATIVE_SENDERS)
#error Without native evidence Forge must inject <execution>.
#endif
#if !defined(FORGE_HAS_STD_PARALLEL_SCHEDULER) || FORGE_HAS_STD_PARALLEL_SCHEDULER != 1
#error The parallel scheduler must be available even without coroutines.
#endif
#if defined(__cpp_lib_senders) || defined(__cpp_lib_task)
#error Forge must not supply the senders or task feature macro.
#endif

#if defined(TASK_FIXTURE_NO_COROUTINES) || defined(TASK_FIXTURE_NO_COROUTINES_RELEASE)
#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L
#error This fixture must compile without coroutine support.
#endif
#if defined(FORGE_HAS_STD_TASK)
#error Forge must not publish the task capability without coroutines.
#endif

static_assert(std::execution::sender<decltype(std::execution::just())>);
int main() {}

#else

#if !defined(FORGE_HAS_STD_TASK) || FORGE_HAS_STD_TASK != 1
#error The injected coroutine task must publish FORGE_HAS_STD_TASK as 1.
#endif

#include <coroutine>
#include <exception>
#include <utility>

namespace ex = std::execution;

struct environment {
    using start_scheduler_type = ex::inline_scheduler;
};

ex::task<int, environment> seven() {
    co_return co_await ex::just(7);
}

struct receiver {
    using receiver_concept = ex::receiver_tag;

    struct env {
        ex::inline_scheduler query(ex::get_start_scheduler_t) const noexcept { return {}; }
    };

    env get_env() const noexcept { return {}; }
    void set_value(int value) && noexcept { *result = value; }
    void set_error(std::exception_ptr) && noexcept { *result = -1; }
    void set_stopped() && noexcept { *result = -2; }

    int* result;
};

// The replacement interface comes with the injection, once.
using owned_proxy = ex::parallel_scheduler_replacement::receiver_proxy;

int main() {
    int result = 0;
    auto operation = ex::connect(seven(), receiver{&result});
    ex::start(operation);
    return result == 7 ? 0 : 1;
}

#endif

#else

#if defined(FORGE_HAS_STD_TASK)
#error Forge must not publish the task capability when it stands aside.
#endif
#if defined(FORGE_HAS_STD_PARALLEL_SCHEDULER)
#error Forge must not publish its parallel scheduler capability when it stands aside.
#endif
#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
#error Forge must not inject <execution> over this fixture.
#endif
#if !defined(FORGE_HAS_NATIVE_SENDERS)
#error The wrapper must be told to stand aside for this fixture.
#endif

#if defined(TASK_FIXTURE_TASK_MACRO) || defined(TASK_FIXTURE_TASK_MACRO_HOST_MACROS) || \
    defined(TASK_FIXTURE_MISSING_TASK_WAIT) || defined(TASK_FIXTURE_LITERAL_TASK_WAIT) || \
    defined(TASK_FIXTURE_OLD_TASK) || \
    defined(TASK_FIXTURE_UPDATED_TASK) || defined(TASK_FIXTURE_UNSIGNED_TASK) || \
    defined(TASK_FIXTURE_ALWAYS_STOPPED) || defined(TASK_FIXTURE_NEVER_STOPPED) || \
    defined(TASK_FIXTURE_UNLINKED_SCHEDULE) || \
    defined(TASK_FIXTURE_UNLINKED_TASK) || defined(TASK_FIXTURE_INPLACE_UPDATED_TASK) || \
    defined(TASK_FIXTURE_INPLACE_OLD_TASK) || defined(TASK_FIXTURE_THREADED_TASK)
#define TASK_FIXTURE_HAS_VENDOR_TASK_MACRO 1
#if !defined(__cpp_lib_task) || __cpp_lib_task != 202506L
#error The task feature macro of the vendor must be left as it is.
#endif
#else
#if defined(__cpp_lib_task)
#error Forge must not supply the task feature macro.
#endif
#endif

#if defined(TASK_FIXTURE_COMPLETE_CORE) || defined(TASK_FIXTURE_UNLINKED_CORE) || \
    (defined(TASK_FIXTURE_HAS_VENDOR_TASK_MACRO) && !defined(TASK_FIXTURE_TASK_MACRO) && \
     !defined(TASK_FIXTURE_TASK_MACRO_HOST_MACROS))
#if !defined(__cpp_lib_senders) || __cpp_lib_senders != 202506L
#error The senders feature macro of the vendor must be left as it is.
#endif
#elif defined(__cpp_lib_senders)
#error Forge must not supply the senders feature macro.
#endif

#if defined(TASK_FIXTURE_COMPLETE_CORE) || \
    (defined(TASK_FIXTURE_HAS_VENDOR_TASK_MACRO) && !defined(TASK_FIXTURE_TASK_MACRO) && \
     !defined(TASK_FIXTURE_TASK_MACRO_HOST_MACROS))
#if !defined(FORGE_NATIVE_SENDERS_COMPLETE) || FORGE_NATIVE_SENDERS_COMPLETE != 1
#error The complete native core must be reported as complete.
#endif
// The native core is the one in use.
using native_sender = std::execution::synthetic_sender<1>;
#else
// Stand-aside without a usable native core: the switch is defined, and the
// completeness value says that senders are not there to be used.
#if !defined(FORGE_NATIVE_SENDERS_COMPLETE) || FORGE_NATIVE_SENDERS_COMPLETE != 0
#error A partial cohort must be reported as incomplete.
#endif
#endif

#if defined(TASK_FIXTURE_PARTIAL_CORE) || defined(TASK_FIXTURE_PARTIAL_CORE_UNLINKED) || \
    defined(TASK_FIXTURE_PARTIAL_CORE_HOST_MACROS)
// The vendor's one declaration is what the consumer sees.
static_assert(sizeof(std::execution::connect_t) == 1);
#endif

#if defined(TASK_FIXTURE_PARTIAL_CORE_UNLINKED)
// The final application supplies the vendor's runtime.
namespace std::execution {
int forge_test_vendor_core_runtime() noexcept { return 1; }
} // namespace std::execution
#endif

#if defined(TASK_FIXTURE_SPI_NAME) || defined(TASK_FIXTURE_SPI_NAME_UNLINKED) || \
    defined(TASK_FIXTURE_SPI_NAME_LINK_OPTION) || defined(TASK_FIXTURE_SPI_NAME_IMPORTED_TARGET) || \
    defined(TASK_FIXTURE_SPI_NAME_HOST_MACROS)
// Still the vendor's forward declaration: the class is incomplete.
template<class Type>
concept complete = requires { sizeof(Type); };
static_assert(!complete<std::execution::parallel_scheduler_replacement::receiver_proxy>);
#endif

#if defined(TASK_FIXTURE_SPI_NAME_UNLINKED)
// The final application supplies the vendor's runtime.
namespace std::execution::parallel_scheduler_replacement {
int forge_test_vendor_runtime() noexcept { return 1; }
} // namespace std::execution::parallel_scheduler_replacement
#endif

#if defined(TASK_FIXTURE_PARALLEL_TYPE)
using vendor_parallel_scheduler = std::execution::parallel_scheduler*;
#endif
#if defined(TASK_FIXTURE_PARALLEL_GETTER)
using vendor_getter = decltype(std::execution::get_parallel_scheduler);
#endif

#if defined(TASK_FIXTURE_HAS_VENDOR_TASK_MACRO) && !defined(TASK_FIXTURE_TASK_MACRO) && \
    !defined(TASK_FIXTURE_TASK_MACRO_HOST_MACROS)
// The vendor's task, not Forge's.
using native_ladder = decltype(std::execution::synthetic_task::select_start_scheduler<
    std::execution::inline_scheduler, std::execution::env<>>);
#endif

#if !defined(TASK_FIXTURE_RUNTIME_MAIN)
int main() {
    return 0;
}
#endif

#endif
