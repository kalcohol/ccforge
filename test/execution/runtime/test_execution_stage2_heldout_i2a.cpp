// HELDOUT-B part I2a, converted for the stage-2 qualification (Q-01).
//
// Black-box controls for the public parallel frontend with a program-supplied
// backend. B-I2A-01 to B-I2A-08 name no policy and run in every policy mode.
// B-I2A-09 onward run through the public bulk function objects where native
// policy objects exist, and the challenges marked PF are replayed in every
// mode through the frontend's policy-free entry (I2a U1).

#include "support.hpp"

// Sanitizer runtimes own the global allocation functions.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define FORGE_Q2_I2A_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define FORGE_Q2_I2A_SANITIZED 1
#endif
#endif
#if !defined(FORGE_Q2_I2A_SANITIZED)
#include "global_allocation_probe.hpp"
#endif

#include <barrier>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <latch>

namespace q2i {
namespace {

// Build an immovable operation state in place.
template<class F>
struct elide {
    F make;
    operator std::invoke_result_t<F&>() { return make(); }
};
template<class F>
elide(F) -> elide<F>;

strings error_tail(const char* terminal) { return {terminal, "R:error(exception_ptr&&)"}; }

// Whether connect is viable, as a substitution probe. A named concept keeps
// requires-expressions out of generic lambda bodies.
template<class S, class R>
concept connectable = requires(S&& sender, R receiver) {
    ex::connect(std::forward<S>(sender), std::move(receiver));
};

// ------------------------------------------------------- ordinary scheduling

TEST(Stage2HeldoutI2A, B_I2A_01_EqualityFollowsTheBackendObject) {
    static_assert(ex::scheduler<ex::parallel_scheduler>);
    journal log;
    auto px = std::make_shared<RB>(&log, "x");
    auto py = std::make_shared<RB>(&log, "y");
    // The same object under an independent control block.
    std::shared_ptr<RB> px2(px.get(), [](RB*) {});
    auto pp = std::make_shared<Pair>(&log);
    std::shared_ptr<RB> pf(pp, &pp->first);
    std::shared_ptr<RB> pg(pp, &pp->second);

    const auto sx = rig::take(px);
    const auto sy = rig::take(py);
    const auto sx2 = rig::take(px2);
    const auto sf = rig::take(pf);
    const auto sg = rig::take(pg);

    EXPECT_EQ(ex::get_forward_progress_guarantee(sx), ex::forward_progress_guarantee::parallel);
    EXPECT_TRUE(sx == sx);
    EXPECT_TRUE(sx != sy);
    EXPECT_FALSE(sx == sy);
    EXPECT_TRUE(sx == sx2);
    EXPECT_TRUE(sf != sg);
    const auto copy = sx;
    EXPECT_TRUE(copy == sx);
    static_assert(noexcept(sx == sy));
    static_assert(noexcept(sx != sy));
}

TEST(Stage2HeldoutI2A, B_I2A_02_OneProviderQueryPerGetterCallAndBackendLifetime) {
    // The dynamic initializer of the second translation unit ran before main.
    EXPECT_EQ(before_main_provider_delta(), 1);
    EXPECT_TRUE(before_main_scheduler() == before_main_scheduler());

    journal log;
    auto x = std::make_shared<RB>(&log, "x");
    auto y = std::make_shared<RB>(&log, "y");
    std::weak_ptr<RB> alive = x;

    const int before = provider_calls();
    install(x);
    std::optional<ex::parallel_scheduler> s1{ex::get_parallel_scheduler()};
    EXPECT_EQ(provider_calls(), before + 1);
    std::optional<ex::parallel_scheduler> s2{other_unit_scheduler()};
    EXPECT_EQ(provider_calls(), before + 2);
    install(y);
    std::optional<ex::parallel_scheduler> s3{ex::get_parallel_scheduler()};
    EXPECT_EQ(provider_calls(), before + 3);
    install(x);
    std::optional<ex::parallel_scheduler> s4{ex::get_parallel_scheduler()};
    EXPECT_EQ(provider_calls(), before + 4);

    EXPECT_TRUE(*s1 == *s2);
    EXPECT_TRUE(*s1 != *s3);
    EXPECT_TRUE(*s4 == *s1);
    EXPECT_TRUE(*s1 != before_main_scheduler());

    clear_slot();
    x.reset();
    s2.reset();
    s4.reset();
    EXPECT_FALSE(alive.expired());
    EXPECT_EQ(log.find("~RB:x"), -1);
    std::optional<ex::parallel_scheduler> copy{*s1};
    s1.reset();
    EXPECT_FALSE(alive.expired());
    EXPECT_EQ(log.find("~RB:x"), -1);
    copy.reset();
    EXPECT_TRUE(alive.expired());
    EXPECT_NE(log.find("~RB:x"), -1);
    EXPECT_EQ(log.find("~RB:y"), -1);
}

// B-I2A-03 is the child process started by check_null.cmake (see main below).

TEST(Stage2HeldoutI2A, B_I2A_04_ScheduleSenderAttributesAndThreeSignatures) {
    rig r;
    auto snd = ex::schedule(r.ps);
    using S = decltype(snd);
    static_assert(has_signatures<S, Eu, ex::set_value_t(), ex::set_error_t(std::exception_ptr),
                                 ex::set_stopped_t()>);
    static_assert(has_signatures<S, Est, ex::set_value_t(), ex::set_error_t(std::exception_ptr),
                                 ex::set_stopped_t()>);
    using scheduler_domain = decltype(ex::get_completion_domain<ex::set_value_t>(r.ps));
    static_assert(std::same_as<scheduler_domain,
        decltype(ex::get_completion_domain<ex::set_value_t>(ex::get_env(snd)))>);
    static_assert(std::same_as<scheduler_domain,
        decltype(ex::get_completion_domain<ex::set_value_t>(r.ps, E0{}))>);
    static_assert(std::same_as<scheduler_domain,
        decltype(ex::get_completion_domain<ex::set_value_t>(ex::get_env(snd), E0{}))>);
    static_assert(std::same_as<scheduler_domain,
        decltype(ex::get_completion_domain<ex::set_value_t>(ex::get_env(snd), Est{}))>);
    EXPECT_TRUE(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(snd)) == r.ps);
    // Forming the sender and naming its signatures made no SPI call.
    EXPECT_TRUE(r.log.texts().empty());
}

TEST(Stage2HeldoutI2A, B_I2A_05_EachChannelOfScheduleInlineAndParked) {
    const auto error = std::make_exception_ptr(std::logic_error("s"));
    for (bool parked_mode : {false, true}) {
        for (term selected : {term::value, term::error, term::stopped}) {
            SCOPED_TRACE(testing::Message() << "parked=" << parked_mode << " terminal=" << static_cast<int>(selected));
            rig r;
            r.rb->park_schedule = parked_mode;
            r.rb->inline_result = selected;
            r.rb->inline_error = error;
            outcome out{&r.log};
            auto op = ex::connect(ex::schedule(r.ps), recorder<>{&out});
            EXPECT_TRUE(r.log.texts().empty()) << "connect made an SPI call";
            ex::start(op);
            auto expected_agent = std::this_thread::get_id();
            if (parked_mode) {
                EXPECT_EQ(r.log.texts(), (strings{"V:schedule"}));
                EXPECT_EQ(out.completions, 0);
                agent a;
                expected_agent = a.id();
                a.run([&] { r.rb->finish(selected, error); });
            }
            const auto entries = r.log.entries();
            ASSERT_EQ(entries.size(), 3u);
            EXPECT_EQ(entries[0].text, "V:schedule");
            EXPECT_EQ(entries[0].object, r.rb.get());
            EXPECT_EQ(r.bulk_virtuals(), 0);
            EXPECT_EQ(out.completions, 1);
            EXPECT_EQ(out.channel, selected);
            EXPECT_EQ(entries[1].agent, expected_agent);
            if (selected == term::value) {
                // The agent of an error or stopped completion is not signed
                // (I2a U6), so only the value channel asserts it.
                EXPECT_EQ(out.agent, expected_agent);
                EXPECT_EQ(entries[2].text, "R:value()");
            } else if (selected == term::stopped) {
                EXPECT_EQ(entries[2].text, "R:stopped()");
            } else {
                EXPECT_EQ(entries[2].text, "R:error(exception_ptr&&)");
                // The pointer was handed over, never rethrown, on the way.
                EXPECT_TRUE(out.error == error);
                EXPECT_EQ(what_of(out.error), "logic_error:s");
            }
        }
    }
}

TEST(Stage2HeldoutI2A, B_I2A_06_ProxyAnswersTheStopTokenQuery) {
    static_assert(noexcept(std::declval<const spi::receiver_proxy&>()
        .try_query<std::inplace_stop_token>(std::get_stop_token)));
    rig r;
    r.rb->park_schedule = true;
    std::inplace_stop_source source;
    std::optional<std::inplace_stop_token> first;
    bool first_requested = true;
    std::optional<int> wrong{1};
    r.rb->inside = [&](const parked& job) {
        first = job.receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
        first_requested = first && first->stop_requested();
        wrong = job.receiver->try_query<int>(std::get_stop_token);
    };
    outcome out{&r.log};
    auto op = ex::connect(ex::schedule(r.ps), recorder<Est>{&out, Est{source.get_token()}});
    ex::start(op);
    ASSERT_TRUE(r.rb->job);
    source.request_stop();
    const auto second = r.rb->job->receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    EXPECT_FALSE(first_requested);
    EXPECT_TRUE(second->stop_requested());
    EXPECT_TRUE(*first == source.get_token());
    EXPECT_TRUE(*second == source.get_token());
    EXPECT_FALSE(wrong);
    EXPECT_EQ(out.completions, 0);
    r.rb->finish(term::stopped);
    EXPECT_EQ(out.completions, 1);
    EXPECT_EQ(out.channel, term::stopped);
}

// The entries after the terminal entry: the receiver's record and the
// destruction of the aliased backend, in any order, and nothing else.
void expect_release_inside_terminal(const journal& log, const std::string& terminal,
                                    const std::string& received) {
    const auto texts = log.texts();
    const auto at = log.find(terminal);
    ASSERT_NE(at, -1);
    EXPECT_EQ(log.find("~Pair") > at, true) << "the backend was destroyed before the terminal";
    strings after(texts.begin() + at + 1, texts.end());
    std::sort(after.begin(), after.end());
    strings expected{received, "~Pair", "~RB:first", "~RB:second"};
    std::sort(expected.begin(), expected.end());
    EXPECT_EQ(after, expected);
}

TEST(Stage2HeldoutI2A, B_I2A_07_ParkedOperationOwnsTheBackendAndMayBeDestroyedInItsCompletion) {
    const auto error = std::make_exception_ptr(std::logic_error("s"));
    for (term selected : {term::value, term::error, term::stopped}) {
        SCOPED_TRACE(static_cast<int>(selected));
        journal log;
        agent a;
        auto pp = std::make_shared<Pair>(&log);
        RB* first = &pp->first;
        first->park_schedule = true;
        std::optional<ex::parallel_scheduler> ps{rig::take(std::shared_ptr<RB>(pp, first))};

        using op_t = ex::connect_result_t<decltype(ex::schedule(*ps)), recorder<>>;
        std::optional<op_t> op;
        outcome out{&log};
        recorder<> rcvr{&out};
        rcvr.storage = &op;
        rcvr.destroy = +[](void* p) noexcept { static_cast<std::optional<op_t>*>(p)->reset(); };
        op.emplace(elide{[&] { return ex::connect(ex::schedule(*ps), rcvr); }});
        ex::start(*op);

        // Drop every external owner. Only the operation keeps the backend.
        ps.reset();
        pp.reset();
        EXPECT_EQ(log.find("~Pair"), -1);
        EXPECT_EQ(out.completions, 0);

        a.run([&log, first, selected, error] {
            auto job = first->take();
            // The span is writable until the terminal is called.
            if (!job.bytes.empty()) std::memset(job.bytes.data(), 0x5a, job.bytes.size());
            run_terminal(log, job, selected, error);
        });

        EXPECT_FALSE(op.has_value());
        EXPECT_EQ(out.completions, 1);
        EXPECT_EQ(out.channel, selected);
        if (selected == term::value) {
            EXPECT_EQ(out.agent, a.id());
        }
        const char* terminal = selected == term::value ? "T:value"
            : selected == term::error ? "T:error" : "T:stopped";
        const char* received = selected == term::value ? "R:value()"
            : selected == term::error ? "R:error(exception_ptr&&)" : "R:stopped()";
        expect_release_inside_terminal(log, terminal, received);
        if (selected == term::error) {
            EXPECT_EQ(what_of(out.error), "logic_error:s");
        }
    }
}

// An infallible scheduler: only set_value_t() in env<>.
struct inf_sch {
    using scheduler_concept = ex::scheduler_tag;
    struct sender {
        using sender_concept = ex::sender_tag;
        template<class Self, class... Env>
        static constexpr ex::completion_signatures<ex::set_value_t()> get_completion_signatures() noexcept {
            return {};
        }
        template<class R>
        struct op {
            using operation_state_concept = ex::operation_state_tag;
            R rcvr;
            void start() & noexcept { ex::set_value(std::move(rcvr)); }
        };
        struct attrs {
            inf_sch query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept { return {}; }
        };
        attrs get_env() const noexcept { return {}; }
        template<class R>
        op<R> connect(R rcvr) const { return {std::move(rcvr)}; }
    };
    sender schedule() const noexcept { return {}; }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const inf_sch&) const noexcept = default;
};

