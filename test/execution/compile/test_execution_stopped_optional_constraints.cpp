#include <execution>
#include "stopped_optional_probe.hpp"

#include <concepts>
#include <exception>
#include <memory>
#include <tuple>
#include <type_traits>

using namespace stopped_optional_probe;

template<class S>
concept direct_optional = requires(S&& source) {
    ex::stopped_as_optional(static_cast<S&&>(source));
};

template<class S>
concept piped_optional = requires(S&& source) {
    static_cast<S&&>(source) | ex::stopped_as_optional;
};

template<class S>
constexpr bool accepts_all_forms =
    direct_optional<S> && piped_optional<S>;

// Force the query itself to be a constant expression, including on compilers
// that elide evaluation of an empty class template argument.
template<class S, class Env>
concept constant_signatures = std::bool_constant<(
    static_cast<void>(ex::get_completion_signatures<S, Env>()), true)>::value;

template<class S, class Env>
concept direct_optional_in = requires(S&& source) {
    requires constant_signatures<
        decltype(ex::stopped_as_optional(static_cast<S&&>(source))), Env>;
};

template<class S, class Env>
concept piped_optional_in = requires(S&& source) {
    requires constant_signatures<
        decltype(static_cast<S&&>(source) | ex::stopped_as_optional), Env>;
};

template<class S, class Env>
constexpr bool accepts_all_forms_in =
    direct_optional_in<S, Env> && piped_optional_in<S, Env>;

template<class S, class Env>
constexpr bool rejects_all_forms_in =
    !direct_optional_in<S, Env> && !piped_optional_in<S, Env>;

static_assert(accepts_all_forms<single_sender>);
static_assert(accepts_all_forms<tuple_sender>);
static_assert(accepts_all_forms<empty_tuple_sender>);
static_assert(accepts_all_forms<zero_sender>);
static_assert(accepts_all_forms<void_sender>);
static_assert(accepts_all_forms<error_sender>);
static_assert(accepts_all_forms<stopped_sender>);
static_assert(accepts_all_forms<multi_sender>);
static_assert(accepts_all_forms<same_decay_sender>);
static_assert(accepts_all_forms<mixed_void_sender>);
static_assert(accepts_all_forms_in<single_sender, ex::env<>>);
static_assert(accepts_all_forms_in<tuple_sender, ex::env<>>);
static_assert(accepts_all_forms_in<empty_tuple_sender, ex::env<>>);
static_assert(rejects_all_forms_in<zero_sender, ex::env<>>);
static_assert(rejects_all_forms_in<void_sender, ex::env<>>);
static_assert(rejects_all_forms_in<error_sender, ex::env<>>);
static_assert(rejects_all_forms_in<stopped_sender, ex::env<>>);
static_assert(rejects_all_forms_in<multi_sender, ex::env<>>);
static_assert(rejects_all_forms_in<same_decay_sender, ex::env<>>);
static_assert(rejects_all_forms_in<mixed_void_sender, ex::env<>>);

using single_optional = decltype(ex::stopped_as_optional(single_sender{}));
using tuple_optional = decltype(ex::stopped_as_optional(tuple_sender{}));
using empty_tuple_optional = decltype(ex::stopped_as_optional(empty_tuple_sender{}));
static_assert(std::same_as<ex::completion_signatures_of_t<single_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<int>), ex::set_error_t(long)>>);
static_assert(std::same_as<ex::completion_signatures_of_t<tuple_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<std::tuple<int, double>>)>>);
static_assert(std::same_as<ex::completion_signatures_of_t<empty_tuple_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<std::tuple<>>)>>);
static_assert(!ex::sends_stopped<single_optional>);

struct throwing_move {
    throwing_move() = default;
    throwing_move(throwing_move&&) noexcept(false) {}
    throwing_move(const throwing_move&) = delete;
};
using throwing_sender = signature_sender<ex::completion_signatures<
    ex::set_value_t(throwing_move), ex::set_stopped_t()>>;
using throwing_optional = decltype(ex::stopped_as_optional(throwing_sender{}));
static_assert(std::same_as<ex::completion_signatures_of_t<throwing_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<throwing_move>),
        ex::set_error_t(std::exception_ptr)>>);
