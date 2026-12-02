// HELDOUT-B part E2 (B-E2-01 to B-E2-15): the erased backend's bulk slots,
// reached through the public SPI base once the backend seam gives the reference.
// The oracle is the sealed manifest as overridden by the signed tables T2-T6.
//
// Modes: M1 native copyable policies, M2 flagged libc++ (borrowed policies),
// M3 no policy objects. "PG on" is M1 and M2.
#include "stage2_heldout_e2_support.hpp"

// Sanitizer runtimes own the global allocation functions.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define FORGE_TEST_Q2_E2_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define FORGE_TEST_Q2_E2_SANITIZED 1
#endif
#endif
#if !defined(FORGE_TEST_Q2_E2_SANITIZED)
#include "global_allocation_probe.hpp"
#endif

namespace q2e2 {

std::optional<std::size_t> global_allocations(const std::function<void()>& body) {
    // MSVC's checked iterators (_ITERATOR_DEBUG_LEVEL > 0, the Debug default)
    // give every standard container a heap-allocated proxy, so the fixtures'
    // own logging inside the window would be counted. Only the allocator-ID
    // accounting is checked there.
#if defined(FORGE_TEST_Q2_E2_SANITIZED) || (defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL > 0)
    body();
    return std::nullopt;
#else
    return allocation_probe::measure(body);
#endif
}

namespace {

auto backend_of(const ex::task_scheduler& ts) { return tsd::__bulk_test_access::__backend_of(ts); }

struct aligned_span {
    alignas(std::max_align_t) std::array<std::byte, 256> bytes{};
    std::span<std::byte> get() noexcept { return bytes; }
};

void expect_all_on(const oplog& log, std::thread::id agent) {
    for (auto& ev : log.snapshot()) {
        if (ev.what == "execute-enter" || ev.what == "execute-exit" || ev.what == "terminal") {
            EXPECT_EQ(ev.agent, agent) << ev.what;
        }
    }
}

// B-E2-01: T5 E-1, E-8; T3 P3, F2; T4 J-T4-4.
TEST(Stage2HeldoutE2, B_E2_01_ZeroCountOneValueTerminal) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        world w;
        ex::task_scheduler ts{WSch<RecW<hb | hc>>{&w}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, chunked, 0, proxy, span.get());
        EXPECT_EQ(w.log.count("execute-enter"), 0u);
        expect_one_terminal(w.log, chan::value);
        if (pg_on) {
            EXPECT_EQ(w.v_bulk, 1u);
            EXPECT_EQ(w.v_chunked, 0u);
            ASSERT_EQ(w.requests.size(), 1u);
            EXPECT_EQ(w.requests[0].shape, 0u);
            EXPECT_TRUE(w.requests[0].shape_size_t);
            EXPECT_EQ(w.wterm_starts, 1u);
        } else {
            EXPECT_EQ(w.requests_total(), 0u);
            EXPECT_EQ(w.wterm_starts, 0u);
        }
    }
}

// B-E2-02: T5 E-2, E-9, J-T5-4; T3 P6, F1, O1.
TEST(Stage2HeldoutE2, B_E2_02_SlotArithmeticDefaultPath) {
    for (bool chunked : {true, false}) {
        for (std::size_t n : {1u, 2u, 5u, 6u, 1000u, 1001u}) {
            SCOPED_TRACE(testing::Message() << "chunked=" << chunked << " n=" << n);
            world w;
            ex::task_scheduler ts{WSch<>{&w}};
            auto backend = backend_of(ts);
            RecProxy proxy{w.log};
            aligned_span span;
            call_slot(*backend, chunked, n, proxy, span.get());
            expect_slot_arithmetic(w.log, chunked, n);
            expect_one_terminal(w.log, chan::value);
            expect_all_on(w.log, std::this_thread::get_id());
            EXPECT_EQ(w.schedules.load(), 0u);
            EXPECT_EQ(w.enqueues.load(), 0u);
        }
    }
}

// B-E2-03, rows E-3 to E-5: fixed chunk sizes through the k seam, every mode.
template<std::size_t K>
void fixed_chunks(std::size_t n, std::vector<interval> expected) {
    world w;
    tsd::__backend_for<WSch<>, std::allocator<void>, fixed_k<K>> backend{WSch<>{&w}, {}};
    RecProxy proxy{w.log};
    aligned_span span;
    call_slot(backend, true, n, proxy, span.get());
    EXPECT_EQ(w.log.entered(), expected);
    expect_one_terminal(w.log, chan::value);
}

TEST(Stage2HeldoutE2, B_E2_03_FixedChunkSizesAndTail) {
    fixed_chunks<1>(1, {{0, 1}});                 // E-3
    fixed_chunks<2>(5, {{0, 2}, {2, 4}, {4, 5}}); // E-4
    fixed_chunks<5>(5, {{0, 5}});                 // E-5
}

