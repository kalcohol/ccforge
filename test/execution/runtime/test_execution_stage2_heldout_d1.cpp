// HELDOUT-B part D1 (stage-2 qualification, Q-01): black-box controls for the
// structured bulk senders and the default lowering. Each TEST names the sealed
// challenge it converts. The must-fail units and their compiling positives are
// configure probes: compile/test_execution_stage2_heldout_d1_probes.cpp.
//
// The per-adaptor bodies are named function objects, not generic lambdas, and
// the callables are named types, so that no closure type of a nested lambda
// reaches the library's templates. The one exception is B-D1-07, which only
// Clang with libc++ compiles. The manifest's lambda forms are compiled as
// written in the probe units.

#include "stage2_heldout_d1_support.hpp"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

namespace q2d1 {
namespace {

#if FORGE_Q2_M3
// B-D1-01 to B-D1-07 and B-D1-09 to B-D1-30 are not applicable in M3: plain
// libc++ has no policy objects, so no public policy-shaped bulk call exists
// (Decision 6), and the manifest names no policy-free public route. B-D1-08
// is the only M3 challenge.

// --- B-D1-08 ---------------------------------------------------------------
// T1 A12; Decision 6. A policy-like local class; no standard trait is
// specialized for it.
struct P {};

template<class A>
concept direct_policy_call = requires(const A& a) { a(ex::just(), P{}, 3, any_fn{}); };
template<class A>
concept bound_policy_call = requires(const A& a) { a(P{}, 3, any_fn{}); };

static_assert(FORGE_NATIVE_EXECUTION_POLICY_OBJECTS == 0);
static_assert(!direct_policy_call<ex::bulk_t>);
static_assert(!direct_policy_call<ex::bulk_chunked_t>);
static_assert(!direct_policy_call<ex::bulk_unchunked_t>);
static_assert(!bound_policy_call<ex::bulk_t>);
static_assert(!bound_policy_call<ex::bulk_chunked_t>);
static_assert(!bound_policy_call<ex::bulk_unchunked_t>);

struct identity_fn {
    int operator()(int v) const { return v; }
};

TEST(Stage2HeldoutD1, B_D1_08_NoPolicyObjectsNoPolicyShapedCall) {
    // Ordinary sender code still works in the same translation unit.
    record out;
    run(ex::just(1) | ex::then(identity_fn{}), out);
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
    EXPECT_EQ(out.number, 1);
    // Ruling U9: the three tag types and the three objects stay declared in
    // every mode. Nothing is asserted about bulk.transform_sender here.
    [[maybe_unused]] const ex::bulk_t& b = ex::bulk;
    [[maybe_unused]] const ex::bulk_chunked_t& c = ex::bulk_chunked;
    [[maybe_unused]] const ex::bulk_unchunked_t& u = ex::bulk_unchunked;
}

#else // policy objects exist: M1 or M2

// B-D1-08 is not applicable in M1 and M2: policy objects exist there.

template<class P>
using policy_binding_t = std::conditional_t<static_cast<bool>(FORGE_Q2_M1), P&, const P&>;

template<class Fn>
void for_each_adaptor(Fn fn) {
    {
        SCOPED_TRACE("bulk");
        fn(ex::bulk);
    }
    {
        SCOPED_TRACE("bulk_chunked");
        fn(ex::bulk_chunked);
    }
    {
        SCOPED_TRACE("bulk_unchunked");
        fn(ex::bulk_unchunked);
    }
}

template<class Fn>
void for_each_final_tag(Fn fn) {
    {
        SCOPED_TRACE("bulk_chunked");
        fn(ex::bulk_chunked);
    }
    {
        SCOPED_TRACE("bulk_unchunked");
        fn(ex::bulk_unchunked);
    }
}

// The callable a bulk sender holds, read through the public bindings.
template<class S>
const Cnt& callable_of(const S& s) {
    auto& [t, d, c] = s;
    auto& [p, n, f] = d;
    (void)t;
    (void)c;
    (void)p;
    (void)n;
    return f;
}

// --- B-D1-01 ---------------------------------------------------------------
std::vector<std::pair<int, int>> fn_calls;
void fn(unsigned char i, int&) { fn_calls.push_back({i, -1}); }
void fn2(unsigned char b, unsigned char e, int&) { fn_calls.push_back({b, e}); }

template<class A, class Policy, class F>
void b01_case(const A& a, const Policy& policy, F& callable) {
    static_assert(std::is_function_v<F>);
    const unsigned char sh = 5;
    auto s = a(ex::just(1), policy, sh, callable);
    auto& [t, d, c] = s;
    auto& [p, n, f] = d;
    static_assert(std::same_as<ex::tag_of_t<decltype(s)>, A>);
    static_assert(std::same_as<std::remove_cvref_t<decltype((t))>, A>);
    static_assert(std::same_as<decltype((n)), unsigned char&>);
    static_assert(std::same_as<decltype((f)), F*&>);
    static_assert(std::same_as<decltype((c)), decltype(ex::just(1))&>);
    // M1: the sender owns its policy. M2: it borrows the argument.
    static_assert(std::same_as<decltype((p)), policy_binding_t<Policy>>);
    EXPECT_EQ(n, 5);
    (void)t;
    (void)p;
    (void)c;
    (void)f;

    fn_calls.clear();
    record out;
    run(std::move(s), out);
    if constexpr (is_chunked<A>) {
        EXPECT_EQ(fn_calls, (std::vector<std::pair<int, int>>{{0, 5}}));
    } else {
        EXPECT_EQ(fn_calls, (std::vector<std::pair<int, int>>{{0, -1}, {1, -1}, {2, -1}, {3, -1}, {4, -1}}));
    }
    ASSERT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
    ASSERT_EQ(out.args.size(), 1u);
    EXPECT_TRUE(is_arg<int&&>(out.args[0]));
    EXPECT_EQ(out.number, 1);
}

template<class Policy>
void b01_policy(const Policy& policy) {
    {
        SCOPED_TRACE("bulk");
        b01_case(ex::bulk, policy, fn);
    }
    {
        SCOPED_TRACE("bulk_chunked");
        b01_case(ex::bulk_chunked, policy, fn2);
    }
    {
        SCOPED_TRACE("bulk_unchunked");
        b01_case(ex::bulk_unchunked, policy, fn);
    }
}

TEST(Stage2HeldoutD1, B_D1_01_DirectFormTagProductAndElementTypes) {
    {
        SCOPED_TRACE("seq");
        b01_policy(ex::seq);
    }
    {
        SCOPED_TRACE("par");
        b01_policy(ex::par);
    }
    {
        SCOPED_TRACE("par_unseq");
        b01_policy(ex::par_unseq);
    }
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    {
        SCOPED_TRACE("unseq");
        b01_policy(ex::unseq);
    }
#endif
}

// --- B-D1-02 ---------------------------------------------------------------
struct b02_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("(a) lvalue");
            Cnt callable;
            CntS child;
            reset_counters();
            auto s = a(child, ex::seq, 3, callable);
            EXPECT_EQ(cnt_counts.copies, 1);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_LE(cnt_counts.moves, 1);
            EXPECT_EQ(snd_counts.copies, 1);
            // The caller's objects are unchanged and form a second sender.
            reset_counters();
            auto again = a(child, ex::seq, 3, callable);
            EXPECT_EQ(cnt_counts.copies, 1);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_EQ(snd_counts.copies, 1);
            (void)s;
            (void)again;
        }
        {
            SCOPED_TRACE("(b) const lvalue");
            const Cnt callable;
            CntS child;
            reset_counters();
            auto s = a(child, ex::seq, 3, callable);
            EXPECT_EQ(cnt_counts.copies, 1);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_LE(cnt_counts.moves, 1);
            EXPECT_EQ(snd_counts.copies, 1);
            reset_counters();
            auto again = a(child, ex::seq, 3, callable);
            EXPECT_EQ(cnt_counts.copies, 1);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_EQ(snd_counts.copies, 1);
            (void)s;
            (void)again;
        }
        {
            SCOPED_TRACE("(c) rvalue");
            Cnt callable;
            CntS child;
            reset_counters();
            auto s = a(std::move(child), ex::seq, 3, std::move(callable));
            EXPECT_EQ(cnt_counts.copies, 0);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_GE(cnt_counts.moves, 1);
            EXPECT_LE(cnt_counts.moves, 2);
            EXPECT_EQ(snd_counts.copies, 0);
            (void)s;
        }
        {
            SCOPED_TRACE("(d) const rvalue");
            const Cnt callable;
            CntS child;
            reset_counters();
            auto s = a(std::move(child), ex::seq, 3, std::move(callable));
            EXPECT_EQ(cnt_counts.copies, 0);
            EXPECT_EQ(cnt_counts.const_rvalues, 1);
            EXPECT_LE(cnt_counts.moves, 1);
            EXPECT_EQ(snd_counts.copies, 0);
            (void)s;
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_02_FirstCaptureAndProductMoveCountedApart) { for_each_adaptor(b02_fn{}); }

// --- B-D1-03 ---------------------------------------------------------------
// The positive, with the manifest's lambda, and the ten rejections (a)-(j)
// are configure probes (case 3). The same positive is formed here with a
// named generic callable.
struct b03_fn {
    template<class A>
    void operator()(const A& a) const {
        [[maybe_unused]] auto s = a(ex::just(), ex::seq, 3, any_fn{});
    }
};

TEST(Stage2HeldoutD1, B_D1_03_ParticipationPositive) { for_each_adaptor(b03_fn{}); }

// --- B-D1-04 ---------------------------------------------------------------
struct VF {
    VF() = default;
    VF(VF&) = default;
    VF(const VF&) = default;
    VF(VF&&) = default;
    explicit VF(volatile VF&) {}
    void operator()(auto&&...) {}
};
static_assert(std::copy_constructible<VF>);
static_assert(!std::is_convertible_v<volatile VF&, VF>);
static_assert(std::is_constructible_v<VF, volatile VF&>);

struct b04_fn {
    template<class A>
    void operator()(const A& a) const {
        VF plain;
        [[maybe_unused]] auto direct = a(ex::just(), ex::seq, 3, plain);
#if FORGE_Q2_M1
        // (b) The bound form direct-initializes its callable (T1 A7), so the
        // explicit constructor from a volatile lvalue is usable.
        volatile VF vf;
        auto cl = a(ex::seq, 3, vf);
        auto piped = ex::just() | cl;
        static_assert(std::same_as<ex::tag_of_t<decltype(piped)>, A>);
        (void)piped;
#endif
        // M2: (b) is not applicable, no closure can bind a native policy
        // there (B-D1-07).
    }
};

// (a), (c) and (d) are must-fail configure probes (cases 4, 5 and 6).
TEST(Stage2HeldoutD1, B_D1_04_VolatileCopyInitVersusDirectInit) { for_each_adaptor(b04_fn{}); }

// --- B-D1-05 ---------------------------------------------------------------
#if FORGE_Q2_M1
template<class A, class S>
void b05_runs_four(S& s) {
    reset_counters();
    record out;
    run(std::move(s), out);
    // The closure holds the shape as captured (4), not the later 9.
    EXPECT_EQ(flat_cnt_log(), expected_indices<A>(4));
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
}

struct b05_fn {
    template<class A>
    void operator()(const A& a) const {
        Cnt k;
        short sh = 4;
        reset_counters();
        auto cl = a(ex::seq, sh, k);
        EXPECT_EQ(cnt_counts.copies, 1) << "forming the closure from an lvalue";
        EXPECT_EQ(cnt_counts.const_rvalues, 0);
        sh = 9;
        reset_counters();
        auto cr = a(ex::seq, 4, Cnt{});
        EXPECT_EQ(cnt_counts.copies, 0) << "forming the closure from an rvalue";
        EXPECT_EQ(cnt_counts.const_rvalues, 0);
        (void)cr;

        reset_counters();
        auto s1 = cl(ex::just());
        EXPECT_EQ(cnt_counts.copies, 1);
        EXPECT_EQ(cnt_counts.const_rvalues, 0);

        reset_counters();
        auto s2 = ex::just() | cl;
        EXPECT_EQ(cnt_counts.copies, 1);
        EXPECT_EQ(cnt_counts.const_rvalues, 0);

        reset_counters();
        auto s3 = std::as_const(cl)(ex::just());
        EXPECT_EQ(cnt_counts.copies, 1);
        EXPECT_EQ(cnt_counts.const_rvalues, 0);

        reset_counters();
        auto s4 = std::move(std::as_const(cl))(ex::just());
        EXPECT_EQ(cnt_counts.const_rvalues, 1);
        EXPECT_EQ(cnt_counts.copies, 0);

        reset_counters();
        auto s5 = std::move(cl)(ex::just());
        EXPECT_EQ(cnt_counts.copies, 0);
        EXPECT_EQ(cnt_counts.const_rvalues, 0);
        EXPECT_GE(cnt_counts.moves, 1);

        using direct = decltype(a(ex::just(), ex::seq, short(4), k));
        static_assert(std::same_as<decltype(s1), direct>);
        static_assert(std::same_as<decltype(s2), direct>);
        static_assert(std::same_as<decltype(s3), direct>);
        static_assert(std::same_as<decltype(s4), direct>);
        static_assert(std::same_as<decltype(s5), direct>);
        {
            auto& [t, d, c] = s1;
            auto& [p, n, f] = d;
            static_assert(std::same_as<decltype((n)), short&>);
            (void)t;
            (void)c;
            (void)p;
            (void)f;
            EXPECT_EQ(n, 4);
        }

        b05_runs_four<A>(s1);
        b05_runs_four<A>(s2);
        b05_runs_four<A>(s3);
        b05_runs_four<A>(s4);
        b05_runs_four<A>(s5);
    }
};

TEST(Stage2HeldoutD1, B_D1_05_BoundFormOwnershipAndCallCategories) { for_each_adaptor(b05_fn{}); }
#endif
// B-D1-05 is not applicable in M2: no closure can bind a native policy there
// (B-D1-07 covers the mode).

// --- B-D1-06 ---------------------------------------------------------------
#if FORGE_Q2_M2
template<class D>
void b06_policy(D& d) {
    auto& [p, n, f] = d;
    static_assert(std::same_as<decltype((p)), const ex::parallel_policy&>);
    EXPECT_EQ(std::addressof(p), std::addressof(ex::par));
    (void)n;
    (void)f;
}

struct b06_fn {
    template<class A>
    void operator()(const A& a) const {
        auto s = a(ex::just(), ex::par, 3, Cnt{});
        auto s2 = s;
        {
            SCOPED_TRACE("B1, the copy");
            auto& [t, d, c] = s2;
            b06_policy(d);
            (void)t;
            (void)c;
        }
        auto s3 = std::move(s2);
        const auto& cs = s;
        {
            SCOPED_TRACE("B1");
            auto& [t, d, c] = s;
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B2");
            auto& [t, d, c] = cs;
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B3");
            auto&& [t, d, c] = std::move(s);
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B4");
            auto&& [t, d, c] = std::move(cs);
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B5");
            auto [t, d, c] = s;
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B7");
            auto [t, d, c] = std::move(cs);
            b06_policy(d);
            (void)t;
            (void)c;
        }
        {
            SCOPED_TRACE("B6, the moved-to sender");
            auto [t, d, c] = std::move(s3);
            b06_policy(d);
            (void)t;
            (void)c;
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_06_BorrowedPolicyIdentityThroughEveryBinding) { for_each_adaptor(b06_fn{}); }
#endif

// B-D1-06 is not applicable in M1: the native policies are copyable and owned.
// The only M1 assertion is the element type of B-D1-01; the policy is an
// element of the sender, so its address is not that of the argument.
#if FORGE_Q2_M1
struct b06_m1_fn {
    template<class A>
    void operator()(const A& a) const {
        auto s = a(ex::just(), ex::par, 3, Cnt{});
        auto& [t, d, c] = s;
        auto& [p, n, f] = d;
        static_assert(std::same_as<decltype((p)), ex::parallel_policy&>);
        EXPECT_NE(static_cast<const void*>(std::addressof(p)), static_cast<const void*>(std::addressof(ex::par)));
        (void)t;
        (void)c;
        (void)n;
        (void)f;
    }
};

TEST(Stage2HeldoutD1, B_D1_06_M1OwnedPolicyIsAnElementOfTheSender) { for_each_adaptor(b06_m1_fn{}); }
#endif

// --- B-D1-07 ---------------------------------------------------------------
#if FORGE_Q2_M2
// The bound-form rejection and the linked positive are configure probes
// (case 7); the must-fail is not narrowed to a substitution failure here.
// The positive also runs. M2 is Clang with libc++ only, so the manifest's
// lambda is used as written.
struct b07_fn {
    template<class A>
    void operator()(const A& a) const {
        record out;
        run(a(ex::just(), ex::seq, 3, [](auto...) noexcept {}), out);
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
        EXPECT_TRUE(out.args.empty());
    }
};

TEST(Stage2HeldoutD1, B_D1_07_NoncopyablePolicyDirectFormRuns) { for_each_adaptor(b07_fn{}); }
#else
// B-D1-07 is not applicable in M1: the bound form is well-formed there
// (B-D1-05 is the positive).
template<class A, class Policy>
concept binds_policy = requires(const A& a, const Policy& policy) { a(policy, 3, noop_fn{}); };
static_assert(binds_policy<ex::bulk_t, ex::sequenced_policy>);
static_assert(binds_policy<ex::bulk_chunked_t, ex::sequenced_policy>);
static_assert(binds_policy<ex::bulk_unchunked_t, ex::sequenced_policy>);
#endif

// --- B-D1-09 ---------------------------------------------------------------
struct element_addresses {
    const void* p;
    const void* d;
    const void* c;
    const void* n;
    const void* f;
    bool operator==(const element_addresses&) const = default;
};

template<class S>
bool inside(const S& s, const void* address) {
    const auto begin = reinterpret_cast<std::uintptr_t>(std::addressof(s));
    const auto at = reinterpret_cast<std::uintptr_t>(address);
    return begin <= at && at < begin + sizeof(S);
}

struct b09_fn {
    template<class A>
    void operator()(const A& a) const {
        auto s = a(CntS{}, ex::seq, 3, Cnt{});
        using S = decltype(s);
        const auto& cs = s;
        reset_counters();

        element_addresses b1{}, b2{}, b3{}, b4{};
        int* shape = nullptr;
        {
            auto& [t, d, c] = s;
            auto& [p, n, f] = d;
            static_assert(std::is_lvalue_reference_v<decltype((d))>);
            static_assert(!std::is_const_v<std::remove_reference_t<decltype((d))>>);
            static_assert(std::same_as<decltype((c)), CntS&>);
            static_assert(std::same_as<decltype((n)), int&>);
            static_assert(std::same_as<decltype((f)), Cnt&>);
            b1 = {std::addressof(p), std::addressof(d), std::addressof(c), std::addressof(n), std::addressof(f)};
            shape = std::addressof(n);
            (void)t;
        }
        {
            auto& [t, d, c] = cs;
            auto& [p, n, f] = d;
            static_assert(std::is_lvalue_reference_v<decltype((d))>);
            static_assert(std::is_const_v<std::remove_reference_t<decltype((d))>>);
            static_assert(std::same_as<decltype((c)), const CntS&>);
            static_assert(std::same_as<decltype((n)), const int&>);
            static_assert(std::same_as<decltype((f)), const Cnt&>);
            b2 = {std::addressof(p), std::addressof(d), std::addressof(c), std::addressof(n), std::addressof(f)};
            (void)t;
        }
        {
            auto&& [t, d, c] = std::move(s);
            auto& [p, n, f] = d;
            static_assert(std::is_lvalue_reference_v<decltype((d))>);
            static_assert(!std::is_const_v<std::remove_reference_t<decltype((d))>>);
            static_assert(std::same_as<decltype((c)), CntS&>);
            static_assert(std::same_as<decltype((n)), int&>);
            static_assert(std::same_as<decltype((f)), Cnt&>);
            b3 = {std::addressof(p), std::addressof(d), std::addressof(c), std::addressof(n), std::addressof(f)};
            (void)t;
        }
        {
            auto&& [t, d, c] = std::move(cs);
            auto& [p, n, f] = d;
            static_assert(std::is_lvalue_reference_v<decltype((d))>);
            static_assert(std::is_const_v<std::remove_reference_t<decltype((d))>>);
            static_assert(std::same_as<decltype((c)), const CntS&>);
            static_assert(std::same_as<decltype((n)), const int&>);
            static_assert(std::same_as<decltype((f)), const Cnt&>);
            b4 = {std::addressof(p), std::addressof(d), std::addressof(c), std::addressof(n), std::addressof(f)};
            (void)t;
        }
        // The four declarations copied and moved nothing.
        EXPECT_EQ(cnt_counts.copies + cnt_counts.moves + cnt_counts.const_rvalues, 0);
        EXPECT_EQ(snd_counts.copies + snd_counts.moves, 0);
        EXPECT_EQ(b1, b2);
        EXPECT_EQ(b1, b3);
        EXPECT_EQ(b1, b4);
#if FORGE_Q2_M1
        EXPECT_TRUE(inside<S>(s, b1.p));
#else
        // M2: the policy is borrowed (B-D1-06) and is not an element of s.
        EXPECT_EQ(b1.p, static_cast<const void*>(std::addressof(ex::seq)));
#endif
        EXPECT_TRUE(inside<S>(s, b1.d));
        EXPECT_TRUE(inside<S>(s, b1.c));
        EXPECT_TRUE(inside<S>(s, b1.n));
        EXPECT_TRUE(inside<S>(s, b1.f));

        // A write through the B1 binding changes the sender itself.
        *shape = 5;
        reset_counters();
        record out;
        run(std::move(s), out);
        EXPECT_EQ(flat_cnt_log(), expected_indices<A>(5));
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
};

TEST(Stage2HeldoutD1, B_D1_09_ReferenceBindingsReferIntoTheSender) { for_each_adaptor(b09_fn{}); }

// --- B-D1-10 ---------------------------------------------------------------
template<class S>
std::pair<const void*, const void*> child_and_callable_addresses(S& s) {
    auto& [t, d, c] = s;
    auto& [p, n, f] = d;
    (void)t;
    (void)p;
    (void)n;
    return {std::addressof(c), std::addressof(f)};
}

template<class A, class S>
void b10_still_runs_three(S& s) {
    reset_counters();
    record out;
    run(s, out);
    EXPECT_EQ(flat_cnt_log(), expected_indices<A>(3));
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
}

struct b10_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("B5");
            auto s = a(CntS{}, ex::seq, 3, Cnt{});
            const auto source = child_and_callable_addresses(s);
            reset_counters();
            auto [t, d, c] = s;
            EXPECT_EQ(cnt_counts.copies, 1);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_EQ(cnt_counts.moves, 0);
            EXPECT_EQ(snd_counts.copies, 1);
            EXPECT_EQ(snd_counts.moves, 0);
            auto& [p, n, f] = d;
            EXPECT_NE(static_cast<const void*>(std::addressof(c)), source.first);
            EXPECT_NE(static_cast<const void*>(std::addressof(f)), source.second);
            (void)t;
            (void)p;
            (void)n;
            b10_still_runs_three<A>(s);
        }
        {
            SCOPED_TRACE("B6");
            auto s = a(CntS{}, ex::seq, 3, Cnt{});
            reset_counters();
            auto [t, d, c] = std::move(s);
            EXPECT_EQ(cnt_counts.copies, 0);
            EXPECT_EQ(cnt_counts.const_rvalues, 0);
            EXPECT_EQ(cnt_counts.moves, 1);
            EXPECT_EQ(snd_counts.copies, 0);
            EXPECT_EQ(snd_counts.moves, 1);
            (void)t;
            (void)d;
            (void)c;
        }
        {
            SCOPED_TRACE("B7");
            auto s = a(CntS{}, ex::seq, 3, Cnt{});
            const auto& cs = s;
            const auto source = child_and_callable_addresses(s);
            reset_counters();
            auto [t, d, c] = std::move(cs);
            // One construction from a const source: a copy or a const&& construction.
            EXPECT_EQ(cnt_counts.copies + cnt_counts.const_rvalues, 1);
            EXPECT_EQ(cnt_counts.moves, 0);
            EXPECT_EQ(snd_counts.copies, 1);
            EXPECT_EQ(snd_counts.moves, 0);
            auto& [p, n, f] = d;
            EXPECT_NE(static_cast<const void*>(std::addressof(c)), source.first);
            EXPECT_NE(static_cast<const void*>(std::addressof(f)), source.second);
            (void)t;
            (void)p;
            (void)n;
            b10_still_runs_three<A>(s);
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_10_ValueBindingsCopyOrMoveEachElementOnce) { for_each_adaptor(b10_fn{}); }

// --- B-D1-11 ---------------------------------------------------------------
struct b11_fn {
    template<class A>
    void operator()(const A& a) const {
        auto x = a(CntS{}, ex::seq, 3, Cnt{});
        using X = decltype(x);
        static_assert(std::same_as<decltype(ex::default_domain().transform_sender(ex::set_value, x, E0{})), X&>);
        static_assert(std::same_as<
            decltype(ex::default_domain().transform_sender(ex::set_value, std::move(x), E0{})), X>);
        reset_counters();
        auto&& same = ex::default_domain().transform_sender(ex::set_value, x, E0{});
        EXPECT_EQ(std::addressof(same), std::addressof(x));
        EXPECT_EQ(cnt_counts.copies + cnt_counts.moves + cnt_counts.const_rvalues, 0);
        EXPECT_EQ(snd_counts.copies + snd_counts.moves, 0);

        reset_counters();
        auto moved = ex::default_domain().transform_sender(ex::set_value, std::move(x), E0{});
        EXPECT_EQ(snd_counts.copies, 0);
        EXPECT_EQ(snd_counts.moves, 1);
        static_assert(std::same_as<ex::tag_of_t<decltype(moved)>, A>);
        (void)moved;
    }
};

// The three must-fail units and their positive are configure probes (case 11).
TEST(Stage2HeldoutD1, B_D1_11_WrongTagGetsNoBulkLowering) { for_each_final_tag(b11_fn{}); }

// --- B-D1-12 ---------------------------------------------------------------
TEST(Stage2HeldoutD1, B_D1_12_LoweringAnRvalueBulkSender) {
    auto bk = ex::bulk(CntS{}, ex::par, short(7), Cnt{});
    static_assert(!std::is_reference_v<decltype(ex::bulk.transform_sender(ex::set_value, std::move(bk), E0{}))>);
    reset_counters();
    auto lo = ex::bulk.transform_sender(ex::set_value, std::move(bk), E0{});
    const auto child = snd_counts;
    const auto callable = cnt_counts;
    auto& [t, d, c] = lo;
    auto& [p, n, f] = d;
    static_assert(std::same_as<ex::tag_of_t<decltype(lo)>, ex::bulk_chunked_t>);
    static_assert(std::same_as<decltype((n)), short&>);
    static_assert(std::same_as<decltype((c)), CntS&>);
    static_assert(!std::same_as<decltype((f)), Cnt&>);
    static_assert(std::same_as<decltype((p)), policy_binding_t<ex::parallel_policy>>);
    EXPECT_EQ(n, 7);
    EXPECT_EQ(child.copies, 0);
    EXPECT_LE(child.moves, 2);
    EXPECT_EQ(callable.copies, 0);
    EXPECT_EQ(callable.const_rvalues, 0);
    EXPECT_LE(callable.moves, 4);
#if FORGE_Q2_M2
    EXPECT_EQ(std::addressof(p), std::addressof(ex::par));
#endif
    (void)t;
    (void)p;
    (void)c;
    (void)f;

    reset_counters();
    record out;
    run(std::move(lo), out);
    EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2, 3, 4, 5, 6}));
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
    EXPECT_TRUE(out.args.empty());
}

