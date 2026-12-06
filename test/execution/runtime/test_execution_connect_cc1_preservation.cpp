#include <execution>

#include <concepts>
#include <coroutine>
#include <exception>
#include <type_traits>
#include <utility>

#include <gtest/gtest.h>

namespace {
namespace ex = std::execution;

using int_value = ex::completion_signatures<ex::set_value_t(int)>;
using associated_value = ex::completion_signatures<ex::set_value_t(int), ex::set_stopped_t()>;

struct leaf {
    using sender_concept = ex::sender_tag;
    template<class, class>
    static consteval auto get_completion_signatures() -> int_value { return {}; }
    template<class R>
    auto connect(R r) const { return ex::connect(ex::just(42), std::move(r)); }
};

struct volatile_start_domain {
    template<class E>
    auto transform_sender(ex::start_t, leaf, const E&) const noexcept { return ex::just(42L); }
};

struct associated_env {
    auto query(ex::get_domain_t) const noexcept -> ex::default_domain { return {}; }
    auto query(ex::get_domain_t) const volatile noexcept -> volatile_start_domain { return {}; }
};

struct completion {
    int calls = 0;
    int value = 0;
};

struct associated_receiver {
    using receiver_concept = ex::receiver_tag;
    const volatile associated_env* env;
    completion* outcome;

    auto get_env() const noexcept -> const volatile associated_env& { return *env; }
    void set_value(int n) && noexcept { ++outcome->calls; outcome->value = n; }
    void set_value(long) && noexcept { ++outcome->calls; outcome->value = -3; }
    void set_error(std::exception_ptr) && noexcept { ++outcome->calls; outcome->value = -1; }
    void set_stopped() && noexcept { ++outcome->calls; outcome->value = -2; }
};

TEST(ConnectCC1Preservation, VolatileEnvironmentKeepsAssociatedValueType) {
    using E = const volatile associated_env&;
    static_assert(std::same_as<ex::completion_signatures_of_t<leaf, E>, int_value>);
    associated_env env;
    completion direct;
    auto direct_op = ex::connect(leaf{}, associated_receiver{&env, &direct});
    ex::start(direct_op);
    EXPECT_EQ(direct.calls, 1);
    EXPECT_EQ(direct.value, 42);

    ex::simple_counting_scope scope;
    completion associated;
    {
        auto sender = ex::associate(leaf{}, scope.get_token());
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), E>, associated_value>);
        auto op = ex::connect(std::move(sender), associated_receiver{&env, &associated});
        ex::start(op);
    }
    EXPECT_EQ(associated.calls, 1);
    EXPECT_EQ(associated.value, 42);

    completion composed;
    {
        auto sender = ex::let_value(ex::associate(leaf{}, scope.get_token()),
            [](auto& n) noexcept { return ex::just(int(n)); });
        auto op = ex::connect(std::move(sender), associated_receiver{&env, &composed});
        ex::start(op);
    }
    EXPECT_EQ(composed.calls, 1);
    EXPECT_EQ(composed.value, 42);
    EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
}

struct extra_error {};
using coroutine_values = ex::completion_signatures<
    ex::set_value_t(int), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
using extra_values = ex::completion_signatures<
    ex::set_value_t(int), ex::set_error_t(std::exception_ptr), ex::set_stopped_t(), ex::set_error_t(extra_error)>;

struct original {
    using sender_concept = ex::sender_tag;
    template<class, class>
    static consteval auto get_completion_signatures() -> coroutine_values { return {}; }
    template<class R>
    auto connect(R r) const { return ex::connect(ex::just(42), std::move(r)); }
};

struct fresh_answer : original {
    template<class, class>
    static consteval auto get_completion_signatures() -> extra_values { return {}; }
};

