#include <gtest/gtest.h>

#include <concepts>
#include <exception>
#include <execution>
#include <stop_token>
#include <type_traits>
#include <utility>

namespace {
namespace ex = std::execution;
using V = ex::set_value_t;
using E = ex::set_error_t;
using S = ex::set_stopped_t;

// Each operation here has at most one pending hop. A queue is an agent
// identity as well as an explicit gate, with no timing or thread assumptions.
struct queue {
    queue*& active;
    int schedules = 0;
    bool reject = false;
    void* work = nullptr;
    void (*invoke)(void*) noexcept = nullptr;

    void run() {
        ASSERT_NE(invoke, nullptr);
        auto* previous = std::exchange(active, this);
        std::exchange(invoke, nullptr)(std::exchange(work, nullptr));
        active = previous;
    }
};

struct domain_a {};
struct domain_b {};
struct rejected_domain {};
struct explicit_domain {};
struct forwarded : std::forwarding_query_t {};
struct private_key {};

template<class Domain, class Refusal = void>
struct scheduler {
    using scheduler_concept = ex::scheduler_tag;
    queue* q;
    queue* refusal_agent = nullptr;
    bool operator==(const scheduler&) const noexcept = default;
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    Domain query(ex::get_domain_t) const noexcept { return {}; }
    scheduler query(ex::get_completion_scheduler_t<V>) const noexcept { return *this; }
    explicit_domain query(ex::get_completion_domain_t<>) const noexcept { return {}; }
    template<class Tag>
        requires std::same_as<Tag, Refusal> && (!std::same_as<Tag, void>)
    rejected_domain query(ex::get_completion_domain_t<Tag>) const noexcept { return {}; }
    template<class Tag>
        requires std::same_as<Tag, Refusal> && (!std::same_as<Tag, void>)
    auto query(ex::get_completion_scheduler_t<Tag>) const noexcept {
        return scheduler<rejected_domain>{refusal_agent};
    }
    Domain query(ex::get_completion_domain_t<V>) const noexcept { return {}; }

    struct attributes {
        queue* q;
        queue* refusal_agent;
        int& query(forwarded) const noexcept { return q->schedules; }
        int query(private_key) const noexcept { return 1; }
        template<class Query>
            requires requires(const scheduler& sch, Query q) { sch.query(q); }
        auto query(Query tag) const noexcept { return scheduler{q, refusal_agent}.query(tag); }
    };

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        queue* q;
        R r;
        void start() & noexcept {
            if constexpr (std::same_as<Refusal, E>) {
                if (q->reject) return ex::set_error(std::move(r), 3);
            } else if constexpr (std::same_as<Refusal, S>) {
                if (q->reject) return ex::set_stopped(std::move(r));
            }
            ASSERT_EQ(q->work, nullptr);
            q->work = this;
            q->invoke = [](void* p) noexcept { ex::set_value(std::move(static_cast<operation*>(p)->r)); };
        }
    };

    struct sender {
        using sender_concept = ex::sender_tag;
        queue* q;
        queue* refusal_agent;
        attributes get_env() const noexcept { return {q, refusal_agent}; }
        template<class Self, class...>
        static constexpr auto get_completion_signatures() noexcept {
            if constexpr (std::same_as<Refusal, E>) return ex::completion_signatures<V(), E(int)>{};
            else if constexpr (std::same_as<Refusal, S>) return ex::completion_signatures<V(), S()>{};
            else return ex::completion_signatures<V()>{};
        }
        template<class R>
        operation<R> connect(R r) const noexcept { return {q, std::move(r)}; }
    };

    sender schedule() const noexcept { ++q->schedules; return {q, refusal_agent}; }
};

template<class Start = scheduler<domain_b>>
struct environment {
    scheduler<domain_a> current;
    Start initial;
    auto query(ex::get_scheduler_t) const noexcept { return current; }
    auto query(ex::get_start_scheduler_t) const noexcept { return initial; }
};

enum class channel { none, value, error, exception, stopped };
struct trace {
    queue* active = nullptr;
    queue* delivered = nullptr;
    channel result = channel::none;
    void record(channel c) noexcept {
        EXPECT_EQ(result, channel::none);
        result = c;
        delivered = active;
    }
};