// --- B-D1-13 ---------------------------------------------------------------
template<class S, class Source>
void b13_case(S& bk, Source&& source) {
    using lowered = decltype(ex::bulk.transform_sender(ex::set_value, std::declval<S>(), E0{}));
    static_assert(!std::is_reference_v<lowered>);
    static_assert(std::same_as<
        decltype(ex::bulk.transform_sender(ex::set_value, std::forward<Source>(source), E0{})), lowered>);
    reset_counters();
    auto lo = ex::bulk.transform_sender(ex::set_value, std::forward<Source>(source), E0{});
    EXPECT_EQ(snd_counts.copies, 1);
    // One construction from a const or lvalue source; the rest are moves.
    EXPECT_EQ(cnt_counts.copies + cnt_counts.const_rvalues, 1);

    // The source is unchanged: it runs by an lvalue connect, on a copy.
    reset_counters();
    record first;
    run(bk, first);
    EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
    EXPECT_EQ(cnt_call_numbers(), (std::vector<int>{0, 1, 2}));
    EXPECT_EQ(first.values, 1);
    EXPECT_EQ(callable_of(bk).calls, 0);

    // The lowered sender calls a callable of its own: its count starts at
    // zero, and the source's callable is still untouched afterwards.
    reset_counters();
    record second;
    run(std::move(lo), second);
    EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
    EXPECT_EQ(cnt_call_numbers(), (std::vector<int>{0, 1, 2}));
    EXPECT_EQ(second.values, 1);
    EXPECT_EQ(callable_of(bk).calls, 0);
    for (const auto& entry : cnt_log) EXPECT_NE(entry.id, callable_of(bk).id);
}

