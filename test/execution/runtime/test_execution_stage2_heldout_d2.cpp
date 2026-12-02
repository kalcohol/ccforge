// HELDOUT-B part D2: domain routing of bulk senders through the public CPOs.
// Each TEST carries the sealed challenge it converts (B-D2-01 to B-D2-22).
// The oracle is stage2/signed/T1-ROUTING-D2.md with the owner rulings.

#include <execution>

#include "native_policy_config.hpp"

#include <gtest/gtest.h>

#include <array>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

// M3 (no native policy objects): no public bulk call exists, so no bulk sender
// can reach a domain. B-D1-08 is the only probe of this mode. The fixtures are
// not compiled here: whether the bulk objects keep their members in this mode
// is unspecified (owner ruling U9 on HELDOUT-B-D1) and nothing is asserted.
TEST(Stage2HeldoutD2, B_D2_01_to_22_NotApplicableWithoutPolicyObjects) {
    GTEST_SKIP() << "B-D2-01 to B-D2-22 are not applicable in M3: no public policy-shaped bulk call exists";
}

#else

#include "stage2_heldout_d2_fixtures.hpp"

namespace {

using namespace q2d2;

// M1: the native policies are copyable and owned. M2: borrowed, no closure.
#define Q2_D2_M1 FORGE_TEST_EXPECT_POLICY_COPYABLE

using arr = std::array<int, 3>;
using call_log = std::vector<std::vector<long long>>;

template<bulk_tag Tag>
constexpr arr one_hot = {tag_index<Tag> == 0, tag_index<Tag> == 1, tag_index<Tag> == 2};

dom_counts& dc(int id) {
    return id == 0 ? counts_of<0> : id == 1 ? counts_of<1> : counts_of<2>;
}

struct snapshot {
    std::array<arr, 6> all;
    bool operator==(const snapshot&) const = default;
};
snapshot handler_counts() {
    return {{dc(0).value, dc(0).start, dc(1).value, dc(1).start, dc(2).value, dc(2).start}};
}

// A recorded type, compared without dereferencing a missing record.
template<class T>
::testing::AssertionResult recorded(const std::type_info* seen) {
    if (seen == nullptr) return ::testing::AssertionFailure() << "no type was recorded";
    if (*seen != typeid(T)) {
        return ::testing::AssertionFailure() << "recorded " << seen->name() << ", expected " << typeid(T).name();
    }
    return ::testing::AssertionSuccess();
}

void expect_counts(int id, arr value, arr start) {
    EXPECT_EQ(dc(id).value, value) << "value counters of domain " << id;
    EXPECT_EQ(dc(id).start, start) << "start counters of domain " << id;
}

// The calls of [exec.bulk]/9 as Idx logs them: the indices, then the datums.
template<bulk_tag Tag>
call_log serial_log(long long shape, std::initializer_list<long long> datums = {}) {
    call_log expected;
    auto entry = [&](std::initializer_list<long long> indices) {
        std::vector<long long> row(indices);
        row.insert(row.end(), datums);
        expected.push_back(std::move(row));
    };
    if constexpr (std::same_as<Tag, ex::bulk_chunked_t>) {
        if (shape > 0) entry({0, shape});
    } else {
        for (long long i = 0; i < shape; ++i) entry({i});
    }
    return expected;
}

// The counting protocol of the manifest: name the signatures, read zero
// counters, connect once, read, start, and require the handlers to stay put.
template<class S, class R, class AfterConnect, class AfterStart>
void protocol(S&& sndr, R rcvr, AfterConnect after_connect, AfterStart after_start) {
    using named = ex::completion_signatures_of_t<S, ex::env_of_t<R>>;
    static_assert(sizeof(named) > 0);
    EXPECT_EQ(handler_counts(), snapshot{}) << "naming the signatures moved a counter";
    EXPECT_EQ(g.term_started, 0);
    auto op = ex::connect(static_cast<S&&>(sndr), std::move(rcvr));
    after_connect();
    const auto connected = handler_counts();
    EXPECT_EQ(g.term_started, 0);
    ex::start(op);
    EXPECT_EQ(handler_counts(), connected) << "start moved a handler counter";
    after_start();
}

template<int C, class S>
decltype(auto) as_cat(S& sndr) {
    if constexpr (C == 0) return std::move(sndr);
    else if constexpr (C == 1) return (sndr);
    else if constexpr (C == 2) return std::as_const(sndr);
    else return std::move(std::as_const(sndr));
}

template<class P>
void expect_policy(const dom_counts& seen, const P& native, bool owner_const) {
    EXPECT_TRUE(recorded<P>(seen.policy));
#if Q2_D2_M1
    (void)native;
    EXPECT_EQ(seen.policy_const, owner_const);
#else
    (void)owner_const;
    EXPECT_TRUE(seen.policy_const);
    EXPECT_EQ(seen.policy_addr, static_cast<const void*>(&native));
#endif
}

void expect_value(const result& out) {
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.total(), 1);
    EXPECT_TRUE(recorded<tl<>>(out.type));
}
void expect_value(const result& out, int value) {
    EXPECT_EQ(out.values, 1);
    EXPECT_EQ(out.total(), 1);
    EXPECT_TRUE(recorded<tl<int&&>>(out.type));
    EXPECT_EQ(out.num, value);
}

template<class Tag, class S>
concept lowered_as = has_tag<S> && std::same_as<ex::tag_of_t<S>, Tag>;

// "Lowering observed", the type-level part: the public transform of a plain
// bulk sender is the default lowering's chunked sender.
template<class B>
constexpr bool lowers_by_default =
    lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(std::declval<B>(), E0{}))> &&
    std::same_as<decltype(ex::transform_sender(std::declval<B>(), E0{})),
        decltype(ex::bulk.transform_sender(ex::set_value, std::declval<B>(), E0{}))>;

// Type level, any tag: no handler replaced the sender. The public transform
// leaves a final-tag sender alone and lowers a plain bulk sender.
template<bulk_tag Tag, class X, class Env>
constexpr bool default_route = std::same_as<Tag, ex::bulk_t>
    ? lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(std::declval<X>(), std::declval<const Env&>()))>
    : std::same_as<decltype(ex::transform_sender(std::declval<X>(), std::declval<const Env&>())), X>;

// Type level, any tag: the handler for this tag replaced the sender.
template<bulk_tag Tag, class X, class Env>
constexpr bool replaced_route = is_term_of<
    std::remove_cvref_t<decltype(ex::transform_sender(std::declval<X>(), std::declval<const Env&>()))>, Tag>;

template<class S>
void check_recorder(const S& s) {
    using D = decltype(ex::get_completion_domain<ex::set_value_t>(s));
    static_assert(ex::scheduler<S>);
    static_assert(std::same_as<D, decltype(ex::get_completion_domain<ex::set_value_t>(s, E0{}))>);
    static_assert(std::same_as<D,
        decltype(ex::get_completion_domain<ex::set_value_t>(ex::get_env(ex::schedule(s))))>);
    static_assert(std::same_as<D,
        decltype(ex::get_completion_domain<ex::set_value_t>(ex::get_env(ex::schedule(s)), E0{}))>);
    static_assert(std::same_as<S, decltype(ex::get_completion_scheduler<ex::set_value_t>(s))>);
    static_assert(std::same_as<S, decltype(ex::get_completion_scheduler<ex::set_value_t>(s, E0{}))>);
    static_assert(std::same_as<S,
        decltype(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(s))))>);
    static_assert(std::same_as<S,
        decltype(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(s)), E0{}))>);
    EXPECT_TRUE(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(s))) == s);
    EXPECT_TRUE(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(s)), E0{}) == s);
}

