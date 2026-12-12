#include <gtest/gtest.h>

#include <concepts>
#include <cstddef>
#include <exception>
#include <execution>
#include <memory>
#include <optional>
#include <span>
#include <type_traits>
#include <utility>

namespace {
namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;
using V = ex::set_value_t;
using E = ex::set_error_t;
using S = ex::set_stopped_t;
using empty = ex::env<>;
using normal = ex::default_domain;

enum class site { caller, a, b, interrupt, backend };
enum class signal { value, error, stopped };

struct trace {
    site current = site::caller;
    site delivered{};
    signal result{};
    int calls = 0;

    void record(signal channel) noexcept {
        ++calls;
        delivered = current;
        result = channel;
    }

    void drain(ex::run_loop& queue, site where) {
        current = where;
        queue.finish();
        queue.run();
        current = site::caller;
    }

    void check(signal channel, site where) const {
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(result, channel);
        EXPECT_EQ(delivered, where);
    }
};

template<class Env>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    trace& events;
    Env env;

    Env get_env() const noexcept { return env; }
    template<class... Vs>
    void set_value(Vs&&...) && noexcept { events.record(signal::value); }
    template<class Error>
    void set_error(Error&&) && noexcept { events.record(signal::error); }
    void set_stopped() && noexcept { events.record(signal::stopped); }
};

// Test the public CPOs, including unary fallback, independently of members.
template<class Tag, class Attrs, class... Env>
concept has_scheduler = std::invocable<ex::get_completion_scheduler_t<Tag>, Attrs, Env...>;

template<class Tag, class Attrs, class... Env>
concept has_domain = std::invocable<ex::get_completion_domain_t<Tag>, Attrs, Env...>;

template<class Tag, class Attrs, class... Env>
concept absent = !has_scheduler<Tag, Attrs, Env...> && !has_domain<Tag, Attrs, Env...>;

template<class Tag, class Domain, class Attrs, class... Env>
void domain_only(const Attrs& a, Env&&... env) {
    static_assert(!has_scheduler<Tag, const Attrs&, Env...>);
    static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(
        a, std::forward<Env>(env)...)), Domain>);
    static_assert(std::same_as<decltype(a.query(
        ex::get_completion_domain<Tag>, std::forward<Env>(env)...)), Domain>);
}

template<class Tag, class Sch, class... Env>
void same_answers(Sch sch, Env&&... env) {
    auto a = ex::get_env(ex::schedule(sch));
    static_assert(has_scheduler<Tag, Sch&, Env...> == has_scheduler<Tag, decltype(a)&, Env...>);
    static_assert(has_domain<Tag, Sch&, Env...> == has_domain<Tag, decltype(a)&, Env...>);
    if constexpr (has_domain<Tag, Sch&, Env...>) {
        static_assert(std::same_as<
            decltype(ex::get_completion_domain<Tag>(sch, std::forward<Env>(env)...)),
            decltype(ex::get_completion_domain<Tag>(a, std::forward<Env>(env)...))>);
    }
    if constexpr (has_scheduler<Tag, Sch&, Env...>) {
        EXPECT_EQ(ex::get_completion_scheduler<Tag>(sch, std::forward<Env>(env)...),
                  ex::get_completion_scheduler<Tag>(a, std::forward<Env>(env)...));
    }
}

template<class Sch>
void compare_scheduler(Sch sch) {
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    auto both = [&]<class Tag> {
        same_answers<Tag>(sch);
        same_answers<Tag>(sch, empty{});
        same_answers<Tag>(sch, env);
    };
    both.template operator()<V>();
    both.template operator()<E>();
    both.template operator()<S>();
}

