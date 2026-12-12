#include "fixture.hpp"
#include "terminal_only_token.hpp"

// Sanitizer runtimes own global allocation replacements.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define FORGE_TEST_I2A_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define FORGE_TEST_I2A_SANITIZED 1
#endif
#endif
#if !defined(FORGE_TEST_I2A_SANITIZED)
#include "global_allocation_probe.hpp"
#endif

#include <gtest/gtest.h>

#include <barrier>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <vector>

namespace i2a {
struct replay_many {};
}

// A policy-free replay of the frontend's SPI arms, not evidence of public
// policy participation. This marker is never passed to a public bulk CPO.
template<>
inline constexpr bool
    std::execution::__forge_scheduler_bulk::__parallel_bulk_policy<i2a::replay_many> = true;

namespace i2a {
namespace {

enum class algo { chunked, unchunked, lowered };

template<algo Kind>
constexpr auto bulk_cpo() {
    if constexpr (Kind == algo::chunked) return ex::bulk_chunked;
    else if constexpr (Kind == algo::unchunked) return ex::bulk_unchunked;
    else return ex::bulk;
}

template<algo Kind, bool Pipe, class S, class Policy, class Shape, class Fn>
auto public_bulk(S&& child, const Policy& policy, Shape shape, Fn fn) {
    if constexpr (Pipe) return std::forward<S>(child) | bulk_cpo<Kind>()(policy, shape, fn);
    else return bulk_cpo<Kind>()(std::forward<S>(child), policy, shape, fn);
}

template<algo Kind, bool Many>
struct replay {
    template<class S, class Shape, class Fn>
    auto operator()(S&& child, Shape shape, Fn fn) const {
        using tag = decltype(bulk_cpo<Kind>());
        using policy = std::conditional_t<Many, replay_many, ex::__forge_bulk::__serial_policy>;
        return ex::__forge_bulk::__make_bulk<tag>(
            std::forward<S>(child), policy{}, shape, std::move(fn));
    }
};

enum class index_form {
    unset, unexpected, spi_lvalues, literal_int_and_shape_lvalue, size_lvalue, shape_lvalue, shape_rvalue
};

struct work_call {
    unsigned hits = 0;
    std::size_t end = 0;
    index_form form = index_form::unset;
    bool operator==(const work_call&) const = default;
};

struct work_log {
    static constexpr std::size_t max_shape = 5;
    // The last slot records any unexpected out-of-range index.
    std::array<work_call, max_shape + 1> entries{};