// B-E2-03, rows E-6, E-7 and the unchunked MAX sample: the request must be
// captured without being enumerated, which needs a wrapped customization.
TEST(Stage2HeldoutE2, B_E2_03_ArithmeticAtMax) {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    {
        world w;
        w.mode = wmode::park;
        tsd::__backend_for<WSch<RecW<hb>>, std::allocator<void>, fixed_k<MAX>> backend{WSch<RecW<hb>>{&w}, {}};
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(backend, true, MAX, proxy, span.get());
        ASSERT_EQ(w.requests.size(), 1u);
        EXPECT_EQ(w.requests[0].shape, 1u); // E-6
        ASSERT_TRUE(w.parked);
        w.parked->run(0);
        EXPECT_EQ(w.log.entered(), (std::vector<interval>{{0, MAX}}));
        w.parked->finish(chan::stopped);
        expect_one_terminal(w.log, chan::stopped);
    }
    {
        constexpr std::size_t half = MAX / 2 + 1;
        world w;
        w.mode = wmode::park;
        tsd::__backend_for<WSch<RecW<hb>>, std::allocator<void>, fixed_k<half>> backend{WSch<RecW<hb>>{&w}, {}};
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(backend, true, MAX, proxy, span.get());
        ASSERT_EQ(w.requests.size(), 1u);
        EXPECT_EQ(w.requests[0].shape, 2u); // E-7
        ASSERT_TRUE(w.parked);
        w.parked->run(0);
        w.parked->run(1);
        EXPECT_EQ(w.log.entered(), (std::vector<interval>{{0, half}, {half, MAX}}));
        w.parked->finish(chan::stopped);
        expect_one_terminal(w.log, chan::stopped);
    }
    {
        world w;
        w.mode = wmode::park;
        ex::task_scheduler ts{WSch<RecW<hb>>{&w}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, false, MAX, proxy, span.get());
        ASSERT_EQ(w.requests.size(), 1u);
        EXPECT_EQ(w.requests[0].shape, MAX);
        ASSERT_TRUE(w.parked);
        w.parked->run(MAX - 1);
        EXPECT_EQ(w.log.entered(), (std::vector<interval>{{MAX - 1, MAX}}));
        w.parked->finish(chan::stopped);
        expect_one_terminal(w.log, chan::stopped);
    }
#else
    GTEST_SKIP() << "B-E2-03 E-6, E-7 and the unchunked MAX sample need a captured request (M1, M2 only)";
#endif
}

struct slot_item {
    using receiver_concept = ex::receiver_tag;
    std::function<void()>* body;
    void set_value() && noexcept { (*body)(); }
};

// Run `body` as one item of the queue resource of `w`, on the agent `queue`.
template<class Sch>
void run_as_queue_item(world& w, Sch sch, agent& queue, std::function<void()> body) {
    auto op = ex::connect(ex::schedule(sch), slot_item{&body});
    ex::start(op);
    ASSERT_EQ(w.items.size(), 1u);
    queue.call([&] {
        auto item = std::move(w.items.front());
        w.items.pop_front();
        item();
    });
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// B-E2-04: [exec.task.scheduler]; T3 P1, P2, P4; T2 TS-11. Not applicable on M3:
// no request is formed there (B-E2-13 covers the mode).
template<unsigned H>
void asked_request(bool expect_bulk_tag) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        world w;
        ex::task_scheduler ts{WSch<RecW<H>>{&w}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, chunked, 5, proxy, span.get());
        EXPECT_EQ(w.v_bulk, expect_bulk_tag ? 1u : 0u);
        EXPECT_EQ(w.v_chunked, expect_bulk_tag ? 0u : 1u);
        EXPECT_EQ(w.v_unchunked, 0u);
        ASSERT_EQ(w.requests.size(), 1u);
        const auto& info = w.requests[0];
        EXPECT_EQ(info.bulk_tag, expect_bulk_tag);
        EXPECT_EQ(info.chunked_tag, !expect_bulk_tag);
        if (!expect_bulk_tag) EXPECT_TRUE(info.rvalue) << "the lowered sender is a non-const rvalue";
        EXPECT_TRUE(info.shape_size_t);
        EXPECT_TRUE(info.policy_par);
#if FORGE_TEST_EXPECT_POLICY_COPYABLE
        EXPECT_FALSE(info.policy_const);
        EXPECT_NE(info.policy_address, static_cast<const void*>(&ex::par));
#else
        EXPECT_TRUE(info.policy_const);
        EXPECT_EQ(info.policy_address, static_cast<const void*>(&ex::par));
#endif
        EXPECT_EQ(info.shape, chunked ? w.log.entered().size() : 5u);
        EXPECT_EQ(w.wterm_starts, 1u);
        EXPECT_EQ(w.schedules.load(), 0u);
        expect_slot_arithmetic(w.log, chunked, 5);
        expect_one_terminal(w.log, chan::value);
    }
}

TEST(Stage2HeldoutE2, B_E2_04_WhatTheWrappedSchedulerIsAsked) {
    asked_request<hb | hc>(true); // P1
    asked_request<hc>(false);     // P2
}

// B-E2-05: just-sndr-like; T3 A1, A2, A3, J-T3-2.
struct Key1 {};
struct Env1 {
    int query(Key1) const noexcept { return 1; }
};

struct inspection {
    world* w = nullptr;
    bool ran = false;
    unsigned calls = 0;
    std::vector<std::size_t> packs;
    unsigned member_delta_empty = 0, member_delta_env = 0;
    std::size_t pack_empty = 99, pack_env = 99;
    unsigned cpo_attrs = 0, cpo_scheduler = 0;
    const void* first = nullptr;
    const void* second = nullptr;
    const void* with_env = nullptr;
    // Every object WQ::schedule() ran on: the reference for "the scheduler
    // stored in the eraser", taken without asking the query under test.
    std::vector<const void*> scheduled_on;
};
inspection inspected;

template<class Sch>
struct plain_sender {
    using sender_concept = ex::sender_tag;
    Sch sch;
    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept { ex::set_value(std::move(receiver)); }
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t()> { return {}; }
    template<ex::receiver R>
    auto connect(R receiver) const noexcept -> operation<R> { return {std::move(receiver)}; }
    Sch get_env() const noexcept { return sch; }
};

