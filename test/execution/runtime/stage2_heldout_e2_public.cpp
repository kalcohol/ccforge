// HELDOUT-B part E2 (B-E2-16 to B-E2-30): the task-domain transform through
// the public CPOs. Not applicable on M3 (no public bulk call exists there),
// except the ordinary schedule(ts) signatures of B-E2-25.
//
// TS-14 participation follows the later signed amendment T2-TS14-AMEND-E22b
// (R-TS14, D-TS14), which replaced K-TS4's literal sender_in.
#include "stage2_heldout_e2_support.hpp"

#include <barrier>

namespace q2e2 {
namespace {
struct Dat;
struct Trk;
struct TrkNC;
struct MO;
} // namespace
template<> struct tname<Dat> { static constexpr const char* value = "Dat"; };
template<> struct tname<Trk> { static constexpr const char* value = "Trk"; };
template<> struct tname<TrkNC> { static constexpr const char* value = "TrkNC"; };
template<> struct tname<MO> { static constexpr const char* value = "MO"; };
namespace {

// B-E2-25, the part that applies in every mode: ordinary schedule(ts) is
// unchanged by E2 (TS-13.4).
struct probe_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    struct sender {
        using sender_concept = ex::sender_tag;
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
        probe_scheduler get_env() const noexcept { return {}; }
    };
    sender schedule() const noexcept { return {}; }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const probe_scheduler&) const noexcept = default;
};
using ts_schedule_sender = decltype(ex::schedule(std::declval<ex::task_scheduler&>()));
static_assert(exactly_signatures<ex::completion_signatures_of_t<ts_schedule_sender, E0>, ex::set_value_t()>);
static_assert(exactly_signatures<ex::completion_signatures_of_t<ts_schedule_sender, Est>,
                                 ex::set_value_t(), ex::set_stopped_t()>);

TEST(Stage2HeldoutE2, B_E2_25_OrdinaryScheduleSignaturesUnchanged) {
    ex::task_scheduler ts{probe_scheduler{}};
    outcome o;
    auto op = ex::connect(ex::schedule(ts), rcv<>{&o});
    ex::start(op);
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_EQ(o.kind, chan::value);
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

enum { a_bulk = 0, a_chunked = 1, a_unchunked = 2 };

template<int A, class S, class P, class Shape, class F>
auto bulk_of(S&& child, const P& policy, Shape shape, F work) {
    if constexpr (A == a_bulk) return ex::bulk(std::forward<S>(child), policy, shape, std::move(work));
    else if constexpr (A == a_chunked) return ex::bulk_chunked(std::forward<S>(child), policy, shape, std::move(work));
    else return ex::bulk_unchunked(std::forward<S>(child), policy, shape, std::move(work));
}

template<bool Nothrow, int A>
using idx_for = std::conditional_t<A == a_chunked, Idx2<Nothrow>, Idx1<Nothrow>>;

template<unsigned H>
ex::task_scheduler make_ts(world& w) { return ex::task_scheduler{WSch<RecW<H>>{&w}}; }

// The k seam: a fixed chunk size of min(K, n). The chunked slot is the only
// caller of the chunk size, and it passes the count it was entered with, so
// the record also tells which slot a submission entered and with what count
// (for a nonzero count; a zero count asks for no chunk size).
template<std::size_t K>
struct grain : tsd::__bulk_config {
    static inline std::vector<std::size_t> chunked_entries;
    static std::size_t __chunk_size(std::size_t n) noexcept {
        chunked_entries.push_back(n);
        return (std::min)(K, n);
    }
};

template<unsigned H, std::size_t K>
ex::task_scheduler make_ts_k(world& w) {
    using sch = WSch<RecW<H>>;
    return erase_backend(std::make_shared<tsd::__backend_for<sch, std::allocator<void>, grain<K>>>(
        sch{&w}, std::allocator<void>{}));
}

// Constructs an immovable operation state in place (guaranteed elision).
template<class F>
struct elide {
    F make;
    operator decltype(std::declval<F&>()())() { return make(); }
};
template<class F>
elide(F) -> elide<F>;

template<class S, class R>
void run_now(S&& sender, R receiver) {
    auto op = ex::connect(std::forward<S>(sender), std::move(receiver));
    ex::start(op);
}

struct fire_void {
    template<class R> void operator()(R& r) noexcept { ex::set_value(std::move(r)); }
};
using void_child = TsChild<ex::completion_signatures<ex::set_value_t()>, fire_void>;

// ---- B-E2-16: participation, decay construction and noexcept of the tagged transform. ----
struct ThrowCopyF {
    static inline int copies = 0;
    static inline int armed = 0;
    ThrowCopyF() = default;
    ThrowCopyF(const ThrowCopyF&) {
        if (armed) throw int{armed};
        ++copies;
    }
    ThrowCopyF(ThrowCopyF&&) noexcept = default;
    template<class... Args>
    void operator()(Args&&...) noexcept {}
};

template<class S, class Env>
concept task_transformable = requires(S&& s, const Env& env) {
    TD::transform_sender(ex::set_value, std::forward<S>(s), env);
};

template<class S, class Env>
concept start_transformable = requires(S&& s, const Env& env) {
    TD::transform_sender(ex::start, std::forward<S>(s), env);
};
template<class S, class Env>
concept untagged_transformable = requires(S&& s, const Env& env) {
    TD::transform_sender(std::forward<S>(s), env);
};

template<int A>
void transform_participation() {
    world w;
    ex::task_scheduler ts{WSch<>{&w}};
    auto b = bulk_of<A>(ex::schedule(ts), ex::seq, 3, ThrowCopyF{});
    using B = decltype(b);
    // K-TS1, K-TS5: well-formed for an lvalue and an rvalue, a prvalue sender.
    static_assert(task_transformable<B&, E0>);
    static_assert(task_transformable<B, E0>);
    static_assert(!std::is_reference_v<decltype(TD::transform_sender(ex::set_value, b, E0{}))>);
    static_assert(!std::is_reference_v<decltype(TD::transform_sender(ex::set_value, std::move(b), E0{}))>);
    static_assert(ex::sender<decltype(TD::transform_sender(ex::set_value, b, E0{}))>);
    // J-T2-5, K-TS6.
    static_assert(!noexcept(TD::transform_sender(ex::set_value, b, E0{})));
    static_assert(noexcept(TD::transform_sender(ex::set_value, std::move(b), E0{})));

    ThrowCopyF::copies = 0;
    auto from_lvalue = TD::transform_sender(ex::set_value, b, E0{});
    EXPECT_EQ(ThrowCopyF::copies, 1);
    ThrowCopyF::copies = 0;
    outcome still;
    run_now(b, rcv<>{&still}); // b is left usable
    EXPECT_EQ(still.kind, chan::value);
    ThrowCopyF::copies = 0;
    auto from_rvalue = TD::transform_sender(ex::set_value, std::move(b), E0{});
    EXPECT_EQ(ThrowCopyF::copies, 0);
    outcome o1, o2;
    run_now(std::move(from_lvalue), rcv<>{&o1});
    run_now(std::move(from_rvalue), rcv<>{&o2});
    EXPECT_EQ(o1.kind, chan::value);
    EXPECT_EQ(o2.kind, chan::value);

    // The lvalue rejection, shown with a move-only child (amendment row 14, 15).
    using mo_child = TsChild<ex::completion_signatures<ex::set_value_t()>, fire_void, false>;
    auto m = bulk_of<A>(mo_child{ts}, ex::seq, 3, ThrowCopyF{});
    static_assert(!task_transformable<decltype(m)&, E0>);
    static_assert(task_transformable<decltype(m), E0>);
    outcome o3;
    run_now(std::move(m), rcv<>{&o3});
    EXPECT_EQ(o3.kind, chan::value);
}

struct nothing {
    void operator()() const noexcept {}
};

TEST(Stage2HeldoutE2, B_E2_16_TransformParticipationAndNoexcept) {
    transform_participation<a_chunked>();
    transform_participation<a_unchunked>();
    // K-TS3: other tags, the start tag and the untagged form do not participate.
    world w;
    ex::task_scheduler ts{WSch<>{&w}};
    auto k = ex::bulk(ex::schedule(ts), ex::seq, 3, ThrowCopyF{});
    auto t = ex::then(ex::schedule(ts), nothing{});
    auto b = ex::bulk_chunked(ex::schedule(ts), ex::seq, 3, ThrowCopyF{});
    static_assert(!task_transformable<decltype(k)&, E0>);
    static_assert(!task_transformable<decltype(t)&, E0>);
    static_assert(!start_transformable<decltype(b)&, E0>);
    static_assert(!untagged_transformable<decltype(b)&, E0>);
    static_assert(task_transformable<decltype(b)&, E0>);
    (void)k;
    (void)t;
}

// ---- B-E2-17: K-TS4 as replaced by R-TS14 (amendment rows 1, 2, 12). ----
struct Key {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct EnvOk {
    int query(Key) const noexcept { return 1; }
};
// A non-forwarding key: FWD-ENV-T hides it from the child (R4 (a)).
struct LocalKey {};
struct EnvLocal {
    int query(LocalKey) const noexcept { return 1; }
};

template<class K>
struct KeyChild {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler ts;
    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept { ex::set_value(std::move(receiver)); }
    };
    template<class Self, class Env>
        requires requires(const Env& env) { env.query(K{}); }
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t()> { return {}; }
    ts_attrs get_env() const noexcept { return {ts}; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> { return {std::move(receiver)}; }
};

template<int A>
void needs_signatures() {
    world w;
    calls log;
    ex::task_scheduler ts{WSch<>{&w}};
    auto b = bulk_of<A>(KeyChild<Key>{ts}, ex::seq, 3, idx_for<true, A>{&log});
    using B = decltype(b);
    static_assert(!task_transformable<B, E0>);
    static_assert(task_transformable<B, EnvOk>);
    static_assert(!ex::sender_in<B, E0>);
    static_assert(ex::sender_in<B, EnvOk>);
    static_assert(!requires(B s, rcv<E0> r) { ex::connect(std::move(s), std::move(r)); });
    static_assert(requires(B s, rcv<EnvOk> r) { ex::connect(std::move(s), std::move(r)); });
    // The query terminates and is stable.
    static_assert(std::same_as<ex::completion_signatures_of_t<B, EnvOk>, ex::completion_signatures_of_t<B, EnvOk>>);
    static_assert(has_signature<ex::set_value_t(), ex::completion_signatures_of_t<B, EnvOk>>);
    outcome o;
    run_now(std::move(b), rcv<EnvOk>{&o});
    EXPECT_EQ(o.kind, chan::value);
    EXPECT_EQ(o.completions.load(), 1);
    if (A == a_chunked) EXPECT_EQ(log.pairs(), (std::vector<interval>{{0, 3}}));
    else EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{0, 1, 2}));

    // R-TS14 R4 (a): the child is asked in FWD-ENV-T(Env). A child that needs a
    // non-forwarding query has no signatures there, so the transform declines.
    auto hidden = bulk_of<A>(KeyChild<LocalKey>{ts}, ex::seq, 3, idx_for<true, A>{&log});
    static_assert(!task_transformable<decltype(hidden), EnvLocal>);
    static_assert(!ex::sender_in<decltype(hidden), EnvLocal>);
}