TEST(Stage2HeldoutI2A, B_I2A_08_InfallibleSchedulerIsErasedAndCompletesWithValue) {
    // The rejection of task_scheduler{get_parallel_scheduler()} is the
    // configure probe FORGE_Q2_I2A_<mode>_ERASURE_REJECT. This is its positive.
    ex::task_scheduler erased{inf_sch{}};
    static_assert(has_signatures<decltype(ex::schedule(erased)), E0, ex::set_value_t()>);
    journal log;
    outcome out{&log};
    auto op = ex::connect(ex::schedule(erased), recorder<>{&out});
    ex::start(op);
    EXPECT_EQ(log.texts(), (strings{"R:value()"}));
}

// ------------------------------------------------------------ bulk callables

// Logs each call with the index values, types and categories.
struct index_log {
    journal* log;
    bool throw_first = false;

    void done(std::string text) const {
        log->add(std::move(text));
        if (throw_first) throw std::out_of_range("z");
    }
    template<class I>
    void operator()(I&& i) const { done("f(" + num(i) + ":" + tag<I&&>() + ")"); }
    template<class B, class E>
    void operator()(B&& b, E&& e) const {
        done("f(" + num(b) + ":" + tag<B&&>() + "," + num(e) + ":" + tag<E&&>() + ")");
    }
    template<class I>
    void operator()(I&& i, Dat&) const { done("f(" + num(i) + ":" + tag<I&&>() + ")"); }
    template<class B, class E>
    void operator()(B&& b, E&& e, Dat&) const {
        done("f(" + num(b) + ":" + tag<B&&>() + "," + num(e) + ":" + tag<E&&>() + ")");
    }
};

// A generic callable that only counts.
struct any_work {
    journal* log;
    template<class... Args>
    void operator()(Args&&...) const { log->add("f"); }
};

struct quiet_work {
    journal* log;
    template<class... Args>
    void operator()(Args&&...) const noexcept { log->add("f"); }
};

// The user-call text of each arm.
struct labels {
    std::function<std::string(std::size_t, std::size_t)> chunk_par;
    std::function<std::string(std::size_t)> chunk_seq; // called with the normalized shape
    std::function<std::string(std::size_t)> index_par;
    std::function<std::string(std::size_t)> index_seq;
    std::function<std::string(std::size_t)> lowered;
};

std::string n2(std::size_t v) { return std::to_string(v); }

labels typed_labels(std::string shape) {
    return {
        [](std::size_t b, std::size_t e) { return "f(" + n2(b) + ":size_t&," + n2(e) + ":size_t&)"; },
        [shape](std::size_t n) { return "f(0:int&&," + n2(n) + ":" + shape + "&)"; },
        [](std::size_t i) { return "f(" + n2(i) + ":size_t&)"; },
        [shape](std::size_t i) { return "f(" + n2(i) + ":" + shape + "&)"; },
        [shape](std::size_t i) { return "f(" + n2(i) + ":" + shape + "&&)"; },
    };
}

// The bulk part of the journal for RB's inline partition: the virtual with
// its count, each execute with the user calls inside it, and the terminal.
strings matrix(algo kind, bool many, long long shape, const labels& text) {
    const auto n = shape < 0 ? std::size_t{0} : static_cast<std::size_t>(shape);
    const auto count = many ? n : std::size_t{1};
    strings out{(kind == algo::unchunked ? "V:unchunked:" : "V:chunked:") + n2(count)};
    std::vector<std::pair<std::size_t, std::size_t>> ranges;
    if (kind == algo::unchunked) {
        for (std::size_t i = 0; i != count; ++i) ranges.emplace_back(i, i + 1);
    } else if (count > 2) {
        ranges = {{0, 2}, {2, count}};
    } else if (count > 0) {
        ranges = {{0, count}};
    }
    for (auto [b, e] : ranges) {
        out.push_back("E+" + n2(b) + "-" + n2(e));
        if (kind == algo::chunked) {
            out.push_back(many ? text.chunk_par(b, e) : text.chunk_seq(n));
        } else if (kind == algo::unchunked) {
            if (many) out.push_back(text.index_par(b));
            else for (std::size_t i = 0; i != n; ++i) out.push_back(text.index_seq(i));
        } else {
            const auto first = many ? b : std::size_t{0};
            const auto last = many ? e : n;
            for (std::size_t i = first; i != last; ++i) out.push_back(text.lowered(i));
        }
        out.push_back("E-" + n2(b) + "-" + n2(e));
    }
    out.push_back("T:value");
    return out;
}

// One arm of a route: the bulk function object and the policy class, fixed
// at compile time so that a control instantiates only the arms it names.
template<class Route, algo Kind, bool Many>
struct arm_maker {
    template<class S, class Shape, class Fn>
    auto operator()(S&& source, Shape shape, Fn fn) const {
        return Route::template make<Kind, Many>(std::forward<S>(source), shape, std::move(fn));
    }
};

template<class Route, algo Kind, bool Many, class F>
void call_arm(F& body) {
    SCOPED_TRACE(testing::Message() << algo_name(Kind) << (Many ? ", p=true (par)" : ", p=false (seq)"));
    body(Kind, Many, arm_maker<Route, Kind, Many>{});
}

// Every route, every bulk function object, both policy classes.
template<class F>
void each_arm(F body) {
    each_route([&](auto route) {
        using route_t = decltype(route);
        call_arm<route_t, algo::chunked, true>(body);
        call_arm<route_t, algo::chunked, false>(body);
        call_arm<route_t, algo::unchunked, true>(body);
        call_arm<route_t, algo::unchunked, false>(body);
        call_arm<route_t, algo::lowered, true>(body);
        call_arm<route_t, algo::lowered, false>(body);
    });
}

// As each_arm, for bulk_chunked and bulk_unchunked only.
template<class F>
void each_final_arm(F body) {
    each_route([&](auto route) {
        using route_t = decltype(route);
        call_arm<route_t, algo::chunked, true>(body);
        call_arm<route_t, algo::chunked, false>(body);
        call_arm<route_t, algo::unchunked, true>(body);
        call_arm<route_t, algo::unchunked, false>(body);
    });
}

// One named arm of a route.
template<algo Kind, bool Many, class Route, class Run>
void with_arm(Route, Run run) {
    run(arm_maker<Route, Kind, Many>{});
}

// Every route, one named arm.
template<algo Kind, bool Many, class F>
void each_route_arm(F body) {
    each_route([&](auto route) { body(arm_maker<decltype(route), Kind, Many>{}); });
}

// --------------------------------------------- bulk on the parallel domain

struct ThrowCopyF {
    static inline int armed = 0;
    ThrowCopyF() = default;
    ThrowCopyF(const ThrowCopyF&) noexcept(false) {
        if (armed) throw int{armed};
    }
    ThrowCopyF(ThrowCopyF&&) noexcept = default;
    template<class... Args>
    void operator()(Args&&...) const noexcept {}
};

// A forwarding query: the child must see it through FWD-ENV.
struct Key {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct EnvOk {
    int query(Key) const noexcept { return 1; }
};

// Signatures only in an environment that answers Key.
struct key_child {
    using sender_concept = ex::sender_tag;
    ps_attrs attrs;
    ps_attrs get_env() const noexcept { return attrs; }

    template<class Self, class Env>
        requires requires(const Env& env) { env.query(Key{}); }
    static constexpr sigs<ex::set_value_t()> get_completion_signatures() noexcept { return {}; }