template<class Env>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    trace* out;
    Env env;
    Env get_env() const noexcept { return env; }
    template<class... Args>
    void set_value(Args&&...) && noexcept { out->record(channel::value); }
    void set_error(int) && noexcept { out->record(channel::error); }
    void set_error(std::exception_ptr) && noexcept { out->record(channel::exception); }
    void set_stopped() && noexcept { out->record(channel::stopped); }
};

template<class Tag, class Sender, class... Envs>
constexpr bool locates = std::invocable<ex::get_completion_scheduler_t<Tag>, ex::env_of_t<Sender>, Envs...>;

template<class Tag, class Sender, class... Envs>
constexpr bool reports = std::invocable<ex::get_completion_domain_t<Tag>, ex::env_of_t<Sender>, Envs...>;

template<class Tag, class Sender, class... Envs>
using domain = decltype(ex::get_completion_domain<Tag>(
    std::declval<ex::env_of_t<Sender>>(), std::declval<Envs>()...));

template<class Tag, class Sender, class Env = environment<>>
constexpr bool absent = !locates<Tag, Sender> && !reports<Tag, Sender> &&
    !locates<Tag, Sender, Env> && !reports<Tag, Sender, Env>;

template<class Sender, class... Signatures>
constexpr bool signatures = std::same_as<ex::completion_signatures_of_t<Sender, environment<>>,
    ex::completion_signatures<Signatures...>>;

struct NestedSites : testing::Test {
    trace state;
    queue a{state.active}, b{state.active};
    scheduler<domain_a> A{&a};
    scheduler<domain_b> B{&b};
    environment<> env{A, B};

    template<class Tag, class Domain, class T, class Sch>
    void located(const T& sender, Sch expected) {
        static_assert(!locates<Tag, T> && !reports<Tag, T>);
        static_assert(std::same_as<domain<Tag, T, environment<>>, Domain>);
        EXPECT_EQ(ex::get_completion_scheduler<Tag>(ex::get_env(sender), env), expected);
    }

    template<class T, class... Q>
    void check(T sender, channel result, queue& destination, Q&... hops) {
        state.result = channel::none;
        auto op = ex::connect(std::move(sender), receiver{&state, env});
        ex::start(op);
        (run_pending(hops), ...);
        EXPECT_EQ(state.result, result);
        EXPECT_EQ(state.delivered, &destination);
        EXPECT_EQ(a.work, nullptr);
        EXPECT_EQ(b.work, nullptr);
    }

    void run_pending(queue& q) {
        EXPECT_EQ(state.result, channel::none);
        q.run();
    }
};

TEST_F(NestedSites, InlineSuccessorsKeepTheInterceptedAgent) {
    auto v = ex::let_value(ex::schedule(B), []() noexcept { return ex::just_stopped(); });
    auto e = ex::let_error(ex::continues_on(ex::just_error(1), B), [](int&) noexcept { return ex::just(); });
    auto s = ex::let_stopped(ex::continues_on(ex::just_stopped(), B), []() noexcept { return ex::just_error(1); });
    static_assert(signatures<decltype(v), S()>);
    static_assert(signatures<decltype(e), V()>);
    static_assert(signatures<decltype(s), E(int)>);
    located<S, domain_b>(v, B);
    located<V, domain_b>(e, B);
    located<E, domain_b>(s, B);
    static_assert(absent<V, decltype(v)> && absent<E, decltype(e)> && absent<S, decltype(s)>);
    check(std::move(v), channel::stopped, b, b);
    check(std::move(e), channel::value, b, b);
    check(std::move(s), channel::error, b, b);
}

TEST_F(NestedSites, SameHopMergesInterceptedAndForwardedErrors) {
    auto source = ex::schedule(scheduler<domain_a, E>{&a, &b});
    auto sender = ex::let_value(ex::continues_on(source, B), []() noexcept {
        return ex::just_error(1);
    });
    static_assert(signatures<decltype(sender), E(int)>);
    located<E, domain_b>(sender, B);
    static_assert(absent<V, decltype(sender)> && absent<S, decltype(sender)>);
    check(sender, channel::error, b, a, b);
    a.reject = true;
    state.active = &b;
    check(sender, channel::error, b, b);
}