// A handler is the expression dom.transform_sender(tag, sender, env) being
// well-formed (T1 section R).
template<class D, class Tag, class S, class Env = E0>
concept handler_for = requires(S&& sndr, const Env& env) {
    D().transform_sender(Tag{}, static_cast<S&&>(sndr), env);
};

// The recording domain has exactly the handlers of its set: for any other
// tag, sender or pass the call is ill-formed. Its replacement is terminal.
template<bulk_tag Tag>
void check_rec_fixture() {
    using X = decltype(cpo<Tag>()(RVal<Rec<V_ALL>, ex::set_value_t()>{}, ex::seq, 3, Idx{}));
    constexpr unsigned value_bit = 1u << tag_index<Tag>;
    constexpr unsigned start_bit = 8u << tag_index<Tag>;
    static_assert(handler_for<Rec<value_bit>, ex::set_value_t, X>);
    static_assert(handler_for<Rec<value_bit>, ex::set_value_t, X&>);
    static_assert(handler_for<Rec<value_bit>, ex::set_value_t, const X&>);
    static_assert(handler_for<Rec<value_bit>, ex::set_value_t, const X>);
    static_assert(!handler_for<Rec<value_bit>, ex::start_t, X>);
    static_assert(!handler_for<Rec<V_ALL & ~value_bit>, ex::set_value_t, X>);
    static_assert(handler_for<Rec<start_bit>, ex::start_t, X>);
    static_assert(!handler_for<Rec<start_bit>, ex::set_value_t, X>);
    static_assert(!handler_for<Rec<S_ALL & ~start_bit>, ex::start_t, X>);
    static_assert(!handler_for<Rec<V_ALL | S_ALL>, ex::set_value_t, decltype(ex::just())>);
    static_assert(!handler_for<Rec<V_ALL | S_ALL>, ex::start_t, decltype(ex::just())>);
    // A start handler returns its argument: the same object and the same type.
    static_assert(std::same_as<decltype(Rec<start_bit>().transform_sender(ex::start, std::declval<X>(), E0{})), X&&>);
    static_assert(std::same_as<decltype(Rec<start_bit>().transform_sender(ex::start, std::declval<X&>(), E0{})), X&>);
    // A value handler returns the terminal replacement: a sender that is not
    // decomposable, so it has no tag, no tag transform and no handler, and
    // whose attributes are env<>.
    using T = decltype(Rec<value_bit>().transform_sender(ex::set_value, std::declval<X>(), E0{}));
    static_assert(is_term_of<T, Tag>);
    static_assert(ex::sender<T>);
    static_assert(!has_tag<T>);
    static_assert(!handler_for<Rec<V_ALL | S_ALL>, ex::set_value_t, T>);
    static_assert(!handler_for<Rec<V_ALL | S_ALL>, ex::start_t, T>);
    static_assert(std::same_as<decltype(ex::get_env(std::declval<const T&>())), E0>);
    static_assert(std::same_as<decltype(ex::transform_sender(std::declval<T>(), E0{})), T>);
}

// ---------------------------------------------------------------- B-D2-01

template<bulk_tag Tag>
void d2_01() {
    using D = Rec<V_ALL>;
    sch_record rec;
    RSch<D> s{&rec};
    reset();
    auto b = cpo<Tag>()(ex::schedule(s), ex::seq, 3, Idx{});
    static_assert(has_a<decltype(b), E0>);
    static_assert(a_names<decltype(b), E0, D>);
    EXPECT_EQ(rec.schedules, 1);
    EXPECT_EQ(handler_counts(), snapshot{});
}