    template<class R>
    child<sigs<ex::set_value_t()>, send_nothing>::op<R> connect(R rcvr) const {
        return {std::move(rcvr), {}};
    }
};

// B-I2A-09 is not applicable without native policy objects (M3): no public
// bulk call exists there (Decision 6), so no tagged sender can be formed
// through public names. The policy-free replay covers the transforms'
// effects (B-I2A-10 onward), not their participation.
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<class X>
concept parallel_transform = requires(X&& x) {
    PD::transform_sender(ex::set_value, std::forward<X>(x), E0{});
    PD{}.transform_sender(ex::set_value, std::forward<X>(x), E0{});
} && noexcept(PD::transform_sender(ex::set_value, std::declval<X>(), E0{}))
  && noexcept(PD{}.transform_sender(ex::set_value, std::declval<X>(), E0{}));

template<class X, class Env>
concept parallel_transform_in = requires(X&& x) {
    PD::transform_sender(ex::set_value, std::forward<X>(x), Env{});
};

TEST(Stage2HeldoutI2A, B_I2A_09_ParticipationAndNoexceptOfTheTwoTransforms) {
    rig r;
    auto c = ex::bulk_chunked(ex::schedule(r.ps), ex::seq, 3, ThrowCopyF{});
    auto u = ex::bulk_unchunked(ex::schedule(r.ps), ex::seq, 3, ThrowCopyF{});
    using C = decltype(c);
    using U = decltype(u);
    // Lvalue and rvalue, static and member form (K-PS1), all noexcept, also
    // where the copy of the callable may throw (K-PS4).
    static_assert(!std::is_nothrow_copy_constructible_v<C>);
    static_assert(parallel_transform<C&> && parallel_transform<C>);
    static_assert(parallel_transform<U&> && parallel_transform<U>);
    static_assert(parallel_transform<const C&> && parallel_transform<const U&>);
    // K-PS3: the rejections for bulk_t, then and the start tag are the
    // configure probes TRANSFORM_BULK, TRANSFORM_THEN and TRANSFORM_START.

    // K-PS5: participation does not depend on sender_in.
    auto check = [&](auto bulk, int calls) {
        auto b = bulk(key_child{{r.ps}}, ex::seq, 3, quiet_work{&r.log});
        using B = decltype(b);
        static_assert(parallel_transform_in<B, E0>);
        static_assert(!ex::sender_in<B, E0>);
        static_assert(!connectable<B, recorder<E0>>);
        static_assert(ex::sender_in<B, EnvOk>);
        static_assert(connectable<B, recorder<EnvOk>>);
        r.log.clear();
        outcome out{&r.log};
        auto op = ex::connect(std::move(b), recorder<EnvOk>{&out});
        ex::start(op);
        EXPECT_EQ(out.completions, 1);
        EXPECT_EQ(out.channel, term::value);
        EXPECT_EQ(r.log.count_prefix("f"), calls);
        EXPECT_EQ(r.bulk_virtuals(), 1);
    };
    check(ex::bulk_chunked, 1);
    check(ex::bulk_unchunked, 3);
}
#endif

TEST(Stage2HeldoutI2A, B_I2A_10_SentinelForAValuePathWithoutABackendAndForwardingOtherwise) {
    // M3: not applicable through public names; the policy-free arm is an
    // extra replay of the same rows (the manifest does not mark it PF).
    each_final_arm([](algo, bool, auto maker) {
        rig r;
        using value_only = sigs<ex::set_value_t()>;
        using NoSchV = child<value_only, send_nothing, value_domain_attrs>;
        using OtherSchV = child<value_only, send_nothing, other_scheduler_attrs>;
        using NoSchE = child<sigs<ex::set_error_t(int)>, send_error<int>, tagless_domain_attrs>;
        using NoSchS = child<sigs<ex::set_stopped_t()>, send_stopped, tagless_domain_attrs>;
        using PsE = child<sigs<ex::set_value_t(), ex::set_error_t(int)>, send_error<int>>;
        using PsS = child<sigs<ex::set_value_t(), ex::set_stopped_t()>, send_stopped>;

        // PS-1v. The connect rejection is the configure probe pair NOSCH and
        // OTHERSCH, each paired with a schedule(ps) child.
        using NoSchBulk = decltype(maker(NoSchV{}, 3, any_work{nullptr}));
        using OtherSchBulk = decltype(maker(OtherSchV{}, 3, any_work{nullptr}));
        using RootBulk = decltype(maker(ex::schedule(r.ps), 3, any_work{nullptr}));
        static_assert(!ex::sender_in<NoSchBulk, E0>);
        static_assert(!ex::sender_in<OtherSchBulk, E0>);
        static_assert(ex::sender_in<RootBulk, E0>);
        static_assert(!connectable<NoSchBulk, recorder<>>);
        static_assert(!connectable<OtherSchBulk, recorder<>>);
        static_assert(connectable<RootBulk, recorder<>>);

        auto run = [&](auto sender, const char* expected, term channel) {
            r.log.clear();
            outcome out{&r.log};
            auto op = ex::connect(std::move(sender), recorder<>{&out});
            ex::start(op);
            // No SPI call and no callable call: only the receiver's record.
            EXPECT_EQ(r.log.texts(), (strings{expected}));
            EXPECT_EQ(out.channel, channel);
            if (channel == term::error) {
                EXPECT_EQ(out.number, 7);
            }
        };
        // PS-1n: connectable without a backend, with exactly the child's signatures.
        auto e = maker(NoSchE{{}, {7}}, 3, any_work{&r.log});
        auto s = maker(NoSchS{{}, {}}, 3, any_work{&r.log});
        static_assert(has_signatures<decltype(e), E0, ex::set_error_t(int)>);
        static_assert(has_signatures<decltype(s), E0, ex::set_stopped_t()>);
        run(std::move(e), "R:error(int&&)", term::error);
        run(std::move(s), "R:stopped()", term::stopped);
        // PS-2: forwarded unchanged.
        run(maker(PsE{{r.ps}, {7}}, 3, any_work{&r.log}), "R:error(int&&)", term::error);
        run(maker(PsS{{r.ps}, {}}, 3, any_work{&r.log}), "R:stopped()", term::stopped);
    });
}

TEST(Stage2HeldoutI2A, B_I2A_11_ShapeMatrixSpiCountExecuteRangesAndUserCalls) {
    each_arm([](algo kind, bool many, auto maker) {
        for (int shape : {0, -3, 1, 5}) {
            SCOPED_TRACE(shape);
            rig r;
            outcome out{&r.log};
            auto op = ex::connect(maker(ex::schedule(r.ps), shape, index_log{&r.log}), recorder<>{&out});
            ex::start(op);
            EXPECT_EQ(r.log.texts(), join({schedule_events(), matrix(kind, many, shape, typed_labels("int")),
                                           {"R:value()"}}));
            EXPECT_EQ(r.bulk_virtuals(), 1);
            for (const auto& item : r.log.entries()) {
                if (item.text.compare(0, 2, "V:") == 0) {
                    EXPECT_EQ(item.object, r.rb.get());
                }
                EXPECT_EQ(item.agent, std::this_thread::get_id());
            }
        }
    });
}

// The index recorders of the manifest ("Arm"), for Shape = unsigned char.
struct arm_uc {
    journal* log;
    const void** end_address = nullptr;
    void operator()(int&& b, unsigned char& e) const {
        if (end_address) *end_address = &e;
        log->add("LIT(" + n2(static_cast<std::size_t>(b)) + "," + n2(e) + ")");
    }
    void operator()(std::size_t& b, std::size_t& e) const { log->add("SPI(" + n2(b) + "," + n2(e) + ")"); }
    void operator()(unsigned char&& b, unsigned char&& e) const { log->add("SER(" + n2(b) + "," + n2(e) + ")"); }
    void operator()(std::size_t& i) const { log->add("SPI(" + n2(i) + ")"); }
    void operator()(unsigned char& i) const { log->add("LOOP(" + n2(i) + ")"); }
    void operator()(unsigned char&& i) const { log->add("SER(" + n2(i) + ")"); }
};

// The category control, for Shape = std::size_t.
struct arm_sz {
    journal* log;
    void operator()(std::size_t& b, std::size_t& e) const { log->add("LL(" + n2(b) + "," + n2(e) + ")"); }
    void operator()(std::size_t&& b, std::size_t&& e) const { log->add("RR(" + n2(b) + "," + n2(e) + ")"); }
    void operator()(int&& b, std::size_t& e) const {
        log->add("LIT(" + n2(static_cast<std::size_t>(b)) + "," + n2(e) + ")");
    }
    void operator()(std::size_t& i) const { log->add("L(" + n2(i) + ")"); }
    void operator()(std::size_t&& i) const { log->add("R(" + n2(i) + ")"); }
};

struct rvalue_index_only {
    int* calls;
    void operator()(std::size_t&&) const { ++*calls; }
};

TEST(Stage2HeldoutI2A, B_I2A_12_IndexTypeAndCategoryInEachParallelArm) {
    const labels uc{
        [](std::size_t b, std::size_t e) { return "SPI(" + n2(b) + "," + n2(e) + ")"; },
        [](std::size_t n) { return "LIT(0," + n2(n) + ")"; },
        [](std::size_t i) { return "SPI(" + n2(i) + ")"; },
        [](std::size_t i) { return "LOOP(" + n2(i) + ")"; },
        [](std::size_t i) { return "SER(" + n2(i) + ")"; },
    };
    const labels sz{
        [](std::size_t b, std::size_t e) { return "LL(" + n2(b) + "," + n2(e) + ")"; },
        [](std::size_t n) { return "LIT(0," + n2(n) + ")"; },
        [](std::size_t i) { return "L(" + n2(i) + ")"; },
        [](std::size_t i) { return "L(" + n2(i) + ")"; },
        [](std::size_t i) { return "R(" + n2(i) + ")"; },
    };
    each_arm([&](algo kind, bool many, auto maker) {
        {
            rig r;
            outcome out{&r.log};
            // The caller's shape variable stays alive and is not what the
            // one-item chunked arm names (T4 J-T4-2).
            unsigned char shape = 5;
            const void* end_address = nullptr;
            auto op = ex::connect(maker(ex::schedule(r.ps), shape, arm_uc{&r.log, &end_address}),
                                  recorder<>{&out});
            ex::start(op);
            EXPECT_EQ(r.log.texts(), join({schedule_events(), matrix(kind, many, 5, uc), {"R:value()"}}));
            if (kind == algo::chunked && !many) {
                EXPECT_NE(end_address, nullptr);
                EXPECT_NE(end_address, static_cast<const void*>(&shape));
            }
        }
        {
            rig r;
            outcome out{&r.log};
            auto op = ex::connect(maker(ex::schedule(r.ps), std::size_t{5}, arm_sz{&r.log}), recorder<>{&out});
            ex::start(op);
            EXPECT_EQ(r.log.texts(), join({schedule_events(), matrix(kind, many, 5, sz), {"R:value()"}}));
        }
    });
    // The paired positive of the must-fail probe RVALUE_INDEX: the same
    // callable under the serial default compiles and runs.
    int calls = 0;
    journal log;
    outcome out{&log};
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    auto serial = ex::bulk_unchunked(ex::just(), ex::par, std::size_t{3}, rvalue_index_only{&calls});
#else
    auto serial = pf_route::make<algo::unchunked, false>(ex::just(), std::size_t{3}, rvalue_index_only{&calls});
#endif
    auto op = ex::connect(std::move(serial), recorder<>{&out});
    ex::start(op);
    EXPECT_EQ(calls, 3);
    EXPECT_EQ(out.completions, 1);
}

// B-I2A-13 runs in M1 only. On flagged libc++ (M2) no closure can bind a
// native policy (B-D1-07), so only the direct form exists there, which is the
// public route of B-I2A-11. Without policy objects (M3) it is not applicable.
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS && FORGE_TEST_EXPECT_POLICY_COPYABLE
template<algo Kind, bool Many, int Form, class Root, class Fn>
auto pipe_form(Root root, int shape, Fn fn) {
    const auto& policy = public_route<false>::policy<Many>();
    if constexpr (Form == 0) {
        return cpo<Kind>()(std::move(root), policy, shape, fn);
    } else if constexpr (Form == 4) {
        return std::move(root) | cpo<Kind>()(policy, shape, fn);
    } else {
        auto closure = cpo<Kind>()(policy, shape, fn);
        if constexpr (Form == 1) return std::move(root) | closure;
        else if constexpr (Form == 2) return std::move(root) | std::as_const(closure);
        else return std::move(root) | std::move(std::as_const(closure));
    }
}

template<algo Kind, bool Many>
void pipes_agree() {
    SCOPED_TRACE(testing::Message() << algo_name(Kind) << " many=" << Many);
    for (int shape : {5, -3}) {
        SCOPED_TRACE(shape);
        std::vector<strings> journals;
        auto run = [&](auto sender) {
            rig r;
            outcome out{&r.log};
            auto fresh = [&] {
                // Rebuild on this rig: every form uses its own backend.
                return sender(ex::schedule(r.ps), shape, index_log{&r.log});
            };
            auto op = ex::connect(fresh(), recorder<>{&out});
            ex::start(op);
            EXPECT_EQ(out.completions, 1);
            journals.push_back(r.log.texts());
        };
        using root = decltype(ex::schedule(std::declval<ex::parallel_scheduler&>()));
        using direct = decltype(pipe_form<Kind, Many, 0>(std::declval<root>(), 0, index_log{}));
        static_assert(std::same_as<direct, decltype(pipe_form<Kind, Many, 1>(std::declval<root>(), 0, index_log{}))>);
        static_assert(std::same_as<direct, decltype(pipe_form<Kind, Many, 2>(std::declval<root>(), 0, index_log{}))>);
        static_assert(std::same_as<direct, decltype(pipe_form<Kind, Many, 3>(std::declval<root>(), 0, index_log{}))>);
        static_assert(std::same_as<direct, decltype(pipe_form<Kind, Many, 4>(std::declval<root>(), 0, index_log{}))>);
        run([](auto r, int s, auto f) { return pipe_form<Kind, Many, 0>(std::move(r), s, f); });
        run([](auto r, int s, auto f) { return pipe_form<Kind, Many, 1>(std::move(r), s, f); });
        run([](auto r, int s, auto f) { return pipe_form<Kind, Many, 2>(std::move(r), s, f); });
        run([](auto r, int s, auto f) { return pipe_form<Kind, Many, 3>(std::move(r), s, f); });
        run([](auto r, int s, auto f) { return pipe_form<Kind, Many, 4>(std::move(r), s, f); });
        ASSERT_EQ(journals.size(), 5u);
        EXPECT_EQ(journals[0], join({schedule_events(), matrix(Kind, Many, shape, typed_labels("int")),
                                     {"R:value()"}}));
        for (std::size_t i = 1; i != journals.size(); ++i) EXPECT_EQ(journals[i], journals[0]) << "form " << i;
    }
}

TEST(Stage2HeldoutI2A, B_I2A_13_DirectFormAndEverySupportedPipeAgree) {
    pipes_agree<algo::chunked, true>();
    pipes_agree<algo::chunked, false>();
    pipes_agree<algo::unchunked, true>();
    pipes_agree<algo::unchunked, false>();
    pipes_agree<algo::lowered, true>();
    pipes_agree<algo::lowered, false>();
}
#endif

struct send_fresh_dat {
    template<class R>
    void operator()(R& r) const noexcept { ex::set_value(std::move(r), Dat{}); }
};

// The wide-shape rows. Every bulk call with the wide shape is in this
// template, so that it is instantiated only where the shape type is integral.
#if defined(__SIZEOF_INT128__)
template<class Wide>
void shape_above_max() {
    each_arm([](algo kind, bool many, auto maker) {
        const Wide wide = static_cast<Wide>(std::numeric_limits<std::size_t>::max()) + 1;
        using DatChild = child<sigs<ex::set_value_t(Dat)>, send_fresh_dat>;
        using ErrChild = child<sigs<ex::set_value_t(Dat), ex::set_error_t(long)>, send_error<long>>;
        using StopChild = child<sigs<ex::set_value_t(Dat), ex::set_stopped_t()>, send_stopped>;
        if (many) {
            for (int armed : {-1, -2}) {
                // A value-carrying submission: range error before any capture.
                rig r;
                Dat::reset();
                Dat::armed_id = armed;
                outcome out{&r.log};
                auto op = ex::connect(maker(DatChild{{r.ps}, {}}, wide, index_log{&r.log}), recorder<>{&out});
                ex::start(op);
                EXPECT_EQ(r.log.texts(), (strings{"R:error(exception_ptr&&)"}));
                EXPECT_EQ(what_of(out.error).compare(0, 12, "range_error:"), 0) << what_of(out.error);
                EXPECT_EQ(Dat::n.copy + Dat::n.move, 0);
                Dat::reset();
            }
            {
                rig r;
                Dat::reset();
                outcome out{&r.log};
                auto op = ex::connect(maker(DatChild{{r.ps}, {}}, Wide{5}, index_log{&r.log}), recorder<>{&out});
                ex::start(op);
                EXPECT_EQ(r.log.texts(), join({matrix(kind, true, 5, typed_labels("u128")), {"R:value(Dat&&)"}}));
            }
            {
                // A child error or stopped is forwarded: no range error.
                rig r;
                outcome out{&r.log};
                auto op = ex::connect(maker(ErrChild{{r.ps}, {9L}}, wide, index_log{&r.log}), recorder<>{&out});
                ex::start(op);
                EXPECT_EQ(r.log.texts(), (strings{"R:error(long&&)"}));
                EXPECT_EQ(out.number, 9);
                r.log.clear();
                outcome stopped{&r.log};
                auto op2 = ex::connect(maker(StopChild{{r.ps}, {}}, wide, index_log{&r.log}), recorder<>{&stopped});
                ex::start(op2);
                EXPECT_EQ(r.log.texts(), (strings{"R:stopped()"}));
            }
        } else {
            // A one-item arm submits 1: no range error, and the callable's
            // own exception is delivered.
            rig r;
            Dat::reset();
            outcome out{&r.log};
            auto op = ex::connect(maker(DatChild{{r.ps}, {}}, wide, index_log{&r.log, true}), recorder<>{&out});
            ex::start(op);
            const std::string call = kind == algo::chunked ? "f(0:int&&,MAX+1:u128&)"
                : kind == algo::unchunked ? "f(0:u128&)" : "f(0:u128&&)";
            EXPECT_EQ(r.log.texts(), (strings{
                kind == algo::unchunked ? "V:unchunked:1" : "V:chunked:1", "E+0-1", call, "E-0-1", "T:value",
                "R:error(exception_ptr&&)"}));
            EXPECT_EQ(what_of(out.error), "out_of_range:z");
        }
    });
}

// In the strict dialects libstdc++ does not treat unsigned __int128 as an
// integral type: the bulk calls would be ill-formed, so the rows are not
// instantiated and the challenge is the prescribed visible skip.
template<class Wide>
void shape_above_max_or_skip() {
    if constexpr (std::integral<Wide>) {
        shape_above_max<Wide>();
    } else {
        GTEST_SKIP() << "unsigned __int128 is not an integral type in this language mode";
    }
}
TEST(Stage2HeldoutI2A, B_I2A_14_ShapeAboveMax) { shape_above_max_or_skip<u128>(); }
#else
TEST(Stage2HeldoutI2A, B_I2A_14_ShapeAboveMax) { GTEST_SKIP() << "no 128-bit integer type on this target"; }
#endif

// The child of B-E2-23 on the parallel path: it owns four datums, sends them
// in four categories, and destroys and poisons them when the call returns.
struct dchild_record {
    const void* child_addresses[4]{};
    counts trk_at_return{};
    counts nc_at_return{};
};

struct DChild {
    using sender_concept = ex::sender_tag;
    ps_attrs attrs;
    journal* log;
    dchild_record* record;