TEST(ProducerSites, InlineUsesCurrentSchedulerAndLoopKeepsItsOwnIdentity) {
    ex::run_loop a, b;
    auto current = ex::prop{ex::get_scheduler, b.get_scheduler()};
    auto in = ex::inline_scheduler{};
    auto sch = a.get_scheduler();
    compare_scheduler(in);
    compare_scheduler(sch);
    same_answers<V>(in, current);
    static_assert(absent<E, decltype(in), empty> && absent<S, decltype(in), empty>);
    static_assert(absent<E, decltype(sch), empty> && absent<S, decltype(sch), empty>);
    auto immediate = ex::schedule(in);
    EXPECT_EQ(ex::get_completion_scheduler<V>(ex::get_env(immediate), current), b.get_scheduler());
    EXPECT_EQ(ex::get_completion_scheduler<V>(ex::get_env(immediate), empty{}), in);
    trace first;
    auto op = ex::connect(immediate, receiver{first, current});
    ex::start(op);
    first.check(signal::value, site::caller);

    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    auto source = ex::schedule(sch);
    auto attrs = ex::get_env(source);
    EXPECT_EQ(attrs.query(ex::get_completion_scheduler<S>), sch);
    EXPECT_EQ(ex::get_completion_scheduler<S>(attrs, env), sch);
    EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, current), sch);
    auto chained = ex::then(std::move(source), []() noexcept {});
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(chained), env), sch);
    static_assert(absent<S, ex::env_of_t<decltype(chained)>, empty>);
    trace second;
    auto pending = ex::connect(std::move(chained), receiver{second, env});
    ex::start(pending);
    stop.request_stop();
    EXPECT_EQ(second.calls, 0);
    second.drain(a, site::a);
    second.check(signal::stopped, site::a);
}

TEST(ProducerSites, ErasedScheduleKeepsValueAndSeparatesStoppedDomain) {
    ex::run_loop a;
    ex::task_scheduler sch{a.get_scheduler()};
    compare_scheduler(sch);
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    auto source = ex::schedule(sch);
    auto attrs = ex::get_env(source);
    static_assert(absent<S, decltype(attrs), empty>);
    domain_only<S, ex::indeterminate_domain<>>(attrs, env);
    EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, empty{}), sch);
    auto chained = ex::then(std::move(source), []() noexcept {});
    domain_only<S, ex::indeterminate_domain<>>(ex::get_env(chained), env);
    trace events;
    auto op = ex::connect(std::move(chained), receiver{events, env});
    ex::start(op);
    stop.request_stop();
    EXPECT_EQ(events.calls, 0);
    events.drain(a, site::a);
    events.check(signal::stopped, site::a);
}

// A program-supplied backend can report a terminal outcome at submission
// or retain a proxy and produce the value later.
struct backend final : spi::parallel_scheduler_backend {
    signal outcome{};
    spi::receiver_proxy* pending = nullptr;
    void schedule(spi::receiver_proxy& proxy, std::span<std::byte>) noexcept override {
        if (outcome == signal::value) pending = &proxy;
        else if (outcome == signal::error) proxy.set_error(std::make_exception_ptr(1));
        else proxy.set_stopped();
    }
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy&,
                               std::span<std::byte>) noexcept override { std::terminate(); }
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&,
                                 std::span<std::byte>) noexcept override { std::terminate(); }
};

auto selected = std::make_shared<backend>();
} // namespace

namespace std::execution::parallel_scheduler_replacement {
shared_ptr<parallel_scheduler_backend> query_parallel_scheduler_backend() { return selected; }
} // namespace std::execution::parallel_scheduler_replacement

namespace {
TEST(ProducerSites, ParallelBackendOnlyCommitsToTheValueSite) {
    auto sch = ex::get_parallel_scheduler();
    compare_scheduler(sch);
    static_assert(absent<E, decltype(sch), empty> && absent<S, decltype(sch), empty>);
    for (auto terminal : {signal::value, signal::error, signal::stopped}) {
        selected->outcome = terminal;
        auto chained = ex::then(ex::schedule(sch), []() noexcept {});
        auto attrs = ex::get_env(chained);
        EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, empty{}), sch);
        static_assert(!has_scheduler<E, decltype(attrs), empty>);
        static_assert(!has_scheduler<S, decltype(attrs), empty>);
        trace events;
        auto op = ex::connect(std::move(chained), receiver{events, empty{}});
        ex::start(op);
        if (terminal == signal::value) {
            ASSERT_NE(selected->pending, nullptr);
            EXPECT_EQ(events.calls, 0);
            events.current = site::backend;
            std::exchange(selected->pending, nullptr)->set_value();
            events.check(terminal, site::backend);
        } else {
            events.check(terminal, site::caller);
        }
    }
}

struct caller_domain {};

