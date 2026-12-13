#include "test_execution_parallel_backend_bulk.hpp"
#if defined(FORGE_TEST_EXPECT_POLICY_OBJECTS)
#include "native_policy_config.hpp"
#endif

#include <limits>
#include <stdexcept>

namespace parallel_backend_test::bulk {
struct replay_policy {};
}

// Exercise translation through the actual frontend even in a policy-free TU.
// Only the internal product builder uses this marker, never a public CPO.
template<>
inline constexpr bool std::execution::__forge_scheduler_bulk::__parallel_bulk_policy<
    parallel_backend_test::bulk::replay_policy> = true;

namespace parallel_backend_test::bulk {
namespace {

namespace ex = std::execution;

// Select one submission at a time. Forward the original scratch and every
// query, item and terminal to the real frontend. Both channels are observable.
struct observer final : backend {
    sample* current = nullptr;
    bool submitted = false;

    void select(sample& s) noexcept {
        current = &s;
        submitted = false;
    }
    void schedule(proxy& r, std::span<std::byte> scratch) noexcept override {
        query()->schedule(r, scratch);
    }
    void schedule_bulk_chunked(std::size_t n, item_proxy& r, std::span<std::byte> scratch) noexcept override {
        submit(true, n, r, scratch);
    }
    void schedule_bulk_unchunked(std::size_t n, item_proxy& r, std::span<std::byte> scratch) noexcept override {
        submit(false, n, r, scratch);
    }
    void submit(bool ranges, std::size_t n, item_proxy& r, std::span<std::byte> scratch) noexcept {
        require(!submitted && current && current->chunked == ranges && current->n == n, "wrong bulk SPI call");
        submitted = true;
        (new operation{*current, &r})->start(scratch);
    }
};

enum class path { value, stop, launch, child_error, child_stopped, capture, callable };

struct datum {
    path which;
    explicit datum(path p) : which(p) {}
    datum(const datum& other) : which(other.which) {
        if (which == path::capture) throw path::capture;
    }
};

// Control the child channel independently of the bulk request, including
// delivery of a value when the downstream stop token is already requested.
struct source {
    using sender_concept = ex::sender_tag;
    ex::parallel_scheduler scheduler;
    path which;
    auto get_env() const noexcept { return ex::get_env(ex::schedule(scheduler)); }

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept -> ex::completion_signatures<
        ex::set_value_t(datum&), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()> { return {}; }

    template<class R>
    struct child {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        path which;
        void start() & noexcept {
            if (which == path::child_error) ex::set_error(std::move(receiver), std::make_exception_ptr(which));
            else if (which == path::child_stopped) ex::set_stopped(std::move(receiver));
            else {
                datum value{which};
                ex::set_value(std::move(receiver), value);
            }
        }
    };
    template<class R>
    child<R> connect(R receiver) const { return {std::move(receiver), which}; }
};

struct downstream {
    sample& spi;
    result out{};
    const std::atomic<bool>* removed = nullptr;
    channel backend_at_entry = channel::pending;
    unsigned exits_at_entry = 0;

    void finish(channel which, std::exception_ptr error = {}) noexcept {
        require(!out.completing.test_and_set(relaxed), "duplicate downstream terminal");
        if (removed) require(removed->load(), "downstream terminal before callback removal");
        backend_at_entry = spi.out.get();
        exits_at_entry = spi.exits.load(relaxed);
        out.agent = std::this_thread::get_id();
        out.error = std::move(error);
        out.terminal.store(which, std::memory_order_release);
    }

    void check(channel expected, path which, channel backend, std::size_t prefix) const {
        out.wait_for(expected);
        require(backend_at_entry == backend, "wrong backend channel at downstream terminal");
        if (backend != channel::pending) {
            spi.check(backend, prefix);
            require(out.agent == spi.out.agent && exits_at_entry == spi.exits_at_entry,
                    "downstream terminal changed agent or overtook items");
        }
        if (expected == channel::error) {
            require(bool(out.error), "missing downstream exception");
            try {
                std::rethrow_exception(out.error);
            } catch (path why) {
                require(why == which, "wrong downstream exception");
            }
        }
    }
};

template<class Token>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    downstream* log;
    Token token;
    struct env {
        Token token;
        Token query(std::get_stop_token_t) const noexcept { return token; }
    };
    env get_env() const noexcept { return {token}; }
    void set_value() && noexcept { log->finish(channel::value); }
    void set_value(datum&&) && noexcept { log->finish(channel::value); }
    void set_error(std::exception_ptr error) && noexcept { log->finish(channel::error, std::move(error)); }
    void set_stopped() && noexcept { log->finish(channel::stopped); }
};

// No synchronization inside the user function under unseq or par_unseq.
// Successful intervals own disjoint entries. The SPI checks precede dispatch.
struct calls {
    std::vector<unsigned> hits;
    unsigned empty = 0;
    const bool whole;
    explicit calls(std::size_t n, bool single = false) : hits(n), whole(single) {}