TEST_F(NestedSites, RecoverySharesTheLastHop) {
    auto source = ex::schedule(scheduler<domain_a, E>{&a, &b});
    auto sender = ex::upon_error(ex::continues_on(source, B), [](int) noexcept {});
    using T = decltype(sender);
    static_assert(signatures<T, V()>);
    static_assert(std::same_as<domain<V, T, environment<>>, domain_b>);
    EXPECT_EQ(ex::get_completion_scheduler<V>(ex::get_env(sender), env), B);
    check(sender, channel::value, b, a, b);
    a.reject = true;
    state.active = &b;
    check(sender, channel::value, b, b);
}

TEST_F(NestedSites, SingleChildRecoveryRetainsTheDomainWithoutGuessingThePrivateToken) {
    auto source = ex::schedule(scheduler<domain_a, E>{&a, &b});
    auto recovered = ex::upon_error(ex::continues_on(source, B), [](int) noexcept {});
    auto single = ex::when_all(recovered);
    static_assert(signatures<decltype(single), V()>);
    auto inspect = [&]<class T>(T sender) {
        // The domain survives the join, but the scheduler query takes
        // the child environment, whose private stop source does not yet exist.
        static_assert(!locates<V, T> && !reports<V, T>);
        static_assert(!locates<V, T, environment<>>);
        static_assert(std::same_as<domain<V, T, environment<>>, domain_b>);
        static_assert(absent<E, T> && absent<S, T>);
        a.reject = false;
        check(sender, channel::value, b, a, b);
        a.reject = true;
        state.active = &b;
        check(sender, channel::value, b, b);
    };
    inspect(single);
    inspect(ex::when_all_with_variant(recovered));
}

TEST_F(NestedSites, DynamicSuccessorDoesNotExposeAResourceInstance) {
    int calls = 0;
    auto sender = ex::let_value(ex::schedule(A), [&]() noexcept {
        ++calls;
        return ex::schedule(B);
    });
    using T = decltype(sender);
    static_assert(signatures<T, V()>);
    static_assert(!locates<V, T> && !reports<V, T> && !locates<V, T, environment<>>);
    static_assert(std::same_as<domain<V, T, environment<>>, domain_b>);
    static_assert(absent<S, T>);
    auto attrs = ex::get_env(sender);
    EXPECT_EQ(&attrs.query(forwarded{}), &a.schedules);
    (void)ex::get_completion_domain<V>(attrs, env);
    EXPECT_EQ(calls, 0);
    EXPECT_EQ(b.schedules, 0);
    check(std::move(sender), channel::value, b, a, b);
    EXPECT_EQ(calls, 1);
}

TEST_F(NestedSites, InvokeFailureUsesTheInterceptedAgent) {
    auto sender = ex::let_value(ex::schedule(B), []() -> decltype(ex::just()) { throw 1; });
    located<E, domain_b>(sender, B);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), environment<>>,
        ex::completion_signatures<V(), E(std::exception_ptr)>>);
    check(std::move(sender), channel::exception, b, b);
}

struct throwing_copy {
    throwing_copy() = default;
    throwing_copy(const throwing_copy&) { throw 1; }
    throwing_copy(throwing_copy&&) = default;
};

TEST_F(NestedSites, SaveFailureBeforeAndAfterTheHop) {
    throwing_copy value;
    auto reference = [&]() noexcept -> throwing_copy& { return value; };
    int calls = 0;
    auto local = ex::let_value(ex::then(ex::schedule(A), reference), [&](throwing_copy&) noexcept {
        ++calls;
        return ex::just();
    });
    static_assert(signatures<decltype(local), V(), E(std::exception_ptr)>);
    located<E, domain_a>(local, A);
    check(std::move(local), channel::exception, a, a);
    EXPECT_EQ(calls, 0);

    auto transfer = ex::continues_on(ex::then(ex::schedule(A), reference), B);
    static_assert(signatures<decltype(transfer), V(throwing_copy), E(std::exception_ptr)>);
    EXPECT_EQ(ex::get_completion_scheduler<E>(ex::get_env(transfer), env), B);
    static_assert(std::same_as<domain<E, decltype(transfer), environment<>>, domain_b>);
    check(std::move(transfer), channel::exception, b, a, b);
}

template<class Attrs>
concept private_visible = requires(Attrs a) { a.query(private_key{}); };