template<class Sch>
struct InspectDom;

// A member answer for the value completion scheduler, with and without an environment.
struct WQ {
    using scheduler_concept = ex::scheduler_tag;
    int id = 0;
    plain_sender<WQ> schedule() const noexcept;
    template<class... Envs>
    constexpr const WQ& query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept {
        if (!std::is_constant_evaluated()) {
            ++inspected.calls;
            inspected.packs.push_back(sizeof...(Envs));
        }
        return *this;
    }
    InspectDom<WQ> query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept;
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const WQ&) const noexcept = default;
};

inline plain_sender<WQ> WQ::schedule() const noexcept {
    inspected.scheduled_on.push_back(this);
    return {*this};
}

// A receiver for the ordinary schedule(ts) operation that locates the stored scheduler.
struct locate_receiver {
    using receiver_concept = ex::receiver_tag;
    int* values;
    void set_value() && noexcept { ++*values; }
    void set_error(std::exception_ptr) && noexcept {}
    void set_stopped() && noexcept {}
};

// A recording completion domain and no member answer for the scheduler query.
struct WD {
    using scheduler_concept = ex::scheduler_tag;
    int id = 0;
    plain_sender<WD> schedule() const noexcept { return {*this}; }
    InspectDom<WD> query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept;
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const WD&) const noexcept = default;
};

template<class T, class... Pack>
concept asks_value_scheduler = requires(const T& t, Pack&&... pack) {
    ex::get_completion_scheduler<ex::set_value_t>(t, std::forward<Pack>(pack)...);
};

template<class Sig>
inline constexpr bool is_value_signature = false;
template<class... Vs>
inline constexpr bool is_value_signature<ex::set_value_t(Vs...)> = true;

template<class CS>
inline constexpr bool only_empty_value = false;
template<class... Sigs>
inline constexpr bool only_empty_value<ex::completion_signatures<Sigs...>> =
    ((is_value_signature<Sigs> ? 1 : 0) + ... + 0) == 1 &&
    (std::same_as<Sigs, ex::set_value_t()> || ...);

template<class J>
void inspect(std::type_identity<WQ>, const J& j) {
    // A1: exactly one value signature, set_value_t().
    static_assert(only_empty_value<ex::completion_signatures_of_t<J, E0>>);
    static_assert(only_empty_value<ex::completion_signatures_of_t<J, Env1>>);
    // A2: the stored scheduler, reached through the queryable protocol.
    const WQ& stored = ex::get_env(j).query(ex::get_completion_scheduler<ex::set_value_t>);
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j))),
                               decltype(ex::get_completion_scheduler<ex::set_value_t>(stored))>);
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j), Env1{})),
                               decltype(ex::get_completion_scheduler<ex::set_value_t>(stored, Env1{}))>);
    static_assert(noexcept(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j))) ==
                  noexcept(ex::get_completion_scheduler<ex::set_value_t>(stored)));
    static_assert(noexcept(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j), Env1{})) ==
                  noexcept(ex::get_completion_scheduler<ex::set_value_t>(stored, Env1{})));

    auto before = inspected.calls;
    const WQ& one = ex::get_env(j).query(ex::get_completion_scheduler<ex::set_value_t>);
    inspected.member_delta_empty = inspected.calls - before;
    inspected.pack_empty = inspected.packs.back();
    const WQ& two = ex::get_env(j).query(ex::get_completion_scheduler<ex::set_value_t>);
    before = inspected.calls;
    const WQ& three = ex::get_env(j).query(ex::get_completion_scheduler<ex::set_value_t>, Env1{});
    inspected.member_delta_env = inspected.calls - before;
    inspected.pack_env = inspected.packs.back();
    inspected.first = &one;
    inspected.second = &two;
    inspected.with_env = &three;

    before = inspected.calls;
    (void)ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j), Env1{});
    inspected.cpo_attrs = inspected.calls - before;
    before = inspected.calls;
    (void)ex::get_completion_scheduler<ex::set_value_t>(stored, Env1{});
    inspected.cpo_scheduler = inspected.calls - before;
}

template<class J>
void inspect(std::type_identity<WD>, const J& j) {
    static_assert(only_empty_value<ex::completion_signatures_of_t<J, E0>>);
    static_assert(only_empty_value<ex::completion_signatures_of_t<J, Env1>>);
    // A3: the empty pack is unavailable on both; with an environment both
    // return the scheduler by value.
    static_assert(!asks_value_scheduler<decltype(ex::get_env(j))>);
    static_assert(!asks_value_scheduler<WD>);
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(j), Env1{})), WD>);
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(WD{}, Env1{})), WD>);
}

template<class Sch>
struct InspectDom {
    template<class Sndr, class Env>
        requires rec_handles<hb, Sndr>
    auto transform_sender(ex::set_value_t, Sndr&& sndr, const Env&) const -> WTerm<std::decay_t<Sndr>, 0> {
        auto& [tag, data, source] = sndr;
        inspect(std::type_identity<Sch>{}, source);
        inspected.ran = true;
        return WTerm<std::decay_t<Sndr>, 0>{inspected.w, std::forward<Sndr>(sndr)};
    }
};

inline InspectDom<WQ> WQ::query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
inline InspectDom<WD> WD::query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }

TEST(Stage2HeldoutE2, B_E2_05_JustSndrLikeSignatureAndSchedulerQuery) {
    {
        world w;
        inspected = {};
        inspected.w = &w;
        WQ local{5};
        ex::task_scheduler ts{local};
        // The independent reference: an ordinary schedule(ts) operation makes
        // the eraser call WQ::schedule() on the scheduler it stores, and that
        // member records its own address. The query is not involved.
        inspected.scheduled_on.clear();
        {
            int values = 0;
            auto op = ex::connect(ex::schedule(ts), locate_receiver{&values});
            ex::start(op);
            ASSERT_EQ(values, 1);
        }
        ASSERT_FALSE(inspected.scheduled_on.empty()) << "the eraser never scheduled on its stored scheduler";
        const void* const wrapped = inspected.scheduled_on.front();
        for (const void* at : inspected.scheduled_on) EXPECT_EQ(at, wrapped);
        ASSERT_NE(wrapped, static_cast<const void*>(&local)) << "the eraser stores its own copy";
        const auto scheduled_before = inspected.scheduled_on.size();
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, false, 5, proxy, span.get());
        ASSERT_TRUE(inspected.ran) << "the bulk_t handler of the wrapped domain was not offered the request";
        // Whatever else was scheduled on meanwhile is the same stored object.
        for (std::size_t i = scheduled_before; i < inspected.scheduled_on.size(); ++i) {
            EXPECT_EQ(inspected.scheduled_on[i], wrapped);
        }
        // A2: every answer refers to the scheduler stored in the eraser.
        EXPECT_EQ(inspected.first, wrapped);
        EXPECT_EQ(inspected.second, wrapped);
        EXPECT_EQ(inspected.with_env, wrapped);
        EXPECT_EQ(inspected.member_delta_empty, 1u);
        EXPECT_EQ(inspected.pack_empty, 0u);
        EXPECT_EQ(inspected.member_delta_env, 1u);
        EXPECT_EQ(inspected.pack_env, 1u);
        EXPECT_EQ(inspected.cpo_attrs, inspected.cpo_scheduler);
        EXPECT_EQ(inspected.first, inspected.second);
        EXPECT_EQ(inspected.first, inspected.with_env);
        EXPECT_NE(inspected.first, static_cast<const void*>(&local)); // the copy stored in the eraser
        expect_one_terminal(w.log, chan::value);
    }
    {
        world w;
        inspected = {};
        inspected.w = &w;
        ex::task_scheduler ts{WD{6}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, false, 5, proxy, span.get());
        ASSERT_TRUE(inspected.ran) << "the bulk_t handler of the wrapped domain was not offered the request";
        expect_one_terminal(w.log, chan::value);
    }
}

// B-E2-06: T3 J-T3-1, A4.
TEST(Stage2HeldoutE2, B_E2_06_JustSndrLikeCompletesInline) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        world w;
        w.res = resource::queue;
        WSch<RecW<hb | hc>> sch{&w};
        ex::task_scheduler ts{sch};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        agent queue;
        bool empty_at_return = false;
        run_as_queue_item(w, sch, queue, [&] {
            call_slot(*backend, chunked, 5, proxy, span.get());
            empty_at_return = w.items.empty();
        });
        ASSERT_EQ(w.wterm_starts, 1u);
        const auto before = w.log.index_of("before");
        const auto value = w.log.index_of("child-value");
        const auto after = w.log.index_of("after");
        ASSERT_GE(before, 0);
        EXPECT_EQ(value, before + 1);
        EXPECT_EQ(after, before + 2);
        EXPECT_EQ(w.bracket_schedules, 0u);
        EXPECT_EQ(w.bracket_enqueues, 0u);
        EXPECT_TRUE(empty_at_return);
        EXPECT_EQ(w.enqueues.load(), 1u); // the test's own item only
    }
}

// B-E2-07 (1)-(4): WRAP-RCVR; T3 J-T3-3, A5; T6 J-T6-7, F-9, F-10.
// Case (5) is the compile-only probe E2_07.
template<int Err>
void fail_early(std::exception_ptr error, chan expected, void (*check)(const std::exception_ptr&)) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        world w;
        w.mode = wmode::fail_early;
        w.early = {0};
        w.early_error = error;
        ex::task_scheduler ts{WSch<RecW<hb, Err>>{&w}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        aligned_span span;
        call_slot(*backend, chunked, 5, proxy, span.get());
        const auto got = w.log.entered();
        ASSERT_EQ(got.size(), 1u);
        EXPECT_EQ(got[0].first, 0u) << "the first interval";
        expect_one_terminal(w.log, expected);
        const auto terminal = w.log.terminal();
        if (check) {
            check(terminal.error);
#if !defined(_MSC_VER)
            // The same exception object, where a rethrow does not copy it.
            EXPECT_EQ(caught_address(terminal.error), caught_address(error));
#endif
        }
    }
}

TEST(Stage2HeldoutE2, B_E2_07_WrapRcvrForwardsEachCompletionOnce) {
    fail_early<0>(std::make_exception_ptr(tagged_logic("w", 71)), chan::error,
                  +[](const std::exception_ptr& e) { expect_payload<tagged_logic>(e, 71, "w"); });
    fail_early<0>(std::make_exception_ptr(tagged_alloc(72)), chan::error,
                  +[](const std::exception_ptr& e) { expect_payload<tagged_alloc>(e, 72); });
    fail_early<0>({}, chan::stopped, nullptr);
    fail_early<1>(std::make_exception_ptr(tagged_logic("ep", 74)), chan::error,
                  +[](const std::exception_ptr& e) { expect_payload<tagged_logic>(e, 74, "ep"); });
}