TEST(Stage2HeldoutD2, B_D2_01_RecorderIsValidAndBulkNamesItsDomain) {
    using D = Rec<V_ALL>;
    sch_record rec;
    RSch<D> s{&rec};
    static_assert(std::same_as<D, decltype(ex::get_completion_domain<ex::set_value_t>(s))>);
    check_recorder(s);
    check_rec_fixture<ex::bulk_t>();
    check_rec_fixture<ex::bulk_chunked_t>();
    check_rec_fixture<ex::bulk_unchunked_t>();
    d2_01<ex::bulk_t>();
    d2_01<ex::bulk_chunked_t>();
    d2_01<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-02

template<int C>
void d2_02() {
    SCOPED_TRACE(::testing::Message() << "category " << C);
    using D = Rec<V_ALL>;
    auto b = ex::bulk(RVal<D, ex::set_value_t()>{}, ex::par, short(4), Idx{});
    using B = decltype(b);
    // No lowering: the transformed sender is the handler's replacement.
    static_assert(!has_tag<decltype(ex::transform_sender(std::move(b), E0{}))>);
    static_assert(is_term_of<std::remove_cvref_t<decltype(ex::transform_sender(std::move(b), E0{}))>, ex::bulk_t>);
    static_assert(is_term_of<std::remove_cvref_t<decltype(ex::transform_sender(b, E0{}))>, ex::bulk_t>);
    static_assert(a_names<B, E0, D>);
    reset();
    result out;
    protocol(as_cat<C>(b), rcv<>{&out},
        [&] {
            expect_counts(0, {1, 0, 0}, {});
            EXPECT_EQ(dc(0).value_lvalue, C == 1 || C == 2);
            EXPECT_EQ(dc(0).value_const, C >= 2);
            if (C == 0) {
                EXPECT_EQ(g.copies, 0);
            } else {
                // At most one, made by the handler when it builds its replacement.
                EXPECT_LE(g.copies, 1);
            }
            EXPECT_EQ(dc(0).value_tag, 0);
            EXPECT_TRUE(recorded<short>(dc(0).shape_type));
            EXPECT_EQ(dc(0).shape, 4);
            EXPECT_TRUE(recorded<Idx>(dc(0).fn)) << "the handler must see the original callable";
            expect_policy(dc(0), ex::par, C >= 2);
        },
        [&] {
            expect_counts(0, {1, 0, 0}, {});
            EXPECT_EQ(g.term_started, 1);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(4));
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_02_R1_BulkHandlerReceivesTheConnectCategory) {
    d2_02<0>();
    d2_02<1>();
    d2_02<2>();
    d2_02<3>();
}

// ---------------------------------------------------------------- B-D2-03

template<int C, class B>
void d2_03_run(B& b, int expected_copies) {
    reset();
    result out;
    protocol(as_cat<C>(b), rcv<>{&out},
        [&] {
            expect_counts(0, {0, 1, 0}, {});
            EXPECT_FALSE(dc(0).value_lvalue);
            EXPECT_FALSE(dc(0).value_const);
            EXPECT_EQ(dc(0).value_tag, 1);
            EXPECT_TRUE(recorded<short>(dc(0).shape_type));
            EXPECT_EQ(dc(0).shape, 4);
            // The lowered sender carries new_f, not the original callable.
            EXPECT_TRUE(dc(0).fn != nullptr && *dc(0).fn != typeid(Idx));
            expect_policy(dc(0), ex::par, false);
            EXPECT_EQ(g.copies, expected_copies);
        },
        [&] {
            EXPECT_EQ(g.term_started, 1);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(4));
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_03_R2_ChunkedHandlerReceivesTheLoweredPrvalue) {
    using D = Rec<V_CHUNK | V_UNCH>;
    {
        // Lowering observed, type level: what leaves the value pass is the
        // chunked handler's replacement, for an rvalue and for an lvalue; no
        // sender with tag bulk_t survives.
        using B = decltype(ex::bulk(RVal<D, ex::set_value_t()>{}, ex::par, short(4), Idx{}));
        static_assert(a_names<B, E0, D>);
        static_assert(is_term_of<std::remove_cvref_t<decltype(ex::transform_sender(std::declval<B>(), E0{}))>,
            ex::bulk_chunked_t>);
        static_assert(is_term_of<std::remove_cvref_t<decltype(ex::transform_sender(std::declval<B&>(), E0{}))>,
            ex::bulk_chunked_t>);
        static_assert(!std::is_reference_v<decltype(ex::transform_sender(std::declval<B&>(), E0{}))>);
    }
    {
        SCOPED_TRACE("rvalue connect");
        auto b = ex::bulk(RVal<D, ex::set_value_t()>{}, ex::par, short(4), Idx{});
        d2_03_run<0>(b, 0);
    }
    {
        SCOPED_TRACE("lvalue connect");
        auto b = ex::bulk(RVal<D, ex::set_value_t()>{}, ex::par, short(4), Idx{});
        d2_03_run<1>(b, 1);
        SCOPED_TRACE("the source sender is unchanged: second lvalue connect");
        d2_03_run<1>(b, 1);
    }
}

// ---------------------------------------------------------------- B-D2-04

template<unsigned Mask, int C>
void d2_04() {
    SCOPED_TRACE(::testing::Message() << "mask " << Mask << " category " << C);
    using D = Rec<Mask>;
    auto b = ex::bulk(RVal<D, ex::set_value_t()>{}, ex::seq, 3, Idx{});
    using B = decltype(b);
    static_assert(has_a<B, E0>);
    static_assert(a_names<B, E0, D>);
    static_assert(lowers_by_default<B>);
    reset();
    result out;
    protocol(as_cat<C>(b), rcv<>{&out},
        [&] {
            expect_counts(0, {}, {});
            EXPECT_EQ(g.copies, C == 0 ? 0 : 1);
        },
        [&] {
            expect_counts(0, {}, {});
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_04_R3_R4_NoEligibleHandlerIsTheSerialDefault) {
    d2_04<0u, 0>();
    d2_04<0u, 1>();
    d2_04<V_UNCH, 0>();
    d2_04<V_UNCH, 1>();
}

// ------------------------------------------------------- B-D2-05, B-D2-06

template<bulk_tag Tag, unsigned Mask, bool Routed>
void d2_final_tag(int shape) {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag> << " mask " << Mask);
    using D = Rec<Mask>;
    auto x = cpo<Tag>()(RVal<D, ex::set_value_t()>{}, ex::seq, shape, Idx{});
    using X = decltype(x);
    if constexpr (Routed) {
        static_assert(replaced_route<Tag, X, E0>);
    } else {
        static_assert(std::same_as<decltype(ex::transform_sender(std::move(x), E0{})), X>);
    }
    reset();
    result out;
    protocol(std::move(x), rcv<>{&out},
        [&] {
            expect_counts(0, Routed ? one_hot<Tag> : arr{}, {});
            EXPECT_EQ(g.copies, 0);
            if (Routed) {
                EXPECT_FALSE(dc(0).value_lvalue);
                EXPECT_FALSE(dc(0).value_const);
                EXPECT_EQ(dc(0).value_tag, tag_index<Tag>);
                EXPECT_TRUE(recorded<Idx>(dc(0).fn));
            }
        },
        [&] {
            EXPECT_EQ(g.term_started, Routed ? 1 : 0);
            EXPECT_EQ(g.log, serial_log<Tag>(shape));
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_05_R5_R6_BulkChunked) {
    d2_final_tag<ex::bulk_chunked_t, V_ALL, true>(5);
    d2_final_tag<ex::bulk_chunked_t, V_BULK | V_UNCH, false>(5);
}

TEST(Stage2HeldoutD2, B_D2_06_R7_R8_BulkUnchunked) {
    d2_final_tag<ex::bulk_unchunked_t, V_ALL, true>(3);
    d2_final_tag<ex::bulk_unchunked_t, V_BULK | V_CHUNK, false>(3);
}

// ---------------------------------------------------------------- B-D2-07

template<int C>
void d2_07() {
    SCOPED_TRACE(::testing::Message() << "category " << C);
    using DR = Rec<V_BULK | V_CHUNK, 0, mode::rvalue_only>;
    auto b = ex::bulk(RVal<DR, ex::set_value_t()>{}, ex::seq, 3, Idx{});
    reset();
    result out;
    protocol(as_cat<C>(b), rcv<>{&out},
        [&] {
            if (C == 0) {
                expect_counts(0, {1, 0, 0}, {});
                EXPECT_EQ(g.copies, 0);
            } else {
                // The rvalue-only handler is absent for this category (R9),
                // so the sender is lowered and the chunked handler gets it.
                expect_counts(0, {0, 1, 0}, {});
                EXPECT_EQ(g.copies, 1);
                EXPECT_FALSE(dc(0).value_lvalue);
                EXPECT_FALSE(dc(0).value_const);
                EXPECT_EQ(dc(0).value_tag, 1);
            }
        },
        [&] {
            EXPECT_EQ(g.term_started, 1);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_07_R9_HandlerNotViableForTheCategoryIsAbsent) {
    d2_07<0>();
    d2_07<1>();
    d2_07<2>();
}

// ---------------------------------------------------------------- B-D2-08

template<bulk_tag Tag>
void d2_08() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    using DE = Rec<V_ALL, 0, mode::env_mark>;
    using Em = decltype(ex::prop(MarkQ{}, 1));
    using X = decltype(cpo<Tag>()(RVal<DE, ex::set_value_t()>{}, ex::seq, 3, Idx{}));
    static_assert(std::same_as<ex::env_of_t<rcv<Em>>, Em>);
    static_assert(sizeof(ex::completion_signatures_of_t<X, E0>) > 0);
    static_assert(sizeof(ex::completion_signatures_of_t<X, ex::env_of_t<rcv<Em>>>) > 0);
    // The handlers exist for env<> only as declarations that are not viable.
    static_assert(default_route<Tag, X, E0>);
    static_assert(replaced_route<Tag, X, Em>);
    {
        SCOPED_TRACE("env<> receiver");
        auto x = cpo<Tag>()(RVal<DE, ex::set_value_t()>{}, ex::seq, 3, Idx{});
        reset();
        result out;
        protocol(std::move(x), rcv<>{&out}, [&] { expect_counts(0, {}, {}); },
            [&] {
                EXPECT_EQ(g.term_started, 0);
                EXPECT_EQ(g.log, serial_log<Tag>(3));
                expect_value(out);
            });
    }
    {
        SCOPED_TRACE("marked receiver");
        auto x = cpo<Tag>()(RVal<DE, ex::set_value_t()>{}, ex::seq, 3, Idx{});
        reset();
        result out;
        protocol(std::move(x), rcv<Em>{&out, ex::prop(MarkQ{}, 1)}, [&] { expect_counts(0, one_hot<Tag>, {}); },
            [&] {
                EXPECT_EQ(g.term_started, 1);
                EXPECT_EQ(g.log, serial_log<Tag>(3));
                expect_value(out);
            });
    }
}

TEST(Stage2HeldoutD2, B_D2_08_R9_HandlerNotViableForTheEnvironmentIsAbsent) {
    d2_08<ex::bulk_t>();
    d2_08<ex::bulk_chunked_t>();
    d2_08<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-09

TEST(Stage2HeldoutD2, B_D2_09_DomainIsReselectedFromTheReturnedSender) {
    using D1 = Rec<V_BULK | V_CHUNK, 1, mode::to_other>;
    auto b = ex::bulk(RVal<D1, ex::set_value_t()>{}, ex::seq, 3, Idx{});
    reset();
    result out;
    protocol(std::move(b), rcv<>{&out},
        [&] {
            expect_counts(1, {1, 0, 0}, {});
            expect_counts(2, {0, 1, 0}, {});
            // No default lowering: the second domain saw the original callable.
            EXPECT_TRUE(recorded<Idx>(dc(2).fn));
        },
        [&] {
            EXPECT_EQ(g.term_started, 1);
            EXPECT_EQ(g.log, (call_log{{0, 3}}));
            expect_value(out);
        });
}

// ---------------------------------------------------------------- B-D2-10

using DT = Rec<V_ALL, 1>;
using DV = Rec<V_ALL, 2>;
using ChildTV = Snd<tv_attrs<DT, DV>, ex::set_value_t(), ex::set_error_t(int)>;
using ChildV = Snd<val_attrs<DV>, ex::set_value_t(), ex::set_error_t(int)>;
using ChildE = Snd<err_attrs<DV>, ex::set_value_t(), ex::set_error_t(int)>;

template<bulk_tag Tag, class Child>
void d2_10(int routed_domain) {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag> << " routed to " << routed_domain);
    auto x = cpo<Tag>()(Child{}, ex::seq, 3, Idx{});
    using X = decltype(x);
    if constexpr (std::same_as<Child, ChildTV>) {
        static_assert(a_names<X, E0, DT>);
        static_assert(replaced_route<Tag, X, E0>);
    } else if constexpr (std::same_as<Child, ChildV>) {
        static_assert(a_names<X, E0, DV>);
        static_assert(replaced_route<Tag, X, E0>);
    } else {
        // ChildE: check (a) is not asserted (undecided U3); the routing is.
        static_assert(default_route<Tag, X, E0>);
    }
    reset();
    result out;
    protocol(std::move(x), rcv<>{&out},
        [&] {
            expect_counts(1, routed_domain == 1 ? one_hot<Tag> : arr{}, {});
            expect_counts(2, routed_domain == 2 ? one_hot<Tag> : arr{}, {});
        },
        [&] {
            EXPECT_EQ(g.term_started, routed_domain ? 1 : 0);
            EXPECT_EQ(g.log, serial_log<Tag>(3));
            expect_value(out);
        });
}

template<bulk_tag Tag>
void d2_10_all() {
    d2_10<Tag, ChildTV>(1);
    d2_10<Tag, ChildV>(2);
    d2_10<Tag, ChildE>(0);
}

TEST(Stage2HeldoutD2, B_D2_10_TaglessThenValueSelectTheDomain) {
    d2_10_all<ex::bulk_t>();
    d2_10_all<ex::bulk_chunked_t>();
    d2_10_all<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-11

struct Inh : ex::default_domain {};

template<bulk_tag Tag>
void d2_11() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    auto make = [] { return cpo<Tag>()(RVal<Inh, ex::set_value_t()>{}, ex::seq, 3, Idx{}); };
    using X = decltype(make());
    static_assert(has_a<X, E0>);
    static_assert(a_names<X, E0, Inh>);
    if constexpr (std::same_as<Tag, ex::bulk_t>) {
        static_assert(lowers_by_default<X>);
        static_assert(lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(std::declval<X&>(), E0{}))>);
    } else {
        static_assert(std::same_as<decltype(ex::transform_sender(std::declval<X>(), E0{})), X>);
        static_assert(std::same_as<decltype(ex::transform_sender(std::declval<X&>(), E0{})), X&>);
        auto x = make();
        reset();
        EXPECT_EQ(&ex::transform_sender(x, E0{}), &x);
        EXPECT_EQ(g.copies, 0);
        EXPECT_EQ(g.moves, 0);
    }
    for (int lvalue = 0; lvalue != 2; ++lvalue) {
        SCOPED_TRACE(lvalue ? "lvalue connect" : "rvalue connect");
        auto x = make();
        reset();
        result out;
        auto after_connect = [&] {
            if constexpr (std::same_as<Tag, ex::bulk_t>) {
                EXPECT_EQ(g.copies, lvalue ? 1 : 0);
            } else {
                EXPECT_EQ(g.copies, 0);
            }
        };
        auto after_start = [&] {
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<Tag>(3));
            expect_value(out);
        };
        if (lvalue) {
            protocol(x, rcv<>{&out}, after_connect, after_start);
        } else {
            protocol(std::move(x), rcv<>{&out}, after_connect, after_start);
        }
    }
}

TEST(Stage2HeldoutD2, B_D2_11_InheritedDefaultDomainHandlerLowersByItself) {
    d2_11<ex::bulk_t>();
    d2_11<ex::bulk_chunked_t>();
    d2_11<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-12

template<class D>
using domain_env = decltype(ex::prop(ex::get_domain, D{}));

template<class D>
rcv<domain_env<D>> start_rcv(result& out) {
    return {&out, ex::prop(ex::get_domain, D{})};
}

TEST(Stage2HeldoutD2, B_D2_12_R11_StartHandlerReceivesTheFinalValuePassResult) {
    using DS = Rec<S_ALL>;
    using DS2 = Rec<S_ALL, 0, mode::start_term>;
    // The receiver's environment names the recording domain as the start
    // domain by the first alternative of [exec.get.domain]/2.
    using rs_type = decltype(start_rcv<DS>(std::declval<result&>()));
    static_assert(std::same_as<std::decay_t<decltype(ex::get_domain(ex::get_env(std::declval<const rs_type&>())))>, DS>);
    using B = decltype(ex::bulk(ex::just(), ex::seq, 3, Idx{}));
    static_assert(lowers_by_default<B>);
    static_assert(lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(std::declval<B&>(), E0{}))>);

    for (int lvalue = 0; lvalue != 2; ++lvalue) {
        SCOPED_TRACE(lvalue ? "(a) lvalue connect" : "(a) rvalue connect");
        auto b = ex::bulk(ex::just(), ex::seq, 3, Idx{});
        reset();
        result out;
        auto after_connect = [&] {
            expect_counts(0, {}, {0, 1, 0});
            EXPECT_EQ(dc(0).start_tag, 1);
        };
        auto after_start = [&] {
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
            expect_value(out);
        };
        if (lvalue) {
            protocol(b, start_rcv<DS>(out), after_connect, after_start);
        } else {
            protocol(std::move(b), start_rcv<DS>(out), after_connect, after_start);
        }
    }
    for (int lvalue = 0; lvalue != 2; ++lvalue) {
        // just() cannot count its copies; the same fixture on a neutral
        // counting child shows the one copy of the lvalue lowering.
        SCOPED_TRACE(lvalue ? "(a) counting child, lvalue connect" : "(a) counting child, rvalue connect");
        auto b = ex::bulk(CntS{}, ex::seq, 3, Idx{});
        reset();
        result out;
        auto after_connect = [&] {
            expect_counts(0, {}, {0, 1, 0});
            EXPECT_EQ(g.copies, lvalue ? 1 : 0);
        };
        auto after_start = [&] {
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
            expect_value(out);
        };
        if (lvalue) {
            protocol(b, start_rcv<DS>(out), after_connect, after_start);
        } else {
            protocol(std::move(b), start_rcv<DS>(out), after_connect, after_start);
        }
    }
    {
        SCOPED_TRACE("(b) bulk_chunked");
        reset();
        result out;
        protocol(ex::bulk_chunked(ex::just(), ex::seq, 3, Idx{}), start_rcv<DS>(out),
            [&] { expect_counts(0, {}, {0, 1, 0}); },
            [&] {
                EXPECT_EQ(g.log, (call_log{{0, 3}}));
                expect_value(out);
            });
    }
    {
        SCOPED_TRACE("(b) bulk_unchunked");
        reset();
        result out;
        protocol(ex::bulk_unchunked(ex::just(), ex::seq, 3, Idx{}), start_rcv<DS>(out),
            [&] { expect_counts(0, {}, {0, 0, 1}); },
            [&] {
                EXPECT_EQ(g.log, serial_log<ex::bulk_unchunked_t>(3));
                expect_value(out);
            });
    }
    {
        SCOPED_TRACE("(c) neutral start domain");
        reset();
        result out;
        protocol(ex::bulk(ex::just(), ex::seq, 3, Idx{}), rcv<>{&out}, [&] { expect_counts(0, {}, {}); },
            [&] {
                EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
                expect_value(out);
            });
    }
    {
        SCOPED_TRACE("(d) start handler returns a replacement; recursion in the start domain ends");
        reset();
        result out;
        protocol(ex::bulk(ex::just(), ex::seq, 3, Idx{}), start_rcv<DS2>(out),
            [&] { expect_counts(0, {}, {0, 1, 0}); },
            [&] {
                EXPECT_EQ(g.term_started, 1);
                EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
                expect_value(out);
            });
    }
}

// ---------------------------------------------------------------- B-D2-13

using DI = Rec<V_BULK | S_ALL, 0, mode::identity>;
using ChildErr = RVal<DI, ex::set_value_t(), ex::set_error_t(int)>;
using ChildStop = RVal<DI, ex::set_value_t(), ex::set_stopped_t()>;

template<class Child>
void d2_13(Child child) {
    constexpr bool error = std::same_as<Child, ChildErr>;
    SCOPED_TRACE(error ? "error child" : "stopped child");
    auto expect_forwarded = [&](const result& out) {
        EXPECT_TRUE(g.log.empty());
        EXPECT_EQ(out.total(), 1);
        if (error) {
            EXPECT_EQ(out.errors, 1);
            EXPECT_TRUE(recorded<tl<int&&>>(out.type));
            EXPECT_EQ(out.num, 7);
        } else {
            EXPECT_EQ(out.stops, 1);
        }
    };
    {
        SCOPED_TRACE("1. direct inspection");
        auto b = ex::bulk(Child(child), ex::seq, 3, Idx{});
        using B = decltype(b);
        static_assert(lowered_as<ex::bulk_t, decltype(ex::transform_sender(std::move(b), E0{}))>);
        static_assert(std::same_as<decltype(ex::transform_sender(b, E0{})), B&>);
        reset();
        EXPECT_EQ(&ex::transform_sender(b, E0{}), &b);
        expect_counts(0, {1, 0, 0}, {});
        EXPECT_EQ(g.copies, 0);
        reset();
        [[maybe_unused]] auto&& moved = ex::transform_sender(std::move(b), E0{});
        expect_counts(0, {1, 0, 0}, {});
        EXPECT_EQ(g.copies, 0);
    }
    {
        SCOPED_TRACE("2. neutral start");
        auto b = ex::bulk(Child(child), ex::seq, 3, Idx{});
        reset();
        result out;
        protocol(std::move(b), rcv<>{&out}, [&] { expect_counts(0, {1, 0, 0}, {}); },
            [&] { expect_forwarded(out); });
    }
    {
        SCOPED_TRACE("3. recording start");
        auto b = ex::bulk(Child(child), ex::seq, 3, Idx{});
        reset();
        result out;
        protocol(std::move(b), start_rcv<DI>(out), [&] { expect_counts(0, {1, 0, 0}, {1, 0, 0}); },
            [&] { expect_forwarded(out); });
    }
}

TEST(Stage2HeldoutD2, B_D2_13_R12_IdentityHandlerForwardsTheChildAndNeverCallsF) {
    d2_13(ChildErr{1, 7});
    d2_13(ChildStop{2, 0});
}

// ---------------------------------------------------------------- B-D2-14

TEST(Stage2HeldoutD2, B_D2_14_R12_DelegatingHandlerLowersOnce) {
    using DD = Rec<V_BULK | S_ALL, 0, mode::delegate>;
    for (int lvalue = 0; lvalue != 2; ++lvalue) {
        SCOPED_TRACE(lvalue ? "(i) lvalue connect" : "(i) rvalue connect");
        auto b = ex::bulk(RVal<DD, ex::set_value_t()>{}, ex::seq, 3, Idx{});
        static_assert(lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(std::move(b), E0{}))>);
        static_assert(lowered_as<ex::bulk_chunked_t, decltype(ex::transform_sender(b, E0{}))>);
        reset();
        result out;
        auto after_connect = [&] {
            expect_counts(0, {1, 0, 0}, {});
            EXPECT_EQ(g.copies, lvalue ? 1 : 0);
        };
        auto after_start = [&] {
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
            expect_value(out);
        };
        if (lvalue) {
            protocol(b, rcv<>{&out}, after_connect, after_start);
        } else {
            protocol(std::move(b), rcv<>{&out}, after_connect, after_start);
        }
    }
    {
        SCOPED_TRACE("(ii) recording start");
        auto b = ex::bulk(RVal<DD, ex::set_value_t()>{}, ex::seq, 3, Idx{});
        reset();
        result out;
        protocol(std::move(b), start_rcv<DD>(out),
            [&] {
                expect_counts(0, {1, 0, 0}, {0, 1, 0});
                EXPECT_EQ(g.copies, 0);
            },
            [&] {
                EXPECT_EQ(g.term_started, 0);
                EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
                expect_value(out);
            });
    }
}

// ------------------------------------------------------- B-D2-15, B-D2-16

struct Ret42 {
    int operator()() const noexcept { return 42; }
};

// One sender of a root through the counting protocol, rvalue connect.
template<bulk_tag Tag, class X>
void run_root(X x, sch_record& rec, bool routed, std::optional<int> value) {
    static_assert(std::same_as<ex::tag_of_t<X>, Tag>);
    reset();
    result out;
    protocol(std::move(x), rcv<>{&out}, [&] { expect_counts(0, routed ? one_hot<Tag> : arr{}, {}); },
        [&] {
            EXPECT_EQ(rec.schedules, 1);
            EXPECT_EQ(g.term_started, routed ? 1 : 0);
            if (value) {
                EXPECT_EQ(g.log, serial_log<Tag>(3, {*value}));
                expect_value(out, *value);
            } else {
                EXPECT_EQ(g.log, serial_log<Tag>(3));
                expect_value(out);
            }
        });
}

// The direct form and, where a closure can bind a native policy, the four
// pipe forms. All five senders have one type and one result.
template<bulk_tag Tag, class MakeRoot>
void root_forms(MakeRoot make_root, sch_record& rec, bool routed, std::optional<int> value) {
    auto fresh = [&] {
        rec.schedules = 0;
        return make_root();
    };
    {
        SCOPED_TRACE("direct form");
        run_root<Tag>(cpo<Tag>()(fresh(), ex::seq, 3, Idx{}), rec, routed, value);
    }
#if Q2_D2_M1
    using X = decltype(cpo<Tag>()(make_root(), ex::seq, 3, Idx{}));
    auto cl = cpo<Tag>()(ex::seq, 3, Idx{});
    static_assert(std::same_as<decltype(make_root() | cl), X>);
    static_assert(std::same_as<decltype(make_root() | std::as_const(cl)), X>);
    static_assert(std::same_as<decltype(make_root() | std::move(std::as_const(cl))), X>);
    static_assert(std::same_as<decltype(make_root() | cpo<Tag>()(ex::seq, 3, Idx{})), X>);
    {
        SCOPED_TRACE("lvalue closure");
        run_root<Tag>(fresh() | cl, rec, routed, value);
    }
    {
        SCOPED_TRACE("const lvalue closure");
        run_root<Tag>(fresh() | std::as_const(cl), rec, routed, value);
    }
    {
        SCOPED_TRACE("const rvalue closure");
        run_root<Tag>(fresh() | std::move(std::as_const(cl)), rec, routed, value);
    }
    {
        SCOPED_TRACE("rvalue closure");
        run_root<Tag>(fresh() | cpo<Tag>()(ex::seq, 3, Idx{}), rec, routed, value);
    }
#endif
    // M2: forms 2 to 5 are not applicable, no closure can bind a native
    // policy there (B-D1-07).
}

template<bulk_tag Tag>
void d2_15() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    using D = Rec<V_ALL>;
    sch_record rec;
    RSch<D> s{&rec};
    {
        SCOPED_TRACE("D-a: schedule(s)");
        auto root = [&] { return ex::schedule(s); };
        using X = decltype(cpo<Tag>()(root(), ex::seq, 3, Idx{}));
        static_assert(a_names<X, E0, D>);
        static_assert(same_set<ex::completion_signatures_of_t<X, E0>, ex::completion_signatures<ex::set_value_t()>>);
        root_forms<Tag>(root, rec, true, std::nullopt);
    }
    {
        SCOPED_TRACE("D-b: then(schedule(s), g)");
        auto root = [&] { return ex::then(ex::schedule(s), Ret42{}); };
        using X = decltype(cpo<Tag>()(root(), ex::seq, 3, Idx{}));
        static_assert(a_names<X, E0, D>);
        static_assert(same_set<ex::completion_signatures_of_t<X, E0>, ex::completion_signatures<ex::set_value_t(int)>>);
        root_forms<Tag>(root, rec, true, 42);
    }
}

TEST(Stage2HeldoutD2, B_D2_15_Da_Db_ScheduleAndThenRootsDirectAndPipes) {
    d2_15<ex::bulk_t>();
    d2_15<ex::bulk_chunked_t>();
    d2_15<ex::bulk_unchunked_t>();
}

// D-c is conditionally held: either the row holds for every tag and form, or
// it is held for every one. The outcome is one compile-time fact per tag.
template<bulk_tag Tag>
bool d2_16() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    using D = Rec<V_ALL>;
    sch_record rec;
    RSch<D> s{&rec};
    auto root = [&] { return ex::continues_on(ex::just(42), s); };
    using X = decltype(cpo<Tag>()(root(), ex::seq, 3, Idx{}));
    constexpr bool holds = a_names<X, E0, D>;
    // No third domain may be named.
    static_assert(holds || !has_a<X, E0> || a_names<X, E0, ex::default_domain>);
    using CS = ex::completion_signatures_of_t<X, E0>;
    static_assert(has_sig<CS, ex::set_value_t(int)>);
    static_assert(value_count<CS> == 1);
    root_forms<Tag>(root, rec, holds, 42);
    return holds;
}

TEST(Stage2HeldoutD2, B_D2_16_Dc_ContinuesOnRootEitherPermittedOutcome) {
    using D = Rec<V_ALL>;
    sch_record rec;
    check_recorder(RSch<D>{&rec});
    const bool plain = d2_16<ex::bulk_t>();
    const bool chunked = d2_16<ex::bulk_chunked_t>();
    const bool unchunked = d2_16<ex::bulk_unchunked_t>();
    EXPECT_EQ(plain, chunked);
    EXPECT_EQ(plain, unchunked);
    RecordProperty("D-c outcome", plain ? "1: the row holds (routed to the recording domain)"
                                        : "2: the row is held under the D3b pause");
    std::cout << "[ B-D2-16 ] D-c outcome " << (plain ? "1: the row holds" : "2: the row is held") << '\n';
}

// ---------------------------------------------------------------- B-D2-17

template<bulk_tag Tag, class Env>
bool d2_17(Env env, sch_record& rec) {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    auto x = cpo<Tag>()(ex::just(42), ex::seq, 3, Idx{});
    using X = decltype(x);
    // Check (a) is only ever evaluated inside a requires-expression.
    static_assert(!has_a<X, Env> || a_names<X, Env, ex::default_domain>);
    // Lowering observed for bulk; the final tags are left alone.
    static_assert(default_route<Tag, X, Env>);
    rec.schedules = 0;
    reset();
    result out;
    protocol(std::move(x), rcv<Env>{&out, env}, [&] { EXPECT_EQ(handler_counts(), snapshot{}); },
        [&] {
            EXPECT_EQ(handler_counts(), snapshot{});
            EXPECT_EQ(rec.schedules, 0);
            EXPECT_EQ(g.term_started, 0);
            EXPECT_EQ(g.log, serial_log<Tag>(3, {42}));
            expect_value(out, 42);
        });
    return has_a<X, Env>;
}

TEST(Stage2HeldoutD2, B_D2_17_Dd_De_FactoryRootStaysOnTheSerialDefault) {
    using D = Rec<V_ALL | S_ALL>;
    sch_record rec;
    RSch<D> s{&rec};
    using Es = decltype(ex::prop(ex::get_start_scheduler, s));
    static_assert(std::same_as<std::decay_t<decltype(ex::get_domain(std::declval<const Es&>()))>, ex::default_domain>);
    static_assert(!has_scheduler<Es>);
    bool available[2][3]{};
    {
        SCOPED_TRACE("D-d: env<>");
        available[0][0] = d2_17<ex::bulk_t>(E0{}, rec);
        available[0][1] = d2_17<ex::bulk_chunked_t>(E0{}, rec);
        available[0][2] = d2_17<ex::bulk_unchunked_t>(E0{}, rec);
    }
    {
        SCOPED_TRACE("D-e: only get_start_scheduler");
        const Es env = ex::prop(ex::get_start_scheduler, s);
        available[1][0] = d2_17<ex::bulk_t>(env, rec);
        available[1][1] = d2_17<ex::bulk_chunked_t>(env, rec);
        available[1][2] = d2_17<ex::bulk_unchunked_t>(env, rec);
    }
    // Either value is accepted; it is recorded.
    for (int row = 0; row != 2; ++row) {
        std::cout << "[ B-D2-17 ] check (a), " << (row ? "D-e" : "D-d") << ": bulk " << available[row][0]
                  << ", bulk_chunked " << available[row][1] << ", bulk_unchunked " << available[row][2] << '\n';
    }
}

// ---------------------------------------------------------------- B-D2-18

template<bulk_tag Tag>
void d2_18() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag>);
    using D = Rec<V_ALL>;
    using V1 = RVal<D, ex::set_value_t(int), ex::set_error_t(long), ex::set_stopped_t()>;
    using base = ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(long), ex::set_stopped_t()>;
    using with_eptr = ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(long), ex::set_stopped_t(),
        ex::set_error_t(std::exception_ptr)>;
    constexpr bool chunked = std::same_as<Tag, ex::bulk_chunked_t>;
    using XN = decltype(cpo<Tag>()(V1{}, ex::seq, 3, NT{}));
    using XT = decltype(cpo<Tag>()(V1{}, ex::seq, 3, TH{}));
    static_assert(same_set<ex::completion_signatures_of_t<XN, E0>, base>);
    static_assert(same_set<ex::completion_signatures_of_t<XT, E0>, with_eptr>);
    const auto datum_log = serial_log<Tag>(3, {5});
    {
        SCOPED_TRACE("value, NT, a receiver without set_error(exception_ptr)");
        auto x = cpo<Tag>()(V1{0, 5}, ex::seq, 3, NT{});
        reset();
        result out;
        protocol(std::move(x), rcv_no_eptr{&out}, [&] { expect_counts(0, one_hot<Tag>, {}); },
            [&] {
                EXPECT_EQ(g.log, datum_log);
                expect_value(out, 5);
            });
    }
    {
        SCOPED_TRACE("error, NT");
        auto x = cpo<Tag>()(V1{1, 9}, ex::seq, 3, NT{});
        reset();
        result out;
        protocol(std::move(x), rcv<>{&out}, [&] { expect_counts(0, one_hot<Tag>, {}); },
            [&] {
                EXPECT_TRUE(g.log.empty());
                EXPECT_EQ(out.errors, 1);
                EXPECT_EQ(out.total(), 1);
                EXPECT_TRUE(recorded<tl<long&&>>(out.type));
                EXPECT_EQ(out.num, 9);
            });
    }
    {
        SCOPED_TRACE("stopped, NT");
        auto x = cpo<Tag>()(V1{2, 0}, ex::seq, 3, NT{});
        reset();
        result out;
        protocol(std::move(x), rcv<>{&out}, [&] { expect_counts(0, one_hot<Tag>, {}); },
            [&] {
                EXPECT_TRUE(g.log.empty());
                EXPECT_EQ(out.stops, 1);
                EXPECT_EQ(out.total(), 1);
            });
    }
    {
        SCOPED_TRACE("value, TH, no throw");
        auto x = cpo<Tag>()(V1{0, 5}, ex::seq, 3, TH{chunked});
        reset();
        result out;
        protocol(std::move(x), rcv<>{&out}, [&] { expect_counts(0, one_hot<Tag>, {}); },
            [&] {
                EXPECT_EQ(g.log, datum_log);
                expect_value(out, 5);
            });
    }
    {
        SCOPED_TRACE("value, TH, throw");
        auto x = cpo<Tag>()(V1{0, 5}, ex::seq, 3, TH{chunked});
        reset();
        result out;
        protocol(std::move(x), rcv<>{&out},
            [&] {
                expect_counts(0, one_hot<Tag>, {});
                g.armed = true;
            },
            [&] {
                g.armed = false;
                EXPECT_EQ(g.log, chunked ? (call_log{{0, 3, 5}}) : (call_log{{0, 5}, {1, 5}}));
                EXPECT_EQ(out.errors, 1);
                EXPECT_EQ(out.total(), 1);
                EXPECT_TRUE(recorded<tl<std::exception_ptr&&>>(out.type));
                ASSERT_TRUE(out.ep);
                try {
                    std::rethrow_exception(out.ep);
                } catch (const std::out_of_range& error) {
                    EXPECT_STREQ(error.what(), "boom");
                } catch (...) {
                    ADD_FAILURE() << "unexpected exception type";
                }
            });
    }
}