TEST(Stage2HeldoutD1, B_D1_13_LoweringLvalueConstLvalueAndConstRvalue) {
    auto bk = ex::bulk(CntS{}, ex::seq, 3, Cnt{});
    {
        SCOPED_TRACE("lvalue");
        b13_case(bk, bk);
    }
    {
        SCOPED_TRACE("const lvalue");
        b13_case(bk, std::as_const(bk));
    }
    {
        SCOPED_TRACE("const rvalue");
        b13_case(bk, std::move(std::as_const(bk)));
    }
}

// --- B-D1-14 ---------------------------------------------------------------
TEST(Stage2HeldoutD1, B_D1_14_NoncopyableChildLowersOnlyAsRvalue) {
    // The lvalue must-fail is a configure probe (case 14).
    auto bk = ex::bulk(CntSMoveOnly{}, ex::seq, 3, Cnt{});
    auto lo = ex::bulk.transform_sender(ex::set_value, std::move(bk), E0{});
    static_assert(std::same_as<ex::tag_of_t<decltype(lo)>, ex::bulk_chunked_t>);
    reset_counters();
    record out;
    run(std::move(lo), out);
    EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
}

// --- B-D1-15 ---------------------------------------------------------------
bool throw_armed = false;
int throws_connects = 0;
int throws_starts = 0;
int throwf_calls = 0;