// B-E2-08: T3 A6 (Forge choice).
TEST(Stage2HeldoutE2, B_E2_08_WrapRcvrStopTokenFromTheProxy) {
    for (int mode : {1, 2, 3}) {
        SCOPED_TRACE(mode);
        world w;
        w.mode = wmode::park;
        ex::task_scheduler ts{WSch<RecW<hb | hc>>{&w}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        std::inplace_stop_source source;
        if (mode == 2) proxy.answer = true;
        if (mode == 3) {
            proxy.answer = true;
            proxy.token = source.get_token();
        }
        aligned_span span;
        call_slot(*backend, false, 5, proxy, span.get());
        ASSERT_TRUE(w.parked);
        ASSERT_TRUE(w.start_token);
        if (mode == 3) {
            EXPECT_TRUE(w.start_token->stop_possible());
            EXPECT_FALSE(w.start_token->stop_requested());
            source.request_stop();
            EXPECT_TRUE(w.start_token->stop_requested());
            EXPECT_TRUE(w.parked->token().stop_requested());
            EXPECT_GT(proxy.answered_token.load(), 0u);
        } else {
            EXPECT_FALSE(w.start_token->stop_possible());
            EXPECT_FALSE(w.parked->token().stop_possible());
            if (mode == 1) {
                EXPECT_GT(proxy.answered_none.load(), 0u);
                EXPECT_EQ(proxy.answered_token.load(), 0u);
            } else {
                EXPECT_GT(proxy.answered_token.load(), 0u);
                EXPECT_EQ(proxy.answered_none.load(), 0u);
            }
        }
        w.parked->finish(chan::stopped);
        expect_one_terminal(w.log, chan::stopped);
    }
}

#endif // FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// B-E2-09: [exec.parschedrepl.psb]/4-/5, /7-/8; T3 Q0, O2. Every mode.
TEST(Stage2HeldoutE2, B_E2_09_QueuedResourceEnteredOnResource) {
    for (bool chunked : {true, false}) {
        for (std::size_t n : {5u, 0u}) {
            SCOPED_TRACE(testing::Message() << "chunked=" << chunked << " n=" << n);
            world w;
            w.res = resource::queue;
            WSch<> sch{&w};
            ex::task_scheduler ts{sch};
            auto backend = backend_of(ts);
            RecProxy proxy{w.log};
            aligned_span span;
            agent queue;
            bool empty_at_return = false;
            run_as_queue_item(w, sch, queue, [&] {
                call_slot(*backend, chunked, n, proxy, span.get());
                empty_at_return = w.items.empty();
            });
            expect_slot_arithmetic(w.log, chunked, n);
            expect_one_terminal(w.log, chan::value);
            expect_all_on(w.log, queue.id());
            EXPECT_TRUE(empty_at_return);
            EXPECT_TRUE(w.items.empty());
            EXPECT_EQ(w.enqueues.load(), 1u);  // the test's own item only
            EXPECT_EQ(w.schedules.load(), 1u); // the test's own schedule only
        }
    }
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// B-E2-10: [exec.parschedrepl.psb]/5, /8; [exec.bulk]/9; T3 O3; T6 X-5.
struct parked_slot {
    world w;
    agent a, b;
    tsd::__backend_for<WSch<RecW<hb>>, std::allocator<void>, fixed_k<2>> backend;
    RecProxy proxy;
    aligned_span span;

    explicit parked_slot(bool chunked) : backend(WSch<RecW<hb>>{&w}, std::allocator<void>{}), proxy(w.log) {
        w.res = resource::two_agent;
        w.mode = wmode::park;
        a.call([&] { call_slot(backend, chunked, 5, proxy, span.get()); });
    }
    void run(std::size_t i, agent& on) {
        on.call([&] { w.parked->run(i); });
    }
    void finish(chan kind, agent& on, std::exception_ptr error = {}) {
        on.call([&] { w.parked->finish(kind, error); });
    }
    std::vector<std::thread::id> enter_agents() const {
        std::vector<std::thread::id> out;
        for (auto& ev : w.log.snapshot())
            if (ev.what == "execute-enter") out.push_back(ev.agent);
        return out;
    }
};

TEST(Stage2HeldoutE2, B_E2_10_ParkedCustomizationSuccess) {
    {
        parked_slot s{true};
        ASSERT_TRUE(s.w.parked);
        ASSERT_EQ(s.w.requests.at(0).shape, 3u);
        s.run(2, s.b);
        s.run(0, s.a);
        s.run(1, s.b);
        s.finish(chan::value, s.a);
        EXPECT_EQ(s.w.log.entered(), (std::vector<interval>{{4, 5}, {0, 2}, {2, 4}}));
        EXPECT_EQ(s.enter_agents(), (std::vector{s.b.id(), s.a.id(), s.b.id()}));
        expect_one_terminal(s.w.log, chan::value);
        EXPECT_EQ(s.w.log.terminal().agent, s.a.id());
    }
    {
        parked_slot s{false};
        ASSERT_TRUE(s.w.parked);
        ASSERT_EQ(s.w.requests.at(0).shape, 5u);
        s.run(2, s.b);
        s.run(0, s.a);
        s.run(1, s.b);
        s.run(3, s.a);
        s.run(4, s.b);
        s.finish(chan::value, s.a);
        EXPECT_EQ(s.w.log.entered(), (std::vector<interval>{{2, 3}, {0, 1}, {1, 2}, {3, 4}, {4, 5}}));
        EXPECT_EQ(s.enter_agents(), (std::vector{s.b.id(), s.a.id(), s.b.id(), s.a.id(), s.b.id()}));
        expect_one_terminal(s.w.log, chan::value);
        EXPECT_EQ(s.w.log.terminal().agent, s.a.id());
    }
}

TEST(Stage2HeldoutE2, B_E2_10_ParkedCustomizationErrorStoppedAndOverlap) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        {
            parked_slot s{chunked};
            ASSERT_TRUE(s.w.parked);
            s.run(1, s.a);
            s.finish(chan::error, s.b, std::make_exception_ptr(tagged_logic("o3", 101)));
            EXPECT_EQ(s.w.log.entered().size(), 1u);
            expect_one_terminal(s.w.log, chan::error);
            expect_payload<tagged_logic>(s.w.log.terminal().error, 101, "o3");
        }
        {
            parked_slot s{chunked};
            ASSERT_TRUE(s.w.parked);
            s.finish(chan::stopped, s.b);
            EXPECT_TRUE(s.w.log.entered().empty());
            expect_one_terminal(s.w.log, chan::stopped);
        }
        {
            parked_slot s{chunked};
            ASSERT_TRUE(s.w.parked);
            const std::size_t items = chunked ? 3 : 5;
            std::mutex mutex;
            std::condition_variable cv;
            bool inside = false, release = false;
            s.proxy.in_execute = [&](std::size_t b, std::size_t) {
                if (b != 0) return;
                std::unique_lock lock(mutex);
                inside = true;
                cv.notify_all();
                cv.wait(lock, [&] { return release; });
            };
            for (std::size_t i = 1; i < items; ++i) s.run(i, s.b);
            s.a.post([&] { s.w.parked->run(0); });
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [&] { return inside; });
                EXPECT_EQ(s.w.log.count("terminal"), 0u);
                release = true;
                cv.notify_all();
            }
            s.a.wait(); // the held execute has returned
            EXPECT_EQ(s.w.log.count("execute-exit"), items);
            s.finish(chan::value, s.b);
            expect_one_terminal(s.w.log, chan::value);
            std::set<interval> unique;
            for (auto& range : s.w.log.entered()) EXPECT_TRUE(unique.insert(range).second);
        }
    }
}

