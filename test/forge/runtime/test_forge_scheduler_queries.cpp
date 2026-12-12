#include <execution>
#include <forge/any_scheduler.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/strand.hpp>
#include <forge/task.hpp>
#include <gtest/gtest.h>

#include <concepts>
#include <exception>
#include <thread>
#include <type_traits>
#include <utility>

namespace {
namespace ex = std::execution;

template<class Tag, class S>
void check_parity(const S& scheduler) {
    auto attributes = ex::get_env(ex::schedule(scheduler));
    EXPECT_EQ(ex::get_completion_scheduler<Tag>(scheduler), scheduler);
    EXPECT_EQ(ex::get_completion_scheduler<Tag>(attributes), scheduler);
    EXPECT_EQ(ex::get_completion_scheduler<Tag>(scheduler, ex::env<>{}),
              ex::get_completion_scheduler<Tag>(attributes, ex::env<>{}));
    EXPECT_EQ(ex::get_completion_scheduler<Tag>(scheduler, ex::env<>{}, ex::env<>{}),
              ex::get_completion_scheduler<Tag>(attributes, ex::env<>{}, ex::env<>{}));
    static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(attributes, ex::env<>{})),
                               decltype(ex::get_completion_domain<Tag>(scheduler, ex::env<>{}))>);
    static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(attributes, ex::env<>{}, ex::env<>{})),
                               decltype(ex::get_completion_domain<Tag>(scheduler, ex::env<>{}, ex::env<>{}))>);
    EXPECT_EQ(ex::get_forward_progress_guarantee(scheduler),
              scheduler.query(ex::get_forward_progress_guarantee));
}

using stopped = ex::set_stopped_t;
using error = ex::set_error_t;
using empty = ex::env<>;
struct caller_domain {};

template<class Tag, class Object, class... Env>
concept member_scheduler = requires(const Object& o, Env&&... env) {
    o.query(ex::get_completion_scheduler<Tag>, std::forward<Env>(env)...);
};

template<class Tag, class Domain, class Sch>
void check_non_value(const Sch& scheduler) {
    auto attrs = ex::get_env(ex::schedule(scheduler));
    using query = ex::get_completion_scheduler_t<Tag>;
    static_assert(!member_scheduler<Tag, Sch> && !member_scheduler<Tag, decltype(attrs)>);
    static_assert(!std::invocable<query, Sch> && !std::invocable<query, decltype(attrs)>);
    static_assert(!std::invocable<ex::get_completion_domain_t<Tag>, Sch>);
    static_assert(!std::invocable<ex::get_completion_domain_t<Tag>, decltype(attrs)>);

    auto contextual = [&]<class... Env>(Env... env) {
        static_assert(!member_scheduler<Tag, Sch, Env...>);
        static_assert(!member_scheduler<Tag, decltype(attrs), Env...>);
        static_assert(!std::invocable<query, decltype(attrs), Env...>);
        // The public CPO falls back to a copy of a scheduler for a
        // contextual query. That fallback is not a member answer and
        // must not leak through the schedule sender's attributes.
        EXPECT_EQ(ex::get_completion_scheduler<Tag>(scheduler, env...), scheduler);
        static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(scheduler, env...)), Domain>);
        static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(attrs, env...)), Domain>);
        static_assert(std::same_as<decltype(attrs.query(ex::get_completion_domain<Tag>, env...)), Domain>);
    };
    contextual(empty{});
    contextual(empty{}, empty{});
}

template<class Sch>
void check_missing_error(const Sch& scheduler) {
    auto source = ex::schedule(scheduler);
    using attrs = ex::env_of_t<decltype(source)>;
    using query = ex::get_completion_scheduler_t<error>;
    using domain = ex::get_completion_domain_t<error>;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(source), empty>,
                               ex::completion_signatures<ex::set_value_t(), stopped()>>);
    static_assert(!member_scheduler<error, Sch, empty> && !member_scheduler<error, attrs, empty>);
    static_assert(!std::invocable<query, attrs, empty> && !std::invocable<domain, attrs, empty>);
    // An explicit environment activates the standard scheduler fallback
    // even though this schedule operation has no error channel.
    EXPECT_EQ(ex::get_completion_scheduler<error>(scheduler, empty{}), scheduler);
    static_assert(std::same_as<decltype(ex::get_completion_domain<error>(scheduler, empty{})),
                               ex::default_domain>);
}

