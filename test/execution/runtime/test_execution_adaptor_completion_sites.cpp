// [exec.snd.general] Preserve the origin of each overload through recovery.
#include <execution>
#include <gtest/gtest.h>
#include "test_bulk.hpp"

#include <concepts>
#include <exception>
#include <type_traits>
#include <utility>
#include <variant>

namespace {
namespace ex = std::execution;
using V = ex::set_value_t;
using E = ex::set_error_t;
using S = ex::set_stopped_t;
using empty = ex::env<>;
using scheduler = ex::run_loop::scheduler;
struct domain_a : ex::default_domain {};
struct domain_b : ex::default_domain {};

template<class Tag, class Attrs, class... Env>
concept absent = !std::invocable<ex::get_completion_scheduler_t<Tag>, Attrs, Env...> &&
                 !std::invocable<ex::get_completion_domain_t<Tag>, Attrs, Env...>;

struct sites {
    scheduler a, b;
    const scheduler& query(ex::get_completion_scheduler_t<V>) const noexcept { return a; }
    scheduler query(ex::get_completion_scheduler_t<S>) const noexcept { return b; }
    domain_a query(ex::get_completion_domain_t<V>) const noexcept { return {}; }
    domain_b query(ex::get_completion_domain_t<S>) const noexcept { return {}; }
};

template<class R>
struct forward_result {
    using receiver_concept = ex::receiver_tag;
    R receiver;
    bool stop;
    void set_value() && noexcept {
        if (stop) ex::set_stopped(std::move(receiver));
        else ex::set_value(std::move(receiver), 42);
    }
};

template<bool Reverse>
struct two_queues {
    using sender_concept = ex::sender_tag;
    using completion_signatures = std::conditional_t<Reverse,
        ex::completion_signatures<S(), V(int)>, ex::completion_signatures<V(int), S()>>;
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() { return completion_signatures{}; }
    sites attrs;
    bool stop;
    const sites& get_env() const noexcept { return attrs; }
    template<class R>
    auto connect(R r) const {
        return ex::connect(ex::schedule(stop ? attrs.b : attrs.a),
                           forward_result<R>{std::move(r), stop});
    }
};

template<bool ThrowsOnInt>
struct map_value {
    int operator()(int n) const noexcept(!ThrowsOnInt) {
        if constexpr (ThrowsOnInt) throw n;
        return n;
    }
    int operator()(double n) const noexcept(ThrowsOnInt) {
        if constexpr (!ThrowsOnInt) throw n;
        return static_cast<int>(n);
    }
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    int* signal;
    void set_value(int n) && noexcept { *signal = n; }
    void set_error(std::exception_ptr) && noexcept { *signal = -1; }
    void set_stopped() && noexcept { *signal = -2; }
};

template<bool Reverse, bool ThrowsOnInt>
void check_recovery(bool stop) {
    ex::run_loop a, b;
    auto sender = ex::schedule_from(
        two_queues<Reverse>{{a.get_scheduler(), b.get_scheduler()}, stop}
        | ex::upon_stopped([]() noexcept { return 7.0; })
        | ex::then(map_value<ThrowsOnInt>{}));
    using sender_t = decltype(sender);
    static_assert(ex::sender_in<sender_t, empty>);
    static_assert(ex::sender_in<const sender_t&, empty>);
    const auto attrs = ex::get_env(sender);
    auto check = [&](auto... env) {
        using attrs_t = decltype(attrs);
        using expected = std::conditional_t<ThrowsOnInt, domain_a, domain_b>;
        using value_domain = decltype(ex::get_completion_domain<V>(attrs, env...));
        static_assert(std::same_as<value_domain, ex::indeterminate_domain<domain_a, domain_b>> ||
                      std::same_as<value_domain, ex::indeterminate_domain<domain_b, domain_a>>);
        static_assert(!std::invocable<ex::get_completion_scheduler_t<V>, attrs_t, decltype(env)...>);
        static_assert(absent<S, attrs_t, decltype(env)...>);
        static_assert(std::same_as<decltype(ex::get_completion_domain<E>(attrs, env...)), expected>);
        EXPECT_EQ(ex::get_completion_scheduler<E>(attrs, env...),
                  ThrowsOnInt ? a.get_scheduler() : b.get_scheduler());
    };
    check();
    check(empty{});
    int signal = 0;
    auto run = [&](auto&& expression) {
        auto op = ex::connect(std::forward<decltype(expression)>(expression), receiver{&signal});
        ex::start(op);
        EXPECT_EQ(signal, 0);
        auto& other = stop ? a : b;
        auto& selected = stop ? b : a;
        other.finish();
        other.run();
        EXPECT_EQ(signal, 0);
        selected.finish();
        selected.run();
        EXPECT_EQ(signal, stop != ThrowsOnInt ? -1 : (stop ? 7 : 42));
    };
    if constexpr (Reverse) run(std::as_const(sender));
    else run(std::move(sender));
}

TEST(AdaptorCompletionSites, OnlyTheThrowingOverloadContributesAnError) {
    for (bool stop : {false, true}) {
        check_recovery<false, false>(stop);
        check_recovery<false, true>(stop);
        check_recovery<true, false>(stop);
        check_recovery<true, true>(stop);
    }
}

TEST(AdaptorCompletionSites, OverlayComesBeforeTheForwardedEnvironment) {
    ex::run_loop a, b;
    auto outer = ex::prop{ex::get_scheduler, a.get_scheduler()};
    auto inner = ex::prop{ex::get_scheduler, b.get_scheduler()};
    auto sender = ex::into_variant(ex::write_env(ex::just_stopped() | ex::stopped_as_error(4)
        | ex::upon_error([](int x) noexcept { return x + 1; }), inner));
    auto attrs = ex::get_env(sender);
    static_assert(absent<E, decltype(attrs), decltype(outer)>);
    static_assert(absent<S, decltype(attrs), decltype(outer)>);
    static_assert(absent<V, decltype(attrs)>);
    EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, outer), b.get_scheduler());
    auto value = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(value);
    EXPECT_EQ(std::get<0>(std::get<0>(std::get<0>(*value))), 5);
}