#endif // FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// B-E2-11: [exec.par.scheduler]/6; T3 O4; T6 J-T6-6, X-1, X-2, X-3.
// The proxy, its span and the last external owner of the eraser share one
// heap block that the proxy's terminal-entry action destroys. The
// address-sanitizer observation belongs to the owner's asan lane.
template<class Sch>
struct heap_block {
    aligned_span span;
    RecProxy proxy;
    std::optional<ex::task_scheduler> owner;
    heap_block(oplog& log, Sch sch) : proxy(log), owner(std::in_place, std::move(sch)) {}
};

TEST(Stage2HeldoutE2, B_E2_11_ProxyReleasesEverythingInTerminal_Default) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(chunked);
        world w;
        auto block = std::make_unique<heap_block<WSch<>>>(w.log, WSch<>{&w});
        auto* backend = backend_of(*block->owner).get(); // no extra owner is kept
        block->proxy.at_terminal = [&block] { block.reset(); };
        call_slot(*backend, chunked, 5, block->proxy, block->span.get());
        EXPECT_FALSE(block);
        expect_slot_arithmetic(w.log, chunked, 5);
        expect_one_terminal(w.log, chan::value);
    }
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
TEST(Stage2HeldoutE2, B_E2_11_ProxyReleasesEverythingInTerminal_Parked) {
    for (bool chunked : {true, false}) {
        for (chan kind : {chan::value, chan::error, chan::stopped}) {
            SCOPED_TRACE(testing::Message() << "chunked=" << chunked << " kind=" << static_cast<int>(kind));
            world w;
            w.res = resource::two_agent;
            w.mode = wmode::park;
            agent a, b;
            using sch = WSch<RecW<hb>>;
            auto block = std::make_unique<heap_block<sch>>(w.log, sch{&w});
            auto* backend = backend_of(*block->owner).get();
            block->proxy.at_terminal = [&block] { block.reset(); };
            a.call([&] { call_slot(*backend, chunked, 5, block->proxy, block->span.get()); });
            ASSERT_TRUE(w.parked);
            if (kind == chan::value) {
                const auto count = w.requests.at(0).shape;
                a.call([&] {
                    for (std::size_t i = 0; i < count; ++i) w.parked->run(i);
                });
            }
            auto error = kind == chan::error ? std::make_exception_ptr(tagged_logic("x", 111)) : nullptr;
            b.call([&] { w.parked->finish(kind, error); });
            EXPECT_FALSE(block);
            expect_one_terminal(w.log, kind);
            // (c): the wrapped operation is destroyed before the proxy terminal.
            const auto destroyed = w.log.index_of("wterm-destroyed");
            ASSERT_GE(destroyed, 0);
            EXPECT_LT(destroyed, w.log.index_of("terminal"));
        }
    }
}
#endif