TEST_F(NestedSites, UnusedContinuationAndOrdinaryForwarding) {
    auto passthrough = ex::let_error(ex::schedule(B), []<class T>(T&) {
        static_assert(!std::same_as<T, T>);
    });
    using P = decltype(passthrough);
    static_assert(signatures<P, V()>);
    static_assert(absent<E, P> && absent<S, P>);
    static_assert(!private_visible<ex::env_of_t<P>>);
    static_assert(std::same_as<domain<void, P, environment<>>, explicit_domain>);
    located<V, domain_b>(passthrough, B);
    check(std::move(passthrough), channel::value, b, b);

    auto local = ex::let_value(ex::schedule(B), []() noexcept {
        return ex::then(ex::just(), []() noexcept {});
    });
    located<V, domain_b>(local, B);
    check(std::move(local), channel::value, b, b);
}

TEST_F(NestedSites, StartsOnRespectsAnIndependentChildHop) {
    auto local = ex::starts_on(B, ex::just());
    auto shifted = ex::starts_on(B, ex::schedule(A));
    located<V, domain_b>(local, B);
    static_assert(signatures<decltype(local), V()> && signatures<decltype(shifted), V()>);
    located<V, domain_a>(shifted, A);
    static_assert(absent<S, decltype(local)> && absent<S, decltype(shifted)>);
    EXPECT_EQ(b.schedules, 0);
    check(std::move(local), channel::value, b, b);
    check(std::move(shifted), channel::value, a, b, a);
}

TEST_F(NestedSites, StartsOnReportsTheChildSiteBeforeTaskSchedulerSubmission) {
    ex::task_scheduler target{B};
    auto shifted = ex::starts_on(target, ex::schedule(A));
    static_assert(signatures<decltype(shifted), V()>);
    located<V, domain_a>(shifted, A);
    EXPECT_EQ(ex::get_completion_scheduler<V>(ex::get_env(shifted), ex::env<>{}), A);
    EXPECT_EQ(a.schedules, 1);
    EXPECT_EQ(b.schedules, 0);
    check(std::move(shifted), channel::value, a, b, a);
}

TEST_F(NestedSites, DeliveryAndRefusalHaveDistinctSites) {
    auto transfer = ex::continues_on(ex::just_error(1), B);
    using T = decltype(transfer);
    static_assert(std::same_as<domain<E, T>, domain_b> && std::same_as<domain<E, T, environment<>>, domain_b>);
    EXPECT_EQ(ex::get_completion_scheduler<E>(ex::get_env(transfer)), B);
    EXPECT_EQ(ex::get_completion_scheduler<E>(ex::get_env(transfer), env), B);
    check(std::move(transfer), channel::error, b, b);

    scheduler<domain_b, E> fallible{&b, &a};
    auto mixed = ex::continues_on(ex::just_error(1), fallible);
    using M = decltype(mixed);
    static_assert(signatures<T, E(int)> && signatures<M, E(int)>);
    static_assert(std::same_as<domain<E, M>, ex::indeterminate_domain<domain_b, rejected_domain>>);
    static_assert(!locates<E, M> && !locates<E, M, environment<>>);
    static_assert(std::same_as<domain<E, M, environment<>>, ex::indeterminate_domain<domain_b, rejected_domain>>);
    check(mixed, channel::error, b, b);
    b.reject = true;
    state.active = &a;
    check(mixed, channel::error, a);
    auto start = ex::starts_on(fallible, ex::just());
    static_assert(signatures<decltype(start), V(), E(int)>);
    located<E, rejected_domain>(start, scheduler<rejected_domain>{&a});
    check(std::move(start), channel::error, a);
    auto stop = ex::continues_on(ex::schedule(A), scheduler<domain_b, S>{&b, &a});
    static_assert(signatures<decltype(stop), V(), S()>);
    static_assert(std::same_as<domain<S, decltype(stop)>, rejected_domain>);
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(stop), env), scheduler<rejected_domain>{&a});
    static_assert(std::same_as<domain<S, decltype(stop), environment<>>, rejected_domain>);
    check(std::move(stop), channel::stopped, a, a);
}