using move_only_optional = decltype(ex::stopped_as_optional(ex::just(std::unique_ptr<int>{})));
static_assert(std::same_as<ex::completion_signatures_of_t<move_only_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<std::unique_ptr<int>>)>>);

static_assert(!ex::sender_in<dependent_sender>);
static_assert(accepts_all_forms<dependent_sender>);
static_assert(accepts_all_forms_in<dependent_sender, value_env>);
static_assert(rejects_all_forms_in<dependent_sender, void_env>);
static_assert(rejects_all_forms_in<dependent_sender, no_value_env>);
static_assert(rejects_all_forms_in<dependent_sender, multi_env>);
using dependent_optional = decltype(ex::stopped_as_optional(dependent_sender{}));
static_assert(!ex::sender_in<dependent_optional>);
static_assert(ex::sender_in<dependent_optional, value_env>);
static_assert(!ex::sender_in<dependent_optional, void_env>);
static_assert(!ex::sender_in<dependent_optional, no_value_env>);
static_assert(!ex::sender_in<dependent_optional, multi_env>);
static_assert(std::same_as<ex::completion_signatures_of_t<dependent_optional, value_env>,
    ex::completion_signatures<ex::set_value_t(std::optional<int>)>>);

template<class S, class Env>
concept member_connectable = requires(S&& source) {
    static_cast<S&&>(source).connect(receiver<Env>{});
};

static_assert(member_connectable<dependent_optional, value_env>);
static_assert(member_connectable<const dependent_optional&, value_env>);
static_assert(ex::__forge_sender_to<dependent_optional, receiver<value_env>>);
static_assert(!member_connectable<dependent_optional, void_env>);
static_assert(!member_connectable<const dependent_optional&, void_env>);
static_assert(!member_connectable<dependent_optional, no_value_env>);
static_assert(!member_connectable<const dependent_optional&, no_value_env>);
static_assert(!member_connectable<dependent_optional, multi_env>);
static_assert(!member_connectable<const dependent_optional&, multi_env>);

using scheduler_source = decltype(ex::read_env(ex::get_scheduler));
static_assert(accepts_all_forms<scheduler_source>);
static_assert(accepts_all_forms_in<scheduler_source, scheduler_env>);
using scheduler_optional = decltype(ex::stopped_as_optional(ex::read_env(ex::get_scheduler)));
static_assert(std::same_as<ex::completion_signatures_of_t<scheduler_optional, scheduler_env>,
    ex::completion_signatures<ex::set_value_t(std::optional<ex::inline_scheduler>)>>);
static_assert(member_connectable<scheduler_optional, scheduler_env>);
static_assert(member_connectable<const scheduler_optional&, scheduler_env>);

static_assert(std::is_void_v<std::invoke_result_t<empty_void_query&, ex::env<>>>);
static_assert(std::same_as<std::invoke_result_t<empty_void_query&, value_env>, int>);
using empty_void_source = decltype(ex::read_env(empty_void_query{}));
static_assert(accepts_all_forms<empty_void_source>);
static_assert(accepts_all_forms_in<empty_void_source, value_env>);
using empty_void_optional = decltype(ex::stopped_as_optional(ex::read_env(empty_void_query{})));
static_assert(std::same_as<ex::completion_signatures_of_t<empty_void_optional, value_env>,
    ex::completion_signatures<ex::set_value_t(std::optional<int>)>>);
static_assert(member_connectable<empty_void_optional, value_env>);
static_assert(member_connectable<const empty_void_optional&, value_env>);

template<class Env>
concept sees_local_query = requires(const Env& env) { env.query(local_query{}); };
static_assert(sees_local_query<value_env>);
static_assert(!sees_local_query<ex::__forge_detail::__fwd_env_t<value_env>>);
static_assert(std::same_as<ex::completion_signatures_of_t<dependent_sender,
    ex::__forge_detail::__fwd_env_t<value_env>>,
    ex::completion_signatures<ex::set_value_t(int), ex::set_stopped_t()>>);

int main() {
    auto direct = ex::stopped_as_optional(ex::just(42));
    auto piped = ex::just(1, 2) | ex::stopped_as_optional;
    auto closure = ex::just(std::tuple<>{}) | ex::stopped_as_optional;
    (void)direct;
    (void)piped;
    (void)closure;
}