template<class R>
struct throws_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept {
        ++throws_starts;
        ex::set_value(std::move(dest));
    }
};

struct ThrowS {
    using sender_concept = ex::sender_tag;
    ThrowS() = default;
    ThrowS(const ThrowS&) {
        if (throw_armed) throw int{17};
    }
    ThrowS(ThrowS&&) noexcept {}

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    template<ex::receiver R>
    auto connect(R r) const {
        ++throws_connects;
        return throws_op<R>{std::move(r)};
    }
};

struct ThrowF {
    ThrowF() = default;
    ThrowF(const ThrowF&) {
        if (throw_armed) throw int{23};
    }
    ThrowF(ThrowF&&) noexcept {}
    void operator()(auto&&...) noexcept { ++throwf_calls; }
};

template<class S>
int thrown_by_lowering(S& bk) {
    try {
        (void)ex::bulk.transform_sender(ex::set_value, bk, E0{});
    } catch (int value) {
        return value;
    }
    return 0;
}

template<class S>
int thrown_by_connect(S& bk, record& out) {
    try {
        (void)ex::connect(bk, receiver<>{&out});
    } catch (int value) {
        return value;
    }
    return 0;
}

TEST(Stage2HeldoutD1, B_D1_15_ThrowingCopyDuringLoweringLeavesBeforeAnyOperation) {
    {
        SCOPED_TRACE("child");
        auto bk = ex::bulk(ThrowS{}, ex::seq, 3, Cnt{});
        reset_counters();
        throws_connects = throws_starts = 0;
        record out;
        throw_armed = true;
        const int lowering = thrown_by_lowering(bk);
        const int connecting = thrown_by_connect(bk, out);
        throw_armed = false;
        EXPECT_EQ(lowering, 17);
        EXPECT_EQ(connecting, 17);
        EXPECT_EQ(throws_connects, 0);
        EXPECT_EQ(throws_starts, 0);
        EXPECT_TRUE(cnt_log.empty());
        EXPECT_EQ(out.completions(), 0);

        // The source sender was not changed by the failed attempts.
        run(bk, out);
        EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
        EXPECT_EQ(throws_starts, 1);
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
    {
        SCOPED_TRACE("callable");
        auto bk = ex::bulk(ex::just(), ex::seq, 3, ThrowF{});
        throwf_calls = 0;
        record out;
        throw_armed = true;
        const int lowering = thrown_by_lowering(bk);
        const int connecting = thrown_by_connect(bk, out);
        throw_armed = false;
        EXPECT_EQ(lowering, 23);
        EXPECT_EQ(connecting, 23);
        EXPECT_EQ(throwf_calls, 0);
        EXPECT_EQ(out.completions(), 0);

        run(bk, out);
        EXPECT_EQ(throwf_calls, 3);
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
}

// --- B-D1-16 ---------------------------------------------------------------
struct idx6_entry {
    std::string label;
    int index;
    const void* a;
    const void* b;
    bool operator==(const idx6_entry&) const = default;
};
std::vector<idx6_entry> idx6_log;

struct Idx6 {
    void operator()(short&& i, int& a, std::string& b) { idx6_log.push_back({"RL", i, &a, &b}); }
    void operator()(short& i, int& a, std::string& b) { idx6_log.push_back({"LL", i, &a, &b}); }
    void operator()(short&& i, int&& a, std::string&& b) { idx6_log.push_back({"RR", i, &a, &b}); }
    void operator()(int i, int& a, std::string& b) { idx6_log.push_back({"WIDE", i, &a, &b}); }
};

TEST(Stage2HeldoutD1, B_D1_16_NewFAscendingPrvalueIndicesSameLvalueDatums) {
    // The child's values make Idx6 callable, so the sender is valid; the child
    // is never run.
    auto lo = ex::bulk.transform_sender(
        ex::set_value, ex::bulk(ex::just(1, std::string("y")), ex::seq, short(9), Idx6{}), E0{});
    auto& [t, d, c] = lo;
    auto& [p, n, nf] = d;
    (void)t;
    (void)c;
    (void)p;
    (void)n;
    int a = 1;
    std::string b = "x";

    idx6_log.clear();
    nf(short(2), short(5), a, b);
    EXPECT_EQ(idx6_log, (std::vector<idx6_entry>{{"RL", 2, &a, &b}, {"RL", 3, &a, &b}, {"RL", 4, &a, &b}}));

    idx6_log.clear();
    nf(short(5), short(5), a, b);
    EXPECT_TRUE(idx6_log.empty());

    // The datums are passed on as lvalues even when new_f receives rvalues.
    idx6_log.clear();
    nf(short(0), short(2), std::move(a), std::move(b));
    EXPECT_EQ(idx6_log, (std::vector<idx6_entry>{{"RL", 0, &a, &b}, {"RL", 1, &a, &b}}));
    EXPECT_EQ(b, "x");
}

// --- B-D1-17 ---------------------------------------------------------------
struct seq_entry {
    char kind;
    int index;
    int call;
    bool operator==(const seq_entry&) const = default;
};
std::vector<seq_entry> seq_log;

struct Seq {
    int calls = 0;
    void operator()(int i) { seq_log.push_back({'N', i, calls++}); }
    void operator()(int i) const { seq_log.push_back({'K', i, -1}); }
};

TEST(Stage2HeldoutD1, B_D1_17_NewFAdjacentRangesOneStoredCallableNonConstCall) {
    auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(), ex::seq, 6, Seq{}), E0{});
    auto& [t, d, c] = lo;
    auto& [p, n, nf] = d;
    (void)t;
    (void)c;
    (void)p;
    (void)n;
    // J1: the call operator of new_f is non-const.
    static_assert(std::invocable<decltype(nf)&, int, int>);
    static_assert(!std::invocable<const decltype(nf)&, int, int>);

    seq_log.clear();
    nf(4, 6);
    nf(0, 1);
    nf(1, 4);
    EXPECT_EQ(seq_log, (std::vector<seq_entry>{{'N', 4, 0}, {'N', 5, 1}, {'N', 0, 2}, {'N', 1, 3}, {'N', 2, 4},
                                               {'N', 3, 5}}));
}

// --- B-D1-18 ---------------------------------------------------------------
// None of these callables is ever made to throw.
struct RvOnly {
    void operator()(int&&) noexcept {}
};
struct Opp1 {
    void operator()(int&) noexcept {}
    void operator()(int&&) noexcept(false) {}
};
struct Opp2 {
    void operator()(int&) noexcept(false) {}
    void operator()(int&&) noexcept {}
};
struct CQ {
    void operator()(int) noexcept(false) {}
    void operator()(int) const noexcept {}
};
struct Dat {
    void operator()(int, int&) noexcept {}
    void operator()(int, int&&) noexcept(false) {}
};

TEST(Stage2HeldoutD1, B_D1_18_NewFExceptionSpecificationIsThatOfTheActualCall) {
    {
        auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(), ex::seq, 3, RvOnly{}), E0{});
        auto& [t, d, c] = lo;
        auto& [p, n, nf] = d;
        static_assert(noexcept(nf(0, 0)));
        nf(0, 3);
        (void)t;
        (void)c;
        (void)p;
        (void)n;
    }
    {
        auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(), ex::seq, 3, Opp1{}), E0{});
        auto& [t, d, c] = lo;
        auto& [p, n, nf] = d;
        static_assert(!noexcept(nf(0, 0)));
        (void)t;
        (void)c;
        (void)p;
        (void)n;
        (void)nf;
    }
    {
        auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(), ex::seq, 3, Opp2{}), E0{});
        auto& [t, d, c] = lo;
        auto& [p, n, nf] = d;
        static_assert(noexcept(nf(0, 0)));
        (void)t;
        (void)c;
        (void)p;
        (void)n;
        (void)nf;
    }
    {
        auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(), ex::seq, 3, CQ{}), E0{});
        auto& [t, d, c] = lo;
        auto& [p, n, nf] = d;
        static_assert(!noexcept(nf(0, 0)));
        (void)t;
        (void)c;
        (void)p;
        (void)n;
        (void)nf;
    }
    {
        auto lo = ex::bulk.transform_sender(ex::set_value, ex::bulk(ex::just(1), ex::seq, 3, Dat{}), E0{});
        auto& [t, d, c] = lo;
        auto& [p, n, nf] = d;
        int x = 0;
        static_assert(noexcept(nf(0, 0, x)));
        // The datum is passed on as an lvalue.
        static_assert(noexcept(nf(0, 0, std::move(x))));
        (void)t;
        (void)c;
        (void)p;
        (void)n;
        (void)nf;
        (void)x;
    }
    // An rvalue-only index callable runs into a receiver that has only set_value().
    int hits = 0;
    auto op = ex::connect(ex::bulk(ex::just(), ex::seq, 3, RvOnly{}), value_only_receiver{&hits});
    ex::start(op);
    EXPECT_EQ(hits, 1);
}