TEST(Stage2HeldoutD2, B_D2_18_SignaturesAgreeWithTheChannelOnARoutedSender) {
    d2_18<ex::bulk_t>();
    d2_18<ex::bulk_chunked_t>();
    d2_18<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-19

template<bulk_tag Tag>
void d2_19(bool lvalue) {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag> << (lvalue ? " lvalue" : " rvalue"));
    int shared = 1;
    result out;
    reset();
    live_violations = 0;
    auto x = cpo<Tag>()(LateS{}, ex::seq, 2, Idx{});
    auto run = [&](auto& op) {
        ex::start(op);
        ASSERT_NE(late_slot, nullptr);
        EXPECT_EQ(out.total(), 0);
        EXPECT_TRUE(g.log.empty());
        shared = 5;
        LateS::fire();
        EXPECT_EQ(g.late_read, 7005);
        EXPECT_EQ(live_violations, 0);
        // Not asserted, recorded: what kind of view the child kept and how many
        // receiver environments were alive when it read through it.
        std::cout << "[ B-D2-19 ] tag " << tag_index<Tag> << (lvalue ? " lvalue" : " rvalue") << ": child view "
                  << (g.late_view_owns ? "is the environment itself" : g.late_view_ref ? "is a reference" : "is a prvalue view")
                  << ", " << g.late_view_size << " bytes; live receiver environments at the late read: "
                  << g.late_live << '\n';
        EXPECT_EQ(g.log, serial_log<Tag>(2));
        EXPECT_EQ(out.values, 1);
        EXPECT_EQ(out.total(), 1);
    };
    if (lvalue) {
        auto op = ex::connect(x, rcv_penv{&out, &shared});
        run(op);
    } else {
        auto op = ex::connect(std::move(x), rcv_penv{&out, &shared});
        run(op);
    }
}