// B-E2-12: T3 Q1, O5: the recorded off-resource limit. It pins the documented
// behaviour; it is not a conformance claim.
TEST(Stage2HeldoutE2, B_E2_12_OffResourceEntryRecordedLimit) {
    for (bool chunked : {true, false}) {
        for (std::size_t n : {0u, 5u}) {
            SCOPED_TRACE(testing::Message() << "chunked=" << chunked << " n=" << n);
            world w;
            w.res = resource::queue;
            ex::task_scheduler ts{WSch<>{&w}};
            auto backend = backend_of(ts);
            RecProxy proxy{w.log};
            aligned_span span;
            call_slot(*backend, chunked, n, proxy, span.get());
            expect_slot_arithmetic(w.log, chunked, n);
            expect_one_terminal(w.log, chan::value);
            expect_all_on(w.log, std::this_thread::get_id());
            EXPECT_TRUE(w.items.empty());
            EXPECT_EQ(w.enqueues.load(), 0u);
        }
    }
}

struct span_case {
    const char* name;
    std::span<std::byte> span;
    bool spills;
};

// The test's own storage uses a second, unrelated allocator (ID 8).
struct span_bank {
    std::vector<std::byte, IdAlloc<std::byte>> storage{65536 + 2 * alignof(std::max_align_t),
                                                       IdAlloc<std::byte>{8}};
    std::byte* aligned() {
        void* p = storage.data();
        std::size_t space = storage.size();
        return static_cast<std::byte*>(std::align(alignof(std::max_align_t), 65536 + 1, p, space));
    }
    std::array<span_case, 5> cases() {
        auto* p = aligned();
        return {span_case{"B-1", {p, 65536}, false},
                span_case{"B-2", {p, 1}, true},
                span_case{"B-3", {p + 1, 2}, true},
                span_case{"B-4", {p + 1, 65536}, false},
                span_case{"B-5", {}, true}};
    }
};

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// B-E2-13: T3 J-T3-4, F1-F4; T6 B-P1 to B-P3; Decision 6. M3 only: on M1 and
// M2 the slots form a request (B-E2-04, B-E2-14).
TEST(Stage2HeldoutE2, B_E2_13_PolicyFreeSerialLoopConsultsNothing) {
    for (int variant : {1, 2, 3, 4, 5}) {
        for (bool chunked : {true, false}) {
            for (std::size_t n : {0u, 1u, 5u}) {
                SCOPED_TRACE(testing::Message() << "variant=" << variant << " chunked=" << chunked << " n=" << n);
                world w;
                ex::task_scheduler ts{WSch<RecW<hb | hc | hu>>{&w}, IdAlloc<std::byte>{7}};
                auto backend = backend_of(ts);
                RecProxy proxy{w.log};
                aligned_span span;
                std::byte one[1]{};
                std::span<std::byte> given = span.get();
                if (variant == 2) given = {};
                if (variant == 3) given = one;
                std::inplace_stop_source source;
                if (variant >= 4) {
                    proxy.answer = true;
                    proxy.token = source.get_token();
                }
                if (variant == 4) source.request_stop();
                if (variant == 5) proxy.in_execute = [&](std::size_t, std::size_t) { source.request_stop(); };
                const auto entry = stats_of(7).allocations;
                unsigned at_terminal = 0;
                proxy.at_terminal = [&] { at_terminal = stats_of(7).allocations; };
                const auto global = global_allocations([&] { call_slot(*backend, chunked, n, proxy, given); });
                expect_slot_arithmetic(w.log, chunked, n);
                expect_one_terminal(w.log, chan::value);
                EXPECT_EQ(w.requests_total(), 0u);
                EXPECT_EQ(w.wterm_starts, 0u);
                EXPECT_EQ(at_terminal, entry);
                if (global) EXPECT_EQ(*global, 0u) << "T6 B-P1: zero slot allocations";
            }
        }
    }
}

#else

// B-E2-14: constructor remark of [exec.task.scheduler]; T6 B-1 to B-5, X-1.
// Not applicable on M3 (B-E2-13).
TEST(Stage2HeldoutE2, B_E2_14_WhereTheWrappedOperationLives) {
    span_bank bank;
    for (auto& c : bank.cases()) {
        for (bool chunked : {true, false}) {
            SCOPED_TRACE(testing::Message() << c.name << " chunked=" << chunked);
            world w;
            ex::task_scheduler ts{WSch<RecW<hb>>{&w}, IdAlloc<std::byte>{7}};
            auto backend = backend_of(ts);
            RecProxy proxy{w.log};
            const auto entry = stats_of(7);
            const auto other = stats_of(8);
            alloc_stats at_terminal;
            proxy.at_terminal = [&] { at_terminal = stats_of(7); };
            const auto global = global_allocations([&] { call_slot(*backend, chunked, 5, proxy, c.span); });
            expect_slot_arithmetic(w.log, chunked, 5);
            expect_one_terminal(w.log, chan::value);
            EXPECT_EQ(at_terminal.allocations - entry.allocations, c.spills ? 1u : 0u);
            EXPECT_EQ(at_terminal.deallocations - entry.deallocations, c.spills ? 1u : 0u);
            EXPECT_EQ(at_terminal.outstanding(), entry.outstanding());
            // No other allocator is charged: the test's own allocator is not, and
            // every global allocation of the slot call is the one made through ID 7.
            EXPECT_EQ(stats_of(8).allocations, other.allocations);
            if (global) EXPECT_EQ(*global, c.spills ? 1u : 0u);
        }
    }
}

// B-E2-15: T6 J-T6-5, J-T6-7, F-5, B-6 to B-9.
enum class failure_point { handler, handler_empty_span, connect_in_span, spill_allocation, connect_after_spill };