    ps_attrs get_env() const noexcept { return attrs; }

    template<class Self, class Env>
    static constexpr sigs<ex::set_value_t(Trk&, const Trk&, Trk, const TrkNC&&)>
    get_completion_signatures() noexcept { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        journal* log;
        dchild_record* record;
        alignas(Trk) unsigned char a_bytes[sizeof(Trk)];
        alignas(Trk) unsigned char b_bytes[sizeof(Trk)];
        alignas(Trk) unsigned char c_bytes[sizeof(Trk)];
        alignas(TrkNC) unsigned char d_bytes[sizeof(TrkNC)];

        void start() & noexcept {
            auto* a = ::new (static_cast<void*>(a_bytes)) Trk{1};
            const auto* b = ::new (static_cast<void*>(b_bytes)) const Trk{2};
            auto* c = ::new (static_cast<void*>(c_bytes)) Trk{3};
            const auto* d = ::new (static_cast<void*>(d_bytes)) const TrkNC{4};
            auto* out = log;
            auto* seen = record;
            seen->child_addresses[0] = a;
            seen->child_addresses[1] = b;
            seen->child_addresses[2] = c;
            seen->child_addresses[3] = d;
            Trk::n = {};
            TrkNC::n = {};
            ex::set_value(std::move(rcvr), *a, *b, std::move(*c), std::move(*d));
            // Every test parks the backend, so this operation is still alive.
            seen->trk_at_return = Trk::n;
            seen->nc_at_return = TrkNC::n;
            a->~Trk();
            b->~Trk();
            c->~Trk();
            d->~TrkNC();
            std::memset(a_bytes, 0xdd, sizeof a_bytes);
            std::memset(b_bytes, 0xdd, sizeof b_bytes);
            std::memset(c_bytes, 0xdd, sizeof c_bytes);
            std::memset(d_bytes, 0xdd, sizeof d_bytes);
            out->add("child-returned");
        }
    };