TEST(Stage2HeldoutD2, B_D2_19_S8_ChildEnvironmentViewStaysLiveAfterStart) {
    for (bool lvalue : {false, true}) {
        d2_19<ex::bulk_t>(lvalue);
        d2_19<ex::bulk_chunked_t>(lvalue);
        d2_19<ex::bulk_unchunked_t>(lvalue);
    }
    EXPECT_TRUE(live_envs.empty());
}

// ---------------------------------------------------------------- B-D2-20

template<class CS, class Seen>
constexpr bool only_value = has_sig<CS, ex::set_value_t(Seen)> && value_count<CS> == 1;

template<bulk_tag Tag, class Env, bool F>
void d2_20() {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag> << " forwarded " << F);
    using X = decltype(cpo<Tag>()(CtxS{}, ex::seq, 2, Nop{}));
    static_assert(only_value<ex::completion_signatures_of_t<X, Env>, Seen<F, false>>);
    static_assert(only_value<ex::completion_signatures_of_t<X&, Env>, Seen<F, false>>);
    static_assert(only_value<ex::completion_signatures_of_t<const X&, Env>, Seen<F, false>>);
    for (int lvalue = 0; lvalue != 2; ++lvalue) {
        SCOPED_TRACE(lvalue ? "lvalue connect" : "rvalue connect");
        auto x = cpo<Tag>()(CtxS{}, ex::seq, 2, Nop{});
        reset();
        g.conn_F = !F;
        g.conn_H = true;
        result out;
        auto check = [&](auto& op) {
            // The connection saw the forwarded environment type.
            EXPECT_EQ(g.conn_F, F);
            EXPECT_FALSE(g.conn_H);
            EXPECT_EQ(out.total(), 0);
            ex::start(op);
            EXPECT_EQ(out.values, 1);
            EXPECT_EQ(out.total(), 1);
            EXPECT_TRUE((recorded<tl<Seen<F, false>&&>>(out.type)));
        };
        if (lvalue) {
            auto op = ex::connect(x, rcv<Env>{&out});
            check(op);
        } else {
            auto op = ex::connect(std::move(x), rcv<Env>{&out});
            check(op);
        }
    }
}