    // Each permitted invocation owns a distinct slot. The callable does not
    // allocate, synchronize or call the test framework under unseq/par_unseq.
    void record(std::size_t begin, std::size_t end, index_form form) noexcept {
        auto& entry = entries[begin < max_shape ? begin : max_shape];
        ++entry.hits;
        entry.end = end;
        entry.form = form;
    }
};

template<class Shape>
struct chunk_work {
    work_log* log;
    template<class Begin, class End>
    void operator()(Begin&& begin, End&& end) const noexcept {
        auto form = index_form::unexpected;
        if constexpr (std::same_as<Begin&&, int&&> && std::same_as<End&&, Shape&>)
            form = index_form::literal_int_and_shape_lvalue;
        else if constexpr (std::same_as<Begin&&, std::size_t&> && std::same_as<End&&, std::size_t&>)
            form = index_form::spi_lvalues;
        log->record(static_cast<std::size_t>(begin), static_cast<std::size_t>(end), form);
    }
};

template<class Shape>
struct index_work {
    work_log* log;
    template<class Index>
    void operator()(Index&& index) const noexcept {
        auto form = index_form::unexpected;
        if constexpr (std::same_as<Index&&, std::size_t&>) form = index_form::size_lvalue;
        else if constexpr (std::same_as<Index&&, Shape&>) form = index_form::shape_lvalue;
        else if constexpr (std::same_as<Index&&, Shape&&>) form = index_form::shape_rvalue;
        log->record(static_cast<std::size_t>(index), 0, form);
    }
};

template<algo Kind, bool Many, class Shape, class Build>
void matrix_row(Shape shape, Build build) {
    SCOPED_TRACE(shape);
    trace log;
    auto backend = make_backend(log);
    auto* identity = backend.owner.get();
    supply_once(std::move(backend.owner));
    auto scheduler = ex::get_parallel_scheduler();
    work_log work;
    using fn = std::conditional_t<Kind == algo::chunked, chunk_work<Shape>, index_work<Shape>>;
    auto sender = build(ex::schedule(scheduler), shape, fn{&work});
    ASSERT_TRUE(std::this_thread::sync_wait(std::move(sender)));
    EXPECT_EQ(log.last_backend, identity);
    EXPECT_EQ(log.submissions, 1);
    EXPECT_EQ(log.ordinary, 1);
    EXPECT_EQ(log.written, 2);
    EXPECT_EQ(log.last, Kind == algo::unchunked ? slot::unchunked : slot::chunked);
    const auto n = shape < 0 ? std::size_t{0} : static_cast<std::size_t>(shape);
    EXPECT_EQ(log.count, Many ? n : 1);
    using range = std::pair<std::size_t, std::size_t>;
    std::vector<range> spi_ranges;
    if constexpr (!Many) spi_ranges.emplace_back(0, 1);
    else if constexpr (Kind == algo::unchunked) {
        for (std::size_t i = 0; i != n; ++i) spi_ranges.emplace_back(i, i + 1);
    } else {
        if (n == 1) spi_ranges.emplace_back(0, 1);
        if (n == 5) spi_ranges = {{0, 2}, {2, 5}};
    }
    EXPECT_EQ((std::vector<range>{log.ranges.begin(), log.ranges.begin() + log.range_count}), spi_ranges);
    work_log expected;
    if constexpr (Kind == algo::chunked) {
        if constexpr (Many) {
            for (auto [begin, end] : spi_ranges) expected.record(begin, end, index_form::spi_lvalues);
        } else {
            expected.record(0, n, index_form::literal_int_and_shape_lvalue);
        }
    } else {
        // Default lowering calls the user with begin++, a prvalue in Shape
        // arithmetic, independently of the backend interval's index type.
        constexpr auto form = Kind == algo::lowered ? index_form::shape_rvalue
            : Many || std::same_as<Shape, std::size_t> ? index_form::size_lvalue : index_form::shape_lvalue;
        for (std::size_t i = 0; i != n; ++i) expected.record(i, 0, form);
    }
    EXPECT_EQ(work.entries, expected.entries);
}

TEST(ParallelSchedulerBulk, PolicyFreeSpiReplay) {
    for (short shape : {0, 1, 5, -3}) {
        matrix_row<algo::chunked, false>(shape, replay<algo::chunked, false>{});
        matrix_row<algo::unchunked, false>(shape, replay<algo::unchunked, false>{});
        matrix_row<algo::lowered, false>(shape, replay<algo::lowered, false>{});
        matrix_row<algo::chunked, true>(shape, replay<algo::chunked, true>{});
        matrix_row<algo::unchunked, true>(shape, replay<algo::unchunked, true>{});
        matrix_row<algo::lowered, true>(shape, replay<algo::lowered, true>{});
    }
    matrix_row<algo::chunked, false>(std::size_t{5}, replay<algo::chunked, false>{});
    matrix_row<algo::chunked, true>(std::size_t{5}, replay<algo::chunked, true>{});
}

TEST(ParallelSchedulerBulk, PolicyFreeSpiReplayPreservesIndexOrder) {
    using visit = std::pair<unsigned, short>;
    auto check = [](auto build, const std::vector<visit>& expected) {
        trace log;
        auto backend = make_backend(log);
        supply_once(std::move(backend.owner));
        std::vector<visit> calls;
        // Replay executes intervals serially. The exit count identifies the
        // current interval without adding ordered observations to public policies.
        auto sender = build(ex::schedule(ex::get_parallel_scheduler()), short{5}, [&](short index) {
            calls.emplace_back(log.exits.load(std::memory_order_relaxed), index);
        });
        ASSERT_TRUE(std::this_thread::sync_wait(std::move(sender)));
        EXPECT_EQ(calls, expected);
    };

    const std::vector<visit> one_item{{0, 0}, {0, 1}, {0, 2}, {0, 3}, {0, 4}};
    check(replay<algo::unchunked, false>{}, one_item);
    check(replay<algo::lowered, false>{}, one_item);
    check(replay<algo::lowered, true>{}, {{0, 0}, {0, 1}, {1, 2}, {1, 3}, {1, 4}});
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<algo Kind, bool Pipe, class Policy>
struct native_build {
    const Policy& policy;
    bool copy_product = false;

    template<class S, class Shape, class Fn>
    auto operator()(S&& child, Shape shape, Fn fn) const {
        auto product = public_bulk<Kind, Pipe>(std::forward<S>(child), policy, shape, fn);
        if (copy_product) return decltype(product)(product);
        return product;
    }
};

template<bool Many, class Policy>
void public_matrix(const Policy& policy) {
    for (short shape : {0, 1, 5, -3}) {
        matrix_row<algo::chunked, Many>(shape, native_build<algo::chunked, false, Policy>{policy});
        matrix_row<algo::unchunked, Many>(shape, native_build<algo::unchunked, false, Policy>{policy});
        matrix_row<algo::lowered, Many>(shape, native_build<algo::lowered, false, Policy>{policy});
        if constexpr (std::copy_constructible<Policy>) {
            matrix_row<algo::chunked, Many>(shape, native_build<algo::chunked, true, Policy>{policy});
            matrix_row<algo::unchunked, Many>(shape, native_build<algo::unchunked, true, Policy>{policy});
            matrix_row<algo::lowered, Many>(shape, native_build<algo::lowered, true, Policy>{policy});
        }
    }
    // A copy of each public product uses the same decomposition and SPI route.
    matrix_row<algo::chunked, Many>(short{5}, native_build<algo::chunked, false, Policy>{policy, true});
    matrix_row<algo::unchunked, Many>(short{5}, native_build<algo::unchunked, false, Policy>{policy, true});
    matrix_row<algo::lowered, Many>(short{5}, native_build<algo::lowered, false, Policy>{policy, true});
    matrix_row<algo::chunked, Many>(std::size_t{5}, native_build<algo::chunked, false, Policy>{policy});
}

TEST(ParallelSchedulerBulk, PublicPolicyDirectAndPipe) {
    public_matrix<true>(ex::par);
    public_matrix<true>(ex::par_unseq);
    public_matrix<false>(ex::seq);
#  if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    public_matrix<false>(ex::unseq);
#  endif
}
#endif

using domain = decltype(ex::get_domain(std::declval<ex::parallel_scheduler>()));
struct absent {};
template<class Sch = absent>
struct attributes {
    [[no_unique_address]] Sch scheduler;
    domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
    Sch query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept
        requires (!std::same_as<Sch, absent>) { return scheduler; }
};

template<class Sigs, class Emit, class Sch = ex::parallel_scheduler>
struct source {
    using sender_concept = ex::sender_tag;
    [[no_unique_address]] Sch scheduler;
    [[no_unique_address]] Emit emit;

    attributes<Sch> get_env() const noexcept { return {scheduler}; }

    template<class Self, class...>
    static constexpr Sigs get_completion_signatures() noexcept { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        Emit emit;
        void start() & noexcept { emit(std::move(rcvr)); }
    };

    template<class R>
    op<R> connect(R rcvr) const {
        return {std::move(rcvr), emit};
    }
};

struct send_error_ref {
    std::exception_ptr* error;
    template<class R>
    void operator()(R&& r) { ex::set_error(std::move(r), *error); }
};

struct send_stopped {
    template<class R>
    void operator()(R&& r) { ex::set_stopped(std::move(r)); }
};

struct send_value {
    template<class R>
    void operator()(R&& r) { ex::set_value(std::move(r)); }
};

struct no_work {
    template<class... Args>
    void operator()(Args&&...) const noexcept { std::terminate(); }
};

struct terminal_log {
    trace* spi;
    channel seen = channel::value;
    int hits = 0;
    int error = -1;
    unsigned exits = 0;
    int value = 0;
    std::exception_ptr* error_address = nullptr;
};

template<class Token = std::inplace_stop_token>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    terminal_log* log;
    Token token{};
    void* storage = nullptr;
    dispose destroy = nullptr;

    struct env {
        Token token;
        Token query(std::get_stop_token_t) const noexcept { return token; }
    };
    env get_env() const noexcept { return {token}; }

    void finish(channel selected) noexcept {
        log->seen = selected;
        ++log->hits;
        log->exits = log->spi->exits.load(std::memory_order_relaxed);
        if (destroy) destroy(storage);
    }

    void set_value() && noexcept { finish(channel::value); }
    void set_value(int&& value) && noexcept {
        log->value = value;
        finish(channel::value);
    }
    void set_stopped() && noexcept { finish(channel::stopped); }
    void set_error(std::exception_ptr&& error) && noexcept {
        log->error = payload_id(error);
        try {
            if (error) std::rethrow_exception(error);
        } catch (const std::range_error&) {
            log->error = 200;
        } catch (...) {}
        finish(channel::error);
    }
    void set_error(std::exception_ptr& error) && noexcept {
        log->error_address = &error;
        log->error = payload_id(error);
        finish(channel::error);
    }
};

template<class Chunk, class Unchunk>
void forward_children(Chunk chunk, Unchunk unchunk) {
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    auto sch = ex::get_parallel_scheduler();
    std::exception_ptr error = std::make_exception_ptr(payload{33});

    using error_only = ex::completion_signatures<ex::set_error_t(std::exception_ptr&)>;
    using stopped_only = ex::completion_signatures<ex::set_stopped_t()>;
    using value_stopped = ex::completion_signatures<ex::set_value_t(), ex::set_stopped_t()>;
    using value_error = ex::completion_signatures<ex::set_value_t(), ex::set_error_t(std::exception_ptr&)>;
    auto a = chunk(source<error_only, send_error_ref, absent>{{}, {&error}}, 5, no_work{});
    auto b = unchunk(source<stopped_only, send_stopped, absent>{{}, {}}, 5, no_work{});
    auto c = chunk(source<value_error, send_error_ref>{sch, {&error}}, 5, no_work{});
    auto d = unchunk(source<value_stopped, send_stopped>{sch, {}}, 5, no_work{});
    using value_only = ex::completion_signatures<ex::set_value_t()>;
    using submitted = decltype(chunk(source<value_only, send_value>{sch, {}}, 5, no_work{}));
    using three_channels = ex::completion_signatures<
        ex::set_value_t(), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
    using stoppable = receiver<>::env;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(a), ex::env<>>, error_only>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(b), ex::env<>>, stopped_only>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(a), stoppable>, error_only>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(b), stoppable>, stopped_only>);
    static_assert(std::same_as<ex::completion_signatures_of_t<submitted, ex::env<>>, three_channels>);
    static_assert(std::same_as<ex::completion_signatures_of_t<submitted, stoppable>, three_channels>);
    terminal_log seen{&log};
    start_deleting(std::move(a), receiver{&seen});
    EXPECT_EQ(seen.error_address, &error);
    EXPECT_EQ(seen.error, 33);
    EXPECT_EQ(seen.seen, channel::error);
    start_deleting(std::move(b), receiver{&seen});
    EXPECT_EQ(seen.seen, channel::stopped);
    start_deleting(std::move(c), receiver{&seen});
    EXPECT_EQ(seen.seen, channel::error);
    start_deleting(std::move(d), receiver{&seen});
    EXPECT_EQ(seen.seen, channel::stopped);
    EXPECT_EQ(seen.hits, 4);
    EXPECT_EQ(log.submissions, 0);
}

TEST(ParallelSchedulerBulk, NonValueChildrenBypassBackendAndKeepTheirChannels) {
    forward_children(replay<algo::chunked, true>{}, replay<algo::unchunked, false>{});
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    forward_children(native_build<algo::chunked, false, decltype(ex::par)>{ex::par},
        native_build<algo::unchunked, false, decltype(ex::seq)>{ex::seq});
#endif
}

template<class Build>
void stopped_only_child(Build build) {
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto scheduler = ex::get_parallel_scheduler();
    using token = scheduler_bulk_test::terminal_only_token;
    using sigs = ex::completion_signatures<ex::set_stopped_t()>;
    auto run = [&](auto child) {
        auto sender = build(std::move(child), 5, no_work{});
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), receiver<token>::env>, sigs>);
        terminal_log seen{&log};
        start_deleting(std::move(sender), receiver<token>{&seen});
        EXPECT_EQ(seen.hits, 1);
        EXPECT_EQ(seen.seen, channel::stopped);
    };
    run(source<sigs, send_stopped, absent>{{}, {}});
    run(source<sigs, send_stopped>{scheduler, {}});
    EXPECT_EQ(log.ordinary, 0);
    EXPECT_EQ(log.submissions, 0);
}

