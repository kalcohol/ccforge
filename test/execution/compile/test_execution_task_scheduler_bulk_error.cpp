#include <execution>

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#error "This probe must see native execution policies"
#endif

#include <exception>
#include <memory>
#include <type_traits>
#include <utility>

namespace ex = std::execution;
namespace ts = ex::__forge_task_scheduler;

#if defined(FORGE_TASK_BULK_ERROR_REJECT)
struct wrapped_error {};
#elif defined(FORGE_TASK_BULK_ERROR_CONVERT)
struct wrapped_error {
    operator std::exception_ptr() const noexcept { return {}; }
};
#else
using wrapped_error = std::exception_ptr;
#endif

template<class S>
concept plain_bulk = requires { typename ex::tag_of_t<S>; } &&
    std::same_as<ex::tag_of_t<S>, ex::bulk_t>;

struct domain {
    template<plain_bulk S, class Env>
    auto transform_sender(ex::set_value_t, S&&, const Env&) const {
        return ex::just_error(wrapped_error{});
    }
};

struct scheduler {
    using scheduler_concept = ex::scheduler_tag;

    auto schedule() const noexcept { return ex::inline_scheduler{}.schedule(); }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
    bool operator==(const scheduler&) const noexcept = default;
};

int main() {
    ts::__backend_for<scheduler, std::allocator<void>> concrete{scheduler{}, {}};
    (void)concrete;
}