TEST(ProducerSites, AssociationSeparatesRefusalFromAcceptedCompletion) {
    for (bool reject : {false, true}) {
        ex::simple_counting_scope scope;
        ex::run_loop a, b;
        auto env = ex::env{ex::prop{ex::get_scheduler, b.get_scheduler()},
                           ex::prop{ex::get_domain, caller_domain{}}};
        if (reject) scope.close();
        {
            auto source = ex::schedule(a.get_scheduler());
            static_assert(std::same_as<decltype(scope.get_token().wrap(source)), decltype(source)&>);
            auto linked = ex::associate(source, scope.get_token());
            using attrs = ex::env_of_t<decltype(linked)>;
            static_assert(absent<S, attrs> && absent<E, attrs, decltype(env)>);
            static_assert(std::same_as<ex::completion_signatures_of_t<decltype(linked), decltype(env)>,
                                       ex::completion_signatures<V(), S()>>);
            auto view = ex::get_env(linked);
            EXPECT_EQ(ex::get_completion_scheduler<V>(view, env), a.get_scheduler());
            EXPECT_EQ(ex::get_completion_scheduler<S>(view, env), b.get_scheduler());
            EXPECT_EQ(view.query(ex::get_completion_scheduler<S>, env), b.get_scheduler());
            static_assert(std::same_as<decltype(ex::get_completion_domain<S>(view, env)),
                                       caller_domain>);
            trace events;
            auto op = ex::connect(std::move(linked), receiver{events, env});
            ex::start(op);
            if (reject) {
                events.check(signal::stopped, site::caller);
            } else {
                EXPECT_EQ(events.calls, 0);
                events.drain(a, site::a);
                events.check(signal::value, site::a);
            }
        }
        EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
    }
}

TEST(ProducerSites, ScopeWrapMakesStoppedReachableEvenForAnUnstoppableReceiver) {
    ex::counting_scope scope;
    ex::run_loop a, b;
    auto wrapped = scope.get_token().wrap(ex::schedule(a.get_scheduler()));
    auto attrs = ex::get_env(wrapped);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(wrapped), empty>,
                               ex::completion_signatures<V(), S()>>);
    static_assert(absent<E, decltype(attrs), empty>);
    EXPECT_EQ(ex::get_completion_scheduler<S>(attrs, empty{}), a.get_scheduler());
    EXPECT_EQ(attrs.query(ex::get_completion_scheduler<S>, empty{}), a.get_scheduler());
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    EXPECT_EQ(ex::get_completion_scheduler<S>(attrs, env), a.get_scheduler());
    {
        auto linked = ex::associate(ex::schedule(a.get_scheduler()), scope.get_token());
        auto current = ex::env{ex::prop{ex::get_scheduler, b.get_scheduler()},
                               ex::prop{ex::get_domain, caller_domain{}}};
        domain_only<S, ex::indeterminate_domain<normal, caller_domain>>(ex::get_env(linked), current);
        trace first, second;
        auto op = ex::connect(std::move(wrapped), receiver{first, empty{}});
        auto accepted = ex::connect(std::move(linked), receiver{second, current});
        ex::start(op);
        ex::start(accepted);
        scope.request_stop();
        EXPECT_EQ(first.calls, 0);
        EXPECT_EQ(second.calls, 0);
        first.current = site::a;
        second.drain(a, site::a);
        first.check(signal::stopped, site::a);
        second.check(signal::stopped, site::a);
    }
    EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
}

template<class Scope>
void joins() {
    for (bool wait : {false, true}) {
        for (bool cancel : {false, true}) {
            ex::run_loop a, b;
            Scope scope;
            auto held = wait ? scope.get_token().try_associate() : typename Scope::scope_association{};
            std::inplace_stop_source stop;
            auto env = ex::env{ex::prop{ex::get_scheduler, a.get_scheduler()},
                               ex::prop{ex::get_start_scheduler, b.get_scheduler()},
                               ex::prop{ex::get_domain, caller_domain{}},
                               ex::prop{std::get_stop_token, stop.get_token()}};
            auto join = scope.join();
            auto attrs = ex::get_env(join);
            static_assert(absent<V, decltype(attrs)> && absent<S, decltype(attrs)>);
            static_assert(absent<E, decltype(attrs), decltype(env)>);
            domain_only<V, ex::indeterminate_domain<caller_domain, normal>>(attrs, env);
            EXPECT_EQ(ex::get_completion_scheduler<S>(attrs, env), b.get_scheduler());
            EXPECT_EQ(attrs.query(ex::get_completion_scheduler<S>, env), b.get_scheduler());
            trace events;
            auto op = ex::connect(std::move(join), receiver{events, env});
            if (cancel) stop.request_stop();
            ex::start(op);
            if (wait) {
                EXPECT_EQ(events.calls, 0);
                held = {};
                EXPECT_EQ(events.calls, 0);
                events.drain(b, site::b);
                events.check(cancel ? signal::stopped : signal::value, site::b);
            } else {
                events.check(signal::value, site::caller);
            }
        }
    }
}