TEST(Stage2HeldoutE2, B_E2_17_TransformNeedsChildSignatures) {
    needs_signatures<a_chunked>();
    needs_signatures<a_unchunked>();
}

// ---- B-E2-18: the contextual scheduler decides (TS-1, TS-2, TS-12). ----
template<class Attrs>
struct AttrChild {
    using sender_concept = ex::sender_tag;
    Attrs attrs;
    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept { ex::set_value(std::move(receiver)); }
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t()> { return {}; }
    Attrs get_env() const noexcept { return attrs; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> { return {std::move(receiver)}; }
};

struct domain_only_attrs {
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};
struct other_scheduler_attrs {
    WSch<> other;
    template<class... Envs>
    WSch<> query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept { return other; }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};

template<int A>
void contextual_scheduler(bool fixed) {
    SCOPED_TRACE(testing::Message() << "A=" << A << (fixed ? " k seam at 2" : " default chunk size"));
    world w1, w2, other;
    w1.id = 1;
    w2.id = 2;
    auto ts1 = fixed ? make_ts_k<hb, 2>(w1) : make_ts<hb>(w1);
    auto ts2 = fixed ? make_ts_k<hb, 2>(w2) : make_ts<hb>(w2);
    using F = idx_for<false, A>;
    {
        calls log;
        auto none = bulk_of<A>(AttrChild<domain_only_attrs>{}, ex::par, 4, F{&log});
        auto wrong = bulk_of<A>(AttrChild<other_scheduler_attrs>{{WSch<>{&other}}}, ex::par, 4, F{&log});
        auto good = bulk_of<A>(AttrChild<ts_attrs>{{ts1}}, ex::par, 4, F{&log});
        static_assert(!ex::sender_in<decltype(none), E0>);  // TS-1
        static_assert(!ex::sender_in<decltype(wrong), E0>); // TS-2
        // R-TS14 row 11: the direct call participates; its result has no signatures.
        static_assert(task_transformable<decltype(none), E0>);
        static_assert(task_transformable<decltype(wrong), E0>);
        static_assert(!ex::sender_in<decltype(TD::transform_sender(ex::set_value, std::move(none), E0{})), E0>);
        static_assert(!ex::sender_in<decltype(TD::transform_sender(ex::set_value, std::move(wrong), E0{})), E0>);
        static_assert(ex::sender_in<decltype(good), E0>);
        static_assert(!requires(decltype(none) s, rcv<> r) { ex::connect(std::move(s), std::move(r)); });
        static_assert(!requires(decltype(wrong) s, rcv<> r) { ex::connect(std::move(s), std::move(r)); });
        static_assert(requires(decltype(good) s, rcv<> r) { ex::connect(std::move(s), std::move(r)); });
    }
    const auto reset = [&] {
        w1.requests.clear();
        w2.requests.clear();
        w1.v_bulk = w2.v_bulk = 0;
        grain<2>::chunked_entries.clear();
    };
    const auto check = [&](world& used, world& idle, const calls& log, const outcome& o) {
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(used.requests_total(), 1u) << "one request on the eraser the child names";
        EXPECT_EQ(idle.requests_total(), 0u) << "none on the other eraser";
        EXPECT_EQ(used.wterm_starts, idle.wterm_starts + 1);
        ASSERT_EQ(used.requests.size(), 1u);
        if (A == a_chunked) {
            // The request's shape is the chunk count; the unchunked slot would ask for 4.
            EXPECT_EQ(log.size(), used.requests[0].shape);
            expect_chunk_rule(log.pairs(), 4);
            if (fixed) {
                EXPECT_EQ(used.requests[0].shape, 2u);
                EXPECT_EQ(log.pairs(), (std::vector<interval>{{0, 2}, {2, 4}}));
                EXPECT_EQ(grain<2>::chunked_entries, (std::vector<std::size_t>{4})) << "the chunked slot, once, with 4";
            }
        } else {
            EXPECT_EQ(used.requests[0].shape, 4u);
            EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{0, 1, 2, 3}));
            if (fixed) EXPECT_TRUE(grain<2>::chunked_entries.empty()) << "the chunked slot is not entered";
        }
    };
    for (int which : {1, 2}) {
        SCOPED_TRACE(which);
        reset();
        w1.wterm_starts = w2.wterm_starts = 0;
        calls log;
        outcome o;
        run_now(bulk_of<A>(AttrChild<ts_attrs>{{which == 1 ? ts1 : ts2}}, ex::par, 4, F{&log}), rcv<>{&o});
        check(which == 1 ? w1 : w2, which == 1 ? w2 : w1, log, o);
    }
    {
        SCOPED_TRACE("schedule(ts1) as the child");
        reset();
        w1.wterm_starts = w2.wterm_starts = 0;
        calls log;
        outcome o;
        run_now(bulk_of<A>(ex::schedule(ts1), ex::par, 4, F{&log}), rcv<>{&o});
        check(w1, w2, log, o);
    }
}

TEST(Stage2HeldoutE2, B_E2_18_ContextualSchedulerDecides) {
    for (bool fixed : {false, true}) {
        contextual_scheduler<a_chunked>(fixed);
        contextual_scheduler<a_unchunked>(fixed);
    }
}

// ---- B-E2-19: dispatch by policy (J-T2-2 (b), a recorded deviation). ----
struct fire_string {
    template<class R> void operator()(R& r) noexcept { ex::set_value(std::move(r), std::string("d")); }
};
using string_child = TsChild<ex::completion_signatures<ex::set_value_t(std::string)>, fire_string>;

struct arm_log {
    std::vector<std::string> labels;
    std::vector<interval> ranges;
    std::set<const void*> datums;
    template<class... D>
    void add(const char* label, std::size_t b, std::size_t e, D&... d) {
        labels.emplace_back(label);
        ranges.emplace_back(b, e);
        (datums.insert(std::addressof(d)), ...);
    }
    std::size_t count(const std::string& label) const {
        return static_cast<std::size_t>(std::count(labels.begin(), labels.end(), label));
    }
};

// Shape = unsigned char (T5 J-T5-5, the four task arms).
struct ArmChunked {
    arm_log* log;
    void operator()(int&& b, unsigned char& e, auto&... d) { log->add("LIT", static_cast<std::size_t>(b), e, d...); }
    void operator()(std::size_t& b, std::size_t& e, auto&... d) { log->add("SPI", b, e, d...); }
    void operator()(unsigned char&& b, unsigned char&& e, auto&... d) { log->add("SER", b, e, d...); }
};
struct ArmUnchunked {
    arm_log* log;
    void operator()(std::size_t& i, auto&... d) { log->add("SPI", i, i + 1, d...); }
    void operator()(unsigned char& i, auto&... d) { log->add("LOOP", i, i + 1u, d...); }
    void operator()(unsigned char&& i, auto&... d) { log->add("SER", i, i + 1u, d...); }
};
// Shape = std::size_t: the category control.
struct CatChunked {
    arm_log* log;
    void operator()(std::size_t& b, std::size_t& e, auto&... d) { log->add("LV", b, e, d...); }
    void operator()(int&& b, std::size_t& e, auto&... d) { log->add("LIT", static_cast<std::size_t>(b), e, d...); }
    void operator()(std::size_t&& b, std::size_t&& e, auto&... d) { log->add("RR", b, e, d...); }
};
struct CatUnchunked {
    arm_log* log;
    void operator()(std::size_t& i, auto&... d) { log->add("LV", i, i + 1, d...); }
    void operator()(std::size_t&& i, auto&... d) { log->add("RV", i, i + 1, d...); }
};