TEST(AdaptorCompletionSites, StopOverlayRemovesTheOnlyStoppedPath) {
    ex::run_loop loop;
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    auto child = ex::schedule(loop.get_scheduler());
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(child), env), loop.get_scheduler());
    auto sender = ex::unstoppable(child);
    auto attrs = ex::get_env(sender);
    static_assert(absent<S, decltype(attrs), decltype(env)>);
    EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, env), loop.get_scheduler());
}

struct by_category {
    using sender_concept = ex::sender_tag;
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() {
        using T = std::conditional_t<std::is_lvalue_reference_v<Self>, double, int>;
        return ex::completion_signatures<V(T)>{};
    }
    auto get_env() const noexcept { return ex::get_env(ex::just()); }
    template<class R>
    auto connect(R r) && { return ex::connect(ex::just(1), std::move(r)); }
    template<class R>
    auto connect(R r) const& { return ex::connect(ex::just(1.0), std::move(r)); }
};

TEST(AdaptorCompletionSites, CategoryDependentErrorDoesNotEscapeGetEnv) {
    using sender = decltype(ex::then(std::declval<by_category>(), map_value<true>{}));
    static_assert(!std::same_as<ex::completion_signatures_of_t<sender, empty>,
                                ex::completion_signatures_of_t<const sender&, empty>>);
    static_assert(absent<E, ex::env_of_t<sender>>);
    static_assert(absent<E, ex::env_of_t<sender>, empty>);
    static_assert(std::invocable<ex::get_completion_domain_t<V>, ex::env_of_t<sender>, empty>);
}

struct move_only_handler {
    move_only_handler() = default;
    move_only_handler(move_only_handler&&) = default;
    template<class T>
    auto operator()(T n) && {
        static_assert(std::same_as<T, int>);
        if (n == 1) throw n;
        return n;
    }
};

TEST(AdaptorCompletionSites, AnUncopyableHandlerRulesOutTheBorrowingPath) {
    auto sender = ex::then(by_category{}, move_only_handler{});
    static_assert(!std::copy_constructible<decltype(sender)>);
    static_assert(std::same_as<decltype(ex::get_completion_domain<E>(ex::get_env(sender), empty{})),
                               ex::default_domain>);
    int signal = 0;
    auto op = ex::connect(std::move(sender), receiver{&signal});
    ex::start(op);
    EXPECT_EQ(signal, -1);
}

struct aggregate_receiver {
    using receiver_concept = ex::receiver_tag;
    int* signal;
    template<class... Args>
    void set_value(Args&&...) && noexcept { *signal = 1; }
    void set_error(int err) && noexcept { *signal = err; }
    void set_stopped() && noexcept { *signal = -1; }
};

TEST(AdaptorCompletionSites, ConversionsKeepTheReachableAggregateChannels) {
    ex::run_loop loop;
    auto all = ex::when_all(ex::just_error(42), ex::schedule(loop.get_scheduler()));
    auto sender = ex::into_variant(all);
    auto check = [](const auto& s) {
        using attrs = decltype(ex::get_env(s));
        static_assert(absent<V, attrs, empty> && absent<S, attrs, empty>);
        static_assert(std::invocable<ex::get_completion_domain_t<E>, attrs, empty>);
    };
    check(all);
    check(sender);
    check(ex::continues_on(all, loop.get_scheduler()));
    int signal = 0;
    auto op = ex::connect(std::move(sender), aggregate_receiver{&signal});
    ex::start(op);
    EXPECT_EQ(signal, 0);
    loop.finish();
    loop.run();
    EXPECT_EQ(signal, 42);
}