    void record(std::size_t b, std::size_t e, path which) {
        require(b <= e && e <= hits.size(), "wrong user range");
        if (whole) require(b == 0 && e == hits.size(), "serial chunk was split");
        if (b == e) ++empty;
        for (auto i = b; i != e; ++i) ++hits[i];
        if (b == 0 && which == path::callable) throw path::callable;
    }
    void check(std::size_t prefix, bool empty_call) const {
        require(empty == unsigned(empty_call), "wrong number of empty chunk calls");
        for (std::size_t i = 0; i != hits.size(); ++i) {
            require(hits[i] == unsigned(i < prefix), "wrong downstream index coverage");
        }
    }
};

struct work {
    calls* log;
    void operator()(std::size_t i, datum& d) const { log->record(i, i + 1, d.which); }
    void operator()(std::size_t b, std::size_t e, datum& d) const { log->record(b, e, d.which); }
    void operator()(std::size_t i) const { log->record(i, i + 1, path::value); }
    void operator()(std::size_t b, std::size_t e) const { log->record(b, e, path::value); }
};

struct callback_events {
    bool late;
    gate forwarding{};
    std::atomic<bool> removing{false};
    std::atomic<bool> removed{false};
};

struct translated_token {
    std::inplace_stop_token upstream;
    callback_events* events;
    bool stop_possible() const noexcept { return upstream.stop_possible(); }
    bool stop_requested() const noexcept { return upstream.stop_requested(); }
    bool operator==(const translated_token&) const noexcept = default;