TEST_F(NestedSites, InlineHopsUseTheSubmittingAgent) {
    state.active = &a;
    auto local = ex::continues_on(ex::just(), ex::inline_scheduler{});
    auto after = ex::continues_on(ex::schedule(B), ex::inline_scheduler{});
    auto start = ex::starts_on(B, ex::schedule(ex::inline_scheduler{}));
    auto next = ex::let_value(ex::schedule(B), []() noexcept {
        return ex::schedule(ex::inline_scheduler{});
    });
    static_assert(signatures<decltype(local), V()> && signatures<decltype(after), V()>);
    static_assert(signatures<decltype(start), V()> && signatures<decltype(next), V()>);
    located<V, domain_a>(local, A);
    located<V, domain_b>(after, B);
    located<V, domain_b>(start, B);
    located<V, domain_b>(next, B);
    check(local, channel::value, a);
    check(after, channel::value, b, b);
    check(start, channel::value, b, b);
    check(next, channel::value, b, b);

    throwing_copy value;
    auto reference = [&]() noexcept -> throwing_copy& { return value; };
    auto failed = ex::continues_on(ex::then(ex::schedule(B), reference), ex::inline_scheduler{});
    located<E, domain_b>(failed, B);
    check(failed, channel::exception, b, b);

    // Same type, different queues. Resolving the inline scheduler against
    // the receiver again would silently substitute a for b.
    scheduler<domain_a> other{&b};
    auto stopped = ex::continues_on(ex::continues_on(ex::just_stopped(), other), ex::inline_scheduler{});
    located<S, domain_a>(stopped, other);
    check(stopped, channel::stopped, b, b);
}

TEST_F(NestedSites, InlineReturnPreservesTheOutboundSite) {
    environment<ex::inline_scheduler> context{A, {}};
    auto verify = [&]<class T>(T sender) {
        static_assert(std::same_as<domain<V, T, decltype(context)>, domain_b>);
        static_assert(locates<V, T, decltype(context)&>);
        EXPECT_EQ(ex::get_completion_scheduler<V>(ex::get_env(sender), context), B);
        state.active = &a;
        state.result = channel::none;
        auto op = ex::connect(std::move(sender), receiver{&state, context});
        ex::start(op);
        run_pending(b);
        EXPECT_EQ(state.result, channel::value);
        EXPECT_EQ(state.delivered, &b);
    };
    verify(ex::on(B, ex::just()));
    verify(ex::affine(ex::schedule(B)));

    auto via = [&](auto target) {
        verify(ex::starts_on(target, ex::schedule(B)));
        verify(ex::on(target, ex::schedule(B)));
        verify(ex::continues_on(ex::starts_on(target, ex::schedule(B)), ex::inline_scheduler{}));
    };
    via(ex::inline_scheduler{});
    via(ex::task_scheduler{ex::inline_scheduler{}});
}

TEST_F(NestedSites, UnreachableAggregateChannelsStayAbsentAfterTransfer) {
    ex::run_loop source, target;
    auto all = ex::when_all(ex::just_error(1), ex::schedule(source.get_scheduler()));
    auto next = ex::continues_on(std::move(all), target.get_scheduler());
    using T = decltype(next);
    // The aggregate's declared set is wider than the paths it can take.
    static_assert(absent<V, T> && absent<S, T>);
    static_assert(std::same_as<domain<E, T, environment<>>, ex::default_domain>);
    EXPECT_EQ(ex::get_completion_scheduler<E>(ex::get_env(next), env), target.get_scheduler());
    auto op = ex::connect(std::move(next), receiver{&state, env});
    ex::start(op);
    state.active = &a;
    source.finish();
    source.run();
    EXPECT_EQ(state.result, channel::none);
    state.active = &b;
    target.finish();
    target.run();
    EXPECT_EQ(state.result, channel::error);
    EXPECT_EQ(state.delivered, &b);
}

TEST_F(NestedSites, StopQueryDoesNotNeedTheValueCallback) {
    ex::run_loop loop;
    auto source = ex::then(ex::schedule(scheduler<domain_b, S>{&b, &a}), []<class... Args>(Args...) {
        static_assert(sizeof...(Args) != 0);
    });
    auto sender = ex::continues_on(std::move(source), loop.get_scheduler());
    static_assert(std::same_as<domain<S, decltype(sender), ex::env<>>, ex::default_domain>);
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(sender), ex::env<>{}), loop.get_scheduler());
}