struct payload {
    payload() = default;
    payload(payload&&) { throw 1; }
};

TEST(AdaptorCompletionSites, ConversionErrorsUseTheValueSite) {
    ex::run_loop loop;
    auto env = ex::prop{ex::get_scheduler, loop.get_scheduler()};
    auto make = [] { return ex::just() | ex::then([]() noexcept { return payload{}; }); };
    auto check = [&](auto sender) {
        auto attrs = ex::get_env(sender);
        EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, env), loop.get_scheduler());
        EXPECT_EQ(ex::get_completion_scheduler<E>(attrs, env), loop.get_scheduler());
        static_assert(absent<S, decltype(attrs), decltype(env)>);
        EXPECT_THROW((void)std::this_thread::sync_wait(std::move(sender)), int);
    };
    check(ex::into_variant(make()));
    check(ex::stopped_as_optional(make()));
}

struct throwing_step {
    void operator()(int) const { throw 42; }
    void operator()(int, int) const { throw 42; }
};

TEST(AdaptorCompletionSites, PlainBulkWithoutAnEnvironmentUsesTheDefaultLoop) {
    ex::run_loop first, second;
    two_queues<false> child{{first.get_scheduler(), second.get_scheduler()}, false};
    auto throwing = test_bulk::bulk(child, 1, [](int, int&) {});
    auto quiet = test_bulk::bulk(child, 1, [](int, int&) noexcept {});
    auto attrs = ex::get_env(throwing);
    static_assert(std::same_as<decltype(ex::get_completion_domain<E>(attrs)), domain_a>);
    EXPECT_EQ(ex::get_completion_scheduler<E>(attrs), first.get_scheduler());
    static_assert(absent<E, decltype(ex::get_env(quiet))>);
    auto uncallable = test_bulk::bulk(child, 1, [](int, int, int&) {});
    static_assert(ex::sender_in<decltype(uncallable)>);
    static_assert(absent<E, decltype(ex::get_env(uncallable))>);

    auto dependent = test_bulk::bulk(ex::read_env(std::get_stop_token), 1, [](int, auto&) noexcept {});
    static_assert(!ex::sender_in<decltype(dependent)>);
    static_assert(ex::sender_in<decltype(dependent), empty>);
}

TEST(AdaptorCompletionSites, LoweredBulkUsesTheMovedChildForTheErrorSite) {
    struct source : by_category {
        auto get_env() const noexcept {
            return ex::env{ex::prop{ex::get_completion_domain<V>, ex::default_domain{}}};
        }
    };
    struct step {
        void operator()(int, int&) const {}
        void operator()(int, double&) const noexcept {}
    };
    auto sender = test_bulk::bulk(source{}, 1, step{});
    using expected = ex::completion_signatures<V(int), E(std::exception_ptr)>;
    using attrs = ex::env_of_t<decltype(sender)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<const decltype(sender)&>, expected>);
    static_assert(std::same_as<ex::completion_signatures_of_t<const decltype(sender)&, empty>, expected>);
    static_assert(std::invocable<ex::get_completion_domain_t<E>, attrs>);
    static_assert(std::invocable<ex::get_completion_domain_t<E>, attrs, empty>);
    auto final_tag = test_bulk::bulk_unchunked(source{}, 1, step{});
    static_assert(absent<E, ex::env_of_t<decltype(final_tag)>>);
}

TEST(AdaptorCompletionSites, DefaultBulkChecksTheActualIndexOrChunkInvocation) {
    ex::run_loop loop;
    auto env = ex::prop{ex::get_scheduler, loop.get_scheduler()};
    auto check = [&](auto sender) {
        using expected = ex::completion_signatures<V(), E(std::exception_ptr)>;
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender)>, expected>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), empty>, expected>);
        auto attrs = ex::get_env(sender);
        static_assert(absent<E, decltype(attrs)>);
        static_assert(absent<S, decltype(attrs), decltype(env)>);
        EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, env), loop.get_scheduler());
        EXPECT_EQ(ex::get_completion_scheduler<E>(attrs, env), loop.get_scheduler());
        EXPECT_THROW((void)std::this_thread::sync_wait(std::move(sender)), int);
    };
    check(test_bulk::bulk(ex::just(), 1, throwing_step{}));
    check(test_bulk::bulk_chunked(ex::just(), 1, throwing_step{}));
    check(test_bulk::bulk_unchunked(ex::just(), 1, throwing_step{}));
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    auto policies = [&](const auto& policy) {
        check(ex::bulk(ex::just(), policy, 1, throwing_step{}));
        check(ex::bulk_chunked(ex::just(), policy, 1, throwing_step{}));
        check(ex::bulk_unchunked(ex::just(), policy, 1, throwing_step{}));
    };
    policies(ex::seq);
    policies(ex::par);
    policies(ex::par_unseq);
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    policies(ex::unseq);
#endif
#endif
}
} // namespace