void expect_request_policy(const request_info& info) {
    EXPECT_TRUE(info.policy_par);
#if !FORGE_TEST_EXPECT_POLICY_COPYABLE
    EXPECT_EQ(info.policy_address, static_cast<const void*>(&ex::par));
#endif
}

template<class P>
void dispatch_by_policy(const P& policy, bool parallel) {
    for (bool fixed : {false, true}) {
        SCOPED_TRACE(fixed ? "k seam at 2" : "default chunk size");
        {
            world w;
            auto ts = fixed ? make_ts_k<hb, 2>(w) : make_ts<hb>(w);
            grain<2>::chunked_entries.clear();
            arm_log log;
            outcome o;
            run_now(ex::bulk_chunked(string_child{ts}, policy, static_cast<unsigned char>(5), ArmChunked{&log}),
                    rcv<>{&o});
            ASSERT_EQ(w.requests.size(), 1u) << "exactly one request";
            expect_request_policy(w.requests[0]);
            if (parallel) {
                const auto c = w.requests[0].shape;
                EXPECT_GE(c, 1u);
                EXPECT_LE(c, 5u);
                EXPECT_EQ(log.count("SPI"), c);
                EXPECT_EQ(log.labels.size(), c);
                expect_chunk_rule(log.ranges, 5);
                if (fixed) {
                    // TS-4p: the chunked slot is entered once with the shape.
                    EXPECT_EQ(grain<2>::chunked_entries, (std::vector<std::size_t>{5}));
                    EXPECT_EQ(log.ranges, (std::vector<interval>{{0, 2}, {2, 4}, {4, 5}}));
                }
            } else {
                EXPECT_EQ(w.requests[0].shape, 1u);
                EXPECT_EQ(log.labels, (std::vector<std::string>{"LIT"}));
                EXPECT_EQ(log.ranges, (std::vector<interval>{{0, 5}}));
                // TS-4s, J-T2-2 (b): the chunked slot is entered once with 1.
                if (fixed) EXPECT_EQ(grain<2>::chunked_entries, (std::vector<std::size_t>{1}));
            }
            EXPECT_EQ(log.count("SER"), 0u);
            EXPECT_EQ(log.datums.size(), 1u) << "one address per run";
            EXPECT_EQ(o.completions.load(), 1);
            EXPECT_EQ(o.types, (std::vector<std::string>{"string&&"}));
            EXPECT_EQ(o.text, "d");
        }
        {
            world w;
            auto ts = fixed ? make_ts_k<hb, 2>(w) : make_ts<hb>(w);
            grain<2>::chunked_entries.clear();
            arm_log log;
            outcome o;
            run_now(ex::bulk_unchunked(string_child{ts}, policy, static_cast<unsigned char>(5), ArmUnchunked{&log}),
                    rcv<>{&o});
            ASSERT_EQ(w.requests.size(), 1u) << "exactly one request";
            expect_request_policy(w.requests[0]);
            EXPECT_EQ(w.requests[0].shape, parallel ? 5u : 1u);
            EXPECT_EQ(log.labels, std::vector<std::string>(5, parallel ? "SPI" : "LOOP"));
            EXPECT_EQ(log.ranges, (std::vector<interval>{{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}}));
            // TS-5p, TS-5s, TS-10: the policy never selects the chunked slot.
            if (fixed) EXPECT_TRUE(grain<2>::chunked_entries.empty());
            EXPECT_EQ(log.datums.size(), 1u) << "one address per run";
            EXPECT_EQ(o.completions.load(), 1);
            EXPECT_EQ(o.types, (std::vector<std::string>{"string&&"}));
            EXPECT_EQ(o.text, "d");
        }
    }
    // The category control, Shape = std::size_t.
    {
        world w;
        auto ts = make_ts<hb>(w);
        arm_log log;
        outcome o;
        run_now(ex::bulk_chunked(string_child{ts}, policy, std::size_t{5}, CatChunked{&log}), rcv<>{&o});
        ASSERT_FALSE(log.labels.empty());
        for (auto& label : log.labels) EXPECT_EQ(label, parallel ? "LV" : "LIT");
        EXPECT_EQ(o.kind, chan::value);
    }
    {
        world w;
        auto ts = make_ts<hb>(w);
        arm_log log;
        outcome o;
        run_now(ex::bulk_unchunked(string_child{ts}, policy, std::size_t{5}, CatUnchunked{&log}), rcv<>{&o});
        EXPECT_EQ(log.labels, std::vector<std::string>(5, "LV"));
        EXPECT_EQ(o.kind, chan::value);
    }
}

TEST(Stage2HeldoutE2, B_E2_19_DispatchByPolicy) {
    dispatch_by_policy(ex::par, true);
    dispatch_by_policy(ex::par_unseq, true);
    dispatch_by_policy(ex::seq, false);
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    dispatch_by_policy(ex::unseq, false);
#endif
}

// ---- B-E2-20: the shape matrix on the task path. ----
template<int A, class P>
void shape_row(const P& policy, bool parallel, int v, bool fixed) {
    SCOPED_TRACE(testing::Message() << "A=" << A << " parallel=" << parallel << " v=" << v << " k-seam=" << fixed);
    world w;
    auto ts = fixed ? make_ts_k<hb, 2>(w) : make_ts<hb>(w);
    grain<2>::chunked_entries.clear();
    calls log;
    outcome o;
    run_now(bulk_of<A>(ex::schedule(ts), policy, v, idx_for<false, A>{&log}), rcv<>{&o});
    EXPECT_EQ(o.kind, chan::value);
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_TRUE(o.types.empty());
    ASSERT_EQ(w.requests.size(), 1u) << "a request is made exactly once per run";
    const auto request = w.requests[0].shape;
    const auto n = static_cast<std::size_t>(v > 0 ? v : 0);
    std::vector<unsigned long long> ascending;
    for (std::size_t i = 0; i < n; ++i) ascending.push_back(i);
    if (fixed) {
        // Which slot was entered, and with what count (T2 TS-4, TS-5, TS-7).
        std::vector<std::size_t> entries;
        if (A != a_unchunked) {
            if (!parallel) entries = {1};
            else if (n > 0) entries = {n};
        }
        EXPECT_EQ(grain<2>::chunked_entries, entries);
    }
    if (!parallel) {
        EXPECT_EQ(request, 1u);
        if (A == a_chunked) {
            // One call (0, v'), where v' is the stored shape: zero for a negative shape.
            ASSERT_EQ(log.size(), 1u);
            EXPECT_EQ(log.all[0].a, 0u);
            EXPECT_EQ(log.all[0].b, n);
            EXPECT_EQ(log.all[0].a_form, 'i') << "an int prvalue";
            EXPECT_EQ(log.all[0].b_form, 'I') << "an int lvalue";
        } else {
            EXPECT_EQ(log.firsts(), ascending);
            // The one-item loop passes its Shape lvalue; new_f passes a prvalue.
            for (auto& c : log.all) EXPECT_EQ(c.a_form, A == a_unchunked ? 'I' : 'i');
        }
        return;
    }
    if (n == 0) {
        EXPECT_EQ(request, 0u);
        EXPECT_EQ(log.size(), 0u);
        return;
    }
    if (A == a_unchunked) {
        EXPECT_EQ(request, n);
        EXPECT_EQ(log.firsts(), ascending);
        for (auto& c : log.all) EXPECT_EQ(c.a_form, 'S');
        return;
    }
    // The chunked slot: the request is the chunk count.
    if (fixed) EXPECT_EQ(request, n / 2 + n % 2);
    EXPECT_GE(request, 1u);
    EXPECT_LE(request, n);
    if (A == a_chunked) {
        EXPECT_EQ(log.size(), request);
        expect_chunk_rule(log.pairs(), n);
        if (fixed && n == 5) EXPECT_EQ(log.pairs(), (std::vector<interval>{{0, 2}, {2, 4}, {4, 5}}));
        for (auto& c : log.all) {
            EXPECT_EQ(c.a_form, 'S');
            EXPECT_EQ(c.b_form, 'S');
        }
    } else {
        // Lowered bulk: each index once; new_f passes a prvalue of the Shape type.
        EXPECT_EQ(log.firsts(), ascending);
        for (auto& c : log.all) EXPECT_EQ(c.a_form, 'i');
    }
}

template<int A>
void shape_matrix() {
    for (bool fixed : {false, true}) {
        for (int v : {0, -3, 1, 5}) {
            shape_row<A>(ex::par, true, v, fixed);
            shape_row<A>(ex::seq, false, v, fixed);
        }
    }
}

// For bulk, a callable overloaded on int& and int&& is always called through int&&.
struct ArmBulk {
    std::vector<std::string>* labels;
    void operator()(int&) { labels->emplace_back("LV"); }
    void operator()(int&&) { labels->emplace_back("RV"); }
};

template<class P>
void lowered_index_category(const P& policy) {
    world w;
    auto ts = make_ts<hb>(w);
    std::vector<std::string> labels;
    outcome o;
    run_now(ex::bulk(ex::schedule(ts), policy, 5, ArmBulk{&labels}), rcv<>{&o});
    EXPECT_EQ(o.kind, chan::value);
    EXPECT_EQ(labels, std::vector<std::string>(5, "RV"));
}

TEST(Stage2HeldoutE2, B_E2_20_ShapeMatrixOnTheTaskPath) {
    shape_matrix<a_chunked>();
    shape_matrix<a_unchunked>();
    shape_matrix<a_bulk>();
    lowered_index_category(ex::par);
    lowered_index_category(ex::seq);
}