void formation_failure(failure_point point, bool listed) {
    span_bank bank;
    const auto all = bank.cases();
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(testing::Message() << "point=" << static_cast<int>(point) << " listed=" << listed
                                        << " chunked=" << chunked);
        world w;
        ex::task_scheduler ts{WSch<RecW<hb>>{&w}, IdAlloc<std::byte>{7}};
        auto backend = backend_of(ts);
        RecProxy proxy{w.log};
        auto thrown = listed ? std::make_exception_ptr(tagged_alloc(150))
                             : std::make_exception_ptr(tagged_logic("f", 151));
        auto span = all[0].span; // B-1
        switch (point) {
        case failure_point::handler: w.handler_throw = thrown; break;
        case failure_point::handler_empty_span:
            w.handler_throw = thrown;
            span = all[4].span;
            break;
        case failure_point::connect_in_span: w.connect_throw = thrown; break;
        case failure_point::spill_allocation:
            stats_of(7).fail_next = thrown;
            span = all[4].span; // B-5
            break;
        case failure_point::connect_after_spill:
            w.connect_throw = thrown;
            span = all[4].span;
            break;
        }
        const auto entry = stats_of(7);
        alloc_stats at_terminal;
        proxy.at_terminal = [&] { at_terminal = stats_of(7); };
        // The slot returns normally: it is noexcept.
        const auto global = global_allocations([&] { call_slot(*backend, chunked, 5, proxy, span); });
        if (global) {
            EXPECT_EQ(*global, at_terminal.allocations - entry.allocations)
                << "an allocation that the eraser's allocator did not make";
        }
        EXPECT_EQ(w.wterm_starts, 0u);
        EXPECT_EQ(w.log.count("execute-enter"), 0u);
        expect_one_terminal(w.log, chan::error);
        const auto terminal = w.log.terminal();
        EXPECT_EQ(terminal.agent, std::this_thread::get_id());
        if (listed) expect_payload<tagged_alloc>(terminal.error, 150);
        else expect_payload<tagged_logic>(terminal.error, 151, "f");
#if !defined(_MSC_VER)
        EXPECT_EQ(caught_address(terminal.error), caught_address(thrown));
#endif
        EXPECT_EQ(at_terminal.outstanding(), entry.outstanding());
        if (point != failure_point::handler_empty_span) {
            // The handler runs inside connect; with an empty span the number of
            // allocations made before it throws is not signed, only the balance.
            const unsigned expected = point == failure_point::connect_after_spill ? 1u : 0u;
            EXPECT_EQ(at_terminal.allocations - entry.allocations, expected);
            EXPECT_EQ(at_terminal.deallocations - entry.deallocations, expected);
        }
        stats_of(7).fail_next = nullptr;
    }
}

// T6 B-6 literally: the request sender's own construction fails, before any
// storage is chosen. The backend's private configuration is the seam for it.
struct throwing_request : tsd::__bulk_config {
    static inline std::exception_ptr armed;
    template<class Sch, class Item>
    static auto __make_request(Sch& sch, std::size_t count, Item item) {
        if (armed) std::rethrow_exception(armed);
        return tsd::__bulk_config::__make_request(sch, count, item);
    }
};

void request_formation_failure(bool listed) {
    for (bool chunked : {true, false}) {
        SCOPED_TRACE(testing::Message() << "request formation, listed=" << listed << " chunked=" << chunked);
        world w;
        using sch = WSch<RecW<hb>>;
        tsd::__backend_for<sch, IdAlloc<std::byte>, throwing_request> backend{sch{&w}, IdAlloc<std::byte>{7}};
        RecProxy proxy{w.log};
        auto thrown = listed ? std::make_exception_ptr(tagged_alloc(152))
                             : std::make_exception_ptr(tagged_logic("r", 153));
        throwing_request::armed = thrown;
        const auto entry = stats_of(7);
        alloc_stats at_terminal;
        proxy.at_terminal = [&] { at_terminal = stats_of(7); };
        // The empty span: a spill would be needed.
        const auto global = global_allocations([&] { call_slot(backend, chunked, 5, proxy, {}); });
        throwing_request::armed = nullptr;
        if (global) EXPECT_EQ(*global, 0u);
        EXPECT_EQ(w.requests_total(), 0u);
        EXPECT_EQ(w.wterm_starts, 0u);
        EXPECT_EQ(w.log.count("execute-enter"), 0u);
        expect_one_terminal(w.log, chan::error);
        const auto terminal = w.log.terminal();
        EXPECT_EQ(terminal.agent, std::this_thread::get_id());
        if (listed) expect_payload<tagged_alloc>(terminal.error, 152);
        else expect_payload<tagged_logic>(terminal.error, 153, "r");
        EXPECT_EQ(at_terminal.allocations, entry.allocations) << "no storage is taken";
        EXPECT_EQ(at_terminal.deallocations, entry.deallocations);
    }
}

TEST(Stage2HeldoutE2, B_E2_15_FormationFailureGoesToSetError) {
    for (bool listed : {true, false}) {
        formation_failure(failure_point::handler, listed);             // B-6, the manifest's fixture
        formation_failure(failure_point::handler_empty_span, listed);  // B-6, with nothing to place it in
        request_formation_failure(listed);                             // B-6, T6's own failure point
        formation_failure(failure_point::connect_in_span, listed);     // B-7
        formation_failure(failure_point::spill_allocation, listed);    // B-8: IdAlloc throws what it is armed with
        formation_failure(failure_point::connect_after_spill, listed); // B-9
    }
}

#endif // FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

} // namespace
} // namespace q2e2