template<bulk_tag Tag>
void d2_20_all() {
    d2_20<Tag, Eb, true>();
    d2_20<Tag, Ef, true>();
    d2_20<Tag, E0, false>();
}

TEST(Stage2HeldoutD2, B_D2_20_S8_ForwardingAndHiddenQueryInSignaturesAndConnection) {
    static_assert(std::forwarding_query(FwdQ{}));
    static_assert(!std::forwarding_query(HidQ{}));
    d2_20_all<ex::bulk_t>();
    d2_20_all<ex::bulk_chunked_t>();
    d2_20_all<ex::bulk_unchunked_t>();
}

// ---------------------------------------------------------------- B-D2-21

template<bulk_tag Tag>
void d2_21(bool shape) {
    SCOPED_TRACE(::testing::Message() << "tag " << tag_index<Tag> << " shape " << shape);
    using D = Rec<V_ALL>;
    // RDep has only the environment form of the signature query. The manifest
    // also asserts ex::dependent_sender<RDep<D>>; the backport does not provide
    // that concept (ledger: "dependent-sender concept surface: not
    // implemented"), so that one assertion is not expressible here.
    static_assert(ex::sender<RDep<D>>);
    static_assert(ex::sender_in<RDep<D>, E0>);
    static_assert(same_set<ex::completion_signatures_of_t<RDep<D>, E0>, ex::completion_signatures<ex::set_value_t()>>);
    static_assert(a_names<decltype(cpo<Tag>()(RDep<D>{}, ex::seq, shape, BoolF{})), E0, D>);
    // Forming the sender is required to succeed.
    auto x = cpo<Tag>()(RDep<D>{}, ex::seq, shape, BoolF{});
    reset();
    result out;
    protocol(std::move(x), rcv<>{&out},
        [&] {
            expect_counts(0, one_hot<Tag>, {});
            EXPECT_TRUE(recorded<bool>(dc(0).shape_type));
        },
        [&] {
            EXPECT_EQ(g.term_started, 1);
            call_log expected;
            if (shape) {
                // f(false, true) for chunked, f(false) otherwise.
                expected.push_back(std::same_as<Tag, ex::bulk_chunked_t> ? std::vector<long long>{0, 1}
                                                                         : std::vector<long long>{0});
            }
            EXPECT_EQ(g.log, expected);
            expect_value(out);
        });
}