    template<class R>
    op<R> connect(R rcvr) const { return {std::move(rcvr), log, record, {}, {}, {}, {}}; }
};

struct datum_calls {
    std::mutex mutex;
    std::vector<std::array<const void*, 4>> addresses;
    std::vector<int> a_payload_on_entry;
    bool exact_types = true;
};

// The generic, mutating callable of B-E2-23.
struct datum_work {
    datum_calls* calls;
    template<class A, class B, class C, class D>
    void operator()(std::size_t, A& a, B& b, C& c, D& d) const {
        std::lock_guard lock(calls->mutex);
        if (!(std::same_as<A, Trk> && std::same_as<B, Trk> && std::same_as<C, Trk> && std::same_as<D, TrkNC>))
            calls->exact_types = false;
        calls->addresses.push_back({&a, &b, &c, &d});
        calls->a_payload_on_entry.push_back(a.payload);
        a.payload += 10;
    }
};

// Sends int or Trk& by a run-time switch.
struct send_alternative {
    bool send_int;
    Trk* referent;
    template<class R>
    void operator()(R& r) const noexcept {
        if (send_int) ex::set_value(std::move(r), 7);
        else ex::set_value(std::move(r), *referent);
    }
};

struct alternative_work {
    journal* log;
    void operator()(std::size_t, int& v) const { log->add("f(int&)=" + std::to_string(v)); }
    void operator()(std::size_t, Trk& v) const { log->add("f(Trk&)=" + std::to_string(v.payload)); }
};

template<class Maker>
void owned_datums(Maker maker) {
    rig r;
    r.rb->park_bulk = true;
    agent a;
    agent b;
    dchild_record record;
    datum_calls calls;
    outcome out{&r.log};
    auto sender = maker(DChild{{r.ps}, &r.log, &record}, 2, datum_work{&calls});
    static_assert(has_signatures<decltype(sender), E0, ex::set_value_t(Trk, Trk, Trk, TrkNC),
                                 ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>);
    auto op = ex::connect(std::move(sender), recorder<>{&out});
    ex::start(op);
    ASSERT_EQ(r.log.texts(), (strings{"V:unchunked:2", "child-returned"}));
    // One copy, one copy, one move, one copy, made at the child's completion.
    EXPECT_EQ(record.trk_at_return.copy, 2);
    EXPECT_EQ(record.trk_at_return.move, 1);
    EXPECT_EQ(record.trk_at_return.const_rvalue, 0);
    EXPECT_EQ(record.nc_at_return.copy, 1);
    EXPECT_EQ(record.nc_at_return.move, 0);
    a.run([&] { r.rb->run(0, 1); });
    b.run([&] { r.rb->run(1, 2); });
    // No further construction of the four before the terminal.
    EXPECT_EQ(Trk::n.copy + Trk::n.move + Trk::n.const_rvalue, 3);
    EXPECT_EQ(TrkNC::n.copy + TrkNC::n.move, 1);
    a.run([&] { r.rb->finish(term::value); });

    ASSERT_EQ(calls.addresses.size(), 2u);
    EXPECT_TRUE(calls.exact_types);
    EXPECT_EQ(calls.addresses[0], calls.addresses[1]);
    for (std::size_t i = 0; i != 4; ++i) {
        for (const void* own : record.child_addresses) EXPECT_NE(calls.addresses[0][i], own);
    }
    EXPECT_EQ(calls.a_payload_on_entry, (std::vector<int>{1, 11}));
    EXPECT_EQ(r.log.texts().back(), "R:value(Trk&&,Trk&&,Trk&&,TrkNC&&)");
    EXPECT_EQ(out.completions, 1);
    EXPECT_EQ(out.agent, a.id());
    EXPECT_EQ(out.payloads, (std::vector<int>{21, 2, 3, 4}));
    ASSERT_EQ(out.addresses.size(), 4u);
    for (std::size_t i = 0; i != 4; ++i) EXPECT_EQ(out.addresses[i], calls.addresses[0][i]);
    EXPECT_EQ(Trk::n.copy + Trk::n.move + Trk::n.const_rvalue, 3);
    EXPECT_EQ(TrkNC::n.copy + TrkNC::n.move, 1);

    // The two alternatives of DChild2.
    using DChild2 = child<sigs<ex::set_value_t(int), ex::set_value_t(Trk&)>, send_alternative>;
    for (bool send_int : {true, false}) {
        rig r2;
        Trk referent{8};
        outcome seen{&r2.log};
        auto alt = maker(DChild2{{r2.ps}, {send_int, &referent}}, 2, alternative_work{&r2.log});
        static_assert(has_signatures<decltype(alt), E0, ex::set_value_t(int), ex::set_value_t(Trk),
                                     ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>);
        auto op2 = ex::connect(std::move(alt), recorder<>{&seen});
        ex::start(op2);
        const std::string call = send_int ? "f(int&)=7" : "f(Trk&)=8";
        EXPECT_EQ(r2.log.texts(), (strings{"V:unchunked:2", "E+0-1", call, "E-0-1", "E+1-2", call, "E-1-2",
                                           "T:value", send_int ? "R:value(int&&)" : "R:value(Trk&&)"}));
    }
}

TEST(Stage2HeldoutI2A, B_I2A_15_OwnedDecayConstructedDatums) {
    each_route_arm<algo::unchunked, true>([](auto maker) { owned_datums(maker); });
}

// T6 D-2: datum storage is part of the operation. A backend, a callable and
// a receiver that never allocate make every global allocation between start
// and the terminal the frontend's own.
struct Plain {
    int words[6];
};

struct silent_backend final : spi::parallel_scheduler_backend {
    void schedule(spi::receiver_proxy& r, std::span<std::byte>) noexcept override { r.set_value(); }
    void schedule_bulk_chunked(std::size_t n, spi::bulk_item_receiver_proxy& r,
                               std::span<std::byte>) noexcept override {
        if (n) r.execute(0, n);
        r.set_value();
    }
    void schedule_bulk_unchunked(std::size_t n, spi::bulk_item_receiver_proxy& r,
                                 std::span<std::byte>) noexcept override {
        for (std::size_t i = 0; i != n; ++i) r.execute(i, i + 1);
        r.set_value();
    }
};

struct plain_seen {
    int completions = 0;
    int first_word = 0;
};

struct plain_receiver {
    using receiver_concept = ex::receiver_tag;
    plain_seen* seen;
    void set_value(Plain&& value) && noexcept {
        ++seen->completions;
        seen->first_word = value.words[0];
    }
    void set_error(std::exception_ptr&&) && noexcept { seen->completions += 100; }
    void set_stopped() && noexcept { seen->completions += 1000; }
};

struct plain_work {
    template<class I>
    void operator()(I&&, Plain& datum) const noexcept { ++datum.words[0]; }
    template<class B, class E>
    void operator()(B&&, E&&, Plain& datum) const noexcept { ++datum.words[0]; }
};

TEST(Stage2HeldoutI2A, B_I2A_15_DatumStorageMakesNoAllocation) {
#if defined(FORGE_Q2_I2A_SANITIZED)
    GTEST_SKIP() << "the sanitizer runtime owns the global allocation functions";
#else
    // Control: the probe counts an allocation that escapes the window.
    std::shared_ptr<int> escaped;
    EXPECT_GE(allocation_probe::measure([&] { escaped = std::make_shared<int>(7); }), 1u);
    each_arm([](algo kind, bool, auto maker) {
        auto ps = rig::take(std::make_shared<silent_backend>());
        Plain source{{40, 0, 0, 0, 0, 0}};
        plain_seen seen;
        using PlainChild = child<sigs<ex::set_value_t(Plain&)>, send_lvalue<Plain>>;
        auto op = ex::connect(maker(PlainChild{{ps}, {&source}}, 2, plain_work{}), plain_receiver{&seen});
        // No googletest call is made while the measurement window is open.
        const auto allocations = allocation_probe::measure([&] { ex::start(op); });
        EXPECT_EQ(allocations, 0u);
        EXPECT_EQ(seen.completions, 1);
        // The owned copy was mutated, the child's object was not.
        EXPECT_EQ(source.words[0], 40);
        EXPECT_EQ(seen.first_word, kind == algo::chunked ? 41 : 42);
    });
#endif
}

struct make_trk {
    Trk operator()() const { return Trk{5}; }
};
// The manifest writes "return x;". Since C++23 that operand is an xvalue and
// cannot bind to Trk&, so the fixture spells the lvalue out.
struct as_lvalue {
    Trk& operator()(Trk&& x) const noexcept { return static_cast<Trk&>(x); }
};
struct refer_to {
    Trk* referent;
    Trk& operator()() const noexcept { return *referent; }
};

// A callback-local lvalue: it is gone when the completion call returns.
struct send_local_trk {
    template<class R>
    void operator()(R& r) const noexcept {
        Trk local{5};
        ex::set_value(std::move(r), local);
    }
};

struct trk_seen {
    const void* address = nullptr;
    int payload = -1;
    int calls = 0;
};

struct trk_work {
    trk_seen* seen;
    int add;
    void operator()(std::size_t, Trk& v) const {
        ++seen->calls;
        seen->address = &v;
        seen->payload = v.payload;
        v.payload += add;
    }
};

template<class Maker, class MakeChild>
void temporary_chain(Maker maker, MakeChild make_child) {
    rig r;
    r.rb->park_bulk = true;
    trk_seen seen;
    outcome out{&r.log};
    auto sender = maker(make_child(r.ps), 1, trk_work{&seen, 0});
    static_assert(connectable<decltype(sender), recorder<>>, "an eligible temporary chain must connect");
    static_assert(has_signatures<decltype(sender), E0, ex::set_value_t(Trk),
                                 ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>);
    auto op = ex::connect(std::move(sender), recorder<>{&out});
    lifeline::reset();
    ex::start(op);
    // The whole child completion call has returned, and nothing has run.
    ASSERT_TRUE(r.rb->job) << "the eligible chain must park a bulk submission";
    ASSERT_EQ(r.rb->job->which, vcall::unchunked);
    ASSERT_EQ(r.rb->job->count, 1u);
    EXPECT_EQ(r.bulk_virtuals(), 1);
    EXPECT_EQ(out.completions, 0);
    EXPECT_EQ(seen.calls, 0);
    const auto events = lifeline::snapshot();
    std::vector<life_event> copies;
    for (const auto& e : events) {
        if (e.kind == 'c' || e.kind == 'k') copies.push_back(e);
    }
    ASSERT_EQ(copies.size(), 1u) << "exactly one copy construction before the child's completion returned";
    bool source_destroyed = false;
    for (const auto& e : events) {
        if (e.kind == 'd' && e.address == copies[0].source) source_destroyed = true;
    }
    EXPECT_TRUE(source_destroyed) << "the temporary must be gone before the backend runs anything";
    r.rb->run(0, 1);
    EXPECT_EQ(seen.calls, 1);
    EXPECT_EQ(seen.address, copies[0].address);
    EXPECT_EQ(seen.payload, 5);
    r.rb->finish(term::value);
    // Nothing more may be submitted or invoked while the terminal runs.
    EXPECT_FALSE(r.rb->job) << "no second bulk submission during completion";
    EXPECT_EQ(r.bulk_virtuals(), 1);
    EXPECT_EQ(seen.calls, 1);
    ASSERT_EQ(out.completions, 1);
    EXPECT_EQ(out.channel, term::value);
    EXPECT_EQ(r.log.texts().back(), "R:value(Trk&&)");
    EXPECT_EQ(out.payloads, (std::vector<int>{5}));
}

template<class Maker, class MakeChild>
void persistent_referent(Maker maker, MakeChild make_child) {
    rig r;
    Trk ext{5};
    trk_seen seen;
    outcome out{&r.log};
    auto sender = maker(make_child(r.ps, &ext), 1, trk_work{&seen, 10});
    static_assert(connectable<decltype(sender), recorder<>>, "an eligible persistent chain must connect");
    auto op = ex::connect(std::move(sender), recorder<>{&out});
    ex::start(op);
    EXPECT_EQ(r.bulk_virtuals(), 1);
    EXPECT_GE(r.log.find("V:unchunked:1"), 0);
    EXPECT_EQ(seen.calls, 1);
    EXPECT_NE(seen.address, static_cast<const void*>(&ext));
    EXPECT_EQ(ext.payload, 5);
    ASSERT_EQ(out.completions, 1);
    EXPECT_EQ(out.channel, term::value);
    EXPECT_EQ(r.log.texts().back(), "R:value(Trk&&)");
    EXPECT_EQ(out.payloads, (std::vector<int>{15}));
}

struct then_temporary {
    auto operator()(const ex::parallel_scheduler& ps) const {
        return ex::schedule(ps) | ex::then(make_trk{}) | ex::then(as_lvalue{});
    }
};
struct then_referent {
    auto operator()(const ex::parallel_scheduler& ps, Trk* ext) const {
        return ex::schedule(ps) | ex::then(refer_to{ext});
    }
};
struct child_temporary {
    auto operator()(const ex::parallel_scheduler& ps) const {
        return child<sigs<ex::set_value_t(Trk&)>, send_local_trk>{{ps}, {}};
    }
};
struct child_referent {
    auto operator()(const ex::parallel_scheduler& ps, Trk* ext) const {
        return child<sigs<ex::set_value_t(Trk&)>, send_lvalue<Trk>>{{ps}, {ext}};
    }
};

// The reviewer's counterexample: the same adaptors over a neutral root. Its
// bulk sender has signatures, but it is lowered serially.
struct just_temporary {
    auto operator()(const ex::parallel_scheduler&) const {
        return ex::just() | ex::then(make_trk{}) | ex::then(as_lvalue{});
    }
};

template<class S>
concept names_parallel_scheduler = std::same_as<std::decay_t<S>, ex::parallel_scheduler>;

// I2a U5 permits substitution only when the child chain lacks routing
// attributes. Query the child in the recorder's context. E0 is env<>, which
// answers no query, so it also stands for its forwarded view in the scheduler
// query the bulk transform makes.
template<class S>
concept has_parallel_routing_attrs = requires(const S& child, const E0& env) {
    { ex::get_completion_domain<ex::set_value_t>(ex::get_env(child), env) } -> std::same_as<PD>;
    { ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(child), env) } -> names_parallel_scheduler;
};