// ---- B-E2-21: a child error or stopped is forwarded; nothing is submitted. ----
std::exception_ptr named_error;

struct fire_long {
    template<class R> void operator()(R& r) noexcept { ex::set_error(std::move(r), 9L); }
};
struct fire_stopped {
    template<class R> void operator()(R& r) noexcept { ex::set_stopped(std::move(r)); }
};
struct fire_named {
    template<class R> void operator()(R& r) noexcept { ex::set_error(std::move(r), named_error); }
};

template<int A, class P, class Child>
outcome* forwarded(const P& policy, world& w, calls& log, outcome& o) {
    auto ts = make_ts<hb | hc>(w);
    run_now(bulk_of<A>(Child{ts}, policy, 5, idx_for<false, A>{&log}), rcv<>{&o});
    EXPECT_EQ(w.requests_total(), 0u);
    EXPECT_EQ(log.size(), 0u);
    EXPECT_EQ(o.completions.load(), 1);
    return &o;
}

template<int A, class P>
void forwards_child_completions(const P& policy) {
    using long_child = TsChild<ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(long)>, fire_long>;
    using stop_child = TsChild<ex::completion_signatures<ex::set_value_t(int), ex::set_stopped_t()>, fire_stopped>;
    using named_child =
        TsChild<ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(std::exception_ptr&)>, fire_named>;
    {
        world w;
        calls log;
        outcome o;
        forwarded<A, P, long_child>(policy, w, log, o);
        EXPECT_EQ(o.kind, chan::error);
        EXPECT_EQ(o.types, (std::vector<std::string>{"long&&"}));
        EXPECT_EQ(o.ints, (std::vector<long long>{9}));
    }
    {
        world w;
        calls log;
        outcome o;
        forwarded<A, P, stop_child>(policy, w, log, o);
        EXPECT_EQ(o.kind, chan::stopped);
    }
    {
        world w;
        calls log;
        outcome o;
        named_error = std::make_exception_ptr(tagged_logic("c", 210));
        forwarded<A, P, named_child>(policy, w, log, o);
        EXPECT_EQ(o.kind, chan::error);
        EXPECT_EQ(o.types, (std::vector<std::string>{"eptr&"})) << "the lvalue overload";
        EXPECT_TRUE(o.error == named_error) << "the same pointer value";
        named_error = nullptr;
    }
}

TEST(Stage2HeldoutE2, B_E2_21_ChildErrorOrStoppedForwarded) {
    forwards_child_completions<a_chunked>(ex::par);
    forwards_child_completions<a_chunked>(ex::seq);
    forwards_child_completions<a_unchunked>(ex::par);
    forwards_child_completions<a_unchunked>(ex::seq);
    forwards_child_completions<a_bulk>(ex::par);
    forwards_child_completions<a_bulk>(ex::seq);
}

// ---- B-E2-22: a shape above MAX. ----
struct Dat {
    static inline int constructions = 0;
    static inline bool armed = false;
    int payload = 0;
    Dat() = default;
    Dat(const Dat& other) : payload(other.payload) {
        if (armed) throw std::runtime_error("armed Dat");
        ++constructions;
    }
    Dat(Dat&& other) : payload(other.payload) {
        if (armed) throw std::runtime_error("armed Dat");
        ++constructions;
    }
};
int dat_child_mode = 0; // 0 value, 1 error(9L), 2 stopped
struct fire_dat {
    template<class R> void operator()(R& r) noexcept {
        if (dat_child_mode == 1) ex::set_error(std::move(r), 9L);
        else if (dat_child_mode == 2) ex::set_stopped(std::move(r));
        else ex::set_value(std::move(r), Dat{});
    }
};
using dat_child = TsChild<
    ex::completion_signatures<ex::set_value_t(Dat), ex::set_error_t(long), ex::set_stopped_t()>, fire_dat>;

template<class Error>
bool holds(const std::exception_ptr& error) {
    try {
        if (error) std::rethrow_exception(error);
    } catch (const Error&) {
        return true;
    } catch (...) {
    }
    return false;
}

template<int A, class W>
void wide_shape() {
    const W w_shape = static_cast<W>(MAX) + 1;
    const W ok = 5;
    using F = idx_for<false, A>;
    for (bool armed : {false, true}) {
        for (int parallel_policy : {0, 1}) {
            SCOPED_TRACE(testing::Message() << "A=" << A << " armed=" << armed << " par_unseq=" << parallel_policy);
            world w;
            auto ts = make_ts<hb>(w);
            calls log;
            outcome o;
            dat_child_mode = 0;
            Dat::constructions = 0;
            Dat::armed = armed;
            if (parallel_policy == 0) run_now(bulk_of<A>(dat_child{ts}, ex::par, w_shape, F{&log}), rcv<>{&o});
            else run_now(bulk_of<A>(dat_child{ts}, ex::par_unseq, w_shape, F{&log}), rcv<>{&o});
            Dat::armed = false;
            EXPECT_EQ(o.completions.load(), 1);
            EXPECT_EQ(o.kind, chan::error);
            EXPECT_EQ(o.types, (std::vector<std::string>{"eptr&&"}));
            EXPECT_TRUE(holds<std::range_error>(o.error));
            EXPECT_EQ(w.requests_total(), 0u);
            EXPECT_EQ(log.size(), 0u);
            EXPECT_EQ(Dat::constructions, 0) << "no datum is captured before the range check";
        }
    }
    {
        SCOPED_TRACE("par, 5");
        world w;
        auto ts = make_ts<hb>(w);
        calls log;
        outcome o;
        run_now(bulk_of<A>(dat_child{ts}, ex::par, ok, F{&log}), rcv<>{&o});
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(o.types, (std::vector<std::string>{"Dat&&"}));
        ASSERT_EQ(w.requests.size(), 1u);
        if (A == a_chunked) expect_chunk_rule(log.pairs(), 5);
        else EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{0, 1, 2, 3, 4}));
    }
    {
        SCOPED_TRACE("seq, w");
        world w;
        auto ts = make_ts<hb>(w);
        calls log;
        log.after = [](const call& c) {
            if (c.a == 0) throw tagged_range("z", 220);
        };
        outcome o;
        run_now(bulk_of<A>(dat_child{ts}, ex::seq, w_shape, F{&log}), rcv<>{&o});
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, chan::error);
        EXPECT_FALSE(holds<std::range_error>(o.error)) << "no range error on a one-item arm";
        expect_payload<tagged_range>(o.error, 220, "z");
        ASSERT_EQ(w.requests.size(), 1u);
        EXPECT_EQ(w.requests[0].shape, 1u);
        ASSERT_EQ(log.size(), 1u);
        EXPECT_EQ(log.all[0].a, 0u);
        if (A == a_chunked) {
            // (0, w): the second argument has the Shape type and the value MAX + 1.
            EXPECT_EQ(log.all[0].b_form, 'W');
            EXPECT_EQ(log.all[0].b, 0u);
            EXPECT_EQ(log.all[0].b_high, 1u);
        }
    }
    for (int mode : {1, 2}) {
        SCOPED_TRACE(testing::Message() << "par, w, child mode " << mode);
        world w;
        auto ts = make_ts<hb>(w);
        calls log;
        outcome o;
        dat_child_mode = mode;
        run_now(bulk_of<A>(dat_child{ts}, ex::par, w_shape, F{&log}), rcv<>{&o});
        dat_child_mode = 0;
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, mode == 1 ? chan::error : chan::stopped);
        if (mode == 1) {
            EXPECT_EQ(o.types, (std::vector<std::string>{"long&&"}));
            // The child's own payload, unchanged by the wide shape.
            EXPECT_EQ(o.ints, (std::vector<long long>{9}));
        } else {
            EXPECT_TRUE(o.types.empty());
            EXPECT_TRUE(o.ints.empty());
        }
        EXPECT_FALSE(o.error) << "no range error";
        EXPECT_EQ(w.requests_total(), 0u);
        EXPECT_EQ(log.size(), 0u);
    }
}

TEST(Stage2HeldoutE2, B_E2_22_ShapeAboveMax) {
#if defined(__SIZEOF_INT128__)
    using wide = unsigned __int128;
    if constexpr (std::integral<wide>) {
        wide_shape<a_chunked, wide>();
        wide_shape<a_unchunked, wide>();
        wide_shape<a_bulk, wide>();
    } else {
        GTEST_SKIP() << "B-E2-22: unsigned __int128 is not an integral type in this lane";
    }
#else
    GTEST_SKIP() << "B-E2-22: no integral type wider than size_t in this lane";
#endif
}

// ---- B-E2-23: owned, decay-constructed datums. ----
struct construction {
    char kind; // C copy, M move, R const&&
    int payload;
    bool operator==(const construction&) const = default;
    auto operator<=>(const construction&) const = default;
};
std::vector<construction> constructions;
int trk_destructions = 0;

struct Trk {
    int payload;
    explicit Trk(int p) noexcept : payload(p) {}
    Trk(const Trk& other) : payload(other.payload) { constructions.push_back({'C', payload}); }
    Trk(Trk&& other) noexcept : payload(other.payload) { constructions.push_back({'M', payload}); }
    Trk(const Trk&& other) : payload(other.payload) { constructions.push_back({'R', payload}); }
    ~Trk() { ++trk_destructions; }
};
struct TrkNC {
    int payload;
    explicit TrkNC(int p) noexcept : payload(p) {}
    TrkNC(const TrkNC& other) : payload(other.payload) { constructions.push_back({'C', payload}); }
    TrkNC(TrkNC&& other) noexcept : payload(other.payload) { constructions.push_back({'M', payload}); }
    ~TrkNC() { ++trk_destructions; }
};


