#include <execution>
#include <exception>
#include <type_traits>

static_assert(std::execution::sender<decltype(std::execution::just(42))>);
static_assert(std::execution::enable_sender<decltype(std::execution::just(42))>);
static_assert(std::execution::scheduler<std::execution::run_loop::scheduler>);
static_assert(std::execution::scheduler<std::execution::inline_scheduler>);
static_assert(std::is_empty_v<std::execution::get_start_scheduler_t>);
static_assert(std::is_empty_v<std::execution::get_delegation_scheduler_t>);
static_assert(std::is_empty_v<std::execution::get_forward_progress_guarantee_t>);
static_assert(std::is_empty_v<std::execution::get_completion_scheduler_t<std::execution::set_value_t>>);
static_assert(std::is_empty_v<std::execution::as_awaitable_t>);
static_assert(std::is_empty_v<std::execution::schedule_from_t>);
static_assert(std::same_as<decltype(std::execution::forward_progress_guarantee::concurrent),
                           std::execution::forward_progress_guarantee>);

template<class S, class CPO>
concept has_completion_scheduler = requires(const S& sndr) {
    std::execution::get_completion_scheduler<CPO>(std::execution::get_env(sndr));
};

static_assert(!has_completion_scheduler<decltype(std::execution::just(42)),
                                        std::execution::set_value_t>);
static_assert(!has_completion_scheduler<decltype(std::execution::just_error(42)),
                                        std::execution::set_error_t>);
static_assert(!has_completion_scheduler<decltype(std::execution::just_stopped()),
                                        std::execution::set_stopped_t>);

static_assert(!has_completion_scheduler<decltype(std::execution::schedule(std::execution::inline_scheduler{})),
                                        std::execution::set_value_t>);

static_assert(std::same_as<
    decltype(std::execution::get_forward_progress_guarantee(std::execution::inline_scheduler{})),
    std::execution::forward_progress_guarantee>);
static_assert(std::execution::get_forward_progress_guarantee(std::execution::inline_scheduler{}) ==
              std::execution::forward_progress_guarantee::weakly_parallel);

struct explicit_progress_scheduler {
    using scheduler_concept = std::execution::scheduler_tag;
    constexpr auto query(std::execution::get_forward_progress_guarantee_t) const noexcept
        -> std::execution::forward_progress_guarantee {
        return std::execution::forward_progress_guarantee::weakly_parallel;
    }

    bool operator==(const explicit_progress_scheduler&) const noexcept = default;

    auto schedule() const noexcept {
        return std::execution::just();
    }
};

static_assert(std::execution::scheduler<explicit_progress_scheduler>);
static_assert(std::execution::get_forward_progress_guarantee(explicit_progress_scheduler{}) ==
              std::execution::forward_progress_guarantee::weakly_parallel);

namespace scheduler_order {
namespace ex = std::execution;
using scheduler = explicit_progress_scheduler;
static_assert(ex::scheduler<const scheduler&>);

template<class S>
concept copyable_value = std::copyable<std::remove_cvref_t<S>>;
template<class S>
concept tagged = std::derived_from<typename std::remove_cvref_t<S>::scheduler_concept, ex::scheduler_tag>;

// [exec.sched] already contains both constraints. Distinct return types
// keep the templates' signatures distinct even when they accept the same S.
template<ex::scheduler S> std::false_type by_copy(S&&);
template<ex::scheduler S> requires copyable_value<S> std::true_type by_copy(S&&);
template<ex::scheduler S> std::false_type by_tag(S&&);
template<ex::scheduler S> requires tagged<S> std::true_type by_tag(S&&);

// Give each dependent requirement a successful substitution too.
void by_copy(int);
void by_tag(int);
template<class S> constexpr bool can_pick_copy = requires(S&& s) { by_copy(static_cast<S&&>(s)); };
template<class S> constexpr bool can_pick_tag = requires(S&& s) { by_tag(static_cast<S&&>(s)); };
static_assert(can_pick_copy<int> && can_pick_tag<int>);
static_assert(!can_pick_copy<scheduler> && !can_pick_tag<scheduler>);
static_assert(!can_pick_copy<const scheduler&> && !can_pick_tag<const scheduler&>);

template<copyable_value S> std::false_type from_copy(S&&);
template<ex::scheduler S> std::true_type from_copy(S&&);
template<tagged S> std::false_type from_tag(S&&);
template<ex::scheduler S> std::true_type from_tag(S&&);
static_assert(decltype(from_copy(scheduler{}))::value);
static_assert(decltype(from_tag(scheduler{}))::value);

// The sender requirement inside the requires-expression is not a
// separate atom, so spelling it separately makes this overload win.
template<ex::scheduler S> std::false_type by_sender(S&&);
template<ex::scheduler S> requires ex::sender<ex::schedule_result_t<S>>
std::true_type by_sender(S&&);
static_assert(decltype(by_sender(scheduler{}))::value);
} // namespace scheduler_order

namespace signature_queries {
namespace ex = std::execution;
using signatures = ex::completion_signatures<ex::set_value_t(int)>;

template<bool Typed, class Error = ex::dependent_sender_error>
struct needs_env {
    using sender_concept = ex::sender_tag;

    template<class Self, class... Env>
    static consteval auto get_completion_signatures() {
        if constexpr (sizeof...(Env) == 0) throw Error{};
        // Without an environment, the return type is void unless Typed.
        if constexpr (sizeof...(Env) != 0 || Typed) return signatures{};
    }
};
static_assert(!ex::sender_in<needs_env<false>> && !ex::sender_in<needs_env<true>>);
static_assert(std::same_as<ex::completion_signatures_of_t<needs_env<false>, ex::env<>>, signatures>);
static_assert(std::same_as<ex::completion_signatures_of_t<needs_env<true>, ex::env<>>, signatures>);

#if defined(__cpp_constexpr_exceptions) && __cpp_constexpr_exceptions >= 202411L && \
    defined(__cpp_lib_constexpr_exceptions) && __cpp_lib_constexpr_exceptions >= 202502L
static_assert(ex::dependent_sender<needs_env<false>> && ex::dependent_sender<needs_env<true>>);

struct other_error : std::exception {};
static_assert([]() consteval {
    try {
        (void)ex::get_completion_signatures<needs_env<false, other_error>>();
    } catch (const other_error&) {
        return true;
    }
    return false;
}());
#endif
} // namespace signature_queries

struct value_only_receiver {
    using receiver_concept = std::execution::receiver_tag;

    void set_value(int) && noexcept {}
    void set_error(std::exception_ptr) && noexcept {}

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

static_assert(requires {
    std::execution::connect(
        std::execution::just(42),
        value_only_receiver{});
});

int main() {
    auto sndr = std::execution::just(42);
    auto op = std::execution::connect(std::move(sndr), value_only_receiver{});
    std::execution::start(op);
    return 0;
}