TEST(ParallelSchedulerBulk, StoppedOnlyChildDoesNotInstantiateStopTranslation) {
    stopped_only_child(replay<algo::chunked, true>{});
    stopped_only_child(replay<algo::unchunked, true>{});
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    stopped_only_child(native_build<algo::chunked, false, decltype(ex::par)>{ex::par});
    stopped_only_child(native_build<algo::unchunked, false, decltype(ex::par)>{ex::par});
#endif
}

using index_counts = std::array<unsigned, 5>;

struct count_indices {
    void operator()(std::size_t begin, std::size_t end, index_counts& counts) const noexcept {
        for (auto i = begin; i != end; ++i) ++counts[i];
    }
};

template<class Build>
void successive_submissions(Build build) {
    trace log;
    auto backend = make_backend(log);
    auto* identity = backend.owner.get();
    supply_once(std::move(backend.owner));
    const auto scheduler = ex::get_parallel_scheduler();
    auto submit = [&](std::size_t shape) {
        auto child = ex::schedule(scheduler) | ex::then([]() noexcept { return index_counts{}; });
        return std::this_thread::sync_wait(build(std::move(child), shape, count_indices{}));
    };
    const auto first = submit(5);
    ASSERT_TRUE(first);
    EXPECT_EQ(std::get<0>(*first), (index_counts{1, 1, 1, 1, 1}));
    EXPECT_EQ(log.last_backend, identity);
    EXPECT_EQ(log.submissions, 1);
    EXPECT_EQ(log.range_count, 2u);
    const auto second = submit(1);
    ASSERT_TRUE(second);
    EXPECT_EQ(std::get<0>(*second), (index_counts{1, 0, 0, 0, 0}));
    EXPECT_EQ(log.last_backend, identity);
    EXPECT_EQ(log.submissions, 2);
    EXPECT_EQ(log.range_count, 3u);
    EXPECT_EQ(log.exits.load(std::memory_order_relaxed), 3u);
}