// --- B-D1-19 ---------------------------------------------------------------
// No program-defined domain exists in this translation unit.
template<class Env>
void b19_case(const Env& env) {
    auto bk = ex::bulk(CntS{}, ex::seq, 3, Cnt{});
    auto ch = ex::bulk_chunked(CntS{}, ex::seq, 3, Cnt{});
    auto un = ex::bulk_unchunked(CntS{}, ex::seq, 3, Cnt{});
    using lowered = decltype(ex::bulk.transform_sender(ex::set_value, std::move(bk), E0{}));
    static_assert(!std::is_reference_v<lowered>);
    static_assert(std::same_as<ex::tag_of_t<lowered>, ex::bulk_chunked_t>);
    static_assert(std::same_as<decltype(ex::transform_sender(std::move(bk), env)), lowered>);
    static_assert(std::same_as<decltype(ex::transform_sender(bk, env)), lowered>);
    static_assert(std::same_as<decltype(ex::transform_sender(std::as_const(bk), env)), lowered>);
    static_assert(std::same_as<decltype(ex::transform_sender(ch, env)), decltype(ch)&>);
    static_assert(std::same_as<decltype(ex::transform_sender(std::as_const(ch), env)), const decltype(ch)&>);
    static_assert(std::same_as<decltype(ex::transform_sender(un, env)), decltype(un)&>);
    static_assert(std::same_as<decltype(ex::transform_sender(std::as_const(un), env)), const decltype(un)&>);

    reset_counters();
    {
        [[maybe_unused]] auto once = ex::transform_sender(bk, env);
        EXPECT_EQ(snd_counts.copies, 1) << "one lowering, not two";
    }
    reset_counters();
    EXPECT_EQ(std::addressof(ex::transform_sender(ch, env)), std::addressof(ch));
    EXPECT_EQ(std::addressof(ex::transform_sender(un, env)), std::addressof(un));
    EXPECT_EQ(cnt_counts.copies + cnt_counts.moves + cnt_counts.const_rvalues, 0);
    EXPECT_EQ(snd_counts.copies + snd_counts.moves, 0);

    {
        SCOPED_TRACE("bulk");
        reset_counters();
        record out;
        run_in(std::move(bk), out, env);
        EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
        EXPECT_EQ(snd_counts.copies, 0);
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
    {
        SCOPED_TRACE("bulk_chunked");
        reset_counters();
        record out;
        run_in(std::move(ch), out, env);
        EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 3}));
        EXPECT_EQ(cnt_log.size(), 1u);
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
    {
        SCOPED_TRACE("bulk_unchunked");
        reset_counters();
        record out;
        run_in(std::move(un), out, env);
        EXPECT_EQ(flat_cnt_log(), (std::vector<long long>{0, 1, 2}));
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
}

TEST(Stage2HeldoutD1, B_D1_19_NeutralRoutingOneLoweringForBulkNoneForFinalTags) {
    {
        SCOPED_TRACE("env<>");
        b19_case(E0{});
    }
    {
        // An environment whose only query is not a domain query.
        SCOPED_TRACE("stop-token environment");
        b19_case(ex::prop(std::get_stop_token, std::never_stop_token{}));
    }
}

// --- B-D1-20 and B-D1-22 -----------------------------------------------------
struct category_result {
    std::string letters;
    int copies;
    bool long_rvalue;
    bool int_rvalue;
    long long number;
    int values;
    int completions;
};

template<class S>
category_result connect_category(S&& sender) {
    cat_letters.clear();
    cat_counts.reset();
    record out;
    auto op = ex::connect(std::forward<S>(sender), receiver<>{&out});
    const int copies = cat_counts.copies;
    ex::start(op);
    const bool one = out.args.size() == 1;
    return {cat_letters, copies, one && is_arg<long&&>(out.args[0]), one && is_arg<int&&>(out.args[0]), out.number,
            out.values, out.completions()};
}

struct b20_fn {
    template<class A>
    void operator()(const A& a) const {
        auto s = a(CatS{}, ex::seq, 2, noop_fn{});
        using S = decltype(s);
        static_assert(sigs_are<S, ex::set_value_t(int)>);
        static_assert(sigs_are<S&, ex::set_value_t(long)>);
        static_assert(sigs_are<const S&, ex::set_value_t(long)>);
        static_assert(sigs_are<const S, ex::set_value_t(long)>);
        {
            SCOPED_TRACE("S&");
            const auto got = connect_category(s);
            EXPECT_EQ(got.letters, "C");
            EXPECT_EQ(got.copies, 0);
            EXPECT_TRUE(got.long_rvalue);
            EXPECT_EQ(got.number, 1);
            EXPECT_EQ(got.values, 1);
            EXPECT_EQ(got.completions, 1);
        }
        {
            SCOPED_TRACE("const S&");
            const auto got = connect_category(std::as_const(s));
            EXPECT_EQ(got.letters, "C");
            EXPECT_EQ(got.copies, 0);
            EXPECT_TRUE(got.long_rvalue);
            EXPECT_EQ(got.number, 1);
            EXPECT_EQ(got.values, 1);
            EXPECT_EQ(got.completions, 1);
        }
        {
            SCOPED_TRACE("const S&&");
            const auto got = connect_category(std::move(std::as_const(s)));
            EXPECT_EQ(got.letters, "C");
            EXPECT_EQ(got.copies, 0);
            EXPECT_TRUE(got.long_rvalue);
            EXPECT_EQ(got.number, 1);
            EXPECT_EQ(got.values, 1);
            EXPECT_EQ(got.completions, 1);
        }
        {
            // The lvalue cases left s usable.
            SCOPED_TRACE("S&&");
            const auto got = connect_category(std::move(s));
            EXPECT_EQ(got.letters, "R");
            EXPECT_EQ(got.copies, 0);
            EXPECT_TRUE(got.int_rvalue);
            EXPECT_EQ(got.number, 1);
            EXPECT_EQ(got.values, 1);
            EXPECT_EQ(got.completions, 1);
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_20_FinalTagsConnectTheChildInTheSenderCategory) { for_each_final_tag(b20_fn{}); }

TEST(Stage2HeldoutD1, B_D1_22_BulkConnectsAChildLoweredAsAnRvalue) {
    auto s = ex::bulk(CatS{}, ex::seq, 2, noop_fn{});
    using S = decltype(s);
    static_assert(sigs_are<S, ex::set_value_t(int)>);
    static_assert(sigs_are<S&, ex::set_value_t(int)>);
    static_assert(sigs_are<const S&, ex::set_value_t(int)>);
    static_assert(sigs_are<const S, ex::set_value_t(int)>);
    {
        SCOPED_TRACE("S&");
        const auto got = connect_category(s);
        EXPECT_EQ(got.letters, "R");
        EXPECT_EQ(got.copies, 1);
        EXPECT_TRUE(got.int_rvalue);
        EXPECT_EQ(got.number, 1);
        EXPECT_EQ(got.values, 1);
        EXPECT_EQ(got.completions, 1);
    }
    {
        SCOPED_TRACE("const S&");
        const auto got = connect_category(std::as_const(s));
        EXPECT_EQ(got.letters, "R");
        EXPECT_EQ(got.copies, 1);
        EXPECT_TRUE(got.int_rvalue);
        EXPECT_EQ(got.number, 1);
        EXPECT_EQ(got.values, 1);
        EXPECT_EQ(got.completions, 1);
    }
    {
        SCOPED_TRACE("const S&&");
        const auto got = connect_category(std::move(std::as_const(s)));
        EXPECT_EQ(got.letters, "R");
        EXPECT_EQ(got.copies, 1);
        EXPECT_TRUE(got.int_rvalue);
        EXPECT_EQ(got.number, 1);
        EXPECT_EQ(got.values, 1);
        EXPECT_EQ(got.completions, 1);
    }
    {
        SCOPED_TRACE("S&&");
        const auto got = connect_category(std::move(s));
        EXPECT_EQ(got.letters, "R");
        EXPECT_EQ(got.copies, 0);
        EXPECT_TRUE(got.int_rvalue);
        EXPECT_EQ(got.number, 1);
        EXPECT_EQ(got.values, 1);
        EXPECT_EQ(got.completions, 1);
    }
}

// --- B-D1-21 ---------------------------------------------------------------
struct b21_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("(a) rvalue");
            auto s = a(CntS{}, ex::seq, 2, Cnt{});
            reset_counters();
            record out;
            auto op = ex::connect(std::move(s), receiver<>{&out});
            EXPECT_EQ(cnt_counts.copies + cnt_counts.const_rvalues, 0);
            EXPECT_EQ(snd_counts.copies, 0);
            (void)op;
        }
        {
            SCOPED_TRACE("(b) lvalue");
            auto s = a(CntS{}, ex::seq, 2, Cnt{});
            const int source_id = callable_of(s).id;
            reset_counters();
            record out;
            auto op = ex::connect(s, receiver<>{&out});
            EXPECT_EQ(cnt_counts.copies + cnt_counts.const_rvalues, 1);
            EXPECT_EQ(snd_counts.copies, 0);
            ex::start(op);
            // The indices are logged by the copy; the source's own callable
            // was not called.
            EXPECT_EQ(flat_cnt_log(), expected_indices<A>(2));
            ASSERT_FALSE(cnt_log.empty());
            for (const auto& entry : cnt_log) EXPECT_NE(entry.id, source_id);
            EXPECT_EQ(callable_of(s).calls, 0);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.completions(), 1);

            // The source connects again.
            reset_counters();
            record again;
            run(s, again);
            EXPECT_EQ(flat_cnt_log(), expected_indices<A>(2));
            EXPECT_EQ(again.values, 1);
            EXPECT_EQ(callable_of(s).calls, 0);
        }
        {
            SCOPED_TRACE("move-only child, rvalue");
            auto m = a(CntSMoveOnly{}, ex::seq, 2, Cnt{});
            reset_counters();
            record out;
            run(std::move(m), out);
            EXPECT_EQ(flat_cnt_log(), expected_indices<A>(2));
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.completions(), 1);
        }
    }
};