std::array<const void*, 4> child_objects{};
oplog* child_log = nullptr;

struct fire_tracked {
    struct store {
        Trk a{1};
        const Trk b{2};
        Trk c{3};
        const TrkNC d{4};
    };
    template<class R> void operator()(R& r) noexcept {
        auto owned = std::make_unique<store>();
        child_objects = {&owned->a, &owned->b, &owned->c, &owned->d};
        constructions.clear();
        ex::set_value(std::move(r), owned->a, owned->b, std::move(owned->c), std::move(owned->d));
        // The operation may be gone by now. Destroy the child's objects.
        owned.reset();
        if (child_log) child_log->note("child-returned");
    }
};
using DChild = TsChild<
    ex::completion_signatures<ex::set_value_t(Trk&, const Trk&, Trk, const TrkNC&&)>, fire_tracked>;

bool second_alternative = false;
struct fire_either {
    template<class R> void operator()(R& r) noexcept {
        if (second_alternative) {
            Trk local{8};
            ex::set_value(std::move(r), local);
        } else {
            ex::set_value(std::move(r), 6);
        }
    }
};
using DChild2 = TsChild<ex::completion_signatures<ex::set_value_t(int), ex::set_value_t(Trk&)>, fire_either>;

// B-E2-23, the second alternative: a generic callable that records, per call,
// the datum type it was instantiated with, the datum's payload and address.
struct alt_call {
    char datum = '?'; // 'i': int&, 'T': Trk&, '?': anything else
    bool nonconst_lvalue = false;
    long long payload = -1;
    unsigned long long index = 0;
    const void* address = nullptr;
};
struct alt_calls {
    std::mutex mutex;
    std::vector<alt_call> all;
};
inline long long alt_payload(const int& v) { return v; }
inline long long alt_payload(const Trk& v) { return v.payload; }
template<class T>
long long alt_payload(const T&) { return -1; }
struct AltIdx {
    alt_calls* log;
    template<class I, class D>
    void operator()(I&& i, D&& datum) {
        alt_call c;
        using T = std::remove_cvref_t<D>;
        c.datum = std::same_as<T, int> ? 'i' : std::same_as<T, Trk> ? 'T' : '?';
        c.nonconst_lvalue = std::is_lvalue_reference_v<D&&> && !std::is_const_v<std::remove_reference_t<D>>;
        c.payload = alt_payload(datum);
        c.index = static_cast<unsigned long long>(i);
        c.address = std::addressof(datum);
        std::lock_guard lock(log->mutex);
        log->all.push_back(c);
    }
};

struct seen_datums {
    std::array<const void*, 4> addresses{};
    bool owned_nonconst = false;
    int a_payload = 0;
};
struct DatF {
    std::vector<seen_datums>* log;
    std::mutex* mutex;
    template<class A, class B, class C, class D>
    void operator()(std::size_t, A& a, B& b, C& c, D& d) {
        seen_datums seen;
        seen.addresses = {&a, &b, &c, &d};
        seen.owned_nonconst = std::same_as<A, Trk> && std::same_as<B, Trk> && std::same_as<C, Trk> &&
                              std::same_as<D, TrkNC>;
        seen.a_payload = a.payload;
        a.payload += 10;
        std::lock_guard lock(*mutex);
        log->push_back(seen);
    }
};

template<class CS>
inline constexpr int value_signatures = -1;
template<class Sig>
inline constexpr int value_sig_of = 0;
template<class... Vs>
inline constexpr int value_sig_of<ex::set_value_t(Vs...)> = 1;
template<class... Sigs>
inline constexpr int value_signatures<ex::completion_signatures<Sigs...>> = (0 + ... + value_sig_of<Sigs>);

struct two_agent_task {
    world w;
    agent a, b;
    ex::task_scheduler ts;
    two_agent_task() : ts(ex::task_scheduler{WSch<RecW<hb>>{&w}, IdAlloc<std::byte>{7}}) {
        w.res = resource::two_agent;
        w.mode = wmode::park;
        child_log = &w.log;
    }
    ~two_agent_task() { child_log = nullptr; }
};

TEST(Stage2HeldoutE2, B_E2_23_OwnedDecayConstructedDatums) {
    two_agent_task t;
    std::vector<seen_datums> seen;
    std::mutex mutex;
    outcome o;
    o.log = &t.w.log;
    auto sender = ex::bulk_unchunked(DChild{t.ts}, ex::par, 2, DatF{&seen, &mutex});
    using S = decltype(sender);
    static_assert(value_signatures<ex::completion_signatures_of_t<S, E0>> == 1);
    static_assert(has_signature<ex::set_value_t(Trk, Trk, Trk, TrkNC), ex::completion_signatures_of_t<S, E0>>);
    constructions.reserve(16);
    seen.reserve(4);
    const auto before_connect = stats_of(7).allocations;
    std::optional<ex::connect_result_t<S, rcv<>>> connected;
    const auto connect_allocations = global_allocations([&] {
        connected.emplace(elide{[&] { return ex::connect(std::move(sender), rcv<>{&o}); }});
    });
    auto& op = *connected;
    std::optional<std::size_t> start_allocations;
    t.a.call([&] { start_allocations = global_allocations([&] { ex::start(op); }); });
    const auto eraser_allocations = stats_of(7).allocations - before_connect;
    ASSERT_TRUE(t.w.parked);
    ASSERT_GE(t.w.log.index_of("child-returned"), 0);
    // D-2: no allocation for datum storage. connect allocates nothing; start
    // makes the child's own allocation of its four objects and whatever the
    // eraser's allocator was asked for (the wrapped operation's spill).
    if (connect_allocations) EXPECT_EQ(*connect_allocations, 0u);
    if (start_allocations) EXPECT_EQ(*start_allocations, 1u + eraser_allocations);
    // D-1: exactly one construction each, from the category it arrived as.
    auto made = constructions;
    std::sort(made.begin(), made.end());
    EXPECT_EQ(made, (std::vector<construction>{{'C', 1}, {'C', 2}, {'C', 4}, {'M', 3}}));
    std::optional<std::size_t> run_allocations[2];
    t.a.call([&] { run_allocations[0] = global_allocations([&] { t.w.parked->run(0); }); });
    t.b.call([&] { run_allocations[1] = global_allocations([&] { t.w.parked->run(1); }); });
    for (auto& during_run : run_allocations) {
        if (during_run) EXPECT_EQ(*during_run, 0u);
    }
    EXPECT_EQ(constructions.size(), 4u) << "no other construction until the terminal";
    t.a.call([&] { t.w.parked->finish(chan::value); });
    const auto datum_allocations = stats_of(7).allocations - before_connect;

    ASSERT_EQ(seen.size(), 2u);
    EXPECT_TRUE(seen[0].owned_nonconst);
    EXPECT_TRUE(seen[1].owned_nonconst);
    EXPECT_EQ(seen[0].addresses, seen[1].addresses);
    for (std::size_t i = 0; i < 4; ++i) EXPECT_NE(seen[0].addresses[i], child_objects[i]); // D-4
    // D-2: the owned datums are part of the operation state, so no allocator
    // (the eraser's or the global one) is charged for their storage.
    {
        const auto* low = reinterpret_cast<const std::byte*>(std::addressof(op));
        const auto* high = low + sizeof(op);
        for (const void* address : seen[0].addresses) {
            const auto* at = static_cast<const std::byte*>(address);
            EXPECT_TRUE(std::less_equal<>{}(low, at) && std::less<>{}(at, high))
                << "an owned datum lies outside the operation state";
        }
    }
    EXPECT_EQ(seen[0].a_payload, 1);
    EXPECT_EQ(seen[1].a_payload, 11); // D-3
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_EQ(o.kind, chan::value);
    EXPECT_EQ(o.types, (std::vector<std::string>{"Trk&&", "Trk&&", "Trk&&", "TrkNC&&"}));
    ASSERT_EQ(o.addresses.size(), 4u);
    for (std::size_t i = 0; i < 4; ++i) EXPECT_EQ(o.addresses[i], seen[0].addresses[i]);
    EXPECT_EQ(o.ints, (std::vector<long long>{21, 2, 3, 4}));
    EXPECT_EQ(constructions.size(), 4u);

    // D-2: the eraser's allocator is charged nothing for datum storage. The
    // same run with a datum-free child costs the same number of allocations.
    {
        two_agent_task plain;
        calls log;
        outcome o2;
        const auto before = stats_of(7).allocations;
        auto op2 = ex::connect(ex::bulk_unchunked(void_child{plain.ts}, ex::par, 2, Idx1<>{&log}), rcv<>{&o2});
        plain.a.call([&] { ex::start(op2); });
        ASSERT_TRUE(plain.w.parked);
        plain.a.call([&] {
            plain.w.parked->run(0);
            plain.w.parked->run(1);
            plain.w.parked->finish(chan::value);
        });
        EXPECT_EQ(o2.kind, chan::value);
        EXPECT_EQ(stats_of(7).allocations - before, datum_allocations);
    }
}