TEST(ProducerSites, JoinDistinguishesImmediateValueFromTheStartScheduler) {
    joins<ex::simple_counting_scope>();
    joins<ex::counting_scope>();
}

struct counted_schedule {
    using scheduler_concept = ex::scheduler_tag;
    ex::run_loop::scheduler target;
    int* calls;

    auto schedule() const noexcept {
        ++*calls;
        return ex::schedule(target);
    }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::get_forward_progress_guarantee(target);
    }
    auto query(ex::get_completion_scheduler_t<V>) const noexcept { return target; }
    auto query(ex::get_completion_scheduler_t<S>) const noexcept { return target; }
    friend bool operator==(const counted_schedule&, const counted_schedule&) noexcept = default;
};

TEST(ProducerSites, JoinDoesNotScheduleWhileQueryingAQueuedStop) {
    ex::run_loop queue;
    int calls = 0;
    ex::simple_counting_scope scope;
    auto hold = scope.get_token().try_associate();
    std::inplace_stop_source stop;
    auto env = ex::env{ex::prop{ex::get_start_scheduler, counted_schedule{queue.get_scheduler(), &calls}},
                       ex::prop{std::get_stop_token, stop.get_token()}};
    auto join = scope.join();
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(join), env), queue.get_scheduler());
    EXPECT_EQ(calls, 0);
    trace events;
    auto op = ex::connect(std::move(join), receiver{events, env});
    EXPECT_EQ(calls, 1);
    ex::start(op);
    stop.request_stop();
    hold = {};
    EXPECT_EQ(events.calls, 0);
    events.drain(queue, site::a);
    events.check(signal::stopped, site::a);
    EXPECT_EQ(calls, 1);
}

TEST(ProducerSites, FutureComputesDomainsWithTheSubmittedEnvironmentAndMergesReadyDelivery) {
    for (bool ready : {false, true}) {
        ex::simple_counting_scope scope;
        ex::run_loop a;
        auto current = ex::prop{ex::get_domain, caller_domain{}};
        trace events;
        {
            auto future = ex::spawn_future(ex::schedule(a.get_scheduler()), scope.get_token());
            auto attrs = ex::get_env(future);
            static_assert(absent<V, decltype(attrs)> && absent<E, decltype(attrs)> &&
                          absent<S, decltype(attrs)>);
            domain_only<V, ex::indeterminate_domain<caller_domain, normal>>(attrs, current);
            domain_only<E, caller_domain>(attrs, current);
            domain_only<S, ex::indeterminate_domain<caller_domain, normal>>(attrs, current);
            if (ready) events.drain(a, site::a);
            auto op = ex::connect(std::move(future), receiver{events, current});
            ex::start(op);
            if (!ready) {
                EXPECT_EQ(events.calls, 0);
                events.drain(a, site::a);
            }
            events.check(signal::value, ready ? site::caller : site::a);
        }
        EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
    }
}

struct token_site {
    using sender_concept = ex::sender_tag;
    ex::run_loop::scheduler a, b;
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() { return ex::completion_signatures<V()>{}; }
    const token_site& get_env() const noexcept { return *this; }
    template<class Env>
    auto query(ex::get_completion_scheduler_t<V>, const Env& e) const noexcept {
        return std::get_stop_token(e).stop_possible() ? a : b;
    }
    template<class R>
    auto connect(R r) const {
        auto target = query(ex::get_completion_scheduler<V>, ex::get_env(r));
        return ex::connect(ex::unstoppable(ex::schedule(target)), std::move(r));
    }
};

TEST(ProducerSites, PrivateStopSourceIsNotApproximatedWithAnEmptyToken) {
    ex::run_loop a, b;
    auto all = ex::when_all(token_site{a.get_scheduler(), b.get_scheduler()});
    static_assert(!has_scheduler<V, ex::env_of_t<decltype(all)>, empty>);
    trace events;
    auto op = ex::connect(std::move(all), receiver{events, empty{}});
    ex::start(op);
    events.drain(b, site::b);
    EXPECT_EQ(events.calls, 0);
    events.drain(a, site::a);
    events.check(signal::value, site::a);
}