TEST(QueryConformanceTest, ForgeSchedulersPreserveResourceIdentity) {
    forge::static_thread_pool first{1};
    forge::static_thread_pool second{1};
    auto scheduler = first.get_scheduler();
    check_parity<ex::set_value_t>(scheduler);
    check_non_value<stopped, ex::default_domain>(scheduler);
    check_missing_error(scheduler);
    EXPECT_NE(scheduler, second.get_scheduler());
    forge::strand serial{scheduler};
    check_parity<ex::set_value_t>(serial.get_scheduler());
    check_non_value<stopped, ex::indeterminate_domain<>>(serial.get_scheduler());
    check_missing_error(serial.get_scheduler());
    forge::any_scheduler erased{scheduler};
    check_parity<ex::set_value_t>(erased);
    check_non_value<stopped, ex::indeterminate_domain<>>(erased);
    check_non_value<error, ex::indeterminate_domain<>>(erased);
    EXPECT_NE(erased, forge::any_scheduler{scheduler});
#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L
    check_parity<ex::set_value_t>(forge::__task_detail::__inline_fallback_scheduler{});
#endif
}

enum class channel { value, stopped, error };

struct observation {
    int calls = 0;
    channel result{};
    std::thread::id agent{};

    void record(channel event) noexcept {
        ++calls;
        result = event;
        agent = std::this_thread::get_id();
    }

    void check(channel event, std::thread::id expected) const {
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(result, event);
        EXPECT_EQ(agent, expected);
    }
};

template<class Env>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    observation& seen;
    Env env;

    Env get_env() const noexcept { return env; }
    void set_value() && noexcept { seen.record(channel::value); }
    void set_stopped() && noexcept { seen.record(channel::stopped); }
    void set_error(std::exception_ptr) && noexcept { seen.record(channel::error); }
};

TEST(QueryConformanceTest, PoolStopDescribesTheSubmittingWorker) {
    forge::static_thread_pool issuer{1}, target{1};
    const auto from = issuer.get_scheduler();
    const auto to = target.get_scheduler();
    std::thread::id worker;
    ASSERT_TRUE(target.__submit([&] { worker = std::this_thread::get_id(); }));
    target.wait();
    enum class submission { accepted, cancelled, rejected };
    for (auto mode : {submission::accepted, submission::cancelled, submission::rejected}) {
        std::inplace_stop_source stop;
        if (mode == submission::cancelled) stop.request_stop();
        if (mode == submission::rejected) target.shutdown();
        auto env = ex::env{ex::prop{ex::get_scheduler, from},
                           ex::prop{ex::get_domain, caller_domain{}},
                           ex::prop{std::get_stop_token, stop.get_token()}};
        auto source = ex::schedule(to);
        auto attrs = ex::get_env(source);
        EXPECT_EQ(to.query(ex::get_completion_scheduler<stopped>, env), from);
        EXPECT_EQ(attrs.query(ex::get_completion_scheduler<stopped>, env), from);
        EXPECT_EQ(ex::get_completion_scheduler<stopped>(to, env), from);
        EXPECT_EQ(ex::get_completion_scheduler<stopped>(attrs, env), from);
        EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(attrs, env), to);
        static_assert(std::same_as<decltype(ex::get_completion_domain<stopped>(attrs, env)),
                                   caller_domain>);

        auto chained = ex::then(std::move(source), []() noexcept {});
        auto actual = ex::get_env(chained);
        EXPECT_EQ(ex::get_completion_scheduler<stopped>(actual, env), from);
        EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(actual, env), to);
        static_assert(std::same_as<decltype(ex::get_completion_domain<stopped>(actual, env)),
                                   caller_domain>);
        observation seen;
        auto op = ex::connect(std::move(chained), receiver{seen, env});
        std::thread::id submitter;
        ASSERT_TRUE(issuer.__submit([&] {
            submitter = std::this_thread::get_id();
            ex::start(op);
        }));
        issuer.wait();
        target.wait();
        EXPECT_NE(worker, submitter);
        if (mode == submission::accepted) seen.check(channel::value, worker);
        else seen.check(channel::stopped, submitter);
    }
}

struct failing_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    forge::static_thread_pool::scheduler worker;
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::get_forward_progress_guarantee(worker);
    }
    auto schedule() const {
        return ex::then(ex::schedule(worker), [] { throw 1; });
    }
    friend bool operator==(const failing_scheduler&, const failing_scheduler&) = default;
};