template<class MakeChild, class... Args>
using child_chain_t = std::invoke_result_t<MakeChild&, const ex::parallel_scheduler&, Args...>;

// Which form of each control is selected next to the PsChild substitution.
struct chain_forms {
    bool temporary_then;
    bool referent_then;
};

template<class Maker>
chain_forms no_identity(Maker maker) {
    // Controls for the eligibility decision on every route. Naming the
    // domain alone is not enough, and a neutral root must not be eligible.
    using domain_only = child<sigs<ex::set_value_t(Trk&)>, send_local_trk, value_domain_attrs>;
    static_assert(!has_parallel_routing_attrs<domain_only>);
    static_assert(!has_parallel_routing_attrs<child_chain_t<just_temporary>>);
    static_assert(has_parallel_routing_attrs<child_chain_t<child_temporary>>);
    static_assert(has_parallel_routing_attrs<child_chain_t<child_referent, Trk*>>);

    constexpr chain_forms selected{has_parallel_routing_attrs<child_chain_t<then_temporary>>,
                                   has_parallel_routing_attrs<child_chain_t<then_referent, Trk*>>};
    // The manifest's substitution (I2a U5, inside the D3b pause): a PsChild
    // sending a callback-local lvalue, respectively a reference to an
    // external object. It runs alone when the then-rooted chain is ineligible
    // and next to that chain when it is eligible.
    {
        SCOPED_TRACE("PsChild substitution");
        temporary_chain(maker, child_temporary{});
        persistent_referent(maker, child_referent{});
    }
    if constexpr (selected.temporary_then) {
        SCOPED_TRACE("then-rooted temporary chain");
        temporary_chain(maker, then_temporary{});
    }
    if constexpr (selected.referent_then) {
        SCOPED_TRACE("then-rooted persistent referent");
        persistent_referent(maker, then_referent{});
    }
    return selected;
}

TEST(Stage2HeldoutI2A, B_I2A_16_NoIdentityWithTheChildsValues) {
    // Visible in the test log and in the XML properties: the selected form
    // for each control on each route (I2a U5).
    each_route([&](auto route) {
        using route_t = decltype(route);
        const auto selected = no_identity(arm_maker<route_t, algo::unchunked, true>{});
        const char* temporary = selected.temporary_then ? "then chain and PsChild substitution"
                                                        : "PsChild substitution only";
        const char* referent = selected.referent_then ? "then chain and PsChild substitution"
                                                      : "PsChild substitution only";
        std::printf("[ B-I2A-16 ] %s: temporary chain: %s; persistent referent: %s\n", route_t::name,
                    temporary, referent);
        const std::string key = std::string("B_I2A_16_") + (std::strcmp(route_t::name, pf_route::name) == 0
            ? "replay" : std::strstr(route_t::name, "unseq") ? "public_unseq" : "public");
        testing::Test::RecordProperty(key + "_temporary", temporary);
        testing::Test::RecordProperty(key + "_referent", referent);
    });
}

struct send_two_dats {
    template<class R>
    void operator()(R& r) const noexcept { ex::set_value(std::move(r), Dat{1}, Dat{2}); }
};
struct send_fresh_mo {
    template<class R>
    void operator()(R& r) const noexcept { ex::set_value(std::move(r), MO{3}); }
};

TEST(Stage2HeldoutI2A, B_I2A_17_UndecayableDatumAndThrowingCapture) {
    each_arm([](algo, bool, auto maker) {
        rig r;
        using RefChild = child<sigs<ex::set_value_t(MO&)>, send_lvalue<MO>>;
        using ValChild = child<sigs<ex::set_value_t(MO)>, send_fresh_mo>;
        // D-6. The connect rejection is the configure probe pair DATUM.
        static_assert(!ex::sender_in<decltype(maker(RefChild{{r.ps}, {nullptr}}, 3, quiet_work{nullptr})), E0>);
        {
            outcome out{&r.log};
            auto op = ex::connect(maker(ValChild{{r.ps}, {}}, 3, quiet_work{&r.log}), recorder<>{&out});
            ex::start(op);
            EXPECT_EQ(r.log.texts().back(), "R:value(MO&&)");
            EXPECT_EQ(out.payloads, (std::vector<int>{3}));
        }
        // D-7: a datum's move throws while the datums are captured. The
        // order of the two captures is unspecified, so each datum is armed in
        // turn: in exactly one of the two runs the other datum was captured,
        // successfully, before the throw. That run is the cleanup case.
        using TwoDats = child<sigs<ex::set_value_t(Dat, Dat)>, send_two_dats>;
        int made_before_throw[2] = {-1, -1};
        for (int thrower : {1, 2}) {
            SCOPED_TRACE(testing::Message() << "datum " << thrower << " throws");
            r.log.clear();
            Dat::reset();
            Dat::armed_id = thrower;
            outcome out{&r.log};
            auto op = ex::connect(maker(TwoDats{{r.ps}, {}}, 3, quiet_work{&r.log}), recorder<>{&out});
            ex::start(op);
            // No SPI call and no callable call.
            EXPECT_EQ(r.log.texts(), (strings{"R:error(exception_ptr&&)"}));
            // The one exception thrown by the capture, of its own type: an
            // unlisted payload is forwarded unchanged (J-T6-7).
            EXPECT_EQ(Dat::thrown, 1);
            EXPECT_EQ(what_of(out.error), "cap_error#1:cap");
            EXPECT_EQ(out.agent, std::this_thread::get_id());
            // Every owned datum was destroyed before the completion was entered.
            EXPECT_EQ(out.owned_dat_live_at_entry, 0);
            made_before_throw[thrower - 1] = out.owned_dat_made_at_entry;
            Dat::reset();
        }
        // Either capture order is accepted, but the cleanup case must exist:
        // one run constructed no owned datum before its throw, and the other
        // constructed exactly one, which was gone at the receiver's entry
        // (the zero live count checked above).
        const bool first_to_last = made_before_throw[0] == 0 && made_before_throw[1] == 1;
        const bool last_to_first = made_before_throw[0] == 1 && made_before_throw[1] == 0;
        EXPECT_TRUE(first_to_last || last_to_first)
            << "owned constructions before the throw: " << made_before_throw[0] << " (datum 1 throws), "
            << made_before_throw[1] << " (datum 2 throws)";
    });
}

template<class Maker>
void bulk_signatures(Maker maker) {
    using root = decltype(ex::schedule(std::declval<ex::parallel_scheduler&>()));
    using RefChild = child<sigs<ex::set_value_t(int&)>, send_lvalue<int>>;
    using ErrChild = child<sigs<ex::set_value_t(int), ex::set_error_t(long)>, send_copy<int>>;
    using NoSchE = child<sigs<ex::set_error_t(int)>, send_error<int>, tagless_domain_attrs>;
    using eptr = ex::set_error_t(std::exception_ptr);
    using stop = ex::set_stopped_t();
    using S1 = decltype(maker(std::declval<root>(), 3, quiet_work{nullptr}));
    using S2 = decltype(maker(std::declval<RefChild>(), 3, quiet_work{nullptr}));
    using S3 = decltype(maker(std::declval<ErrChild>(), 3, quiet_work{nullptr}));
    using S4 = decltype(maker(std::declval<NoSchE>(), 3, quiet_work{nullptr}));
    static_assert(has_signatures<S1, Eu, ex::set_value_t(), eptr, stop>);
    static_assert(has_signatures<S1, Est, ex::set_value_t(), eptr, stop>);
    static_assert(has_signatures<S2, Eu, ex::set_value_t(int), eptr, stop>);
    static_assert(has_signatures<S2, Est, ex::set_value_t(int), eptr, stop>);
    static_assert(has_signatures<S3, Eu, ex::set_value_t(int), ex::set_error_t(long), eptr, stop>);
    static_assert(has_signatures<S3, Est, ex::set_value_t(int), ex::set_error_t(long), eptr, stop>);
    static_assert(has_signatures<S4, Eu, ex::set_error_t(int)>);
    static_assert(has_signatures<S4, Est, ex::set_error_t(int)>);
}

TEST(Stage2HeldoutI2A, B_I2A_18_SignaturesInBothTokenEnvironments) {
    // The receivers lacking set_stopped() or set_error(exception_ptr) are the
    // configure probe pairs NO_STOPPED and NO_ERROR.
    int instantiated = 0;
    each_arm([&](algo, bool, auto maker) {
        bulk_signatures(maker);
        ++instantiated;
    });
    EXPECT_GE(instantiated, 6);
}

// Logs the index and throws at one index when armed.
struct throw_at {
    journal* log;
    std::size_t at;
    bool armed;
    const char* what = "k";
    template<class I>
    void operator()(I&& i) const {
        log->add("f(" + num(i) + ")");
        if (armed && static_cast<std::size_t>(i) == at) throw std::out_of_range(what);
    }
};

TEST(Stage2HeldoutI2A, B_I2A_19_WhichTerminalWinsAfterTheChildsSuccess) {
    const auto e = std::make_exception_ptr(std::logic_error("b"));
    struct row {
        const char* id;
        bool throws;
        term finish;
        const char* received;
        const char* what;
    };
    const row rows[] = {
        {"F-8", false, term::value, "R:value()", ""},
        {"F-9", false, term::error, "R:error(exception_ptr&&)", "logic_error:b"},
        {"F-10", false, term::stopped, "R:stopped()", ""},
        {"F-11", true, term::value, "R:error(exception_ptr&&)", "out_of_range:k"},
        {"F-12", true, term::stopped, "R:error(exception_ptr&&)", "out_of_range:k"},
        {"F-13", true, term::error, "R:error(exception_ptr&&)", "logic_error:b"},
    };
    each_route_arm<algo::unchunked, true>([&](auto maker) {
        for (const auto& row : rows) {
            for (bool subset : {false, true}) {
                // The subset variant runs [0,1) only, where f does not
                // throw and the finish is not value.
                if (subset && (row.throws || row.finish == term::value)) continue;
                SCOPED_TRACE(testing::Message() << row.id << (subset ? " subset" : ""));
                rig r;
                r.rb->park_bulk = true;
                outcome out{&r.log};
                auto op = ex::connect(maker(ex::schedule(r.ps), 3, throw_at{&r.log, 1, row.throws}),
                                      recorder<>{&out});
                ex::start(op);
                ASSERT_EQ(r.log.texts(), join({schedule_events(), {"V:unchunked:3"}}));
                strings executed;
                for (std::size_t i = 0; i != (subset ? 1u : 3u); ++i) {
                    r.rb->run(i, i + 1);
                    executed.insert(executed.end(), {"E+" + n2(i) + "-" + n2(i + 1), "f(" + n2(i) + ")",
                                                     "E-" + n2(i) + "-" + n2(i + 1)});
                }
                EXPECT_EQ(out.completions, 0);
                r.rb->finish(row.finish, e);
                const char* terminal = row.finish == term::value ? "T:value"
                    : row.finish == term::error ? "T:error" : "T:stopped";
                EXPECT_EQ(r.log.texts(), join({schedule_events(), {"V:unchunked:3"}, executed,
                                               {terminal, row.received}}));
                EXPECT_EQ(out.completions, 1);
                if (*row.what) {
                    EXPECT_EQ(what_of(out.error), row.what);
                }
                if (std::string(row.id) == "F-9") {
                    EXPECT_TRUE(out.error == e);
                }
            }
        }
    });
}