TEST(ParallelSchedulerBulk, SuccessiveSubmissionsExecuteOnlyTheirOwnRanges) {
    successive_submissions(replay<algo::chunked, true>{});
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    successive_submissions(native_build<algo::chunked, false, decltype(ex::par)>{ex::par});
#endif
}

struct datum_events {
    int copies = 0;
    int moves = 0;
    int source_gone = 0;
    int owned_gone = 0;
};

using visits_by_index = std::array<std::atomic<unsigned>, 5>;

struct datum {
    datum_events* events;
    visits_by_index entries{};
    bool original = true;

    explicit datum(datum_events& log) noexcept : events(&log) {}
    datum(const datum& from) noexcept : events(from.events), original(false) {
        copy_entries(from);
        ++events->copies;
    }
    datum(datum&& from) noexcept : events(from.events), original(false) {
        copy_entries(from);
        ++events->moves;
    }
    ~datum() {
        if (original) ++events->source_gone;
        else ++events->owned_gone;
    }

    void copy_entries(const datum& from) noexcept {
        for (std::size_t i = 0; i != entries.size(); ++i)
            entries[i].store(from.entries[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
};

struct new_datum {
    datum_events* events;
    datum operator()() const noexcept { return datum{*events}; }
};

struct borrow_temporary {
    datum& operator()(datum&& value) const noexcept { return static_cast<datum&>(value); }
};

struct datum_ref {
    datum* value;
    template<class R>
    void operator()(R&& r) { ex::set_value(std::move(r), *value); }
};

struct datum_receiver : receiver<> {
    void set_value(datum&& value) && noexcept {
        for (const auto& n : value.entries) log->value += static_cast<int>(n.load(std::memory_order_relaxed));
        finish(channel::value);
    }
};

struct write_intervals {
    const datum* external;
    visits_by_index& visits;
    std::barrier<>* rendezvous = nullptr;
    bool throws = false;
    void operator()(std::size_t& begin, std::size_t& end, datum& value) const {
        EXPECT_FALSE(value.original);
        if (external) EXPECT_NE(&value, external);
        if (rendezvous) rendezvous->arrive_and_wait();
        for (auto i = begin; i != end; ++i) {
            value.entries[i].fetch_add(1, std::memory_order_relaxed);
            visits[i].fetch_add(1, std::memory_order_relaxed);
        }
        if (throws) throw payload{static_cast<int>(begin) + 10};
    }
};

void check_visits(const visits_by_index& visits, channel result) {
    for (std::size_t i = 0; i != visits.size(); ++i) {
        SCOPED_TRACE(i);
        const auto hits = visits[i].load(std::memory_order_relaxed);
        if (result == channel::value) EXPECT_EQ(hits, 1u);
        else EXPECT_LE(hits, 1u);
    }
}

template<class Build>
void queued_temporary(Build build) {
    trace log;
    log.queue_bulk = true;
    log.two_agents = true;
    datum_events events;
    auto backend = make_backend(log);
    auto* identity = backend.owner.get();
    supply_once(std::move(backend.owner));
    terminal_log seen{&log};
    visits_by_index visits{};
    std::barrier rendezvous{2};
    auto submit = [&] {
        auto child = ex::schedule(ex::get_parallel_scheduler())
            | ex::then(new_datum{&events}) | ex::then(borrow_temporary{});
        return build(std::move(child), 5, write_intervals{nullptr, visits, &rendezvous});
    };
    using sender_type = decltype(submit());
    using sigs = ex::completion_signatures<
        ex::set_value_t(datum), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
    static_assert(std::same_as<ex::completion_signatures_of_t<sender_type, ex::env<>>, sigs>);
    static_assert(std::same_as<ex::completion_signatures_of_t<sender_type, receiver<>::env>, sigs>);
    // Drop the sender too, so the queued operation is the only backend owner.
    using op = ex::connect_result_t<sender_type, datum_receiver>;
    op* operation = nullptr;
    datum_receiver rcvr{{&seen, {}, &operation, +[](void* storage) noexcept {
        auto& ptr = *static_cast<op**>(storage);
        delete std::exchange(ptr, nullptr);
    }}};
    operation = new op(ex::connect(submit(), rcvr));
#if !defined(FORGE_TEST_I2A_SANITIZED)
    const auto allocations = allocation_probe::measure([&] { ex::start(*operation); });
    EXPECT_EQ(allocations, 0);
#else
    ex::start(*operation);
#endif
    ASSERT_TRUE(log.pending);
    EXPECT_EQ(log.last_backend, identity);
    EXPECT_EQ(log.written, 1); // The child schedule ran, but bulk is still parked.
    EXPECT_EQ(seen.hits, 0);
    EXPECT_EQ(events.copies, 1);
    EXPECT_EQ(events.moves, 0);
    EXPECT_EQ(events.source_gone, 1);
    EXPECT_EQ(events.owned_gone, 0);
    log.release();
    EXPECT_EQ(log.written, 2);
    EXPECT_EQ(seen.hits, 1);
    EXPECT_EQ(seen.seen, channel::value);
    EXPECT_EQ(seen.exits, 2);
    EXPECT_EQ(seen.value, 5);
    EXPECT_EQ(events.owned_gone, 1);
    EXPECT_EQ(operation, nullptr);
    check_visits(visits, seen.seen);
    EXPECT_TRUE(backend.lifetime.expired());
}

template<class Build>
void queued_terminals(Build build) {
    for (auto selected : {channel::value, channel::stopped, channel::error}) {
        for (bool throws : {false, true}) {
            trace log;
            log.queue_bulk = true;
            log.two_agents = true;
            log.result = selected;
            log.error = std::make_exception_ptr(payload{47});
            datum_events events;
            datum external{events};
            auto backend = make_backend(log);
            supply_once(std::move(backend.owner));
            auto sch = ex::get_parallel_scheduler();
            using sigs = ex::completion_signatures<ex::set_value_t(datum&)>;
            std::barrier rendezvous{2};
            visits_by_index visits{};
            auto sender = build(source<sigs, datum_ref>{sch, {&external}}, 5,
                write_intervals{&external, visits, &rendezvous, throws});
            terminal_log seen{&log};
            start_deleting(std::move(sender), datum_receiver{{&seen}}, [&] {
                EXPECT_TRUE(log.pending);
                EXPECT_EQ(seen.hits, 0);
                EXPECT_EQ(events.copies, 1);
                EXPECT_EQ(events.source_gone, 0);
                log.release();
            });
            EXPECT_EQ(seen.hits, 1);
            EXPECT_EQ(seen.exits, 2);
            for (const auto& n : external.entries) EXPECT_EQ(n.load(std::memory_order_relaxed), 0u);
            EXPECT_EQ(events.owned_gone, 1);
            if (selected == channel::error) {
                EXPECT_EQ(seen.seen, channel::error);
                EXPECT_EQ(seen.error, 47);
            } else if (throws) {
                EXPECT_EQ(seen.seen, channel::error);
                EXPECT_TRUE(seen.error == 10 || seen.error == 12);
            } else {
                EXPECT_EQ(seen.seen, selected);
                if (selected == channel::value) EXPECT_EQ(seen.value, 5);
            }
            check_visits(visits, seen.seen);
        }
    }
}

TEST(ParallelSchedulerBulk, DelayedOwnedDatumsAndJoinedTerminalPrecedence) {
    queued_temporary(replay<algo::chunked, true>{});
    queued_terminals(replay<algo::chunked, true>{});
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    queued_temporary(native_build<algo::chunked, false, decltype(ex::par)>{ex::par});
    queued_terminals(native_build<algo::chunked, false, decltype(ex::par)>{ex::par});
#endif
}

struct throw_from_call {
    unsigned* calls;
    template<class... Args>
    void operator()(Args&&...) const {
        ++*calls;
        throw payload{116};
    }
};

struct capture_attempts {
    int fail_on = 1;
    int attempts = 0;
    int destroyed_copies = 0;
};

struct bad_capture {
    capture_attempts* events;
    bool copy = false;
    explicit bad_capture(capture_attempts& e) : events(&e) {}
    bad_capture(const bad_capture& from) : events(from.events), copy(true) {
        if (++events->attempts == events->fail_on) throw payload{117};
    }
    ~bad_capture() { if (copy) ++events->destroyed_copies; }
};

struct bad_capture_ref {
    bad_capture* value;
    template<class R>
    void operator()(R&& r) { ex::set_value(std::move(r), *value); }
};

struct capture_receiver : receiver<> {
    void set_value(bad_capture&&) && noexcept { std::terminate(); }
};

struct bad_capture_pair {
    bad_capture* first;
    bad_capture* second;
    template<class R>
    void operator()(R&& r) { ex::set_value(std::move(r), *first, *second); }
};

struct partial_capture_receiver : receiver<> {
    capture_attempts* events;
    void set_value(bad_capture&&, bad_capture&&) && noexcept { std::terminate(); }
    void set_error(std::exception_ptr&& error) && noexcept {
        EXPECT_EQ(events->destroyed_copies, 1);
        std::move(static_cast<receiver<>&>(*this)).set_error(std::move(error));
    }
};

TEST(ParallelSchedulerBulk, CaptureFailureAndEmptyChunkCallableFailure) {
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto sch = ex::get_parallel_scheduler();
    terminal_log seen{&log};
    capture_attempts events{2};
    bad_capture first{events}, second{events};
    using cs = ex::completion_signatures<ex::set_value_t(bad_capture&, bad_capture&)>;
    auto s = replay<algo::chunked, true>{}(source<cs, bad_capture_pair>{sch, {&first, &second}}, 5, no_work{});
    start_deleting(std::move(s), partial_capture_receiver{{&seen}, &events});
    EXPECT_EQ(events.attempts, 2);
    EXPECT_EQ(events.destroyed_copies, 1);
    EXPECT_EQ(seen.hits, 1);
    EXPECT_EQ(seen.error, 117);
    EXPECT_EQ(log.submissions, 0);

    unsigned calls = 0;
    auto f = replay<algo::chunked, false>{}(ex::schedule(sch), -1, throw_from_call{&calls});
    start_deleting(std::move(f), receiver{&seen});
    EXPECT_EQ(log.count, 1);
    EXPECT_EQ(calls, 1);
    EXPECT_EQ(seen.hits, 2);
    EXPECT_EQ(seen.error, 116);
}

struct throw_on_copy {
    bool* fail;
    explicit throw_on_copy(bool& enabled) noexcept : fail(&enabled) {}
    throw_on_copy(const throw_on_copy& from) : fail(from.fail) {
        if (*fail) throw payload{118};
    }
    throw_on_copy(throw_on_copy&&) noexcept = default;
    template<class... Args>
    void operator()(Args&&...) const noexcept { std::terminate(); }
};

struct bad_connect : source<ex::completion_signatures<ex::set_value_t()>, send_value> {
    template<class R>
    auto connect(R rcvr) const -> op<R> {
        (void)rcvr;
        throw payload{119};
    }
};

TEST(ParallelSchedulerBulk, FormationErrorsEscapeConnectBeforeStart) {
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto sch = ex::get_parallel_scheduler();
    terminal_log seen{&log};
    bool fail = false;
    auto a = replay<algo::chunked, true>{}(ex::schedule(sch), 1, throw_on_copy{fail});
    fail = true;
    try {
        (void)ex::connect(a, receiver{&seen});
        ADD_FAILURE() << "sender formation did not throw";
    } catch (const payload& error) {
        EXPECT_EQ(error.id, 118);
    }
    auto b = replay<algo::unchunked, false>{}(bad_connect{{sch, {}}}, 1, no_work{});
    try {
        (void)ex::connect(std::move(b), receiver{&seen});
        ADD_FAILURE() << "child connect did not throw";
    } catch (const payload& error) {
        EXPECT_EQ(error.id, 119);
    }
    EXPECT_EQ(log.ordinary, 0);
    EXPECT_EQ(log.submissions, 0);
    EXPECT_EQ(seen.hits, 0);
}

template<class Shape>
void wide_shape() {
    if constexpr (std::integral<Shape> &&
        std::numeric_limits<Shape>::digits > std::numeric_limits<std::size_t>::digits) {
        const Shape oversize = static_cast<Shape>((std::numeric_limits<std::size_t>::max)()) + 1;
        trace log;
        auto backend = make_backend(log);
        supply_once(std::move(backend.owner));
        const auto sch = ex::get_parallel_scheduler();
        terminal_log seen{&log};

        capture_attempts events;
        bad_capture datum{events};
        using cs = ex::completion_signatures<ex::set_value_t(bad_capture&)>;
        auto child = source<cs, bad_capture_ref>{sch, {&datum}};
        auto a = replay<algo::chunked, true>{}(child, oversize, no_work{});
        start_deleting(std::move(a), capture_receiver{{&seen}});
        auto b = replay<algo::unchunked, true>{}(child, oversize, no_work{});
        start_deleting(std::move(b), capture_receiver{{&seen}});
        EXPECT_EQ(events.attempts, 0);
        EXPECT_EQ(log.submissions, 0);
        EXPECT_EQ(seen.hits, 2);
        EXPECT_EQ(seen.error, 200);
        unsigned calls = 0;
        auto c = replay<algo::unchunked, false>{}(ex::schedule(sch), oversize, throw_from_call{&calls});
        start_deleting(std::move(c), receiver{&seen});
        EXPECT_EQ(calls, 1);
        EXPECT_EQ(log.count, 1);
        EXPECT_EQ(log.submissions, 1);
        EXPECT_EQ(seen.error, 116);

        using error_only = ex::completion_signatures<ex::set_error_t(std::exception_ptr&)>;
        std::exception_ptr error = std::make_exception_ptr(payload{123});
        auto d = replay<algo::chunked, true>{}(
            source<error_only, send_error_ref, absent>{{}, {&error}}, oversize, no_work{});
        start_deleting(std::move(d), receiver{&seen});
        EXPECT_EQ(log.submissions, 1);
        EXPECT_EQ(seen.error, 123);
        EXPECT_EQ(seen.error_address, &error);
    } else {
        GTEST_SKIP() << "No integral Shape is wider than size_t in this mode";
    }
}

TEST(ParallelSchedulerBulk, WideShapeRangeBeforeCaptureAndOnlyWhenSubmitted) {
#if defined(__SIZEOF_INT128__)
    wide_shape<__uint128_t>();
#else
    wide_shape<unsigned long long>();
#endif
}

template<class Build, class Token>
void requested_stop(Build build, const Token& token) {
    trace log;
    log.queue_bulk = true;
    log.cancel_if_requested = true;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto sch = ex::get_parallel_scheduler();
    auto sender = build(ex::schedule(sch), 5, no_work{});
    terminal_log seen{&log};
    start_deleting(std::move(sender), receiver<Token>{&seen, token}, [&] {
        EXPECT_EQ(log.submissions, 1);
        EXPECT_EQ(seen.hits, 0);
        log.release();
    });
    EXPECT_EQ(seen.seen, channel::stopped);
    EXPECT_EQ(seen.hits, 1);
    EXPECT_EQ(log.range_count, 0);
    EXPECT_TRUE(log.token_stable);
}

struct translated_token {
    std::inplace_stop_token upstream;
    std::weak_ptr<void>* cell = nullptr;

    template<class F>
    struct callback_type {
        static F observe(F fn, const translated_token& token) noexcept {
            if constexpr (requires { fn.__source; }) {
                if (token.cell) *token.cell = fn.__source;
            }
            return fn;
        }

        std::inplace_stop_callback<F> callback;
        callback_type(translated_token token, F fn) noexcept
            : callback(token.upstream, observe(std::move(fn), token)) {}
    };

    operator std::inplace_stop_token() const noexcept { return upstream; }
    bool stop_possible() const noexcept { return upstream.stop_possible(); }
    bool stop_requested() const noexcept { return upstream.stop_requested(); }
    friend bool operator==(translated_token lhs, translated_token rhs) noexcept {
        return lhs.upstream == rhs.upstream;
    }
};

TEST(ParallelSchedulerBulk, PreRequestedStopStillSubmits) {
    std::inplace_stop_source stop;
    stop.request_stop();
    requested_stop(replay<algo::chunked, true>{}, stop.get_token());
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    requested_stop(native_build<algo::chunked, false, decltype(ex::seq)>{ex::seq}, stop.get_token());
    requested_stop(native_build<algo::chunked, false, decltype(ex::par)>{ex::par}, stop.get_token());
#endif
    requested_stop(replay<algo::chunked, false>{}, translated_token{stop.get_token()});
}

TEST(ParallelSchedulerBulk, OnlyTheChildsContextualBackendReceivesWork) {
    trace neither, selected;
    auto parent = make_backend(neither);
    auto child = make_backend(selected);
    supply_once(std::move(parent.owner));
    auto context = ex::get_parallel_scheduler();
    supply_once(std::move(child.owner));
    auto scheduler = ex::get_parallel_scheduler();
    using sigs = ex::completion_signatures<ex::set_value_t()>;
    work_log work;
    auto product = replay<algo::chunked, true>{}(
        source<sigs, send_value>{scheduler, {}}, short{5}, chunk_work<short>{&work});
    // Invoke the domain on a different scheduler; the actual child selects
    // its backend. The domain object cannot capture context's identity.
    auto transformed = ex::get_domain(context).transform_sender(ex::set_value_t{}, std::move(product), ex::env<>{});
    ASSERT_TRUE(std::this_thread::sync_wait(std::move(transformed)));
    EXPECT_EQ(neither.ordinary + neither.submissions, 0);
    EXPECT_EQ(selected.submissions, 1);
    EXPECT_EQ(selected.range_count, 2);
    EXPECT_EQ(work.entries[0], (work_call{1, 2, index_form::spi_lvalues}));
    EXPECT_EQ(work.entries[2], (work_call{1, 5, index_form::spi_lvalues}));
}

#if !defined(FORGE_TEST_I2A_SANITIZED)
TEST(ParallelSchedulerBulk, TranslatedStopCellAllocatesAtConnectAndCanFailThere) {
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto sch = ex::get_parallel_scheduler();
    using sigs = ex::completion_signatures<ex::set_value_t()>;
    auto s = replay<algo::chunked, true>{}(source<sigs, send_value>{sch, {}}, 0, no_work{});
    terminal_log seen{&log};
    std::inplace_stop_source stop;

    // Stack-allocate each operation and use a child with no stop machinery,
    // so the only difference is C's default-allocator shared source cell.
    const auto direct = allocation_probe::measure([&] {
        auto state = ex::connect(s, receiver{&seen, stop.get_token()});
        (void)state;
    });
    const auto translated = allocation_probe::measure([&] {
        auto state = ex::connect(s, receiver{&seen, translated_token{stop.get_token()}});
        (void)state;
    });
    EXPECT_EQ(direct, 0);
    EXPECT_EQ(translated, 1);

    bool failed = false;
    allocation_probe::fail_allocations = true;
    try {
        auto state = ex::connect(s, receiver{&seen, translated_token{stop.get_token()}});
        (void)state;
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    allocation_probe::fail_allocations = false;
    EXPECT_TRUE(failed);
    EXPECT_EQ(log.submissions, 0);
    EXPECT_EQ(seen.hits, 0);

    // Observe C's shared stop-cell ownership without retaining the cell.
    std::weak_ptr<void> cell;
    {
        auto state = ex::connect(s, receiver{&seen, translated_token{stop.get_token(), &cell}});
        ex::start(state);
        EXPECT_FALSE(cell.expired());
        EXPECT_EQ(seen.hits, 1);
    }
    EXPECT_TRUE(cell.expired());
    cell.reset();
}
#endif

struct fail_index_loop {
    std::array<int, 5>* hits;
    int stop_at;

    void operator()(int& index) const { run(index); }
    void operator()(int&& index) const { run(index); }
    void run(int index) const {
        ++(*hits)[index];
        if (index == stop_at) throw payload{120};
    }
};

TEST(ParallelSchedulerBulk, FailureCutsOffOnlyTheCurrentIndexLoop) {
    for (auto selected : {channel::value, channel::stopped, channel::error}) {
        trace log;
        log.queue_bulk = true;
        log.result = selected;
        log.error = std::make_exception_ptr(payload{121});
        auto backend = make_backend(log);
        supply_once(std::move(backend.owner));
        const auto sch = ex::get_parallel_scheduler();
        terminal_log seen{&log};
        std::array<int, 5> hits{};
        auto a = replay<algo::lowered, true>{}(ex::schedule(sch), 5, fail_index_loop{&hits, 0});
        start_deleting(std::move(a), receiver{&seen}, [&] { log.release(); });
        EXPECT_EQ(hits, (std::array<int, 5>{1, 0, 1, 1, 1}));
        EXPECT_EQ(seen.hits, 1);
        EXPECT_EQ(seen.exits, 2);
        EXPECT_EQ(seen.error, selected == channel::error ? 121 : 120);
    }
    trace log;
    auto backend = make_backend(log);
    supply_once(std::move(backend.owner));
    const auto sch = ex::get_parallel_scheduler();
    terminal_log seen{&log};
    std::array<int, 5> hits{};
    auto b = replay<algo::unchunked, false>{}(ex::schedule(sch), 5, fail_index_loop{&hits, 2});
    start_deleting(std::move(b), receiver{&seen});
    EXPECT_EQ(hits, (std::array<int, 5>{1, 1, 1, 0, 0}));
    EXPECT_EQ(seen.error, 120);
    EXPECT_EQ(seen.exits, 1);
}

TEST(ParallelSchedulerBulk, BackendMayStopOrErrorAfterASubsetOrZeroItems) {
    for (auto selected : {channel::stopped, channel::error}) {
        for (int shape : {0, 5}) {
            trace log;
            log.queue_bulk = true;
            log.first_interval_only = true;
            log.result = selected;
            log.error = std::make_exception_ptr(payload{122});
            auto backend = make_backend(log);
            supply_once(std::move(backend.owner));
            const auto sch = ex::get_parallel_scheduler();
            terminal_log seen{&log};
            std::array<int, 5> hits{};
            auto s = replay<algo::lowered, true>{}(ex::schedule(sch), shape, fail_index_loop{&hits, -1});
            start_deleting(std::move(s), receiver{&seen}, [&] {
                EXPECT_EQ(seen.hits, 0);
                log.release();
            });
            EXPECT_EQ(hits, (shape ? std::array<int, 5>{1, 1, 0, 0, 0} : std::array<int, 5>{}));
            EXPECT_EQ(seen.hits, 1);
            EXPECT_EQ(seen.seen, selected);
            EXPECT_EQ(seen.exits, shape ? 1u : 0u);
        }
    }
}

struct capture_counts {
    unsigned lvalue = 0, const_lvalue = 0, rvalue = 0, const_rvalue = 0;
};

struct categorical {
    capture_counts* counts;
    explicit categorical(capture_counts& result) noexcept : counts(&result) {}
    categorical(categorical& x) noexcept : counts(x.counts) { ++counts->lvalue; }
    categorical(const categorical& x) noexcept : counts(x.counts) { ++counts->const_lvalue; }
    categorical(categorical&& x) noexcept : counts(x.counts) { ++counts->rvalue; }
    categorical(const categorical&& x) noexcept : counts(x.counts) { ++counts->const_rvalue; }
};

struct alternatives {
    categorical* data;
    bool four;
    template<class R>
    void operator()(R&& r) {
        if (four) {
            ex::set_value(std::move(r), data[0], std::as_const(data[1]),
                          std::move(data[2]), std::move(std::as_const(data[3])));
        } else {
            ex::set_value(std::move(r), std::make_unique<int>(19));
        }
    }
};

struct alternatives_work {
    int* hits;
    void operator()(std::size_t&, categorical&, categorical&, categorical&, categorical&) const noexcept {
        ++*hits;
    }
    void operator()(std::size_t&, std::unique_ptr<int>& x) const noexcept {
        ++*hits;
        ++*x;
    }
};

struct alternatives_receiver : receiver<> {
    void set_value(categorical&&, categorical&&, categorical&&, categorical&&) && noexcept {
        log->value = 4;
        finish(channel::value);
    }
    void set_value(std::unique_ptr<int>&& x) && noexcept {
        log->value = *x;
        finish(channel::value);
    }
};

TEST(ParallelSchedulerBulk, DecayConstructsOnceAndDeliversEitherAlternativeAsRvalues) {
    using values = ex::completion_signatures<
        ex::set_value_t(categorical&, const categorical&, categorical&&, const categorical&&),
        ex::set_value_t(std::unique_ptr<int>)>;
    for (bool four : {true, false}) {
        trace log;
        capture_counts counts;
        categorical data[]{categorical{counts}, categorical{counts}, categorical{counts}, categorical{counts}};
        auto backend = make_backend(log);
        supply_once(std::move(backend.owner));
        const auto sch = ex::get_parallel_scheduler();
        terminal_log seen{&log};
        int hits = 0;
        auto s = replay<algo::unchunked, true>{}(
            source<values, alternatives>{sch, {data, four}}, 1, alternatives_work{&hits});
        start_deleting(std::move(s), alternatives_receiver{{&seen}});
        EXPECT_EQ(hits, 1);
        EXPECT_EQ(seen.hits, 1);
        EXPECT_EQ(seen.value, four ? 4 : 20);
        EXPECT_EQ(counts.lvalue, four ? 1u : 0u);
        EXPECT_EQ(counts.const_lvalue, four ? 1u : 0u);
        EXPECT_EQ(counts.rvalue, four ? 1u : 0u);
        EXPECT_EQ(counts.const_rvalue, four ? 1u : 0u);
    }
}

} // namespace
} // namespace i2a
