// [exec.getcomplsigs] and [exec.connect] through evaluated operation states.
#include <execution>
#include <gtest/gtest.h>

#include <concepts>
#include <exception>
#include <type_traits>
#include <utility>

namespace {
namespace ex = std::execution;
using value = ex::completion_signatures<ex::set_value_t(int)>;
struct extra {};
using more = ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(extra)>;
struct context {};

template<class Env = ex::env<>>
struct destination {
    using receiver_concept = ex::receiver_tag;
    int* result;
    std::remove_reference_t<Env>* environment = nullptr;
    auto get_env() const noexcept -> Env {
        if constexpr (std::is_reference_v<Env>) return static_cast<Env>(*environment);
        else return {};
    }
    void set_value(int n) && noexcept { *result = n; }
    void set_stopped() && noexcept { *result = -1; }
    void set_error(std::exception_ptr) && noexcept { *result = -2; }
};

template<class R>
struct operation {
    using operation_state_concept = ex::operation_state_tag;
    mutable R receiver;
    explicit operation(R r) : receiver(std::move(r)) {}
    operation(operation&&) = delete;
    void start() const& noexcept { ex::set_value(std::move(receiver), 42); }
};

struct basic {
    using sender_concept = ex::sender_tag;
    template<class R>
    auto connect(R r) const -> operation<R> { return operation<R>{std::move(r)}; }
};

template<class T>
struct colliding : basic {
    template<class>
    static constexpr auto get_completion_signatures() { return value{}; }
    template<class Env>
    constexpr auto get_completion_signatures(Env&&) const { return T{}; }
};

struct instance_only : basic {
    constexpr auto get_completion_signatures(ex::env<>) const { return value{}; }
};
static_assert(!ex::sender_in<instance_only, ex::env<>>);
static_assert(ex::dependent_sender<instance_only>);

struct not_constant : basic {
    template<class>
    static constexpr auto get_completion_signatures() { return value{}; }
    template<class, class>
    static auto get_completion_signatures() { return more{}; }
};
struct invalid_result : basic {
    template<class>
    static constexpr auto get_completion_signatures() { return value{}; }
    template<class, class>
    static constexpr auto get_completion_signatures() { return 0; }
};
static_assert(ex::sender_in<not_constant> && ex::sender_in<invalid_result>);
static_assert(!ex::sender_in<not_constant, context>);
static_assert(!ex::sender_in<invalid_result, context>);

struct exact : basic {
    template<class, class Env> requires std::same_as<Env, context&&>
    static consteval auto get_completion_signatures() { return value{}; }
};
static_assert(!ex::sender_in<exact, context> && !ex::sender_in<exact, context&>);
static_assert(ex::sender_in<exact, context&&>);
static_assert(ex::dependent_sender<exact>);
static_assert(!ex::sender_in<exact, context&&, context&&>);

struct wrapper {
    using sender_concept = ex::sender_tag;
    context* environment;
    template<class, class...>
    static constexpr auto get_completion_signatures() {
        return ex::completion_signatures_of_t<exact, context&&>{};
    }
    auto connect(destination<> d) const {
        return ex::connect(exact{}, destination<context&&>{d.result, environment});
    }
};

template<class S, class R>
void run(S s, R r) {
    *r.result = 0;
    auto op = ex::connect(std::move(s), r);
    ex::start(op);
    EXPECT_EQ(*r.result, 42);
}

TEST(ConnectRequirements, ExactEnvironmentAndStaticQueryAcrossComposition) {
    ex::simple_counting_scope scope;
    int result = 0;
    context c;
    auto check = [&](auto s, auto r) {
        run(s, r);
        run(ex::associate(s, scope.get_token()), r);
    };
    check(colliding<more>{}, destination<>{&result});
    check(colliding<int>{}, destination<>{&result});
    check(exact{}, destination<context&&>{&result, &c});
    run(wrapper{&c}, destination<>{&result});
    (void)std::this_thread::sync_wait(scope.join());
}

struct selected : basic {
    template<class Self, class>
    static consteval auto get_completion_signatures() {
        if constexpr (std::same_as<Self, selected&>) return value{};
        else return more{};
    }
    template<class R>
    auto connect(R r) & { return operation<R>{std::move(r)}; }
};
struct domain {
    selected& transform_sender(ex::start_t, selected&&, const auto&) const noexcept {
        static selected persistent;
        return persistent;
    }
};
struct starts_here {
    domain query(ex::get_domain_t) const noexcept { return {}; }
};
static_assert(std::same_as<ex::completion_signatures_of_t<selected, context>, more>);
static_assert(std::same_as<ex::completion_signatures_of_t<selected, starts_here>, value>);

TEST(ConnectRequirements, TerminalLvalueOfStartDomain) {
    int result = 0;
    run(selected{}, destination<starts_here>{&result});
}

template<bool Const>
struct child {
    using sender_concept = ex::sender_tag;
    template<class>
    static constexpr auto get_completion_signatures() { return value{}; }
    template<class R>
    auto connect(R r) const -> std::conditional_t<Const, const operation<R>, operation<R>> {
        return operation<R>{std::move(r)};
    }
};

TEST(ConnectRequirements, ImmovableResultPreservesConstThroughWhenAll) {
    using op = operation<destination<>>;
    static_assert(std::same_as<ex::connect_result_t<child<true>, destination<>>, const op>);
    static_assert(std::same_as<ex::connect_result_t<child<false>, destination<>>, op>);
    int result = 0;
    destination<> r{&result};
    decltype(auto) c = ex::connect(child<true>{}, r);
    ex::start(c);
    EXPECT_EQ(result, 42);
    run(child<false>{}, r);
    run(ex::when_all(child<true>{}), r);
    run(ex::when_all(child<false>{}), r);
}
} // namespace