struct chunk_throw {
    journal* log;
    template<class B, class E>
    void operator()(B&& b, E&& e) const {
        log->add("f(" + num(b) + "," + num(e) + ")");
        if (b == 0) throw std::out_of_range("k");
    }
};

struct barrier_throw {
    journal* log;
    std::barrier<>* gate;
    template<class I>
    void operator()(I&& i) const {
        const auto index = static_cast<std::size_t>(i);
        gate->arrive_and_wait();
        log->add("f(" + n2(index) + ")");
        throw std::logic_error(index == 0 ? "X0" : "X1");
    }
};

TEST(Stage2HeldoutI2A, B_I2A_20_WhereAThrowCutsAnIndexLoop) {
    const auto e = std::make_exception_ptr(std::logic_error("b"));
    each_route([&](auto route) {
        // 1. F-15, one-item unchunked: the loop stops at the throwing index.
        with_arm<algo::unchunked, false>(route, [&](auto maker) {
            rig r;
            r.rb->park_bulk = true;
            outcome out{&r.log};
            auto op = ex::connect(maker(ex::schedule(r.ps), 5, throw_at{&r.log, 2, true}), recorder<>{&out});
            ex::start(op);
            r.rb->run(0, 1);
            r.rb->finish(term::value);
            EXPECT_EQ(r.log.texts(), join({schedule_events(),
                {"V:unchunked:1", "E+0-1", "f(0)", "f(1)", "f(2)", "E-0-1"}, error_tail("T:value")}));
            EXPECT_EQ(what_of(out.error), "out_of_range:k");
        });
        // 2. F-15/F-17, lowered: the throw cuts only its own interval.
        with_arm<algo::lowered, true>(route, [&](auto maker) {
            for (term finish : {term::value, term::stopped, term::error}) {
                SCOPED_TRACE(static_cast<int>(finish));
                rig r;
                r.rb->park_bulk = true;
                outcome out{&r.log};
                auto op = ex::connect(maker(ex::schedule(r.ps), 5, throw_at{&r.log, 0, true}), recorder<>{&out});
                ex::start(op);
                r.rb->run(2, 5);
                r.rb->run(0, 2);
                r.rb->finish(finish, e);
                const char* terminal = finish == term::value ? "T:value"
                    : finish == term::error ? "T:error" : "T:stopped";
                EXPECT_EQ(r.log.texts(), join({schedule_events(),
                    {"V:chunked:5", "E+2-5", "f(2)", "f(3)", "f(4)", "E-2-5", "E+0-2", "f(0)", "E-0-2"},
                    error_tail(terminal)}));
                EXPECT_EQ(what_of(out.error), finish == term::error ? "logic_error:b" : "out_of_range:k");
            }
        });
        // 3. F-16, direct chunked.
        with_arm<algo::chunked, true>(route, [&](auto maker) {
            rig r;
            r.rb->park_bulk = true;
            outcome out{&r.log};
            auto op = ex::connect(maker(ex::schedule(r.ps), 5, chunk_throw{&r.log}), recorder<>{&out});
            ex::start(op);
            r.rb->run(2, 5);
            r.rb->run(0, 2);
            r.rb->finish(term::value);
            EXPECT_EQ(r.log.texts(), join({schedule_events(),
                {"V:chunked:5", "E+2-5", "f(2,5)", "E-2-5", "E+0-2", "f(0,2)", "E-0-2"}, error_tail("T:value")}));
            EXPECT_EQ(what_of(out.error), "out_of_range:k");
        });
        // 4. F-14, two agents: one of two concurrent exceptions is kept.
        with_arm<algo::unchunked, true>(route, [&](auto maker) {
            rig r;
            r.rb->park_bulk = true;
            agent a;
            agent b;
            std::barrier<> gate(2);
            outcome out{&r.log};
            auto op = ex::connect(maker(ex::schedule(r.ps), 2, barrier_throw{&r.log, &gate}), recorder<>{&out});
            ex::start(op);
            auto first = a.post([&] { r.rb->run(0, 1); });
            auto second = b.post([&] { r.rb->run(1, 2); });
            first.get();
            second.get();
            EXPECT_EQ(out.completions, 0);
            r.rb->finish(term::value);
            EXPECT_EQ(out.completions, 1);
            const auto kept = what_of(out.error);
            EXPECT_TRUE(kept == "logic_error:X0" || kept == "logic_error:X1") << kept;
            const auto texts = r.log.texts();
            EXPECT_EQ(texts.back(), "R:error(exception_ptr&&)");
            EXPECT_EQ(r.log.count_prefix("E-"), 2);
            // Both execute calls returned before the backend's terminal and
            // before the one downstream completion.
            ASSERT_EQ(texts.size(), 11u);
            EXPECT_EQ(texts[9], "T:value");
            EXPECT_LT(r.log.find("E-0-1"), 9);
            EXPECT_LT(r.log.find("E-1-2"), 9);
            EXPECT_EQ(r.log.count_prefix("R:"), 1);
            EXPECT_EQ(r.log.count_prefix("f("), 2);
        });
    });
}

std::vector<std::pair<std::size_t, std::size_t>> intervals(algo kind, bool many, std::size_t n) {
    if (!many) return {{0, 1}};
    if (kind == algo::unchunked) {
        std::vector<std::pair<std::size_t, std::size_t>> out;
        for (std::size_t i = 0; i != n; ++i) out.emplace_back(i, i + 1);
        return out;
    }
    if (n > 2) return {{0, 2}, {2, n}};
    return {{0, n}};
}

TEST(Stage2HeldoutI2A, B_I2A_06_BulkProxyAnswersTheStopTokenQuery) {
    // The reads of B-I2A-06 on a bulk proxy: before and after a stop request
    // made while the bulk virtual is parked.
    each_final_arm([](algo, bool, auto maker) {
        rig r;
        r.rb->park_bulk = true;
        std::inplace_stop_source source;
        std::optional<std::inplace_stop_token> first;
        bool first_requested = true;
        std::optional<int> wrong{1};
        r.rb->inside = [&](const parked& job) {
            if (!job.bulk) return;
            first = job.receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
            first_requested = first && first->stop_requested();
            wrong = job.receiver->try_query<int>(std::get_stop_token);
        };
        outcome out{&r.log};
        auto op = ex::connect(maker(ex::schedule(r.ps), 3, quiet_work{&r.log}),
                              recorder<Est>{&out, Est{source.get_token()}});
        ex::start(op);
        ASSERT_TRUE(r.rb->job);
        ASSERT_NE(r.rb->job->bulk, nullptr);
        source.request_stop();
        const auto second = r.rb->job->receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);
        EXPECT_FALSE(first_requested);
        EXPECT_TRUE(second->stop_requested());
        EXPECT_TRUE(*first == source.get_token());
        EXPECT_TRUE(*second == source.get_token());
        EXPECT_FALSE(wrong);
        EXPECT_EQ(out.completions, 0);
        r.rb->finish(term::stopped);
        EXPECT_EQ(out.completions, 1);
        EXPECT_EQ(out.channel, term::stopped);
        EXPECT_EQ(r.log.count_prefix("f"), 0);
    });
}

TEST(Stage2HeldoutI2A, B_I2A_21_PreRequestedStopDoesNotPreventTheSubmission) {
    each_final_arm([](algo kind, bool many, auto maker) {
        for (bool cancel : {true, false}) {
            SCOPED_TRACE(cancel ? "finish(stopped)" : "finish(value)");
            rig r;
            r.rb->park_bulk = true;
            std::inplace_stop_source source;
            source.request_stop();
            std::optional<std::inplace_stop_token> read;
            r.rb->inside = [&](const parked& job) {
                read = job.receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
            };
            using IntChild = child<sigs<ex::set_value_t(int)>, send_copy<int>>;
            outcome out{&r.log};
            auto op = ex::connect(maker(IntChild{{r.ps}, {1}}, 3, quiet_work{&r.log}),
                                  recorder<Est>{&out, Est{source.get_token()}});
            ex::start(op);
            const std::string virtual_call =
                std::string(kind == algo::chunked ? "V:chunked:" : "V:unchunked:") + (many ? "3" : "1");
            ASSERT_EQ(r.log.texts(), (strings{virtual_call}));
            ASSERT_TRUE(read);
            EXPECT_TRUE(read->stop_requested());
            if (cancel) {
                r.rb->finish(term::stopped);
                EXPECT_EQ(r.log.texts(), (strings{virtual_call, "T:stopped", "R:stopped()"}));
            } else {
                for (auto [b, e] : intervals(kind, many, 3)) r.rb->run(b, e);
                r.rb->finish(term::value);
                EXPECT_EQ(r.log.texts().back(), "R:value(int&&)");
                EXPECT_EQ(out.number, 1);
                EXPECT_EQ(r.log.count_prefix("f"), kind == algo::chunked ? (many ? 2 : 1) : 3);
            }
            EXPECT_EQ(out.completions, 1);
        }
    });
}

// A two-phase gate: the callable reports its entry and waits for release.
struct hold {
    std::latch entered{1};
    std::latch release{1};
};

struct vector_work {
    journal* log;
    std::barrier<>* together = nullptr;
    hold* held = nullptr;
    template<class B, class E>
    void operator()(B&& b, E&& e, std::vector<int>& v) const {
        log->add("f(" + num(b) + "," + num(e) + ")");
        if (together) together->arrive_and_wait();
        if (held) {
            held->entered.count_down();
            held->release.wait();
        }
        for (auto i = static_cast<std::size_t>(b); i != static_cast<std::size_t>(e); ++i) ++v[i];
    }
};

void expect_exits_before_completion(const journal& log) {
    const auto texts = log.texts();
    long completion = -1;
    for (std::size_t i = 0; i != texts.size(); ++i) {
        if (texts[i].compare(0, 2, "R:") == 0) completion = static_cast<long>(i);
    }
    ASSERT_NE(completion, -1);
    for (std::size_t i = 0; i != texts.size(); ++i) {
        if (texts[i].compare(0, 2, "E-") == 0 || texts[i].compare(0, 2, "E+") == 0) {
            EXPECT_LT(static_cast<long>(i), completion);
        }
    }
    EXPECT_EQ(log.count_prefix("R:"), 1);
    EXPECT_EQ(log.count_prefix("E+"), log.count_prefix("E-"));
}