TEST_F(NestedSites, ContextualInputRequiresAnEnvironment) {
    auto source = ex::read_env([](const auto&) noexcept { return 1; });
    auto sender = ex::continues_on(std::move(source), B);
    static_assert(signatures<decltype(sender), V(int)>);
    located<V, domain_b>(sender, B);
    check(std::move(sender), channel::value, b, b);
}

TEST_F(NestedSites, QueuedAndForwardedStopShareTheRunLoop) {
    for (bool request : {false, true}) {
        ex::run_loop loop;
        std::inplace_stop_source stop;
        auto context = ex::prop{std::get_stop_token, stop.get_token()};
        auto sender = ex::continues_on(ex::just_stopped(), loop.get_scheduler());
        EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(sender), context), loop.get_scheduler());
        static_assert(std::same_as<domain<S, decltype(sender), decltype(context)>, ex::default_domain>);
        if (request) stop.request_stop();
        trace observed;
        auto op = ex::connect(sender, receiver{&observed, context});
        ex::start(op);
        EXPECT_EQ(observed.result, channel::none);
        loop.finish();
        loop.run();
        EXPECT_EQ(observed.result, channel::stopped);
    }
}

TEST_F(NestedSites, OnReturnsToStartOrToTheOriginalChild) {
    auto first = ex::on(A, ex::just_error(1));
    static_assert(signatures<decltype(first), E(int)>);
    located<E, domain_b>(first, B);
    static_assert(absent<V, decltype(first)> && absent<S, decltype(first)>);
    check(std::move(first), channel::error, b, a, b);
    int calls = 0;
    auto closure = ex::on(ex::schedule(A), B, ex::then([&]() noexcept {
        EXPECT_EQ(state.active, &b);
        ++calls;
    }));
    static_assert(signatures<decltype(closure), V()>);
    located<V, domain_a>(closure, A);
    EXPECT_EQ(calls, 0);
    check(std::move(closure), channel::value, a, a, b, a);
    EXPECT_EQ(calls, 1);
}

TEST_F(NestedSites, OnCanBeRefusedOnTheReturnTrip) {
    scheduler<domain_b, E> fallible{&b, &a};
    environment<decltype(fallible)> env_with_refusal{A, fallible};
    b.reject = true;
    auto sender = ex::on(A, ex::just());
    using T = decltype(sender);
    using R = decltype(env_with_refusal);
    static_assert(!locates<E, T> && !reports<E, T>);
    static_assert(std::same_as<ex::completion_signatures_of_t<T, R>, ex::completion_signatures<V(), E(int)>>);
    static_assert(std::same_as<domain<E, T, R>, rejected_domain>);
    EXPECT_EQ(ex::get_completion_scheduler<E>(ex::get_env(sender), env_with_refusal),
              scheduler<rejected_domain>{&a});
    auto op = ex::connect(std::move(sender), receiver{&state, env_with_refusal});
    ex::start(op);
    run_pending(a);
    EXPECT_EQ(state.result, channel::error);
    EXPECT_EQ(state.delivered, &a);
    EXPECT_EQ(b.work, nullptr);
}

struct member_source {
    using sender_concept = ex::sender_tag;
    int* calls;
    explicit member_source(int* count) : calls(count) {}
    member_source(member_source&&) = default;
    auto affine() && { ++*calls; return ex::just(); }
};

TEST_F(NestedSites, AffineMemberAndFallback) {
    int calls = 0;
    auto member = ex::affine(member_source{&calls});
    static_assert(signatures<decltype(member), V()>);
    located<V, domain_a>(member, A);
    static_assert(absent<E, decltype(member)> && absent<S, decltype(member)>);
    EXPECT_EQ(calls, 0);
    state.active = &a;
    check(std::move(member), channel::value, a);
    EXPECT_EQ(calls, 1);
    auto fallback = ex::affine(ex::continues_on(ex::just_stopped(), A));
    static_assert(signatures<decltype(fallback), S()>);
    located<S, domain_b>(fallback, B);
    static_assert(absent<V, decltype(fallback)> && absent<E, decltype(fallback)>);
    check(std::move(fallback), channel::stopped, b, a, b);
}
} // namespace