TEST(Stage2HeldoutE2, B_E2_23_SeveralValueSignatures) {
    for (bool second : {false, true}) {
        SCOPED_TRACE(second);
        world w;
        auto ts = make_ts<hb>(w);
        alt_calls log;
        outcome o;
        auto sender = ex::bulk_unchunked(DChild2{ts}, ex::par, 2, AltIdx{&log});
        using CS = ex::completion_signatures_of_t<decltype(sender), E0>;
        static_assert(value_signatures<CS> == 2);
        static_assert(has_signature<ex::set_value_t(int), CS>);
        static_assert(has_signature<ex::set_value_t(Trk), CS>);
        second_alternative = second;
        run_now(std::move(sender), rcv<>{&o});
        second_alternative = false;
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(o.types, (std::vector<std::string>{second ? "Trk&&" : "int&&"}));
        EXPECT_EQ(o.ints, (std::vector<long long>{second ? 8 : 6}));
        // The callable ran with the alternative that arrived, on every call:
        // the instantiation (int& or Trk&), the payload and one owned object.
        ASSERT_EQ(log.all.size(), 2u);
        std::vector<unsigned long long> indices;
        for (const auto& c : log.all) {
            EXPECT_EQ(c.datum, second ? 'T' : 'i');
            EXPECT_TRUE(c.nonconst_lvalue);
            EXPECT_EQ(c.payload, second ? 8 : 6);
            EXPECT_EQ(c.address, log.all[0].address);
            indices.push_back(c.index);
        }
        std::sort(indices.begin(), indices.end());
        EXPECT_EQ(indices, (std::vector<unsigned long long>{0, 1}));
        ASSERT_EQ(o.addresses.size(), 1u);
        EXPECT_EQ(o.addresses[0], log.all[0].address) << "the receiver gets the object the callable saw";
    }
}

// ---- B-E2-24: a datum that cannot be decay-constructed; a capture that throws. ----
struct MO {
    int payload;
    explicit MO(int p) noexcept : payload(p) {}
    MO(MO&&) = default;
    MO(const MO&) = delete;
};
struct fire_mo_ref {
    MO held{5};
    template<class R> void operator()(R& r) noexcept { ex::set_value(std::move(r), held); }
};
struct fire_mo {
    template<class R> void operator()(R& r) noexcept { ex::set_value(std::move(r), MO{5}); }
};

struct CapDat {
    static inline oplog* log = nullptr;
    static inline int throw_id = 2; // the datum whose capture throws
    int id;
    bool owned = false;
    explicit CapDat(int i) noexcept : id(i) {}
    CapDat(const CapDat& other) : id(other.id), owned(true) {
        if (log) log->note("owned-constructed");
    }
    CapDat(CapDat&& other) : id(other.id), owned(true) {
        if (id == throw_id) throw tagged_logic("cap", 240);
        if (log) log->note("owned-constructed");
    }
    ~CapDat() {
        if (owned && log) log->note("owned-destroyed");
    }
};
struct fire_capture {
    template<class R> void operator()(R& r) noexcept {
        auto* log = CapDat::log;
        ex::set_value(std::move(r), CapDat{1}, CapDat{2});
        if (log) log->note("child-returned");
    }
};


template<int A, class P>
void datum_capture(const P& policy) {
    using F = idx_for<true, A>;
    using ref_child = TsChild<ex::completion_signatures<ex::set_value_t(MO&)>, fire_mo_ref>;
    using val_child = TsChild<ex::completion_signatures<ex::set_value_t(MO)>, fire_mo>;
    using cap_child = TsChild<ex::completion_signatures<ex::set_value_t(CapDat, CapDat)>, fire_capture>;
    world w;
    auto ts = make_ts<hb>(w);
    {
        // D-6 (amendment row 18: the transform participates, the task sender has no signatures).
        using bad = decltype(bulk_of<A>(ref_child{ts}, policy, 3, F{nullptr}));
        static_assert(!ex::sender_in<bad, E0>);
        static_assert(!requires(bad s, rcv<> r) { ex::connect(std::move(s), std::move(r)); });
        // R-TS14 row 18: RAW holds, so the direct transform of a final-tag product participates.
        static_assert(A == a_bulk || task_transformable<bad, E0>);
        calls log;
        outcome o;
        run_now(bulk_of<A>(val_child{ts}, policy, 3, F{&log}), rcv<>{&o});
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(o.types, (std::vector<std::string>{"MO&&"}));
        EXPECT_EQ(o.ints, (std::vector<long long>{5}));
        EXPECT_GT(log.size(), 0u);
    }
    // D-7. The draft and T6 D-7 do not fix the order in which the datums are
    // captured ("objects decay-copied from the value result datums"), so the
    // control runs the manifest's fixture (the second datum throws) and its
    // mirror (the first throws): whatever was constructed before the throw is
    // destroyed before the error completion is entered, and exactly one of
    // the two runs has such a datum.
    std::size_t constructed_before_throw = 0;
    for (int thrower : {2, 1}) {
        SCOPED_TRACE(testing::Message() << "the capture of datum " << thrower << " throws");
        world w2;
        auto ts2 = make_ts<hb>(w2);
        calls log;
        outcome o;
        o.log = &w2.log;
        CapDat::log = &w2.log;
        CapDat::throw_id = thrower;
        run_now(bulk_of<A>(cap_child{ts2}, policy, 3, F{&log}), rcv<>{&o});
        CapDat::log = nullptr;
        CapDat::throw_id = 2;
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, chan::error);
        EXPECT_EQ(o.types, (std::vector<std::string>{"eptr&&"}));
        expect_payload<tagged_logic>(o.error, 240, "cap");
        EXPECT_EQ(o.agent, std::this_thread::get_id());
        EXPECT_EQ(w2.requests_total(), 0u);
        EXPECT_EQ(log.size(), 0u);
        const auto all = w2.log.snapshot();
        const auto received = w2.log.index_of("receiver");
        const auto returned = w2.log.index_of("child-returned");
        ASSERT_GE(received, 0);
        std::size_t constructed = 0, destroyed = 0;
        for (std::ptrdiff_t i = 0; i < received; ++i) {
            constructed += all[static_cast<std::size_t>(i)].what == "owned-constructed";
            destroyed += all[static_cast<std::size_t>(i)].what == "owned-destroyed";
        }
        EXPECT_EQ(w2.log.count("owned-constructed"), constructed) << "nothing is captured after the failure";
        EXPECT_LE(constructed, 1u);
        EXPECT_EQ(destroyed, constructed) << "destroyed before the error completion is entered";
        EXPECT_LT(received, returned) << "delivered before the child's completion call returns";
        constructed_before_throw += constructed;
        // Informational only: which order this standard library captures in.
        if (constructed) {
            testing::Test::RecordProperty("datum_capture_order", thrower == 2 ? "first-to-last" : "last-to-first");
        }
    }
    EXPECT_EQ(constructed_before_throw, 1u) << "one of the two orders constructs a datum before the thrower";
}

TEST(Stage2HeldoutE2, B_E2_24_DatumCaptureFailures) {
    datum_capture<a_chunked>(ex::par);
    datum_capture<a_chunked>(ex::seq);
    datum_capture<a_unchunked>(ex::par);
    datum_capture<a_unchunked>(ex::seq);
    datum_capture<a_bulk>(ex::par);
    datum_capture<a_bulk>(ex::seq);
}

// ---- B-E2-25: the signatures a task-path bulk sender advertises (J-T6-2). ----
struct fire_unused {
    template<class R> void operator()(R&) noexcept {}
};
using V_child = TsChild<ex::completion_signatures<ex::set_value_t(int&)>, fire_unused>;
using VE_child = TsChild<ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(long)>, fire_unused>;

template<int A, class P, class Child, class... Expected>
constexpr bool advertises() {
    using S = decltype(bulk_of<A>(std::declval<Child>(), std::declval<const P&>(), 3, idx_for<true, A>{nullptr}));
    return exactly_signatures<ex::completion_signatures_of_t<S, E0>, Expected...> &&
           exactly_signatures<ex::completion_signatures_of_t<S, Est>, Expected...>;
}

template<int A, class P>
constexpr bool advertised_signatures() {
    return advertises<A, P, V_child, ex::set_value_t(int), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>() &&
           advertises<A, P, VE_child, ex::set_value_t(int), ex::set_error_t(long),
                      ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>() &&
           advertises<A, P, ts_schedule_sender, ex::set_value_t(), ex::set_error_t(std::exception_ptr),
                      ex::set_stopped_t()>();
}
static_assert(advertised_signatures<a_bulk, ex::parallel_policy>());
static_assert(advertised_signatures<a_chunked, ex::parallel_policy>());
static_assert(advertised_signatures<a_unchunked, ex::parallel_policy>());
static_assert(advertised_signatures<a_bulk, ex::sequenced_policy>());
static_assert(advertised_signatures<a_chunked, ex::sequenced_policy>());
static_assert(advertised_signatures<a_unchunked, ex::sequenced_policy>());

// ---- B-E2-26: which terminal wins after the child's success (J-T6-4, split). ----
struct terminal_row {
    const char* name;
    bool throws;
    chan finish;
    chan expected;
    int serial; // of the expected error
};

