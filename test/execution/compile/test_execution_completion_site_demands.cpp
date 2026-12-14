// A control and two deliberate instantiations of the guarded expressions.
#include <execution>
#include <concepts>
#include <type_traits>
#include <utility>

namespace {
namespace ex = std::execution;
using V = ex::set_value_t;
using E = ex::set_error_t;
using S = ex::set_stopped_t;
using empty = ex::env<>;

struct attrs {
    template<class Tag, class... Env>
    auto query(ex::get_completion_domain_t<Tag>, Env&&...) const noexcept {
        static_assert(!std::same_as<Tag, E>, "unused error query");
        return ex::default_domain{};
    }
};
struct source {
    using sender_concept = ex::sender_tag;
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() {
        return ex::completion_signatures<V(int), S()>{};
    }
    attrs get_env() const noexcept { return {}; }
};
struct callback {
    template<class T>
    auto operator()(T n) const {
        static_assert(!std::same_as<T, int>, "unused callback");
        return n;
    }
};
using sender = decltype(ex::then(source{}, callback{}));
using attributes = ex::env_of_t<sender>;
using recovered = decltype(ex::upon_stopped(std::declval<sender>(), []() noexcept { return 0; }));
static_assert(std::invocable<ex::get_completion_domain_t<S>, attributes, empty>);
static_assert(std::invocable<ex::get_completion_domain_t<V>, attributes, empty>);
static_assert(!std::invocable<ex::get_completion_domain_t<S>, ex::env_of_t<recovered>, empty>);
static_assert(!std::invocable<ex::get_completion_scheduler_t<S>, ex::env_of_t<recovered>, empty>);
// A stopped query does not depend on the value callback, even when the
// value result would otherwise be needed to form the full signatures.
using group = decltype(ex::when_all(std::declval<sender>()));
using bound = decltype(ex::associate(std::declval<sender>(),
                                    std::declval<ex::simple_counting_scope::scope_token>()));
using shifted = decltype(ex::continues_on(std::declval<sender>(),
                                         std::declval<ex::run_loop::scheduler>()));
using converted = decltype(ex::into_variant(std::declval<sender>()));
static_assert(std::invocable<ex::get_completion_domain_t<S>, ex::env_of_t<group>, empty>);
static_assert(std::invocable<ex::get_completion_domain_t<S>, ex::env_of_t<bound>, empty>);
static_assert(std::invocable<ex::get_completion_domain_t<S>, ex::env_of_t<shifted>, empty>);
static_assert(std::invocable<ex::get_completion_domain_t<S>, ex::env_of_t<converted>, empty>);

using valid = decltype(ex::then(source{}, [](int n) noexcept { return n; }));
static_assert(!std::invocable<ex::get_completion_domain_t<E>, ex::env_of_t<valid>, empty>);
static_assert(std::invocable<ex::get_completion_domain_t<V>, ex::env_of_t<valid>, empty>);
#if defined(FORGE_TEST_QUERY_ACTIVE)
static_assert(std::invocable<ex::get_completion_domain_t<E>, attrs, empty>);
#elif defined(FORGE_TEST_CALLBACK_ACTIVE)
static_assert(std::invocable<ex::get_completion_domain_t<E>, attributes, empty>);
#endif
}

int main() {}