// The noncopyable-lvalue must-fail is a configure probe (case 21).
TEST(Stage2HeldoutD1, B_D1_21_FinalTagsCallableOwnershipAtConnect) { for_each_final_tag(b21_fn{}); }

// --- B-D1-23 ---------------------------------------------------------------
template<class R>
struct multi_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest), 7); }
};

struct MultiS {
    using sender_concept = ex::sender_tag;
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int), ex::set_value_t(std::string), ex::set_error_t(int)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return multi_op<R>{std::move(r)}; }
};

template<bool Chunked>
struct NT {
    void operator()(int, auto&) noexcept {}
};
template<>
struct NT<true> {
    void operator()(int, int, auto&) noexcept {}
};
// Not noexcept; never throws in the test.
template<bool Chunked>
struct TH {
    void operator()(int, auto&) {}
};
template<>
struct TH<true> {
    void operator()(int, int, auto&) {}
};
template<bool Chunked>
struct Mixed {
    void operator()(int, int&) noexcept {}
    void operator()(int, std::string&) {}
};
template<>
struct Mixed<true> {
    void operator()(int, int, int&) noexcept {}
    void operator()(int, int, std::string&) {}
};
// The index overloads have opposite specifications.
template<bool Chunked>
struct ByCat {
    void operator()(int&, auto&) {}
    void operator()(int&&, auto&) noexcept {}
};
template<>
struct ByCat<true> {
    void operator()(int&, int&, auto&) {}
    void operator()(int&&, int&&, auto&) noexcept {}
};

// RV accepts set_value(int), set_value(std::string) and set_error(int) only.
struct RV {
    using receiver_concept = ex::receiver_tag;
    record* out;
    void set_value(int&& v) && noexcept {
        ++out->values;
        out->number = v;
    }
    void set_value(std::string&&) && noexcept { ++out->values; }
    void set_error(int) && noexcept { ++out->errors; }
};
// RE additionally accepts set_error(std::exception_ptr).
struct RE {
    using receiver_concept = ex::receiver_tag;
    record* out;
    void set_value(int&& v) && noexcept {
        ++out->values;
        out->number = v;
    }
    void set_value(std::string&&) && noexcept { ++out->values; }
    void set_error(int) && noexcept { ++out->errors; }
    void set_error(std::exception_ptr) && noexcept { ++out->errors; }
};

struct b23_fn {
    template<class A>
    void operator()(const A& a) const {
        constexpr bool chunked = is_chunked<A>;
        using nt = decltype(a(MultiS{}, ex::seq, 3, NT<chunked>{}));
        using th = decltype(a(MultiS{}, ex::seq, 3, TH<chunked>{}));
        using mixed = decltype(a(MultiS{}, ex::seq, 3, Mixed<chunked>{}));
        using by_cat = decltype(a(MultiS{}, ex::seq, 3, ByCat<chunked>{}));
        static_assert(sigs_are<nt, ex::set_value_t(int), ex::set_value_t(std::string), ex::set_error_t(int)>);
        static_assert(sigs_are<th, ex::set_value_t(int), ex::set_value_t(std::string), ex::set_error_t(int),
                               ex::set_error_t(std::exception_ptr)>);
        static_assert(sigs_are<mixed, ex::set_value_t(int), ex::set_value_t(std::string), ex::set_error_t(int),
                               ex::set_error_t(std::exception_ptr)>);
        static_assert(!advertises<by_cat, ex::set_error_t(std::exception_ptr)>);
        static_assert(connects_to<nt, RV>);
        static_assert(connects_to<by_cat, RV>);
        static_assert(connects_to<th, RE>);
        static_assert(connects_to<mixed, RE>);
        static_assert(sigs_are<decltype(a(ex::just(1), ex::seq, 3, Mixed<chunked>{})), ex::set_value_t(int)>);

        {
            SCOPED_TRACE("NT");
            record out;
            auto op = ex::connect(a(MultiS{}, ex::seq, 3, NT<chunked>{}), RV{&out});
            ex::start(op);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.number, 7);
            EXPECT_EQ(out.completions(), 1);
        }
        {
            SCOPED_TRACE("ByCat");
            record out;
            auto op = ex::connect(a(MultiS{}, ex::seq, 3, ByCat<chunked>{}), RV{&out});
            ex::start(op);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.number, 7);
            EXPECT_EQ(out.completions(), 1);
        }
    }
};

// connect(S&&, RV) for TH and Mixed is a must-fail configure probe (case 23).
// The Mixed unit is a recorded defect: see the defect CTests of
// stage2_heldout_d1.cmake.
TEST(Stage2HeldoutD1, B_D1_23_ExceptionPtrSignatureExactlyWhenTheActualCallCanThrow) { for_each_adaptor(b23_fn{}); }

// --- B-D1-24 ---------------------------------------------------------------
template<class R>
struct dep_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest), 1, std::string("x")); }
};

// A dependent sender: it has no environment-free signatures, and in any
// environment it advertises exactly set_value_t(int, std::string). The
// backport does not provide the dependent_sender concept (ledger: "dependent
// sender concept surface: not implemented"), so that precondition of the
// fixture is not asserted here.
struct DepS {
    using sender_concept = ex::sender_tag;
    template<class, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int, std::string)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return dep_op<R>{std::move(r)}; }
};

// Dependent, with two value signatures.
struct DepM {
    using sender_concept = ex::sender_tag;
    template<class, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int), ex::set_value_t(std::string)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return multi_op<R>{std::move(r)}; }
};

// The manifest's callables are lambdas: their call operators are const.
struct too_few {
    void operator()(int) const {}
};
struct too_many {
    void operator()(int, int&, std::string&, int) const {}
};
struct rvalue_datum {
    void operator()(int, int&&, std::string&) const {}
};
struct string_index {
    void operator()(std::string, int&, std::string&) const {}
};
struct one_index {
    void operator()(int, int&, std::string&) const {}
};
struct two_indices {
    void operator()(int, int, int&, std::string&) const {}
};
struct int_datum_only {
    void operator()(int, int&) const {}
};
struct chunked_int_datum_only {
    void operator()(int, int, int&) const {}
};

template<class A, class Child, class F>
void b24_rejected(const A& a) {
    // Forming the sender must compile: the child is dependent.
    auto s = a(Child{}, ex::seq, 3, F{});
    static_assert(!ex::sender_in<decltype(s), E0>);
    static_assert(!connects_to_accept_all<decltype(s)>);
    (void)s;
}

struct b24_positive_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("DepS");
            auto s = a(DepS{}, ex::seq, 3, any_fn{});
            static_assert(ex::sender_in<decltype(s), E0>);
            static_assert(connects_to_accept_all<decltype(s)>);
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.completions(), 1);
        }
        {
            SCOPED_TRACE("DepM");
            auto s = a(DepM{}, ex::seq, 3, any_fn{});
            static_assert(ex::sender_in<decltype(s), E0>);
            static_assert(connects_to_accept_all<decltype(s)>);
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.completions(), 1);
        }
    }
};

// Rows (a)-(f) with the non-dependent child are must-fail configure probes (case 24).
TEST(Stage2HeldoutD1, B_D1_24_UncallableCallableMakesConnectNonViable) {
    // (a) too few parameters
    b24_rejected<ex::bulk_t, DepS, too_few>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepS, too_few>(ex::bulk_unchunked);
    // (b) too many
    b24_rejected<ex::bulk_t, DepS, too_many>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepS, too_many>(ex::bulk_unchunked);
    // (c) a datum is offered as an lvalue
    b24_rejected<ex::bulk_t, DepS, rvalue_datum>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepS, rvalue_datum>(ex::bulk_unchunked);
    // (d) the index is not convertible
    b24_rejected<ex::bulk_t, DepS, string_index>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepS, string_index>(ex::bulk_unchunked);
    // (e) one index instead of two
    b24_rejected<ex::bulk_chunked_t, DepS, one_index>(ex::bulk_chunked);
    // (f) two indices instead of one
    b24_rejected<ex::bulk_t, DepS, two_indices>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepS, two_indices>(ex::bulk_unchunked);
    // (g) one of two value signatures is not callable
    b24_rejected<ex::bulk_t, DepM, int_datum_only>(ex::bulk);
    b24_rejected<ex::bulk_unchunked_t, DepM, int_datum_only>(ex::bulk_unchunked);
    b24_rejected<ex::bulk_chunked_t, DepM, chunked_int_datum_only>(ex::bulk_chunked);

    // The paired positive of every row: the generic callable.
    for_each_adaptor(b24_positive_fn{});
}

// --- B-D1-25 ---------------------------------------------------------------
// A class that no integer can construct: a callable that no index can call.
struct NotAnIndex {
    NotAnIndex() = delete;
};
struct not_an_index_fn {
    void operator()(NotAnIndex&) const {}
};

template<class R>
struct err_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_error(std::move(dest), 42); }
};
struct ErrS {
    using sender_concept = ex::sender_tag;
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(int)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return err_op<R>{std::move(r)}; }
};

struct b25_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("(1) just_error(42)");
            auto s = a(ex::just_error(42), ex::seq, 5, Cnt{});
            static_assert(sigs_are<decltype(s), ex::set_error_t(int)>);
            reset_counters();
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.errors, 1);
            EXPECT_EQ(out.completions(), 1);
            ASSERT_EQ(out.args.size(), 1u);
            EXPECT_TRUE(is_arg<int&&>(out.args[0]));
            EXPECT_EQ(out.number, 42);
            EXPECT_TRUE(cnt_log.empty());
        }
        {
            SCOPED_TRACE("(2) just_stopped()");
            auto s = a(ex::just_stopped(), ex::seq, 5, Cnt{});
            static_assert(sigs_are<decltype(s), ex::set_stopped_t()>);
            reset_counters();
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.stops, 1);
            EXPECT_EQ(out.completions(), 1);
            EXPECT_TRUE(cnt_log.empty());
        }
        {
            // The child has no value signature, so the sender is valid.
            SCOPED_TRACE("(3) a callable no index can call");
            auto s = a(ex::just_error(std::string("e")), ex::seq, 5, not_an_index_fn{});
            static_assert(sigs_are<decltype(s), ex::set_error_t(std::string)>);
            static_assert(connects_to_accept_all<decltype(s)>);
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.errors, 1);
            EXPECT_EQ(out.completions(), 1);
            ASSERT_EQ(out.args.size(), 1u);
            EXPECT_TRUE(is_arg<std::string&&>(out.args[0]));
            EXPECT_EQ(out.text, "e");
        }
        {
            SCOPED_TRACE("(4) a value-capable child that fails at run time");
            auto s = a(ErrS{}, ex::seq, 5, Cnt{});
            reset_counters();
            record out;
            run(std::move(s), out);
            EXPECT_EQ(out.errors, 1);
            EXPECT_EQ(out.completions(), 1);
            ASSERT_EQ(out.args.size(), 1u);
            EXPECT_TRUE(is_arg<int&&>(out.args[0]));
            EXPECT_EQ(out.number, 42);
            EXPECT_TRUE(cnt_log.empty());
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_25_ChildErrorOrStoppedIsForwardedWithoutAskingTheCallable) { for_each_adaptor(b25_fn{}); }

