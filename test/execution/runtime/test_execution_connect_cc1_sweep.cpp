#include <execution>
#include <forge_native_execution.hpp>

#include "native_policy_config.hpp"

#include <concepts>
#include <exception>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>

#include <gtest/gtest.h>

namespace {
namespace ex = std::execution;

struct sweep_environment {
    std::inplace_stop_token token;

    auto query(std::get_stop_token_t) const noexcept -> std::inplace_stop_token { return token; }
    auto query(ex::get_scheduler_t) const noexcept -> ex::inline_scheduler { return {}; }
    auto query(ex::get_start_scheduler_t) const noexcept -> ex::inline_scheduler { return {}; }
};

struct completion_count {
    int values = 0;
    int errors = 0;
    int stopped = 0;
};

template<class E>
struct sweep_receiver {
    using receiver_concept = ex::receiver_tag;
    sweep_environment* env;
    completion_count* count;

    auto get_env() const noexcept -> E { return *env; }
    void set_value(auto&&...) && noexcept { ++count->values; }
    void set_error(auto&&) && noexcept { ++count->errors; }
    void set_stopped() && noexcept { ++count->stopped; }
};

template<class A, class B>
struct same_signatures;
template<class... As, class... Bs>
struct same_signatures<ex::completion_signatures<As...>, ex::completion_signatures<Bs...>> {
    template<class T>
    static constexpr bool contains_a = (std::same_as<T, As> || ...);
    template<class T>
    static constexpr bool contains_b = (std::same_as<T, Bs> || ...);
    static constexpr bool value = sizeof...(As) == sizeof...(Bs) && (contains_b<As> && ...) && (contains_a<Bs> && ...);
};

struct inline_finish {
    void operator()() const noexcept {}
};

template<class E, class... Sigs, class S, class Drive = inline_finish>
void check(const char* name, sweep_environment& env, S sender, Drive drive = {}) {
    SCOPED_TRACE(name);
    using R = sweep_receiver<E>;
    static_assert(std::same_as<ex::env_of_t<R>, E>);
    static_assert(ex::sender_in<S, E>);
    using actual = ex::completion_signatures_of_t<S, E>;
    static_assert(same_signatures<actual, ex::completion_signatures<Sigs...>>::value);
    completion_count count;
    auto op = ex::connect(std::move(sender), R{&env, &count});
    ex::start(op);
    drive();
    EXPECT_EQ(count.values, 1);
    EXPECT_EQ(count.errors, 0);
    EXPECT_EQ(count.stopped, 0);
}

using int_value = ex::set_value_t(int);
using empty_value = ex::set_value_t();
using stopped = ex::set_stopped_t();
using exception_error = ex::set_error_t(std::exception_ptr);
using variant_value = ex::set_value_t(std::variant<std::tuple<int>>);

static_assert(!same_signatures<ex::completion_signatures<int_value, int_value>,
                               ex::completion_signatures<int_value, stopped>>::value);

template<class E>
void sweep() {
    std::inplace_stop_source stop_source;
    sweep_environment env{stop_source.get_token()};
    const ex::inline_scheduler scheduler{};
    const auto identity = [](int n) noexcept { return n; };
    const auto make_value = [](int n) noexcept { return ex::just(n); };

    check<E, int_value>("just", env, ex::just(3));
    check<E, int_value>("then", env, ex::then(ex::just(3), identity));
    check<E, int_value>("upon_error", env, ex::upon_error(ex::just_error(3), identity));
    check<E, int_value>("let_value", env, ex::let_value(ex::just(3), make_value));
    check<E, ex::set_value_t(std::inplace_stop_token)>("let_value environment-reading successor", env,
        ex::just() | ex::let_value([]() noexcept { return ex::read_env(std::get_stop_token); }));
    check<E, ex::set_value_t(int, int)>("when_all", env, ex::when_all(ex::just(3), ex::just(4)));
    check<E, variant_value>("when_all_with_variant", env, ex::when_all_with_variant(ex::just(3)));
    check<E, variant_value>("into_variant", env, ex::into_variant(ex::just(3)));
    check<E, int_value>("starts_on", env, ex::starts_on(scheduler, ex::just(3)));
    check<E, int_value>("continues_on", env, ex::continues_on(ex::just(3), scheduler));
    check<E, int_value>("on", env, ex::on(scheduler, ex::just(3)));
    check<E, int_value>("on with closure", env, ex::on(ex::continues_on(ex::just(3), scheduler), scheduler, ex::then(identity)));
    check<E, empty_value>("schedule", env, ex::schedule(scheduler));
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    int invocations = 0;
    check<E, int_value>("bulk", env, ex::bulk(ex::just(3), ex::seq, 2,
        [&](int, int&) noexcept { ++invocations; }));
    EXPECT_EQ(invocations, 2);
#endif
    check<E, int_value>("write_env", env, ex::write_env(ex::just(3), ex::env<>{}));
    check<E, ex::set_value_t(std::inplace_stop_token)>(
        "read_env", env, ex::read_env(std::get_stop_token));
    check<E, ex::set_value_t(std::optional<int>)>(
        "stopped_as_optional", env, ex::stopped_as_optional(ex::just(3)));
    check<E, int_value>("stopped_as_error", env, ex::stopped_as_error(ex::just(3), 5));
    check<E, int_value>("unstoppable", env, ex::unstoppable(ex::just(3)));

    ex::simple_counting_scope simple;
    check<E, int_value, stopped>("associate", env, ex::associate(ex::just(3), simple.get_token()));
    check<E, int_value, exception_error, stopped>(
        "spawn_future", env, ex::spawn_future(ex::just(3), simple.get_token()));
    // check destroys each operation and its sender before the scope is joined.
    check<E, empty_value>("simple_counting_scope::join", env, simple.join());

    ex::counting_scope counted;
    check<E, empty_value>("counting_scope::join", env, counted.join());

    ex::run_loop loop;
    check<E, empty_value, stopped>("run_loop::schedule", env, ex::schedule(loop.get_scheduler()), [&] {
        loop.finish();
        loop.run();
    });
}

TEST(ConnectCC1Sweep, LibrarySendersInObjectAndBorrowedEnvironments) {
    sweep<sweep_environment>();
    sweep<const sweep_environment&>();
    sweep<sweep_environment&>();
}
} // namespace