    template<class F>
    struct callback_type {
        struct invoke {
            callback_events* events;
            F forward;
            void operator()() noexcept {
                if (events->late) events->forwarding.hold();
                forward();
                if (!events->late) events->forwarding.hold();
            }
        };
        struct lifetime {
            callback_events* events;
            ~lifetime() { events->removed.store(true); }
        } registration;
        std::inplace_stop_callback<invoke> callback;
        callback_type(translated_token token, F fn) noexcept
            : registration{token.events}, callback(token.upstream, invoke{token.events, std::move(fn)}) {}
        ~callback_type() { registration.events->removing.store(true); }
    };
};

template<class Tag>
void translation(observer& tap, bool late, bool throws) {
    const auto which = throws ? path::callable : path::value;
    const auto sch = ex::get_parallel_scheduler();
    sample s{5, std::same_as<Tag, ex::bulk_chunked_t>, 1};
    tap.select(s);
    calls user{s.n};
    downstream log{s};
    callback_events events{late};
    log.removed = &events.removed;
    gate first;
    s.after_item = [&](std::size_t b) { if (b == 0) first.hold(); };
    std::inplace_stop_source stop;
    auto sender = ex::__forge_bulk::__make_bulk<Tag>(
        source{sch, which}, replay_policy{}, s.n, work{&user});
    auto op = ex::connect(std::move(sender), receiver{&log, translated_token{stop.get_token(), &events}});
    ex::start(op);
    first.wait();
    std::thread requester{[&] { stop.request_stop(); }};
    events.forwarding.wait();
    first.release();
    // The upstream callback is running as the terminal starts unregistering.
    // In the late case it forwards only after the last backend poll.
    await([&] { return events.removing.load(); });
    const auto terminal = late ? channel::value : channel::stopped;
    require(s.out.get() == terminal && log.out.get() == channel::pending && !events.removed.load(),
            "translated callback did not overlap backend retirement");
    events.forwarding.release();
    requester.join();
    const auto prefix = late ? s.n : s.chunk;
    log.check(throws ? channel::error : terminal, which, terminal, prefix);
    user.check(prefix, false);
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<bool Pipe, class Tag, class Policy, class Child>
auto product(Tag tag, const Policy& policy, Child child, std::size_t n, work fn) {
    if constexpr (Pipe) return std::move(child) | tag(policy, n, fn);
    else return tag(std::move(child), policy, n, fn);
}

template<bool Parallel, bool Pipe, class Tag, class Policy>
void public_row(observer& tap, Tag tag, const Policy& policy, std::size_t n, path which) {
    constexpr bool ranges = std::same_as<Tag, ex::bulk_chunked_t>;
    sample s{Parallel ? n : 1, !std::same_as<Tag, ex::bulk_unchunked_t>, 2};
    tap.select(s);
    downstream log{s};
    calls user{n, ranges && !Parallel};
    const auto sch = ex::get_parallel_scheduler();
    std::inplace_stop_source stop;
    if (which == path::stop || which == path::launch) stop.request_stop();
    auto sender = product<Pipe>(tag, policy, source{sch, which}, n, work{&user});
    auto op = ex::connect(std::move(sender), receiver{&log, stop.get_token()});
    const auto calls_before = inspect().publications;
    ex::start(op);
    const bool bypass = which == path::child_error || which == path::child_stopped || which == path::capture;
    const auto spi = bypass ? channel::pending : which == path::launch ? channel::error :
                     which == path::stop ? channel::stopped : channel::value;
    const auto outward = which == path::value ? channel::value :
                         which == path::stop || which == path::child_stopped ? channel::stopped : channel::error;
    log.check(outward, which, spi, spi == channel::value ? s.n : 0);
    require(tap.submitted == !bypass && inspect().publications == calls_before + (!bypass && which != path::launch),
            "child bypass or publication mismatch");
    if (bypass || which == path::launch) {
        require(log.out.agent == std::this_thread::get_id(), "synchronous error or bypass changed thread");
    }
    const bool serial_index_throw = !Parallel && !ranges && which == path::callable;
    user.check(spi != channel::value ? 0 : serial_index_throw ? 1 : n,
               spi == channel::value && !Parallel && ranges && n == 0);
}

template<bool Parallel, bool Pipe, class Tag, class Policy>
void public_rows(observer& tap, Tag tag, const Policy& policy) {
    for (auto n : {0, 1, 5}) {
        for (auto which : {path::value, path::stop, path::child_stopped, path::child_error, path::capture}) {
            public_row<Parallel, Pipe>(tap, tag, policy, n, which);
        }
        if (n || (!Parallel && std::same_as<Tag, ex::bulk_chunked_t>)) {
            public_row<Parallel, Pipe>(tap, tag, policy, n, path::callable);
        }
    }
}

template<bool Parallel, class Policy>
void matrix(observer& tap, const Policy& policy) {
    public_rows<Parallel, false>(tap, ex::bulk_chunked, policy);
    public_rows<Parallel, false>(tap, ex::bulk_unchunked, policy);
    if constexpr (!Parallel) public_row<false, false>(tap, ex::bulk, policy, 0, path::value);
    if constexpr (std::copy_constructible<Policy>) {
        public_rows<Parallel, true>(tap, ex::bulk_chunked, policy);
        public_rows<Parallel, true>(tap, ex::bulk_unchunked, policy);
    }
}

template<class Shape>
void range_failure(observer& tap) {
    if constexpr (std::integral<Shape> &&
                  std::numeric_limits<Shape>::digits > std::numeric_limits<std::size_t>::digits) {
        const Shape count = static_cast<Shape>((std::numeric_limits<std::size_t>::max)()) + 1;
        sample s{0, true, 2};
        tap.select(s);
        downstream log{s};
        calls user{0};
        auto sender = ex::bulk_chunked(source{ex::get_parallel_scheduler(), path::capture},
                                       ex::par, count, work{&user});
        auto op = ex::connect(std::move(sender), receiver{&log, std::inplace_stop_token{}});
        ex::start(op);
        log.out.wait_for(channel::error);
        require(!tap.submitted && log.out.error, "oversize shape reached the backend");
        try {
            std::rethrow_exception(log.out.error);
        } catch (const std::range_error&) {
            return;
        }
    }
}

template<class Tag>
void scheduled(observer& tap, Tag tag) {
    constexpr std::size_t width = 2;
    const std::size_t counts[] = {0, 1, 2, 5, width - 1, width + 1, large};
    for (auto n : counts) {
        sample s{n, std::same_as<Tag, ex::bulk_chunked_t>, width};
        tap.select(s);
        downstream log{s};
        calls user{n};
        auto sender = product<false>(tag, ex::par, ex::schedule(ex::get_parallel_scheduler()), n, work{&user});
        auto op = ex::connect(std::move(sender), receiver{&log, std::inplace_stop_token{}});
        ex::start(op);
        log.check(channel::value, path::value, channel::value, n);
        user.check(n, false);
    }
}
#endif

} // namespace

int frontend_case(std::string_view row) {
    observer tap;
    if (row == "bulk-translated") {
        one_worker(&tap);
        for (bool late : {false, true}) {
            for (bool throws : {false, true}) {
                translation<ex::bulk_chunked_t>(tap, late, throws);
                translation<ex::bulk_unchunked_t>(tap, late, throws);
            }
        }
        return 0;
    }
    require(row == "bulk-public", "unknown bulk test");
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    static bool cold_failure = true;
    configure({.hc = workers<2>, .launch = [](std::size_t, std::size_t) {
        if (cold_failure) throw path::launch;
    }, .frontend = &tap});
    public_row<true, false>(tap, ex::bulk_chunked, ex::par, 0, path::launch);
    public_row<true, false>(tap, ex::bulk_unchunked, ex::par, 0, path::launch);
    cold_failure = false;
    matrix<true>(tap, ex::par);
    matrix<true>(tap, ex::par_unseq);
    matrix<false>(tap, ex::seq);
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    matrix<false>(tap, ex::unseq);
#endif
#if defined(__SIZEOF_INT128__)
    range_failure<__uint128_t>(tap);
#else
    range_failure<unsigned long long>(tap);
#endif
    scheduled(tap, ex::bulk_chunked);
    scheduled(tap, ex::bulk_unchunked);
    return 0;
#else
    std::puts("I1b skip: native execution policies unavailable");
    return 77;
#endif
}

} // namespace parallel_backend_test::bulk