TEST(QueryConformanceTest, ErasureAndStrandDoNotPromiseALocationForEveryChannel) {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    const auto caller = std::this_thread::get_id();
    std::thread::id worker;
    ASSERT_TRUE(pool.__submit([&] { worker = std::this_thread::get_id(); }));
    pool.wait();
    ASSERT_NE(worker, caller);

    auto observe = [&](auto sch, bool cancel, channel terminal, std::thread::id expected) {
        std::inplace_stop_source stop;
        if (cancel) stop.request_stop();
        auto env = ex::prop{std::get_stop_token, stop.get_token()};
        auto source = ex::then(ex::schedule(sch), []() noexcept {});
        auto attrs = ex::get_env(source);
        static_assert(!std::invocable<ex::get_completion_scheduler_t<stopped>,
                                      decltype(attrs), decltype(env)>);
        static_assert(!std::invocable<ex::get_completion_scheduler_t<error>,
                                      decltype(attrs), decltype(env)>);
        EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(attrs, env), sch);
        observation seen;
        auto op = ex::connect(std::move(source), receiver{seen, env});
        ex::start(op);
        serial.wait();
        pool.wait();
        seen.check(terminal, expected);
    };

    observe(serial.get_scheduler(), false, channel::value, worker);
    observe(serial.get_scheduler(), true, channel::stopped, worker);
    observe(forge::any_scheduler{serial.get_scheduler()}, true, channel::stopped, worker);
    observe(forge::any_scheduler{pool.get_scheduler()}, true, channel::stopped, caller);
    observe(forge::any_scheduler{}, false, channel::error, caller);
    observe(forge::any_scheduler{failing_scheduler{pool.get_scheduler()}}, false, channel::error, worker);
    serial.shutdown();
    observe(serial.get_scheduler(), false, channel::stopped, caller);
}

template<class Scope, class Tag, class Env>
void check_deferred_join(forge::static_thread_pool& issuer, Env env, channel terminal) {
    Scope scope;
    auto hold = scope.get_token().try_associate();
    auto sender = scope.join();
    auto attrs = ex::get_env(sender);
    using query = ex::get_completion_scheduler_t<Tag>;
    static_assert(!member_scheduler<Tag, decltype(attrs), Env>);
    static_assert(!std::invocable<query, decltype(attrs), Env>);
    static_assert(std::same_as<decltype(ex::get_completion_domain<Tag>(attrs, env)),
                               ex::indeterminate_domain<>>);
    observation seen;
    auto op = ex::connect(std::move(sender), receiver{seen, env});
    ASSERT_TRUE(issuer.__submit([&] { ex::start(op); }));
    issuer.wait();
    EXPECT_EQ(seen.calls, 0);
    // The waiting join submits its schedule operation here, outside the
    // issuer. An inline rejection therefore reaches this thread.
    hold = {};
    seen.check(terminal, std::this_thread::get_id());
}

TEST(QueryConformanceTest, JoinCannotReuseASchedulerFallbackOrTheOriginalSubmitter) {
    forge::static_thread_pool issuer{1}, target{1};
    forge::strand serial{issuer.get_scheduler()};
    const auto strand = serial.get_scheduler();
    serial.shutdown();
    target.shutdown();
    auto closed_strand = ex::prop{ex::get_start_scheduler, strand};
    auto closed_pool = ex::env{ex::prop{ex::get_scheduler, issuer.get_scheduler()},
                               ex::prop{ex::get_domain, caller_domain{}},
                               ex::prop{ex::get_start_scheduler, target.get_scheduler()}};
    auto no_backend = ex::prop{ex::get_start_scheduler, forge::any_scheduler{}};
    auto attrs = ex::get_env(ex::schedule(strand));
    static_assert(!std::invocable<ex::get_completion_scheduler_t<stopped>,
                                  decltype(attrs), decltype(closed_strand)>);
    EXPECT_EQ(ex::get_completion_scheduler<stopped>(strand, closed_strand), strand);
    auto both = [&]<class Scope> {
        check_deferred_join<Scope, stopped>(issuer, closed_strand, channel::stopped);
        check_deferred_join<Scope, stopped>(issuer, closed_pool, channel::stopped);
        check_deferred_join<Scope, error>(issuer, no_backend, channel::error);
    };
    both.template operator()<ex::simple_counting_scope>();
    both.template operator()<ex::counting_scope>();
}

TEST(QueryConformanceTest, RejectedTransferIsDeliveredByTheSubmittingPredecessor) {
    ex::run_loop queue;
    forge::static_thread_pool issuer{1}, target{1};
    target.shutdown();
    auto env = ex::env{ex::prop{ex::get_scheduler, issuer.get_scheduler()},
                       ex::prop{ex::get_domain, caller_domain{}}};
    auto sender = ex::continues_on(ex::schedule(queue.get_scheduler()), target.get_scheduler());
    using signatures = ex::completion_signatures<ex::set_value_t(), stopped()>;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), decltype(env)>,
                               signatures>);
    auto attrs = ex::get_env(sender);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(attrs, env), target.get_scheduler());
    EXPECT_EQ(ex::get_completion_scheduler<stopped>(attrs, env), queue.get_scheduler());
    static_assert(std::same_as<decltype(ex::get_completion_domain<stopped>(attrs, env)),
                               ex::default_domain>);
    observation seen;
    auto op = ex::connect(std::move(sender), receiver{seen, env});
    ASSERT_TRUE(issuer.__submit([&] { ex::start(op); }));
    issuer.wait();
    EXPECT_EQ(seen.calls, 0);
    queue.finish();
    queue.run();
    seen.check(channel::stopped, std::this_thread::get_id());
}
} // namespace