TEST(Stage2HeldoutI2A, B_I2A_22_TwoDisjointIntervalsOnTwoAgents) {
    const auto e = std::make_exception_ptr(std::logic_error("b"));
    each_route_arm<algo::chunked, true>([&](auto maker) {
        using VecChild = child<sigs<ex::set_value_t(std::vector<int>)>, send_copy<std::vector<int>>>;
        const std::vector<int> zeros(5, 0);
        {
            // 1. Success: the two intervals overlap in time.
            rig r;
            r.rb->park_bulk = true;
            agent a;
            agent b;
            std::barrier<> together(2);
            outcome out{&r.log};
            auto op = ex::connect(maker(VecChild{{r.ps}, {zeros}}, 5, vector_work{&r.log, &together}),
                                  recorder<>{&out});
            ex::start(op);
            auto second = b.post([&] { r.rb->run(2, 5); });
            auto first = a.post([&] { r.rb->run(0, 2); });
            first.get();
            second.get();
            a.run([&] { r.rb->finish(term::value); });
            EXPECT_EQ(r.log.texts().back(), "R:value(vector&&)");
            EXPECT_EQ(out.vector, (std::vector<int>{1, 1, 1, 1, 1}));
            EXPECT_EQ(out.agent, a.id());
            EXPECT_EQ(r.log.count_prefix("f("), 2);
            expect_exits_before_completion(r.log);
        }
        {
            // 2. Held: the terminal waits for the exit of the held call.
            rig r;
            r.rb->park_bulk = true;
            agent a;
            agent b;
            hold held;
            outcome out{&r.log};
            auto op = ex::connect(maker(VecChild{{r.ps}, {zeros}}, 5, vector_work{&r.log, nullptr, &held}),
                                  recorder<>{&out});
            ex::start(op);
            auto first = a.post([&] { r.rb->run(0, 2); });
            held.entered.wait();
            EXPECT_EQ(out.completions, 0);
            held.release.count_down();
            first.get();
            EXPECT_NE(r.log.find("E-0-2"), -1);
            b.run([&] { r.rb->finish(term::error, e); });
            EXPECT_EQ(r.log.texts(), (strings{"V:chunked:5", "E+0-2", "f(0,2)", "E-0-2", "T:error",
                                               "R:error(exception_ptr&&)"}));
            EXPECT_EQ(what_of(out.error), "logic_error:b");
            expect_exits_before_completion(r.log);
        }
        {
            // 3. Cancelled after one interval.
            rig r;
            r.rb->park_bulk = true;
            agent b;
            outcome out{&r.log};
            auto op = ex::connect(maker(VecChild{{r.ps}, {zeros}}, 5, vector_work{&r.log}), recorder<>{&out});
            ex::start(op);
            b.run([&] { r.rb->run(2, 5); });
            b.run([&] { r.rb->finish(term::stopped); });
            EXPECT_EQ(r.log.texts(), (strings{"V:chunked:5", "E+2-5", "f(2,5)", "E-2-5", "T:stopped",
                                               "R:stopped()"}));
            expect_exits_before_completion(r.log);
        }
    });
}

// Moves the value out, then destroys its operation, then logs.
struct trk_dropper {
    using receiver_concept = ex::receiver_tag;
    outcome* out;
    void* storage;
    dispose destroy;

    void set_value(Trk&& v) && noexcept {
        auto* seen = out;
        Trk moved{std::move(v)};
        destroy(storage);
        seen->payloads.push_back(moved.payload);
        ++seen->completions;
        seen->channel = term::value;
        seen->log->add("R:value(Trk&&)");
    }
    void set_error(std::exception_ptr&& error) && noexcept {
        auto* seen = out;
        auto kept = std::move(error);
        destroy(storage);
        seen->error = std::move(kept);
        ++seen->completions;
        seen->channel = term::error;
        seen->log->add("R:error(exception_ptr&&)");
    }
    void set_stopped() && noexcept {
        auto* seen = out;
        destroy(storage);
        ++seen->completions;
        seen->channel = term::stopped;
        seen->log->add("R:stopped()");
    }
};

struct add_one {
    bool throw_at_one;
    template<class I>
    void operator()(I&& i, Trk& v) const {
        ++v.payload;
        if (throw_at_one && static_cast<std::size_t>(i) == 1) throw std::out_of_range("k");
    }
};

struct send_fresh_trk {
    template<class R>
    void operator()(R& r) const noexcept { ex::set_value(std::move(r), Trk{5}); }
};

enum class drop_run { value, callable_failure, backend_error, stopped };

template<class Maker>
void destroy_in_completion(Maker maker, drop_run which) {
    SCOPED_TRACE(static_cast<int>(which));
    const auto e = std::make_exception_ptr(std::logic_error("b"));
    journal log;
    agent a;
    auto pp = std::make_shared<Pair>(&log);
    RB* first = &pp->first;
    first->park_bulk = true;
    std::optional<ex::parallel_scheduler> ps{rig::take(std::shared_ptr<RB>(pp, first))};

    using TrkChild = child<sigs<ex::set_value_t(Trk)>, send_fresh_trk>;
    auto make = [&] { return maker(TrkChild{{*ps}, {}}, 2, add_one{which == drop_run::callable_failure}); };
    using op_t = ex::connect_result_t<decltype(make()), trk_dropper>;
    std::optional<op_t> op;
    outcome out{&log};
    trk_dropper rcvr{&out, &op, +[](void* p) noexcept { static_cast<std::optional<op_t>*>(p)->reset(); }};
    op.emplace(elide{[&] { return ex::connect(make(), rcvr); }});
    ex::start(*op);
    ps.reset();
    pp.reset();
    EXPECT_EQ(log.find("~Pair"), -1);

    const char* terminal = "T:value";
    const char* received = "R:value(Trk&&)";
    a.run([&log, first, which, e, &terminal, &received] {
        auto job = first->take();
        if (which == drop_run::value || which == drop_run::callable_failure) {
            run_interval(log, job, 0, 1);
            run_interval(log, job, 1, 2);
            if (which == drop_run::callable_failure) received = "R:error(exception_ptr&&)";
            run_terminal(log, job, term::value);
        } else if (which == drop_run::backend_error) {
            run_interval(log, job, 0, 1);
            terminal = "T:error";
            received = "R:error(exception_ptr&&)";
            run_terminal(log, job, term::error, e);
        } else {
            terminal = "T:stopped";
            received = "R:stopped()";
            run_terminal(log, job, term::stopped);
        }
    });
    EXPECT_FALSE(op.has_value());
    EXPECT_EQ(out.completions, 1);
    expect_release_inside_terminal(log, terminal, received);
    if (which == drop_run::value) {
        EXPECT_EQ(out.payloads, (std::vector<int>{7}));
    }
    if (which == drop_run::callable_failure) {
        EXPECT_EQ(what_of(out.error), "out_of_range:k");
    }
    if (which == drop_run::backend_error) {
        EXPECT_EQ(what_of(out.error), "logic_error:b");
    }
}

TEST(Stage2HeldoutI2A, B_I2A_23_ReceiverDestroysTheOperationAndDropsTheBackendInItsCompletion) {
    each_route_arm<algo::unchunked, true>([](auto maker) {
        destroy_in_completion(maker, drop_run::value);
        destroy_in_completion(maker, drop_run::callable_failure);
        destroy_in_completion(maker, drop_run::backend_error);
        destroy_in_completion(maker, drop_run::stopped);
    });
}

TEST(Stage2HeldoutI2A, B_I2A_24_SpanOfABulkVirtualIsWritableUntilTheTerminal) {
    each_final_arm([](algo kind, bool many, auto maker) {
        rig r;
        r.rb->park_bulk = true;
        agent a;
        outcome out{&r.log};
        auto op = ex::connect(maker(ex::schedule(r.ps), 2, quiet_work{&r.log}), recorder<>{&out});
        ex::start(op);
        ASSERT_TRUE(r.rb->job);
        bool intact = false;
        a.run([&] {
            const auto bytes = r.rb->job->bytes;
            for (auto& byte : bytes) byte = std::byte{0xa5};
            for (auto [b, e] : intervals(kind, many, 2)) r.rb->run(b, e);
            intact = std::all_of(bytes.begin(), bytes.end(), [](std::byte v) { return v == std::byte{0xa5}; });
            r.rb->finish(term::value);
        });
        EXPECT_TRUE(intact);
        EXPECT_EQ(r.log.texts().back(), "R:value()");
        EXPECT_EQ(out.completions, 1);
        EXPECT_EQ(r.log.count_prefix("f"), kind == algo::chunked ? 1 : 2);
    });
}

struct connect_throws {
    using sender_concept = ex::sender_tag;
    ps_attrs attrs;
    ps_attrs get_env() const noexcept { return attrs; }
    template<class Self, class Env>
    static constexpr sigs<ex::set_value_t()> get_completion_signatures() noexcept { return {}; }
    template<class R>
    child<sigs<ex::set_value_t()>, send_nothing>::op<R> connect(R) const { throw int{52}; }
};

TEST(Stage2HeldoutI2A, B_I2A_25_FailuresBeforeStartAndAZeroCount) {
    const auto e = std::make_exception_ptr(std::logic_error("b"));
    each_arm([&](algo kind, bool many, auto maker) {
        if (many) {
            // F-1a/F-1d: the copy made for an lvalue connect throws.
            rig r;
            outcome out{&r.log};
            auto sender = maker(ex::schedule(r.ps), 3, ThrowCopyF{});
            ThrowCopyF::armed = 51;
            int caught = 0;
            try {
                auto op = ex::connect(sender, recorder<>{&out});
                ADD_FAILURE() << "connect returned";
            } catch (int value) {
                caught = value;
            }
            ThrowCopyF::armed = 0;
            EXPECT_EQ(caught, 51);
            EXPECT_EQ(out.completions, 0);
            EXPECT_TRUE(r.log.texts().empty());
        }
        if (many) {
            // F-1b: the child's connect throws.
            rig r;
            outcome out{&r.log};
            int caught = 0;
            try {
                auto op = ex::connect(maker(connect_throws{{r.ps}}, 3, quiet_work{&r.log}), recorder<>{&out});
                ADD_FAILURE() << "connect returned";
            } catch (int value) {
                caught = value;
            }
            EXPECT_EQ(caught, 52);
            EXPECT_EQ(out.completions, 0);
            EXPECT_TRUE(r.log.texts().empty());
        }
        if (many) {
            // A zero count still reaches the backend, which decides the channel.
            for (term finish : {term::error, term::stopped, term::value}) {
                SCOPED_TRACE(static_cast<int>(finish));
                rig r;
                r.rb->park_bulk = true;
                outcome out{&r.log};
                auto op = ex::connect(maker(ex::schedule(r.ps), 0, any_work{&r.log}), recorder<>{&out});
                ex::start(op);
                const std::string virtual_call = kind == algo::unchunked ? "V:unchunked:0" : "V:chunked:0";
                ASSERT_EQ(r.log.texts(), join({schedule_events(), {virtual_call}}));
                r.rb->finish(finish, e);
                const char* terminal = finish == term::value ? "T:value"
                    : finish == term::error ? "T:error" : "T:stopped";
                const char* received = finish == term::value ? "R:value()"
                    : finish == term::error ? "R:error(exception_ptr&&)" : "R:stopped()";
                EXPECT_EQ(r.log.texts(), join({schedule_events(), {virtual_call, terminal, received}}));
                if (finish == term::error) {
                    EXPECT_TRUE(out.error == e);
                    EXPECT_EQ(what_of(out.error), "logic_error:b");
                }
            }
        }
    });
}

} // namespace
} // namespace q2i

namespace {
int provider_calls_before_null_getter = 0;
}

int main(int argc, char** argv) {
    // B-I2A-03: the child process of check_null.cmake. Its provider returns an
    // empty pointer; the terminate handler writes the marker and exits with 42.
    if (argc == 2 && std::strcmp(argv[1], "--q2-null-provider") == 0) {
        std::set_terminate(+[] {
            std::printf("Q2-NULL-TERMINATE provider_calls=%d\n",
                        q2i::provider_calls() - provider_calls_before_null_getter);
            std::fflush(stdout);
            std::_Exit(42);
        });
        q2i::return_null_from_provider();
        provider_calls_before_null_getter = q2i::provider_calls();
        (void)q2i::ex::get_parallel_scheduler();
        std::printf("Q2-NULL-RETURNED\n");
        std::fflush(stdout);
        return 43;
    }
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