// Asking about a stopped path must not instantiate a value-only body.
struct unused_value {
    template<class... Args>
    auto operator()(Args...) const {
        static_assert(sizeof...(Args) != 0, "unused value callback");
        return 1;
    }
};

TEST(ProducerSites, StoppedQueriesDoNotInstantiateUnrelatedValueBodies) {
    ex::run_loop queue;
    auto child = ex::then(ex::schedule(queue.get_scheduler()), unused_value{});
    auto group = ex::when_all(child);
    EXPECT_EQ(ex::get_completion_scheduler<S>(ex::get_env(group), empty{}), queue.get_scheduler());
    static_assert(std::same_as<decltype(ex::get_completion_domain<S>(
        ex::get_env(group), empty{})), normal>);
    std::inplace_stop_source stop;
    auto context = ex::prop{std::get_stop_token, stop.get_token()};
    ex::simple_counting_scope scope;
    {
        auto associated = ex::associate(std::move(child), scope.get_token());
        domain_only<S, normal>(ex::get_env(associated), context);
    }
    EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
}

TEST(ProducerSites, SingleChildAndVariantRetainAnUnambiguousScheduler) {
    ex::run_loop a;
    auto sch = a.get_scheduler();
    auto single = ex::when_all(ex::schedule(sch));
    auto variant = ex::when_all_with_variant(ex::schedule(sch));
    auto inspect = [&](auto& sender) {
        auto attrs = ex::get_env(sender);
        static_assert(absent<V, decltype(attrs)> && absent<S, decltype(attrs)>);
        EXPECT_EQ(ex::get_scheduler(attrs), sch);
        EXPECT_EQ(attrs.query(ex::get_completion_scheduler<V>, empty{}), sch);
        EXPECT_EQ(ex::get_completion_scheduler<V>(attrs, empty{}), sch);
        EXPECT_EQ(ex::get_completion_scheduler<S>(attrs, empty{}), sch);
        std::inplace_stop_source stop;
        auto env = ex::prop{std::get_stop_token, stop.get_token()};
        domain_only<V, normal>(attrs, env);
        domain_only<S, normal>(attrs, env);
    };
    inspect(single);
    inspect(variant);
    trace first, second;
    auto op = ex::connect(single, receiver{first, empty{}});
    auto also = ex::connect(std::move(variant), receiver{second, empty{}});
    ex::start(op);
    ex::start(also);
    first.current = site::a;
    second.drain(a, site::a);
    first.check(signal::value, site::a);
    second.check(signal::value, site::a);
}

TEST(ProducerSites, WhenAllLastChildMayBeEitherOfTwoDistinctQueues) {
    for (bool reverse : {false, true}) {
        ex::run_loop a, b;
        auto all = ex::when_all(ex::schedule(a.get_scheduler()), ex::schedule(b.get_scheduler()));
        auto attrs = ex::get_env(all);
        static_assert(absent<E, decltype(attrs), empty>);
        static_assert(!std::invocable<ex::get_scheduler_t, decltype(attrs)>);
        domain_only<V, normal>(attrs, empty{});
        domain_only<S, normal>(attrs, empty{});
        trace events;
        auto op = ex::connect(std::move(all), receiver{events, empty{}});
        ex::start(op);
        if (reverse) events.drain(b, site::b);
        else events.drain(a, site::a);
        EXPECT_EQ(events.calls, 0);
        if (reverse) events.drain(a, site::a);
        else events.drain(b, site::b);
        events.check(signal::value, reverse ? site::a : site::b);
    }
}

TEST(ProducerSites, FirstFailureDoesNotIdentifyTheLastChild) {
    ex::run_loop a, b;
    auto all = ex::when_all(
        ex::then(ex::schedule(a.get_scheduler()), []() -> int { throw 1; }),
        ex::schedule(b.get_scheduler()));
    auto attrs = ex::get_env(all);
    domain_only<E, normal>(attrs, empty{});
    trace events;
    auto op = ex::connect(std::move(all), receiver{events, empty{}});
    ex::start(op);
    events.drain(a, site::a);
    EXPECT_EQ(events.calls, 0);
    events.drain(b, site::b);
    events.check(signal::error, site::b);
}