// --- B-D1-26 ---------------------------------------------------------------
struct MO {
    int value;
    explicit MO(int v) noexcept : value(v) {}
    MO(MO&&) = default;
    MO(const MO&) = delete;
};

const void* dat_m = nullptr;
const void* dat_k = nullptr;

// The operation state owns the two datums and publishes their addresses.
template<class R>
struct dat_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    MO m{3};
    int k = 4;
    void start() & noexcept {
        dat_m = &m;
        dat_k = &k;
        ex::set_value(std::move(dest), std::move(m), k);
    }
};
struct DatS {
    using sender_concept = ex::sender_tag;
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(MO, int&)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return dat_op<R>{std::move(r)}; }
};

struct seen_entry {
    long long begin;
    long long end;
    const void* a;
    const void* b;
    bool operator==(const seen_entry&) const = default;
};
std::vector<seen_entry> seen_log;

template<bool Chunked>
struct Seen {
    void operator()(int i, MO& a, int& b) { seen_log.push_back({i, -1, &a, &b}); }
};
template<>
struct Seen<true> {
    void operator()(int b, int e, MO& a, int& d) { seen_log.push_back({b, e, &a, &d}); }
};
template<bool Chunked>
struct Thrower {
    void operator()(int i, MO& a, int& b) {
        seen_log.push_back({i, -1, &a, &b});
        if (i == 2) throw std::out_of_range("boom");
    }
};
template<>
struct Thrower<true> {
    void operator()(int b, int e, MO& a, int& d) {
        seen_log.push_back({b, e, &a, &d});
        throw std::out_of_range("boom");
    }
};