TEST(Stage2HeldoutE2, B_E2_26_WhichTerminalWins) {
    const terminal_row rows[] = {
        {"F-8", false, chan::value, chan::value, 0},   {"F-9", false, chan::error, chan::error, 261},
        {"F-10", false, chan::stopped, chan::stopped, 0}, {"F-11", true, chan::value, chan::error, 260},
        {"F-12", true, chan::stopped, chan::error, 260},  {"F-13", true, chan::error, chan::error, 261},
    };
    for (auto& row : rows) {
        SCOPED_TRACE(row.name);
        world w;
        w.mode = wmode::park;
        auto ts = make_ts<hb>(w);
        calls log;
        if (row.throws) {
            log.after = [](const call& c) {
                if (c.a == 1) throw tagged_range("k", 260);
            };
        }
        outcome o;
        o.log = &w.log;
        auto e = std::make_exception_ptr(tagged_logic("b", 261));
        auto op = ex::connect(ex::bulk_unchunked(ex::schedule(ts), ex::par, 3, Idx1<>{&log}), rv_rcv<>{&o});
        ex::start(op);
        ASSERT_TRUE(w.parked);
        for (std::size_t i : {0u, 1u, 2u}) w.parked->run(i);
        EXPECT_EQ(o.completions.load(), 0);
        EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{0, 1, 2}));
        w.parked->finish(row.finish, row.finish == chan::error ? e : nullptr);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, row.expected);
        if (row.serial == 260) expect_payload<tagged_range>(o.error, 260, "k");
        if (row.serial == 261) {
            expect_payload<tagged_logic>(o.error, 261, "b");
#if !defined(_MSC_VER)
            EXPECT_EQ(caught_address(o.error), caught_address(e)) << "the same exception object";
#endif
        }
    }
}

// ---- B-E2-27: where a throw cuts an index loop (F-14 to F-17). ----
TEST(Stage2HeldoutE2, B_E2_27_OneItemUnchunkedLoopIsCut) {
    world w;
    auto ts = make_ts<hb>(w);
    calls log;
    log.after = [](const call& c) {
        if (c.a == 2) throw tagged_range("k", 270);
    };
    outcome o;
    run_now(ex::bulk_unchunked(ex::schedule(ts), ex::seq, 5, Idx1<>{&log}), rv_rcv<>{&o});
    EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{0, 1, 2}));
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_EQ(o.kind, chan::error);
    expect_payload<tagged_range>(o.error, 270, "k");
}

TEST(Stage2HeldoutE2, B_E2_27_LoweredBulkIntervalIsCut) {
    for (chan finish : {chan::value, chan::stopped, chan::error}) {
        SCOPED_TRACE(static_cast<int>(finish));
        world w;
        w.mode = wmode::park;
        auto ts = make_ts_k<hb, 2>(w);
        calls log;
        log.after = [](const call& c) {
            if (c.a == 0) throw tagged_range("k", 271);
        };
        outcome o;
        auto e = std::make_exception_ptr(tagged_logic("b", 272));
        auto op = ex::connect(ex::bulk(ex::schedule(ts), ex::par, 5, Idx1<>{&log}), rv_rcv<>{&o});
        ex::start(op);
        ASSERT_TRUE(w.parked);
        ASSERT_EQ(w.requests.at(0).shape, 3u);
        for (std::size_t i : {2u, 1u, 0u}) w.parked->run(i); // last interval first
        // Only index 0 of the interval [0, 2) is called; the others run to their end.
        EXPECT_EQ(log.firsts(), (std::vector<unsigned long long>{4, 2, 3, 0}));
        w.parked->finish(finish, finish == chan::error ? e : nullptr);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, chan::error);
        if (finish == chan::error) expect_payload<tagged_logic>(o.error, 272, "b");
        else expect_payload<tagged_range>(o.error, 271, "k");
    }
}

TEST(Stage2HeldoutE2, B_E2_27_DirectChunkedCallThrowsOnce) {
    world w;
    w.mode = wmode::park;
    auto ts = make_ts_k<hb, 2>(w);
    calls log;
    log.after = [](const call& c) {
        if (c.a == 0) throw tagged_range("k", 273);
    };
    outcome o;
    auto op = ex::connect(ex::bulk_chunked(ex::schedule(ts), ex::par, 5, Idx2<>{&log}), rv_rcv<>{&o});
    ex::start(op);
    ASSERT_TRUE(w.parked);
    for (std::size_t i : {2u, 1u, 0u}) w.parked->run(i);
    EXPECT_EQ(log.pairs(), (std::vector<interval>{{4, 5}, {2, 4}, {0, 2}}));
    w.parked->finish(chan::value);
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_EQ(o.kind, chan::error);
    expect_payload<tagged_range>(o.error, 273, "k");
}

TEST(Stage2HeldoutE2, B_E2_27_TwoAgentsThrow) {
    world w;
    w.res = resource::two_agent;
    w.mode = wmode::park;
    agent a, b;
    auto ts = make_ts<hb>(w);
    calls log;
    std::barrier together(2);
    log.after = [&](const call& c) {
        together.arrive_and_wait();
        throw tagged_range("x", c.a == 0 ? 274 : 275);
    };
    outcome o;
    o.log = &w.log;
    auto op = ex::connect(ex::bulk_unchunked(ex::schedule(ts), ex::par, 2, Idx1<>{&log}), rv_rcv<>{&o});
    a.call([&] { ex::start(op); });
    // The child is schedule(ts): its value completion is an item of the
    // two-agent resource, run here on agent A.
    ASSERT_EQ(w.items.size(), 1u);
    a.call([&] {
        auto item = std::move(w.items.front());
        w.items.pop_front();
        item();
    });
    ASSERT_TRUE(w.parked);
    a.post([&] { w.parked->run(0); });
    b.post([&] { w.parked->run(1); });
    a.wait();
    b.wait();
    EXPECT_EQ(o.completions.load(), 0);
    a.call([&] { w.parked->finish(chan::value); });
    EXPECT_EQ(o.completions.load(), 1);
    EXPECT_EQ(o.kind, chan::error);
    int serial = 0;
    try {
        if (o.error) std::rethrow_exception(o.error);
    } catch (const tagged_range& caught) {
        serial = caught.serial;
    } catch (...) {
    }
    EXPECT_TRUE(serial == 274 || serial == 275) << serial;
    EXPECT_EQ(log.size(), 2u);
}

// ---- B-E2-28: a pre-requested stop does not prevent the submission (F-7). ----
struct fire_one {
    template<class R> void operator()(R& r) noexcept { ex::set_value(std::move(r), 1); }
};
using one_child = TsChild<ex::completion_signatures<ex::set_value_t(int)>, fire_one>;

template<int A, class P>
void pre_requested_stop(const P& policy, bool parallel) {
    for (bool cancel : {true, false}) {
        SCOPED_TRACE(testing::Message() << "A=" << A << " parallel=" << parallel << " cancel=" << cancel);
        world w;
        w.mode = wmode::park;
        auto ts = make_ts<hb>(w);
        calls log;
        outcome o;
        std::inplace_stop_source source;
        source.request_stop();
        auto op = ex::connect(bulk_of<A>(one_child{ts}, policy, 3, idx_for<false, A>{&log}),
                              rcv<Est>{&o, ex::prop(std::get_stop_token, source.get_token())});
        ex::start(op);
        ASSERT_EQ(w.requests.size(), 1u) << "exactly one request";
        ASSERT_TRUE(w.parked);
        const auto shape = w.requests[0].shape;
        if (!parallel) EXPECT_EQ(shape, 1u);
        else if (A == a_unchunked) EXPECT_EQ(shape, 3u);
        else {
            EXPECT_GE(shape, 1u);
            EXPECT_LE(shape, 3u);
        }
        ASSERT_TRUE(w.start_token);
        EXPECT_TRUE(w.start_token->stop_requested());
        if (cancel) {
            w.parked->finish(chan::stopped);
            EXPECT_EQ(o.kind, chan::stopped);
            EXPECT_EQ(log.size(), 0u);
        } else {
            for (std::size_t i = 0; i < shape; ++i) w.parked->run(i);
            w.parked->finish(chan::value);
            EXPECT_EQ(o.kind, chan::value);
            EXPECT_EQ(o.types, (std::vector<std::string>{"int&&"}));
            EXPECT_EQ(o.ints, (std::vector<long long>{1}));
        }
        EXPECT_EQ(o.completions.load(), 1);
    }
}

TEST(Stage2HeldoutE2, B_E2_28_PreRequestedStopStillSubmits) {
    pre_requested_stop<a_chunked>(ex::par, true);
    pre_requested_stop<a_chunked>(ex::seq, false);
    pre_requested_stop<a_unchunked>(ex::par, true);
    pre_requested_stop<a_unchunked>(ex::seq, false);
}

// ---- B-E2-29: the child's environment (TS-9; T1 S8). ----
struct FwdQ {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct HidQ {
    constexpr bool query(std::forwarding_query_t) const noexcept { return false; }
};

std::set<const void*> live_envs;
bool dead_env_read = false;

struct PEnv {
    int stamp;
    int* cell;
    PEnv(int s, int* c) : stamp(s), cell(c) { live_envs.insert(this); }
    PEnv(const PEnv& other) : stamp(other.stamp), cell(other.cell) { live_envs.insert(this); }
    ~PEnv() {
        live_envs.erase(this);
        stamp = -1;
    }
    int query(FwdQ) const noexcept {
        if (!live_envs.contains(this)) dead_env_read = true;
        return stamp * 1000 + *cell;
    }
    int query(HidQ) const noexcept { return 1; }
};

template<class Env>
struct env_rcv {
    using receiver_concept = ex::receiver_tag;
    outcome* o;
    int* cell;
    // A prvalue environment on every call.
    Env get_env() const noexcept { return Env{7, cell}; }
    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        auto* out = o;
        (out->types.push_back(category_name<Vs&&>()), ...);
        out->enter(chan::value);
    }
    template<class E>
    void set_error(E&&) && noexcept { o->enter(chan::error); }
    void set_stopped() && noexcept { o->enter(chan::stopped); }
};

