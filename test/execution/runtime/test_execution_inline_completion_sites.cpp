// [exec.snd.general] Inline completion attributes and observed channels.
#include <execution>
#include <gtest/gtest.h>

#include <concepts>
#include <exception>
#include <tuple>
#include <utility>
#include <variant>

namespace {
namespace ex = std::execution;
using V = ex::set_value_t;
using E = ex::set_error_t;
using S = ex::set_stopped_t;
struct local_domain : ex::default_domain {};
struct domain_only {
    local_domain query(ex::get_domain_t) const noexcept { return {}; }
};
struct location : domain_only {
    ex::run_loop::scheduler current;
    ex::run_loop::scheduler start;
    using domain_only::query;
    auto query(ex::get_scheduler_t) const noexcept { return current; }
    auto query(ex::get_start_scheduler_t) const noexcept { return start; }
};

template<class Tag, class Sender, class... Env>
concept has_scheduler = requires(const Sender& s, Env... e) {
    ex::get_completion_scheduler<Tag>(ex::get_env(s), e...);
};
template<class Tag, class Sender, class... Env>
concept has_domain = requires(const Sender& s, Env... e) {
    ex::get_completion_domain<Tag>(ex::get_env(s), e...);
};
template<class Tag, class Sender>
consteval bool responds(bool active) {
    return !has_scheduler<Tag, Sender> && !has_domain<Tag, Sender> &&
           !has_scheduler<Tag, Sender, ex::env<>> &&
           !has_scheduler<Tag, Sender, domain_only> &&
           has_domain<Tag, Sender, ex::env<>> == active &&
           has_domain<Tag, Sender, domain_only> == active &&
           has_domain<Tag, Sender, location> == active &&
           has_scheduler<Tag, Sender, location> == active;
}
template<class Sender, bool Value, bool Error, bool Stopped>
consteval bool sites() {
    return responds<V, Sender>(Value) && responds<E, Sender>(Error) && responds<S, Sender>(Stopped);
}

struct read {
    template<class Env>
    int operator()(const Env&) const noexcept { return 42; }
};
struct read_throw {
    template<class Env>
    int operator()(const Env&) const { throw 42; }
};
struct unavailable {};
static_assert(sites<decltype(ex::just(42)), true, false, false>());
static_assert(sites<decltype(ex::just_error(42)), false, true, false>());
static_assert(sites<decltype(ex::just_stopped()), false, false, true>());
static_assert(sites<decltype(ex::read_env(read{})), true, false, false>());
static_assert(sites<decltype(ex::read_env(read_throw{})), true, true, false>());
static_assert(sites<decltype(ex::read_env(unavailable{})), false, false, false>());

struct receiver {
    using receiver_concept = ex::receiver_tag;
    location env;
    int* result;
    location get_env() const noexcept { return env; }
    void set_value(int n) && noexcept { *result += n; }
    void set_error(int n) && noexcept { *result -= n; }
    void set_error(std::exception_ptr) && noexcept { *result -= 1; }
    void set_stopped() && noexcept { *result += 1; }
};

TEST(InlineCompletionSites, UsesCurrentSchedulerAndReceiverDomain) {
    ex::run_loop a, b;
    location env{{}, a.get_scheduler(), b.get_scheduler()};
    auto check = [&]<class Tag>(Tag, auto s, int expected) {
        const auto attrs = ex::get_env(s);
        static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(attrs, env)), local_domain>);
        EXPECT_EQ(ex::get_completion_scheduler<Tag>(attrs, env), a.get_scheduler());
        int result = 0;
        auto op = ex::connect(std::move(s), receiver{env, &result});
        ex::start(op);
        EXPECT_EQ(result, expected);
    };
    check(V{}, ex::just(42), 42);
    check(E{}, ex::just_error(42), -42);
    check(S{}, ex::just_stopped(), 1);
    check(V{}, ex::read_env(read{}), 42);
    check(E{}, ex::read_env(read_throw{}), -1);
}

TEST(InlineCompletionSites, BothWaitsConsumeAnInlineResult) {
    auto plain = std::this_thread::sync_wait(ex::just(42));
    auto variant = std::this_thread::sync_wait_with_variant(ex::just(42));
    ASSERT_TRUE(plain && variant);
    EXPECT_EQ(std::get<0>(*plain), 42);
    EXPECT_EQ(std::get<0>(std::get<0>(*variant)), 42);
}
} // namespace