TEST(Stage2HeldoutD2, B_D2_21_BoolShapeInterceptingDomainIsUnaffected) {
    for (bool shape : {true, false}) {
        d2_21<ex::bulk_t>(shape);
        d2_21<ex::bulk_chunked_t>(shape);
        d2_21<ex::bulk_unchunked_t>(shape);
    }
    // The paired negatives (no interception, bulk and bulk_unchunked) are the
    // configure probes FORGE_Q2_D2_<mode>_1_REJECT and _2_REJECT.
}

// ---------------------------------------------------------------- B-D2-22

struct disarm {
    ~disarm() { g.armed = false; }
};

// Evaluate connect while armed; the armed int must leave the expression.
template<class Connect>
void expect_formation_throw(int expected, result& out, Connect connect) {
    disarm guard;
    int caught = 0;
    g.armed = true;
    try {
        connect();
        ADD_FAILURE() << "connect returned";
    } catch (int value) {
        g.armed = false;
        caught = value;
    }
    EXPECT_EQ(caught, expected);
    EXPECT_EQ(out.total(), 0);
    EXPECT_EQ(g.child_starts, 0);
    EXPECT_TRUE(g.log.empty());
    EXPECT_EQ(g.term_started, 0);
}

template<bulk_tag Tag>
void d2_22_a() {
    SCOPED_TRACE(::testing::Message() << "(a) tag " << tag_index<Tag>);
    auto x = cpo<Tag>()(CntS{}, ex::seq, 3, ThrowCopyF{});
    result out;
    static_assert(!noexcept(ex::connect(x, rcv<>{&out})));
    reset();
    expect_formation_throw(31, out, [&] { (void)ex::connect(x, rcv<>{&out}); });
    // The lvalue sender is unchanged.
    auto op = ex::connect(x, rcv<>{&out});
    ex::start(op);
    EXPECT_EQ(g.log, serial_log<Tag>(3));
    expect_value(out);
    // A fresh, identically built sender.
    auto fresh = cpo<Tag>()(CntS{}, ex::seq, 3, ThrowCopyF{});
    reset();
    result again;
    auto op2 = ex::connect(fresh, rcv<>{&again});
    ex::start(op2);
    EXPECT_EQ(g.log, serial_log<Tag>(3));
    expect_value(again);
}