template<bool F, bool H>
struct Seen {};

template<class Env>
concept answers_fwd = requires(const Env& env) { env.query(FwdQ{}); };
template<class Env>
concept answers_hid = requires(const Env& env) { env.query(HidQ{}); };

bool conn_f = false, conn_h = false;

struct ctx_attrs {
    ex::task_scheduler ts;
    // The scheduler is named only to a forwarded view of the environment.
    template<class Env>
        requires answers_fwd<Env> && (!answers_hid<Env>)
    ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, const Env&) const noexcept {
        return ts;
    }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};

struct CtxTs {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler ts;
    template<class R, bool F, bool H>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept { ex::set_value(std::move(receiver), Seen<F, H>{}); }
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t(Seen<answers_fwd<Env>, answers_hid<Env>>)> { return {}; }
    ctx_attrs get_env() const noexcept { return {ts}; }
    template<ex::receiver R>
    auto connect(R receiver) const
        -> operation<R, answers_fwd<ex::env_of_t<R>>, answers_hid<ex::env_of_t<R>>> {
        conn_f = answers_fwd<ex::env_of_t<R>>;
        conn_h = answers_hid<ex::env_of_t<R>>;
        return {std::move(receiver)};
    }
};

struct late_base {
    virtual void fire() noexcept = 0;

protected:
    ~late_base() = default;
};
late_base* late_slot = nullptr;
int late_read = 0;

struct LateTs {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler ts;
    template<class R>
    struct operation final : late_base {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        ex::env_of_t<R> view;
        explicit operation(R&& r) : receiver(std::move(r)), view(ex::get_env(receiver)) {}
        void start() & noexcept { late_slot = this; }
        void fire() noexcept override {
            late_read = view.query(FwdQ{});
            ex::set_value(std::move(receiver));
        }
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t()> { return {}; }
    ts_attrs get_env() const noexcept { return {ts}; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> { return operation<R>{std::move(receiver)}; }
};

template<int A, class P>
void child_environment(const P& policy) {
    SCOPED_TRACE(A);
    {
        world w;
        auto ts = make_ts<hb>(w);
        calls log;
        outcome o;
        int cell = 1;
        auto sender = bulk_of<A>(CtxTs{ts}, policy, 2, idx_for<true, A>{&log});
        using S = decltype(sender);
        static_assert(ex::sender_in<S, PEnv>);
        static_assert(has_signature<ex::set_value_t(Seen<true, false>), ex::completion_signatures_of_t<S, PEnv>>);
        static_assert(!ex::sender_in<S, E0>); // TS-1
        static_assert(!requires(S s, rcv<> r) { ex::connect(std::move(s), std::move(r)); });
        conn_f = conn_h = false;
        run_now(std::move(sender), env_rcv<PEnv>{&o, &cell});
        EXPECT_TRUE(conn_f);
        EXPECT_FALSE(conn_h);
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(w.requests_total(), 1u);
    }
    {
        world w;
        auto ts = make_ts<hb>(w);
        calls log;
        outcome o;
        int cell = 1;
        dead_env_read = false;
        late_slot = nullptr;
        late_read = 0;
        auto op = ex::connect(bulk_of<A>(LateTs{ts}, policy, 2, idx_for<true, A>{&log}), env_rcv<PEnv>{&o, &cell});
        ex::start(op);
        ASSERT_TRUE(late_slot);
        EXPECT_EQ(o.completions.load(), 0);
        cell = 5;
        late_slot->fire();
        EXPECT_EQ(late_read, 7005) << "a live read through a live environment";
        EXPECT_FALSE(dead_env_read);
        EXPECT_EQ(w.requests_total(), 1u);
        EXPECT_GT(log.size(), 0u);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, chan::value);
    }
}

TEST(Stage2HeldoutE2, B_E2_29_ChildEnvironment) {
    child_environment<a_chunked>(ex::par);
    child_environment<a_unchunked>(ex::par);
    child_environment<a_chunked>(ex::seq);
    child_environment<a_unchunked>(ex::seq);
}

// ---- B-E2-30: failures before start; a receiver that destroys the operation. ----
template<int A>
void failures_before_start() {
    SCOPED_TRACE(A);
    world w;
    auto ts = make_ts<hb>(w);
    {
        auto s = bulk_of<A>(ex::schedule(ts), ex::par, 3, ThrowCopyF{});
        outcome o;
        ThrowCopyF::armed = 41;
        int caught = 0;
        try {
            auto op = ex::connect(s, rcv<>{&o}); // F-1a, F-1d
            ADD_FAILURE() << "connect returned";
        } catch (int value) {
            caught = value;
        }
        ThrowCopyF::armed = 0;
        EXPECT_EQ(caught, 41);
        EXPECT_EQ(o.completions.load(), 0);
        EXPECT_EQ(w.requests_total(), 0u);
        EXPECT_EQ(w.wterm_starts, 0u);
    }
    {
        calls log;
        outcome o;
        auto s = bulk_of<A>(void_child{ts}, ex::par, 3, idx_for<false, A>{&log});
        child_connect_throw = 42;
        int caught = 0;
        try {
            auto op = ex::connect(std::move(s), rcv<>{&o}); // F-1b
            ADD_FAILURE() << "connect returned";
        } catch (int value) {
            caught = value;
        }
        child_connect_throw = 0;
        EXPECT_EQ(caught, 42);
        EXPECT_EQ(o.completions.load(), 0);
        EXPECT_EQ(w.requests_total(), 0u);
        EXPECT_EQ(log.size(), 0u);
    }
}

TEST(Stage2HeldoutE2, B_E2_30_FailuresBeforeStart) {
    failures_before_start<a_chunked>();
    failures_before_start<a_unchunked>();
    failures_before_start<a_bulk>();
}

// X-2, X-4: the receiver destroys the operation inside its completion. The
// address-sanitizer observation belongs to the owner's asan lane.
struct destroying_rcv {
    using receiver_concept = ex::receiver_tag;
    outcome* o;
    void* slot;
    void (*reset)(void*) noexcept;

    template<class... Rest>
    void set_value(Trk&& first, Rest&&...) && noexcept {
        auto* out = o;
        auto* storage = slot;
        auto destroy = reset;
        Trk local(std::move(first)); // move the value out, then destroy
        destroy(storage);
        out->ints.push_back(local.payload);
        out->enter(chan::value);
    }
    void set_value() && noexcept {
        auto* out = o;
        reset(slot);
        out->enter(chan::value);
    }
    void set_error(std::exception_ptr&&) && noexcept {
        auto* out = o;
        reset(slot); // at entry: the argument is not read afterwards
        out->enter(chan::error);
    }
    void set_stopped() && noexcept {
        auto* out = o;
        reset(slot);
        out->enter(chan::stopped);
    }
};

template<class S>
struct self_destroying {
    using op_type = ex::connect_result_t<S, destroying_rcv>;
    std::optional<op_type> op;
    static void reset(void* self) noexcept { static_cast<self_destroying*>(self)->op.reset(); }
    void connect(S&& sender, outcome& o) {
        op.emplace(elide{[&] { return ex::connect(std::move(sender), destroying_rcv{&o, this, &reset}); }});
    }
};

TEST(Stage2HeldoutE2, B_E2_30_ReceiverDestroysTheOperation) {
    {
        SCOPED_TRACE("value");
        two_agent_task t;
        std::vector<seen_datums> seen;
        std::mutex mutex;
        outcome o;
        o.log = &t.w.log;
        auto sender = ex::bulk_unchunked(DChild{t.ts}, ex::par, 2, DatF{&seen, &mutex});
        self_destroying<decltype(sender)> holder;
        holder.connect(std::move(sender), o);
        t.a.call([&] { ex::start(*holder.op); });
        ASSERT_TRUE(t.w.parked);
        t.a.call([&] { t.w.parked->run(0); });
        t.b.call([&] { t.w.parked->run(1); });
        t.b.call([&] { t.w.parked->finish(chan::value); });
        EXPECT_FALSE(holder.op);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, chan::value);
        EXPECT_EQ(o.ints, (std::vector<long long>{21}));
        EXPECT_EQ(t.w.log.snapshot().back().what, "receiver") << "nothing is logged after the completion";
    }
    for (bool error : {true, false}) {
        SCOPED_TRACE(error ? "error (F-11)" : "stopped (F-10)");
        world w;
        w.mode = wmode::park;
        auto ts = make_ts<hb>(w);
        calls log;
        if (error) {
            log.after = [](const call& c) {
                if (c.a == 1) throw tagged_range("k", 300);
            };
        }
        outcome o;
        o.log = &w.log;
        auto sender = ex::bulk_unchunked(ex::schedule(ts), ex::par, 3, Idx1<>{&log});
        self_destroying<decltype(sender)> holder;
        holder.connect(std::move(sender), o);
        ex::start(*holder.op);
        ASSERT_TRUE(w.parked);
        for (std::size_t i : {0u, 1u, 2u}) w.parked->run(i);
        w.parked->finish(error ? chan::value : chan::stopped);
        EXPECT_FALSE(holder.op);
        EXPECT_EQ(o.completions.load(), 1);
        EXPECT_EQ(o.kind, error ? chan::error : chan::stopped);
        EXPECT_EQ(w.log.snapshot().back().what, "receiver");
    }
}

#endif // FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

} // namespace
} // namespace q2e2