struct b26_fn {
    template<class A>
    void operator()(const A& a) const {
        constexpr bool chunked = is_chunked<A>;
        {
            SCOPED_TRACE("Seen");
            auto s = a(DatS{}, ex::seq, 3, Seen<chunked>{});
            // The callable is not noexcept.
            static_assert(sigs_are<decltype(s), ex::set_value_t(MO, int&), ex::set_error_t(std::exception_ptr)>);
            seen_log.clear();
            dat_m = dat_k = nullptr;
            record out;
            run(std::move(s), out);
            ASSERT_NE(dat_m, nullptr);
            if constexpr (chunked) {
                EXPECT_EQ(seen_log, (std::vector<seen_entry>{{0, 3, dat_m, dat_k}}));
            } else {
                EXPECT_EQ(seen_log,
                          (std::vector<seen_entry>{{0, -1, dat_m, dat_k}, {1, -1, dat_m, dat_k}, {2, -1, dat_m, dat_k}}));
            }
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.completions(), 1);
            ASSERT_EQ(out.args.size(), 2u);
            EXPECT_TRUE(is_arg<MO&&>(out.args[0]));
            EXPECT_EQ(out.args[0].address, dat_m);
            EXPECT_TRUE(is_arg<int&>(out.args[1]));
            EXPECT_EQ(out.args[1].address, dat_k);
        }
        {
            SCOPED_TRACE("Thrower");
            auto s = a(DatS{}, ex::seq, 5, Thrower<chunked>{});
            seen_log.clear();
            record out;
            run(std::move(s), out);
            if constexpr (chunked) {
                ASSERT_EQ(seen_log.size(), 1u);
                EXPECT_EQ(seen_log[0].begin, 0);
                EXPECT_EQ(seen_log[0].end, 5);
            } else {
                ASSERT_EQ(seen_log.size(), 3u);
                EXPECT_EQ(seen_log[0].begin, 0);
                EXPECT_EQ(seen_log[1].begin, 1);
                EXPECT_EQ(seen_log[2].begin, 2);
            }
            EXPECT_EQ(out.values, 0);
            ASSERT_EQ(out.errors, 1);
            EXPECT_EQ(out.completions(), 1);
            ASSERT_EQ(out.args.size(), 1u);
            EXPECT_EQ(out.args[0].type, std::type_index(typeid(std::exception_ptr)));
            ASSERT_TRUE(out.exception);
            // Type and message, not exception_ptr identity.
            try {
                std::rethrow_exception(out.exception);
            } catch (const std::out_of_range& error) {
                EXPECT_STREQ(error.what(), "boom");
            } catch (...) {
                ADD_FAILURE() << "unexpected exception type";
            }
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_26_CallableSeesLvaluesReceiverGetsOriginalCategories) { for_each_adaptor(b26_fn{}); }

// --- B-D1-27 ---------------------------------------------------------------
// A simple allocator carrying an ID.
template<class T>
struct IdAlloc {
    using value_type = T;
    int id = 0;
    IdAlloc() = default;
    explicit IdAlloc(int i) noexcept : id(i) {}
    template<class U>
    IdAlloc(const IdAlloc<U>& o) noexcept : id(o.id) {}
    T* allocate(std::size_t n) { return std::allocator<T>{}.allocate(n); }
    void deallocate(T* p, std::size_t n) noexcept { std::allocator<T>{}.deallocate(p, n); }
    template<class U>
    bool operator==(const IdAlloc<U>& o) const noexcept { return id == o.id; }
};

std::vector<int> af_seen;

struct AF {
    using allocator_type = IdAlloc<std::byte>;
    int id;
    explicit AF(int i) noexcept : id(i) {}
    AF(const AF&) noexcept = default;
    AF(AF&&) noexcept = default;
    AF(std::allocator_arg_t, const allocator_type& a, const AF&) noexcept : id(a.id) {}
    AF(std::allocator_arg_t, const allocator_type& a, AF&&) noexcept : id(a.id) {}
    void operator()(auto...) noexcept { af_seen.push_back(id); }
};
static_assert(std::uses_allocator_v<AF, IdAlloc<std::byte>>);

template<class S>
int af_id_of(S& s) {
    auto& [t, d, c] = s;
    auto& [p, n, f] = d;
    (void)t;
    (void)c;
    (void)p;
    (void)n;
    return f.id;
}

struct b27_fn {
    template<class A>
    void operator()(const A& a) const {
        // ID A = 1 is the callable's; ID B = 2 is the receiver's allocator.
        constexpr bool lowered = std::same_as<A, ex::bulk_t>;
        const std::size_t calls = is_chunked<A> ? 1u : 2u;
        const auto with_allocator = std::vector<int>(calls, lowered ? 1 : 2);
        const auto control = std::vector<int>(calls, 1);
        const auto alloc_env = ex::prop(std::get_allocator, IdAlloc<std::byte>{2});
        {
            SCOPED_TRACE("rvalue, allocator B");
            af_seen.clear();
            record out;
            run_in(a(ex::just(), ex::seq, 2, AF{1}), out, alloc_env);
            EXPECT_EQ(af_seen, with_allocator);
            EXPECT_EQ(out.values, 1);
        }
        {
            SCOPED_TRACE("rvalue, control");
            af_seen.clear();
            record out;
            run(a(ex::just(), ex::seq, 2, AF{1}), out);
            EXPECT_EQ(af_seen, control);
            EXPECT_EQ(out.values, 1);
        }
        {
            SCOPED_TRACE("lvalue, allocator B");
            auto s = a(ex::just(), ex::seq, 2, AF{1});
            af_seen.clear();
            record out;
            run_in(s, out, alloc_env);
            EXPECT_EQ(af_seen, with_allocator);
            EXPECT_EQ(out.values, 1);
            // The source sender's own callable keeps its ID.
            EXPECT_EQ(af_id_of(s), 1);
        }
        {
            SCOPED_TRACE("lvalue, control");
            auto s = a(ex::just(), ex::seq, 2, AF{1});
            af_seen.clear();
            record out;
            run(s, out);
            EXPECT_EQ(af_seen, control);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(af_id_of(s), 1);
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_27_ReceiverAllocatorReachesFinalTagCallablesOnly) {
    for_each_adaptor(b27_fn{});

    // The signed noexcept(connect) fixture (T1 S9; owner ruling U3): an rvalue
    // sender, a just() child, an int shape, a nothrow callable and a receiver
    // with a noexcept move and environment env<>.
    using chunked = decltype(ex::bulk_chunked(ex::just(), ex::seq, 3, noop_fn{}));
    using unchunked = decltype(ex::bulk_unchunked(ex::just(), ex::seq, 3, noop_fn{}));
    using plain = decltype(ex::bulk(ex::just(), ex::seq, 3, noop_fn{}));
    static_assert(std::is_nothrow_move_constructible_v<value_only_receiver>);
    static_assert(noexcept(ex::connect(std::declval<chunked>(), std::declval<value_only_receiver>())));
    static_assert(noexcept(ex::connect(std::declval<unchunked>(), std::declval<value_only_receiver>())));
    static_assert(!noexcept(ex::connect(std::declval<plain>(), std::declval<value_only_receiver>())));
}

// --- B-D1-28 ---------------------------------------------------------------
struct shape_entry {
    long long begin;
    long long end;
    const void* datum;
};
std::vector<shape_entry> shape_log;

struct ShapeLog {
    template<class I>
    void operator()(I i, std::string& d) {
        shape_log.push_back({static_cast<long long>(i), -1, &d});
    }
    template<class I>
    void operator()(I b, I e, std::string& d) {
        shape_log.push_back({static_cast<long long>(b), static_cast<long long>(e), &d});
    }
};

// expected is the number of indices: 0 for a zero or negative shape.
template<class A, class Shape>
void b28_case(const A& a, Shape shape, long long expected) {
    shape_log.clear();
    record out;
    run(a(ex::just(std::string("d")), ex::seq, shape, ShapeLog{}), out);
    if constexpr (is_chunked<A>) {
        if (expected == 0) {
            EXPECT_TRUE(shape_log.empty());
        } else {
            ASSERT_EQ(shape_log.size(), 1u);
            EXPECT_EQ(shape_log[0].begin, 0);
            EXPECT_EQ(shape_log[0].end, expected);
        }
    } else {
        ASSERT_EQ(shape_log.size(), static_cast<std::size_t>(expected));
        for (long long i = 0; i != expected; ++i) {
            EXPECT_EQ(shape_log[static_cast<std::size_t>(i)].begin, i);
            EXPECT_EQ(shape_log[static_cast<std::size_t>(i)].end, -1);
        }
    }
    for (const auto& entry : shape_log) EXPECT_EQ(entry.datum, shape_log[0].datum);
    // The receiver completes exactly once, also in the rows with no call.
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
    ASSERT_EQ(out.args.size(), 1u);
    EXPECT_TRUE(is_arg<std::string&&>(out.args[0]));
    EXPECT_EQ(out.text, "d");
}

struct b28_fn {
    template<class A>
    void operator()(const A& a) const {
        {
            SCOPED_TRACE("0");
            b28_case(a, 0, 0);
        }
        {
            SCOPED_TRACE("0u");
            b28_case(a, 0u, 0);
        }
        {
            SCOPED_TRACE("-1");
            b28_case(a, -1, 0);
        }
        {
            SCOPED_TRACE("INT_MIN");
            b28_case(a, std::numeric_limits<int>::min(), 0);
        }
        {
            SCOPED_TRACE("LLONG_MIN");
            b28_case(a, std::numeric_limits<long long>::min(), 0);
        }
        {
            SCOPED_TRACE("1");
            b28_case(a, 1, 1);
        }
        {
            SCOPED_TRACE("5");
            b28_case(a, 5, 5);
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_28_SerialShapesZeroNegativeOneFive) { for_each_adaptor(b28_fn{}); }

// --- B-D1-29 ---------------------------------------------------------------
std::vector<std::string> label_log;
std::vector<int> narrow_log;

// Overloaded on the index type.
struct IdxT {
    void operator()(unsigned char) { label_log.push_back("UC"); }
    void operator()(int) { label_log.push_back("INT"); }
    void operator()(std::size_t) { label_log.push_back("SZ"); }
    void operator()(unsigned char, unsigned char) { label_log.push_back("UC"); }
    void operator()(int, int) { label_log.push_back("INT"); }
    void operator()(std::size_t, std::size_t) { label_log.push_back("SZ"); }
};
// Overloaded on the index category.
template<bool Chunked>
struct IdxC {
    void operator()(std::size_t&) { label_log.push_back("LV"); }
    void operator()(std::size_t&&) { label_log.push_back("RV"); }
};
template<>
struct IdxC<true> {
    void operator()(std::size_t&, std::size_t&) { label_log.push_back("LV"); }
    void operator()(std::size_t&&, std::size_t&&) { label_log.push_back("RV"); }
};
// Rvalue indices only.
template<bool Chunked>
struct RvIdx {
    void operator()(std::size_t&&) { label_log.push_back("RV"); }
};
template<>
struct RvIdx<true> {
    void operator()(std::size_t&&, std::size_t&&) { label_log.push_back("RV"); }
};
struct NarrowLog {
    template<class I>
    void operator()(I i) {
        static_assert(sizeof(I) == 1);
        narrow_log.push_back(static_cast<int>(i));
    }
};

struct b29_fn {
    template<class A>
    void operator()(const A& a) const {
        constexpr bool chunked = is_chunked<A>;
        const std::size_t calls = chunked ? 1u : 3u;
        {
            SCOPED_TRACE("type control");
            label_log.clear();
            record out;
            run(a(ex::just(), ex::seq, static_cast<unsigned char>(3), IdxT{}), out);
            EXPECT_EQ(label_log, std::vector<std::string>(calls, "UC"));
            EXPECT_EQ(out.values, 1);
        }
        {
            SCOPED_TRACE("category control");
            label_log.clear();
            record out;
            run(a(ex::just(), ex::seq, std::size_t{3}, IdxC<chunked>{}), out);
            EXPECT_EQ(label_log, std::vector<std::string>(calls, "RV"));
            EXPECT_EQ(out.values, 1);
        }
        {
            SCOPED_TRACE("rvalue-only positive");
            label_log.clear();
            record out;
            run(a(ex::just(), ex::seq, std::size_t{3}, RvIdx<chunked>{}), out);
            EXPECT_EQ(label_log, std::vector<std::string>(calls, "RV"));
            EXPECT_EQ(out.values, 1);
        }
    }
};

TEST(Stage2HeldoutD1, B_D1_29_SerialIndexTypeAndCategory) { for_each_adaptor(b29_fn{}); }

template<class A, class Shape>
void b29_narrow_max(const A& a, Shape shape) {
    narrow_log.clear();
    record out;
    run(a(ex::just(), ex::seq, shape, NarrowLog{}), out);
    ASSERT_EQ(narrow_log.size(), static_cast<std::size_t>(shape));
    for (int i = 0; i != static_cast<int>(shape); ++i) EXPECT_EQ(narrow_log[static_cast<std::size_t>(i)], i);
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
}

TEST(Stage2HeldoutD1, B_D1_29_MaximumOfANarrowType) {
    {
        SCOPED_TRACE("bulk, signed char 127");
        b29_narrow_max(ex::bulk, static_cast<signed char>(127));
    }
    {
        SCOPED_TRACE("bulk, unsigned char 255");
        b29_narrow_max(ex::bulk, static_cast<unsigned char>(255));
    }
    {
        SCOPED_TRACE("bulk_unchunked, signed char 127");
        b29_narrow_max(ex::bulk_unchunked, static_cast<signed char>(127));
    }
    {
        SCOPED_TRACE("bulk_unchunked, unsigned char 255");
        b29_narrow_max(ex::bulk_unchunked, static_cast<unsigned char>(255));
    }
}

struct wide_record {
    int calls = 0;
    bool types_match = false;
    bool begin_zero = false;
    bool end_is_max = false;
};
wide_record wide_seen;

// Records its two arguments and does not iterate.
template<class Shape>
struct WideMax {
    template<class B, class E>
    void operator()(B b, E e) {
        ++wide_seen.calls;
        wide_seen.types_match = std::same_as<B, Shape> && std::same_as<E, Shape>;
        wide_seen.begin_zero = b == 0;
        wide_seen.end_is_max = e == std::numeric_limits<Shape>::max();
    }
};

template<class Shape>
void b29_wide_max() {
    wide_seen = {};
    record out;
    run(ex::bulk_chunked(ex::just(), ex::seq, std::numeric_limits<Shape>::max(), WideMax<Shape>{}), out);
    EXPECT_EQ(wide_seen.calls, 1);
    EXPECT_TRUE(wide_seen.types_match);
    EXPECT_TRUE(wide_seen.begin_zero);
    EXPECT_TRUE(wide_seen.end_is_max);
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.completions(), 1);
}

TEST(Stage2HeldoutD1, B_D1_29_MaximumOfSizeT) { b29_wide_max<std::size_t>(); }

#if defined(__SIZEOF_INT128__)
template<class Wide>
void b29_wide_or_skip() {
    if constexpr (std::integral<Wide>) {
        b29_wide_max<Wide>();
    } else {
        GTEST_SKIP() << "unsigned __int128 is not an integral type in this language mode";
    }
}
TEST(Stage2HeldoutD1, B_D1_29_MaximumOfUnsignedInt128) { b29_wide_or_skip<unsigned __int128>(); }
#else
TEST(Stage2HeldoutD1, B_D1_29_MaximumOfUnsignedInt128) { GTEST_SKIP() << "no 128-bit integer type on this target"; }
#endif

// --- B-D1-30 ---------------------------------------------------------------
std::vector<std::string> bool_log;

struct BoolFn {
    void operator()(bool b, bool e) { bool_log.push_back(std::string("BOOL ") + (b ? "1" : "0") + (e ? "1" : "0")); }
    void operator()(int, int) { bool_log.push_back("INT"); }
};

#if FORGE_Q2_M1
struct b30_closure_fn {
    template<class A>
    void operator()(const A& a) const {
        [[maybe_unused]] auto closure = a(ex::seq, true, any_fn{});
    }
};
#endif

// The bulk and bulk_unchunked must-fail units, and their bulk_chunked
// positive, are configure probes (case 30).
TEST(Stage2HeldoutD1, B_D1_30_BoolAsAShape) {
#if FORGE_Q2_M1
    // Participation: a bool shape forms a closure for all three adaptors.
    for_each_adaptor(b30_closure_fn{});
#endif
    // M2: closure formation is rejected for the policy, not for the shape (B-D1-07).
    [[maybe_unused]] auto formed = ex::bulk_chunked(ex::just(), ex::seq, true, BoolFn{});
    {
        SCOPED_TRACE("true");
        bool_log.clear();
        record out;
        run(ex::bulk_chunked(ex::just(), ex::seq, true, BoolFn{}), out);
        EXPECT_EQ(bool_log, (std::vector<std::string>{"BOOL 01"}));
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
    {
        SCOPED_TRACE("false");
        bool_log.clear();
        record out;
        run(ex::bulk_chunked(ex::just(), ex::seq, false, BoolFn{}), out);
        EXPECT_TRUE(bool_log.empty());
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.completions(), 1);
    }
}

#endif // policy objects

} // namespace
} // namespace q2d1