template<class Child, class F>
void d2_22_bulk(int expected, int expected_terms) {
    result out;
    {
        auto b = ex::bulk(Child{}, ex::seq, 3, F{});
        static_assert(!noexcept(ex::connect(std::move(b), rcv<>{&out})));
        reset();
        expect_formation_throw(expected, out, [&] { (void)ex::connect(std::move(b), rcv<>{&out}); });
    }
    auto fresh = ex::bulk(Child{}, ex::seq, 3, F{});
    reset();
    auto op = ex::connect(std::move(fresh), rcv<>{&out});
    ex::start(op);
    EXPECT_EQ(g.child_starts, 1);
    EXPECT_EQ(g.term_started, expected_terms);
    EXPECT_EQ(g.log, serial_log<ex::bulk_t>(3));
    expect_value(out);
}

TEST(Stage2HeldoutD2, B_D2_22_ExceptionWhileTheOperationIsFormedLeavesConnect) {
    d2_22_a<ex::bulk_chunked_t>();
    d2_22_a<ex::bulk_unchunked_t>();
    {
        SCOPED_TRACE("(b) callable move, rvalue bulk");
        d2_22_bulk<CntS, ThrowMoveF>(32, 0);
    }
    {
        SCOPED_TRACE("(c) child move, rvalue bulk");
        d2_22_bulk<ThrowMoveS, Idx>(33, 0);
    }
    {
        SCOPED_TRACE("(d) routed: the handler's replacement moves the callable");
        d2_22_bulk<RVal<Rec<V_BULK>, ex::set_value_t()>, ThrowMoveF>(32, 1);
    }
}

} // namespace

#endif