TEST(ProducerSites, UnavoidableFailureExcludesValueAndStoppedAndMergesDistinctDomains) {
    ex::run_loop a;
    auto all = ex::when_all(ex::just_error(1), ex::schedule(a.get_scheduler()));
    auto env = ex::prop{ex::get_domain, caller_domain{}};
    // The aggregate's declared set is broader than what these children
    // can deliver. The first child unconditionally chooses the error.
    using declared = ex::completion_signatures<V(), E(int), S()>;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(all), decltype(env)>, declared>);
    auto attrs = ex::get_env(all);
    static_assert(absent<V, decltype(attrs), decltype(env)>);
    static_assert(absent<S, decltype(attrs), decltype(env)>);
    domain_only<E, ex::indeterminate_domain<caller_domain, normal>>(attrs, env);
    trace events;
    auto op = ex::connect(std::move(all), receiver{events, env});
    ex::start(op);
    EXPECT_EQ(events.calls, 0);
    events.drain(a, site::a);
    events.check(signal::error, site::a);
}

TEST(ProducerSites, WrappingAnUnavoidableErrorCannotReintroduceValue) {
    ex::simple_counting_scope scope;
    ex::run_loop queue;
    {
        auto all = ex::when_all(ex::just_error(1), ex::schedule(queue.get_scheduler()));
        auto linked = ex::associate(all, scope.get_token());
        auto future = ex::spawn_future(std::move(all), scope.get_token());
        static_assert(absent<V, ex::env_of_t<decltype(linked)>, empty>);
        static_assert(absent<V, ex::env_of_t<decltype(future)>, empty>);
        domain_only<E, normal>(ex::get_env(future), empty{});
        trace first, second;
        auto op = ex::connect(std::move(linked), receiver{first, empty{}});
        auto consume = ex::connect(std::move(future), receiver{second, empty{}});
        ex::start(op);
        ex::start(consume);
        first.current = site::a;
        second.drain(queue, site::a);
        first.check(signal::error, site::a);
        second.check(signal::error, site::a);
    }
    EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
}

TEST(ProducerSites, FutureStopCanDeliverBeforeTheProducerDrains) {
    ex::simple_counting_scope scope;
    ex::run_loop a;
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    trace events;
    {
        auto future = ex::spawn_future(ex::schedule(a.get_scheduler()), scope.get_token());
        domain_only<S, normal>(ex::get_env(future), env);
        auto op = ex::connect(std::move(future), receiver{events, env});
        ex::start(op);
        EXPECT_EQ(events.calls, 0);
        events.current = site::interrupt;
        stop.request_stop();
        events.check(signal::stopped, site::interrupt);
        events.drain(a, site::a);
        events.check(signal::stopped, site::interrupt);
    }
    EXPECT_TRUE(std::this_thread::sync_wait(scope.join()).has_value());
}

struct wait_for_stop {
    using sender_concept = ex::sender_tag;
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() { return ex::completion_signatures<S()>{}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        struct on_stop {
            R* target;
            void operator()() noexcept { ex::set_stopped(std::move(*target)); }
        };
        std::optional<std::inplace_stop_callback<on_stop>> registration;
        void start() & noexcept {
            registration.emplace(std::get_stop_token(ex::get_env(rcvr)), on_stop{&rcvr});
        }
    };

    template<class R>
    auto connect(R r) const -> op<R> { return {std::move(r), {}}; }
};

TEST(ProducerSites, WhenAllOuterStopCanDeliverAfterTheLastChildAcknowledges) {
    std::inplace_stop_source stop;
    auto env = ex::prop{std::get_stop_token, stop.get_token()};
    auto all = ex::when_all(wait_for_stop{});
    auto attrs = ex::get_env(all);
    static_assert(absent<V, decltype(attrs), decltype(env)>);
    static_assert(absent<E, decltype(attrs), decltype(env)>);
    domain_only<S, ex::indeterminate_domain<>>(attrs, env);
    trace events;
    auto op = ex::connect(std::move(all), receiver{events, env});
    ex::start(op);
    EXPECT_EQ(events.calls, 0);
    events.current = site::interrupt;
    stop.request_stop();
    events.check(signal::stopped, site::interrupt);
}
} // namespace