struct ready {
    using sender_concept = ex::sender_tag;
    template<class, class>
    static consteval auto get_completion_signatures() -> coroutine_values { return {}; }
    bool await_ready() const noexcept { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    int await_resume() const noexcept { return 42; }
};

struct tempting_awaitable;
struct fresh_domain {
    template<class E>
    auto transform_sender(ex::set_value_t, const tempting_awaitable&, const E&) const noexcept
        -> fresh_answer { return {}; }
};
struct fresh_attrs {
    template<class E>
    auto query(ex::get_completion_domain_t<>, const E&) const noexcept -> fresh_domain { return {}; }
};
struct tempting_awaitable : ready {
    auto get_env() const noexcept -> fresh_attrs { return {}; }
};
struct awaitable_start_domain {
    template<class S, class E>
        requires std::same_as<std::remove_cvref_t<S>, original>
    auto transform_sender(ex::start_t, S&&, const E&) const noexcept
        -> tempting_awaitable { return {}; }
};
struct awaitable_start_env {
    auto query(ex::get_domain_t) const noexcept -> awaitable_start_domain { return {}; }
};

struct ordinary_env;
struct volatile_env;
struct member_domain {
    auto transform_sender(ex::start_t, ready, const ordinary_env&) const noexcept -> fresh_answer { return {}; }
    auto transform_sender(ex::start_t, ready, const volatile_env&) const noexcept -> original { return {}; }
};
struct ordinary_env {
    auto query(ex::get_domain_t) const noexcept -> member_domain { return {}; }
};
struct volatile_env {
    auto query(ex::get_domain_t) const noexcept -> member_domain { return {}; }
};

struct observed_env {};
struct q4_awaitable : ready {
    template<class, class E>
    static consteval auto get_completion_signatures()
        -> std::conditional_t<std::same_as<E, ex::env<>>, extra_values, coroutine_values> { return {}; }
};

template<class OrdinaryEnv, class VolatileEnv>
struct volatile_receiver {
    using receiver_concept = ex::receiver_tag;
    completion* outcome;
    int* queries;

    volatile_receiver(completion* o, int* q) noexcept : outcome(o), queries(q) {}
    volatile_receiver(volatile_receiver&&) noexcept = default;
    volatile_receiver(volatile volatile_receiver& r) noexcept : volatile_receiver(r.outcome, r.queries) {}
    volatile_receiver(volatile volatile_receiver&& r) noexcept : volatile_receiver(r.outcome, r.queries) {}

    auto get_env() const noexcept -> OrdinaryEnv { return {}; }
    auto get_env() const volatile noexcept -> VolatileEnv { ++*queries; return {}; }
    void set_value(int n) volatile && noexcept { ++outcome->calls; outcome->value = n; }
    void set_error(std::exception_ptr) volatile && noexcept { ++outcome->calls; outcome->value = -1; }
    void set_stopped() volatile && noexcept { ++outcome->calls; outcome->value = -2; }
};

TEST(ConnectCC1Preservation, VolatileLvalueReceiverKeepsMemberConnection) {
    static_assert(std::same_as<ex::completion_signatures_of_t<original, awaitable_start_env>, coroutine_values>);
    static_assert(std::same_as<ex::completion_signatures_of_t<tempting_awaitable, awaitable_start_env>, extra_values>);
    completion outcome;
    int queries = 0;
    volatile volatile_receiver<ex::env<>, awaitable_start_env> r{&outcome, &queries};
    auto op = ex::connect(original{}, r);
    ex::start(op);
    EXPECT_EQ(outcome.calls, 1);
    EXPECT_EQ(outcome.value, 42);
    EXPECT_EQ(queries, 0);
}

TEST(ConnectCC1Preservation, VolatileXvalueReceiverKeepsMemberConnection) {
    static_assert(std::same_as<ex::completion_signatures_of_t<ready, ex::env<>>, coroutine_values>);
    static_assert(std::same_as<ex::completion_signatures_of_t<ready, ordinary_env>, extra_values>);
    completion outcome;
    int queries = 0;
    volatile volatile_receiver<ordinary_env, volatile_env> r{&outcome, &queries};
    auto op = ex::connect(ready{}, std::move(r));
    ex::start(op);
    EXPECT_EQ(outcome.calls, 1);
    EXPECT_EQ(outcome.value, 42);
    EXPECT_EQ(queries, 1);
}

TEST(ConnectCC1Preservation, VolatileXvalueAwaitableKeepsItsAdvertisedList) {
    static_assert(std::same_as<ex::completion_signatures_of_t<q4_awaitable, observed_env>, coroutine_values>);
    static_assert(std::same_as<ex::completion_signatures_of_t<q4_awaitable, ex::env<>>, extra_values>);
    completion outcome;
    int queries = 0;
    volatile volatile_receiver<observed_env, observed_env> r{&outcome, &queries};
    // No custom domain. The coroutine candidate still checks the original
    // receiver category's advertised list before forming the by-value helper.
    static_assert(!noexcept(ex::connect(q4_awaitable{}, std::move(r))));
    auto op = ex::connect(q4_awaitable{}, std::move(r));
    ex::start(op);
    EXPECT_EQ(outcome.calls, 1);
    EXPECT_EQ(outcome.value, 42);
    EXPECT_EQ(queries, 0);
}

} // namespace
