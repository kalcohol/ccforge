#include "test_bulk.hpp"
#include "../bulk_policy_probe.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <limits>
#include <memory_resource>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using namespace bulk_policy_probe;
namespace bulk_detail = ex::__forge_bulk;

template<class S, std::size_t I>
using element = std::tuple_element_t<I, std::remove_cvref_t<S>>;

template<std::size_t I, class S>
decltype(auto) get(S&& sender) {
    return static_cast<S&&>(sender).template get<I>();
}

template<class T, std::size_t I>
void check_indexed_cvref() {
    using E = element<T, I>;
    static_assert(std::same_as<decltype(get<I>(std::declval<T&>())), E&>);
    static_assert(std::same_as<decltype(get<I>(std::declval<const T&>())), const E&>);
    static_assert(std::same_as<decltype(get<I>(std::declval<T>())), E&&>);
    static_assert(std::same_as<decltype(get<I>(std::declval<const T>())), const E&&>);
}

template<class S, std::size_t... Is>
void check_indexed(std::index_sequence<Is...>) {
    static_assert(std::tuple_size_v<S> == sizeof...(Is));
    (check_indexed_cvref<S, Is>(), ...);
}

struct construction_counts {
    int copies = 0;
    int moves = 0;
    bool throw_on_copy = false;
};
struct counted {
    construction_counts* counts;
    explicit counted(construction_counts& c) noexcept : counts(&c) {}
    counted(const counted& other) : counts(other.counts) {
        ++counts->copies;
        if (counts->throw_on_copy) {
            throw std::runtime_error("copy");
        }
    }
    counted(counted&& other) noexcept : counts(other.counts) { ++counts->moves; }
};

template<class Tag>
struct counted_fn : counted {
    using counted::counted;

    template<class T>
    void operator()(int&&, T&) & noexcept requires (!std::same_as<Tag, ex::bulk_chunked_t>) {}
    template<class T>
    void operator()(int&&, int&&, T&) & noexcept requires std::same_as<Tag, ex::bulk_chunked_t> {}
};

template<class Child, class Fn>
struct tuple_data_bulk {
    using sender_concept = ex::sender_tag;
    ex::bulk_t tag;
    std::tuple<copyable_policy, int, Fn> data;
    Child child;

    template<std::size_t I> requires (I == 0)
    ex::bulk_t get() const noexcept { return tag; }
};

struct capture_counts {
    int explicit_moves = 0;
    int implicit_const_moves = 0;
};

struct explicit_move_callback {
    capture_counts* counts;
    explicit explicit_move_callback(capture_counts& c) noexcept : counts(&c) {}
    explicit_move_callback(const explicit_move_callback&) = default;
    explicit explicit_move_callback(explicit_move_callback&& other) noexcept : counts(other.counts) {
        ++counts->explicit_moves;
    }
    explicit_move_callback(const explicit_move_callback&& other) noexcept : counts(other.counts) {
        ++counts->implicit_const_moves;
    }
    void operator()(int) & noexcept {}
};

static_assert([] {
    struct literal_child { using sender_concept = ex::sender_tag; };
    auto sndr = bulk_detail::__make_bulk<ex::bulk_t>(literal_child{}, bulk_detail::__serial_policy{}, 4,
        [](int&& i, int& value) mutable noexcept { value += i; });
    auto lowered = ex::bulk.transform_sender(ex::set_value, std::move(sndr), ex::env<>{});
    auto& [policy, end, range_fn] = lowered.template get<1>();
    int value = 1;
    range_fn(1, end, value);
    return value == 7;
}());

struct receiver {
    using receiver_concept = ex::receiver_tag;
    int* channel;
    void set_value(int&) && noexcept { *channel = 1; }
    void set_value(long&) && noexcept { *channel = 2; }
};

struct child_state {
    int rvalue_connections = 0;
    int const_lvalue_connections = 0;
    int starts = 0;
    int first = 1;
    long second = 2;
};

template<bool ExplicitDefault = false>
struct child : counted {
    using sender_concept = ex::sender_tag;
    child_state* state;
    child(construction_counts& c, child_state& s) noexcept : counted(c), state(&s) {}

    template<class Self>
    static constexpr bool rvalue =
        !std::is_lvalue_reference_v<Self> && !std::is_const_v<std::remove_reference_t<Self>>;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (rvalue<Self>) {
            return ex::completion_signatures<ex::set_value_t(int&)>{};
        } else {
            return ex::completion_signatures<ex::set_value_t(long&)>{};
        }
    }

    auto get_env() const noexcept {
        if constexpr (ExplicitDefault) {
            return ex::env{ex::prop{ex::get_completion_domain<>, ex::default_domain{}}};
        } else {
            return ex::env<>{};
        }
    }

    template<bool Rvalue, class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        child_state* state;
        R dest;
        void start() & noexcept {
            ++state->starts;
            if constexpr (Rvalue) {
                ex::set_value(std::move(dest), state->first);
            } else {
                ex::set_value(std::move(dest), state->second);
            }
        }
    };

    template<ex::receiver R>
    auto connect(R dest) && noexcept {
        ++state->rvalue_connections;
        return op<true, R>{state, std::move(dest)};
    }
    template<ex::receiver R>
    auto connect(R dest) const& noexcept {
        ++state->const_lvalue_connections;
        return op<false, R>{state, std::move(dest)};
    }
};

template<class Tag, class Policy>
void check_products(Policy& policy) {
    auto& policy_counts = policy.state->constructions;
    construction_counts source_counts, fn_counts;
    child_state state;
    auto sndr = bulk_detail::__make_bulk<Tag>(
        child{source_counts, state}, policy, 5, counted_fn<Tag>{fn_counts});
    using S = decltype(sndr);
    using D = element<S, 1>;
    using P = element<D, 0>;
    static_assert(std::same_as<ex::tag_of_t<S>, Tag>);
    static_assert(std::same_as<element<S, 2>, child<>>);
    static_assert(std::same_as<element<D, 1>, int>);
    static_assert(std::same_as<element<D, 2>, counted_fn<Tag>>);
    check_indexed<S>(std::make_index_sequence<3>{});
    check_indexed<D>(std::make_index_sequence<3>{});
    auto reset_counts = [&] {
        policy_counts = {};
        fn_counts = {};
        source_counts = {};
    };
    reset_counts();

    auto check_aliases = [&]<class T, class Data, class C>(T& tag, Data& data, C& c) {
        EXPECT_EQ(std::addressof(tag), std::addressof(get<0>(sndr)));
        EXPECT_EQ(std::addressof(data), std::addressof(get<1>(sndr)));
        EXPECT_EQ(std::addressof(c), std::addressof(get<2>(sndr)));

        auto& [p, n, f] = data;
        static_assert(std::same_as<decltype((p)), std::conditional_t<
            std::is_const_v<Data>, const P&, P&>>);
        static_assert(std::same_as<decltype((n)), std::conditional_t<
            std::is_const_v<Data>, const int&, int&>>);
        static_assert(std::same_as<decltype((f)), std::conditional_t<
            std::is_const_v<Data>, const counted_fn<Tag>&, counted_fn<Tag>&>>);
        EXPECT_EQ(std::addressof(p), std::addressof(get<0>(get<1>(sndr))));
        EXPECT_EQ(std::addressof(n), std::addressof(get<1>(get<1>(sndr))));
        EXPECT_EQ(std::addressof(f), std::addressof(get<2>(get<1>(sndr))));
        if constexpr (std::is_reference_v<P>) {
            EXPECT_EQ(std::addressof(p), std::addressof(policy));
        } else {
            EXPECT_NE(std::addressof(p), std::addressof(policy));
        }
    };

    auto& [t1, d1, c1] = sndr;
    auto& [t2, d2, c2] = std::as_const(sndr);
    auto&& [t3, d3, c3] = std::move(sndr);
    auto&& [t4, d4, c4] = std::move(std::as_const(sndr));
    static_assert(std::same_as<decltype((t1)), Tag&> && std::same_as<decltype((t3)), Tag&>);
    static_assert(std::same_as<decltype((t2)), const Tag&> && std::same_as<decltype((t4)), const Tag&>);
    check_aliases(t1, d1, c1);
    check_aliases(t2, d2, c2);
    check_aliases(t3, d3, c3);
    check_aliases(t4, d4, c4);
    EXPECT_EQ(source_counts.moves + source_counts.copies, 0);
    EXPECT_EQ(fn_counts.moves + fn_counts.copies, 0);

    auto check_value = [&](auto& data, auto& c, int copies, int moves) {
        auto& [p, n, f] = data;
        if constexpr (std::is_reference_v<P>) {
            EXPECT_EQ(std::addressof(p), std::addressof(policy));
            EXPECT_EQ(policy_counts, (std::array<int, 4>{}));
        } else {
            EXPECT_NE(std::addressof(p), std::addressof(get<0>(d1)));
            EXPECT_EQ(policy_counts[0] + policy_counts[1], copies);
            EXPECT_EQ(policy_counts[2] + policy_counts[3], moves);
        }
        EXPECT_EQ(source_counts.copies, copies);
        EXPECT_EQ(source_counts.moves, moves);
        EXPECT_EQ(fn_counts.copies, copies);
        EXPECT_EQ(fn_counts.moves, moves);
        EXPECT_NE(std::addressof(f), std::addressof(get<2>(d1)));
        EXPECT_NE(std::addressof(c), std::addressof(c1));
        EXPECT_EQ(n, 5);
    };

    auto [t5, d5, c5] = sndr;
    check_value(d5, c5, 1, 0); // B5: mutable lvalue.
    reset_counts();
    auto [t7, d7, c7] = std::move(std::as_const(sndr));
    check_value(d7, c7, 1, 0); // B7: const rvalue, before moving from the original.
    reset_counts();
    auto [t6, d6, c6] = std::move(sndr);
    check_value(d6, c6, 0, 1); // B6: mutable rvalue.
}

template<category Cat, class T>
decltype(auto) forward_category(T& item) {
    if constexpr (Cat == category::lvalue) return (item);
    if constexpr (Cat == category::const_lvalue) return std::as_const(item);
    if constexpr (Cat == category::rvalue) return std::move(item);
    if constexpr (Cat == category::const_rvalue) return std::move(std::as_const(item));
}

template<category Cat, class Policy>
void check_lowering(Policy& policy) {
    construction_counts source_counts, fn_counts;
    child_state state;
    auto sndr = bulk_detail::__make_bulk<ex::bulk_t>(
        child{source_counts, state}, policy, 5, counted_fn<ex::bulk_t>{fn_counts});
    source_counts = {};
    fn_counts = {};
    policy.state->constructions = {};

    auto transformed = ex::default_domain::transform_sender(
        ex::set_value, forward_category<Cat>(sndr), ex::env<>{});
    static_assert(std::same_as<ex::tag_of_t<decltype(transformed)>, ex::bulk_chunked_t>);
    auto& [tag, data, lowered_child] = transformed;
    auto& [p, n, lowered_fn] = data;
    static_assert(std::same_as<decltype(n), int>);
    EXPECT_EQ(n, 5);
    EXPECT_EQ(lowered_child.state, &state);
    EXPECT_EQ(source_counts.copies, Cat == category::rvalue ? 0 : 1);
    EXPECT_EQ(fn_counts.copies, Cat == category::rvalue ? 0 : 1);
    EXPECT_LE(source_counts.moves, 2);
    EXPECT_LE(fn_counts.moves, 4);
    if constexpr (std::copy_constructible<Policy>) {
        EXPECT_NE(std::addressof(p), std::addressof(policy));
        EXPECT_EQ(policy.state->constructions[0], 1); // The decomposed policy is a named lvalue.
    } else {
        EXPECT_EQ(std::addressof(p), std::addressof(policy));
        EXPECT_EQ(policy.state->constructions, (std::array<int, 4>{}));
    }
}

template<class Tag, category Cat, bool ExplicitDefault = false>
void check_connection() {
    construction_counts source_counts, fn_counts;
    child_state state;
    policy_state policy;
    auto sndr = bulk_detail::__make_bulk<Tag>(child<ExplicitDefault>{source_counts, state},
        copyable_policy{policy}, 1, counted_fn<Tag>{fn_counts});
    source_counts = {};
    fn_counts = {};
    policy.constructions = {};
    int channel = 0;
    constexpr bool lower = std::same_as<Tag, ex::bulk_t>;
    constexpr bool move = Cat == category::rvalue;
    using S = decltype(forward_category<Cat>(sndr));
    using expected_signature = std::conditional_t<lower || move,
        ex::set_value_t(int&), ex::set_value_t(long&)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<S>,
        ex::completion_signatures<expected_signature>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<S, ex::env<>>,
        ex::completion_signatures<expected_signature>>);
    static_assert(noexcept(ex::connect(std::declval<S>(), receiver{})) == (move && !lower));
    using Attrs = decltype(ex::get_env(sndr));
    using customization = std::invoke_result_t<decltype(ex::get_completion_domain<>),
        Attrs, const ex::env<>&>;
    static_assert(std::same_as<customization, std::conditional_t<ExplicitDefault,
        ex::default_domain, ex::indeterminate_domain<>>>);
    static_assert(std::same_as<std::invoke_result_t<decltype(ex::get_completion_domain<ex::set_value_t>),
        Attrs, const ex::env<>&>, ex::indeterminate_domain<>>);
    auto op = ex::connect(forward_category<Cat>(sndr), receiver{&channel});
    // [exec.domain.default] materializes a final-tag const rvalue in both
    // passes. Plain bulk instead copies once into a mutable lowered sender.
    constexpr int transform_copies = !lower && Cat == category::const_rvalue ? 2 : 0;
    EXPECT_EQ(source_counts.copies, transform_copies + (lower && !move ? 1 : 0));
    EXPECT_EQ(fn_counts.copies, transform_copies + (!move ? 1 : 0));
    EXPECT_EQ(state.rvalue_connections, lower || move ? 1 : 0);
    EXPECT_EQ(state.const_lvalue_connections, lower || move ? 0 : 1);
    EXPECT_EQ(policy.constructions[0], lower ? 1 : 0);
    ex::start(op);
    EXPECT_EQ(state.starts, 1);
    EXPECT_EQ(channel, lower || move ? 1 : 2);
}

struct nothrow_generic {
    template<class... A> void operator()(A&&...) & noexcept {}
};

template<class Tag>
struct allocated_fn {
    using allocator_type = std::pmr::polymorphic_allocator<int>;
    std::pmr::memory_resource* resource;
    std::pmr::memory_resource** observed;
    allocated_fn(std::pmr::memory_resource* a, std::pmr::memory_resource** out) noexcept
        : resource(a), observed(out) {}
    allocated_fn(std::allocator_arg_t, allocator_type a, const allocated_fn& from) noexcept
        : resource(a.resource()), observed(from.observed) {}
    void operator()(int, int&) & noexcept requires (!std::same_as<Tag, ex::bulk_chunked_t>) {
        *observed = resource;
    }
    void operator()(int, int, int&) & noexcept requires std::same_as<Tag, ex::bulk_chunked_t> {
        *observed = resource;
    }
};
struct allocated_receiver {
    using receiver_concept = ex::receiver_tag;
    std::pmr::memory_resource* resource;
    void set_value(int) && noexcept {}
    auto get_env() const noexcept {
        return ex::env{ex::prop{std::get_allocator, std::pmr::polymorphic_allocator<int>{resource}}};
    }
};

struct typed_error { int value; };
struct terminal_receiver {
    using receiver_concept = ex::receiver_tag;
    int* channel;
    void set_value(int i) && noexcept { *channel = i; }
    void set_error(typed_error e) && noexcept { *channel = e.value; }
    void set_stopped() && noexcept { *channel = -1; }
};

struct exception_receiver {
    using receiver_concept = ex::receiver_tag;
    std::exception_ptr* error;
    bool* received_value;
    void set_value(int, long) && noexcept { *received_value = true; }
    void set_error(std::exception_ptr e) && noexcept { *error = std::move(e); }
};

struct identity_bulk_domain {
    template<class S, class Env>
        requires std::same_as<ex::tag_of_t<S>, ex::bulk_t>
    S transform_sender(ex::set_value_t, S&& s, const Env&) const
        noexcept(std::is_nothrow_constructible_v<S, S&&>) {
        return static_cast<S&&>(s);
    }
};

struct identity_child {
    using sender_concept = ex::sender_tag;
    int outcome;
    using signatures = ex::completion_signatures<
        ex::set_value_t(int), ex::set_error_t(typed_error), ex::set_stopped_t()>;

    auto get_env() const noexcept {
        return ex::env{ex::prop{ex::get_completion_domain<>, identity_bulk_domain{}}};
    }

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept { return signatures{}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        int outcome;
        R dest;
        void start() & noexcept {
            if (outcome > 0) {
                ex::set_value(std::move(dest), int(outcome));
            } else if (outcome == 0) {
                ex::set_error(std::move(dest), typed_error{29});
            } else {
                ex::set_stopped(std::move(dest));
            }
        }
    };

    template<ex::receiver R>
    auto connect(R dest) && noexcept { return op<R>{outcome, std::move(dest)}; }
};

struct bool_index_fn {
    void operator()(bool, int&) const noexcept {}
};
struct bool_intercept {
    template<class S, class Env>
        requires (std::same_as<ex::tag_of_t<S>, ex::bulk_t> ||
                  std::same_as<ex::tag_of_t<S>, ex::bulk_unchunked_t>)
    auto transform_sender(ex::set_value_t, S&&, const Env&) const noexcept {
        return ex::just(17);
    }
};
struct bool_child {
    using sender_concept = ex::sender_tag;
    auto get_env() const noexcept {
        return ex::env{ex::prop{ex::get_completion_domain<>, bool_intercept{}}};
    }
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int)>{};
    }
};

} // namespace

TEST(ExecutionBulkD1, ProductBindingsOwnOrBorrowInEveryCategory) {
    policy_state state;
    copyable_policy owned{state};
    move_only_policy borrowed{state};
    auto run = [&]<class Tag>(Tag) {
        check_products<Tag>(owned);
        check_products<Tag>(borrowed);
    };
    run(ex::bulk);
    run(ex::bulk_chunked);
    run(ex::bulk_unchunked);
}

TEST(ExecutionBulkD1, DefaultLoweringRetainsPolicyIdentityAndBoundsCopies) {
    policy_state state;
    copyable_policy owned{state};
    move_only_policy borrowed{state};
    auto run = [](auto& policy) {
        check_lowering<category::rvalue>(policy);
        check_lowering<category::lvalue>(policy);
        check_lowering<category::const_lvalue>(policy);
        check_lowering<category::const_rvalue>(policy);
    };
    run(owned);
    run(borrowed);
}

TEST(ExecutionBulkD1, MemberTransformAcceptsTupleData) {
    policy_state state;
    auto child = ex::just(5);
    auto fn = [](int i, int& value) noexcept { value += i; };
    auto source = tuple_data_bulk<decltype(child), decltype(fn)>{
        ex::bulk, {copyable_policy{state}, 4, fn}, std::move(child)};
    static_assert(ex::sender<decltype((source))>);
    static_assert(std::same_as<ex::tag_of_t<decltype((source))>, ex::bulk_t>);

    auto lowered = ex::bulk.transform_sender(ex::set_value, source, ex::env<>{});
    static_assert(std::same_as<ex::tag_of_t<decltype(lowered)>, ex::bulk_chunked_t>);
    auto result = std::this_thread::sync_wait(std::move(lowered));
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 11);
}

TEST(ExecutionBulkD1, LoweringCopyInitializesTheCallableCapture) {
    static_assert(std::copy_constructible<explicit_move_callback>);
    capture_counts counts;
    auto source = test_bulk::bulk(ex::just(), 1, explicit_move_callback{counts});
    counts = {};

    (void)ex::bulk.transform_sender(ex::set_value, source, ex::env<>{});
    EXPECT_EQ(counts.implicit_const_moves, 1);
    EXPECT_GT(counts.explicit_moves, 0);
}

TEST(ExecutionBulkD1, WrongTagDefaultTransformIsIdentity) {
    auto sndr = test_bulk::bulk_unchunked(ex::just(1), 1, nothrow_generic{});
    decltype(auto) result = ex::default_domain::transform_sender(ex::set_value, sndr, ex::env<>{});
    static_assert(std::same_as<decltype(result), decltype(sndr)&>);
    EXPECT_EQ(std::addressof(result), std::addressof(sndr));

    construction_counts source_counts, fn_counts;
    child_state state;
    auto final = test_bulk::bulk_unchunked(
        child{source_counts, state}, 1, counted_fn<ex::bulk_unchunked_t>{fn_counts});
    source_counts = {};
    fn_counts = {};
    auto moved = ex::default_domain::transform_sender(ex::set_value, std::move(final), ex::env<>{});
    static_assert(std::same_as<decltype(moved), decltype(final)>);
    EXPECT_EQ(source_counts.moves, 1);
    EXPECT_EQ(fn_counts.moves, 1);
}

TEST(ExecutionBulkD1, SubrangesUseMutableCallbackAndOriginalDatums) {
    int value = 1;
    long extra = 2;
    std::vector<short> indices;
    auto fn = [&, captured = 0](short&& i, int& v, long& e) mutable {
        EXPECT_EQ(&v, &value);
        EXPECT_EQ(&e, &extra);
        EXPECT_EQ(captured++, i);
        indices.push_back(i);
        v += i;
        e += i;
        i = -1;
    };
    auto sndr = test_bulk::bulk(ex::just(0), short{5}, fn);
    auto lowered = ex::bulk.transform_sender(ex::set_value, std::move(sndr), ex::env<>{});
    auto& [policy, shape, range_fn] = get<1>(lowered);
    EXPECT_EQ(shape, 5);
    range_fn(short{0}, short{2}, value, extra);
    range_fn(short{2}, short{2}, value, extra);
    range_fn(short{2}, short{5}, value, extra);
    EXPECT_EQ(indices, (std::vector<short>{0, 1, 2, 3, 4}));
    EXPECT_EQ(value, 11);
    EXPECT_EQ(extra, 12);
}

TEST(ExecutionBulkD1, LoweringCopyExceptionEscapesBeforeConnect) {
    construction_counts source_counts, fn_counts;
    child_state state;
    auto sndr = test_bulk::bulk(
        child{source_counts, state}, 1, counted_fn<ex::bulk_t>{fn_counts});
    source_counts.throw_on_copy = true;
    int channel = 0;
    EXPECT_THROW((void)ex::bulk.transform_sender(ex::set_value, sndr, ex::env<>{}), std::runtime_error);
    EXPECT_THROW((void)ex::connect(sndr, receiver{&channel}), std::runtime_error);
    EXPECT_EQ(state.rvalue_connections + state.const_lvalue_connections + state.starts, 0);
    EXPECT_EQ(channel, 0);
}

TEST(ExecutionBulkD1, SignaturesFollowTheConnectedCategory) {
    auto run = []<class Tag>(Tag) {
        check_connection<Tag, category::rvalue>();
        check_connection<Tag, category::lvalue>();
        check_connection<Tag, category::const_lvalue>();
        check_connection<Tag, category::const_rvalue>();
        check_connection<Tag, category::rvalue, true>();
    };
    run(ex::bulk);
    run(ex::bulk_chunked);
    run(ex::bulk_unchunked);
}

TEST(ExecutionBulkD1, FinalTagsRebuildCallableButLoweringDoesNot) {
    std::pmr::monotonic_buffer_resource a, b;
    auto run = [&]<class Tag>(Tag) {
        std::pmr::memory_resource* observed = nullptr;
        auto sndr = bulk_detail::__make_bulk<Tag>(ex::just(0), bulk_detail::__serial_policy{},
            1, allocated_fn<Tag>{&a, &observed});
        static_assert(noexcept(ex::connect(std::move(sndr), allocated_receiver{&b})) ==
            !std::same_as<Tag, ex::bulk_t>);
        auto op = ex::connect(std::move(sndr), allocated_receiver{&b});
        ex::start(op);
        EXPECT_EQ(observed, (std::same_as<Tag, ex::bulk_t> ? &a : &b));
    };
    run(ex::bulk);
    run(ex::bulk_chunked);
    run(ex::bulk_unchunked);
}

TEST(ExecutionBulkD1, TypedErrorAndStoppedBypassAllCallbacks) {
    auto run = [](auto algo) {
        int calls = 0;
        int channel = 0;
        auto fn = [&](auto&&...) noexcept { ++calls; };
        auto err = algo(ex::just_error(typed_error{29}), 5, fn);
        auto stop = algo(ex::just_stopped(), 5, fn);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(err)>,
            ex::completion_signatures<ex::set_error_t(typed_error)>>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(stop)>,
            ex::completion_signatures<ex::set_stopped_t()>>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(err), ex::env<>>,
            ex::completion_signatures<ex::set_error_t(typed_error)>>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(stop), ex::env<>>,
            ex::completion_signatures<ex::set_stopped_t()>>);
        auto eop = ex::connect(std::move(err), terminal_receiver{&channel});
        auto sop = ex::connect(std::move(stop), terminal_receiver{&channel});
        ex::start(eop);
        EXPECT_EQ(channel, 29);
        ex::start(sop);
        EXPECT_EQ(channel, -1);
        EXPECT_EQ(calls, 0);
    };
    run(test_bulk::bulk);
    run(test_bulk::bulk_chunked);
    run(test_bulk::bulk_unchunked);
}

TEST(ExecutionBulkD1, UnloweredBulkForwardsCompletion) {
    int calls = 0;
    for (int outcome : {-1, 0, 1}) {
        // Error/stopped may have positive shape. A successful identity arm has no work.
        auto s = test_bulk::bulk(identity_child{outcome}, outcome > 0 ? 0 : 5,
            [&](int, int&) { ++calls; });
        using Transformed = decltype(ex::transform_sender(std::move(s), ex::env<>{}));
        static_assert(std::same_as<ex::tag_of_t<Transformed>, ex::bulk_t>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(s), ex::env<>>,
            identity_child::signatures>);
        int channel = 0;
        auto op = ex::connect(std::move(s), terminal_receiver{&channel});
        ex::start(op);
        EXPECT_EQ(channel, outcome == 0 ? 29 : outcome);
    }
    EXPECT_EQ(calls, 0);
}

TEST(ExecutionBulkD1, CallbackExceptionReachesTheExceptionPtrReceiver) {
    auto check = [](auto s, int& calls) {
        using expected = ex::completion_signatures<ex::set_value_t(int, long),
            ex::set_error_t(std::exception_ptr)>;
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(s)>, expected>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(s), ex::env<>>, expected>);
        std::exception_ptr error;
        bool received_value = false;
        auto op = ex::connect(std::move(s), exception_receiver{&error, &received_value});
        ex::start(op);
        EXPECT_FALSE(received_value);
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE(error);
        try {
            std::rethrow_exception(error);
        } catch (const typed_error& e) {
            EXPECT_EQ(e.value, 43);
        } catch (...) {
            ADD_FAILURE() << "Expected the exception thrown by the callback";
        }
    };
    auto run_per_index = [&](auto algo) {
        int calls = 0;
        auto s = algo(ex::just(7, 11L), 5, [&](int, int&, long&) {
            ++calls;
            throw typed_error{43};
        });
        check(std::move(s), calls);
    };
    run_per_index(test_bulk::bulk);
    run_per_index(test_bulk::bulk_unchunked);

    int calls = 0;
    auto s = test_bulk::bulk_chunked(ex::just(7, 11L), 5, [&](int, int, int&, long&) {
        ++calls;
        throw typed_error{43};
    });
    check(std::move(s), calls);
}

TEST(ExecutionBulkD1, SerialShapesAndMultiDatumValues) {
    auto check = []<class Shape>(std::initializer_list<Shape> shapes) {
        for (Shape shape : shapes) {
            auto per_index = [&](auto algo) {
                std::vector<Shape> indices;
                auto s = algo(ex::just(7, 11L), shape,
                    [&]<class I>(I&& i, int& x, long& y) {
                        // MSVC cannot name the enclosing lambda's Shape in a requires-clause.
                        static_assert(std::same_as<I, Shape>);
                        indices.push_back(i);
                        x += i;
                        y += i;
                    });
                auto result = std::this_thread::sync_wait(std::move(s));
                ASSERT_TRUE(result);
                ASSERT_EQ(indices.size(), shape > 0 ? static_cast<std::size_t>(shape) : 0);
                for (std::size_t i = 0; i < indices.size(); ++i) {
                    EXPECT_EQ(indices[i], i);
                }
                const int sum = shape > 0 ? int(shape) * (int(shape) - 1) / 2 : 0;
                EXPECT_EQ(*result, (std::tuple{7 + sum, 11L + sum}));
            };
            per_index(test_bulk::bulk);
            per_index(test_bulk::bulk_unchunked);

            std::vector<std::pair<Shape, Shape>> chunks;
            auto s = test_bulk::bulk_chunked(ex::just(7, 11L), shape,
                [&]<class B, class E>(B&& b, E&& e, int& x, long& y) {
                    static_assert(std::same_as<B, Shape> && std::same_as<E, Shape>);
                    chunks.emplace_back(b, e);
                    x += e;
                    y += e;
                });
            auto result = std::this_thread::sync_wait(std::move(s));
            ASSERT_TRUE(result);
            if (shape > 0) {
                EXPECT_EQ(chunks, (std::vector<std::pair<Shape, Shape>>{{0, shape}}));
            } else {
                EXPECT_TRUE(chunks.empty());
            }
            const int delta = std::max(0, int(shape));
            EXPECT_EQ(*result, (std::tuple{7 + delta, 11L + delta}));
        }
    };
    check.template operator()<short>({-1, 0, 1, 5});
    check.template operator()<std::size_t>({0, 1, 5});
    check.template operator()<unsigned char>({0, 1, 5});
}

TEST(ExecutionBulkD1, BoolChunkedAndInterceptedDefaults) {
    for (bool shape : {false, true}) {
        int calls = 0;
        auto closure = test_bulk::bulk_chunked(shape, [&](bool&& b, bool&& e, int& value) {
            EXPECT_FALSE(b);
            EXPECT_TRUE(e);
            ++calls;
            ++value;
        });
        auto op = std::this_thread::sync_wait(ex::just(1) | closure);
        ASSERT_TRUE(op);
        EXPECT_EQ(calls, int(shape));
        EXPECT_EQ(std::get<0>(*op), 1 + int(shape));
    }
    auto loop = [](auto algo) {
        auto closure = algo(false, bool_index_fn{});
        auto result = std::this_thread::sync_wait(bool_child{} | closure);
        ASSERT_TRUE(result);
        EXPECT_EQ(std::get<0>(*result), 17);
    };
    loop(test_bulk::bulk);
    loop(test_bulk::bulk_unchunked);
}

TEST(ExecutionBulkD1, MaximumShapeIsPassedAsOneChunkEndpoint) {
    using shape = std::size_t;
    constexpr auto max = std::numeric_limits<shape>::max();
    int calls = 0;
    auto result = std::this_thread::sync_wait(test_bulk::bulk_chunked(ex::just(), max,
        [&](shape&& b, shape&& e) {
            ++calls;
            EXPECT_EQ(b, 0u);
            EXPECT_EQ(e, max);
        }));
    EXPECT_TRUE(result);
    EXPECT_EQ(calls, 1);
}

TEST(ExecutionBulkD1, WideShapeStaysInSerialShapeArithmetic) {
#if defined(__SIZEOF_INT128__)
    using wide_shape = std::conditional_t<
        (std::numeric_limits<std::uint64_t>::digits > std::numeric_limits<std::size_t>::digits),
        std::uint64_t, __uint128_t>;
#else
    using wide_shape = std::uint64_t;
#endif
    auto check = []<class Shape>() {
        if constexpr (std::integral<Shape> &&
            std::numeric_limits<Shape>::digits > std::numeric_limits<std::size_t>::digits) {
            for (Shape shape : {Shape{5}, std::numeric_limits<Shape>::max()}) {
                int calls = 0;
                auto s = test_bulk::bulk_chunked(ex::just(), shape,
                    [&]<class B, class E>(B&& b, E&& e) noexcept {
                        static_assert(std::same_as<B, Shape> && std::same_as<E, Shape>);
                        ++calls;
                        EXPECT_TRUE(b == Shape{0});
                        EXPECT_TRUE(e == shape);
                    });
                static_assert(std::same_as<ex::completion_signatures_of_t<decltype(s), ex::env<>>,
                    ex::completion_signatures<ex::set_value_t()>>);
                EXPECT_TRUE(std::this_thread::sync_wait(std::move(s)));
                EXPECT_EQ(calls, 1);
            }
        } else {
            GTEST_SKIP() << "No integral Shape wider than size_t in this mode";
        }
    };
    check.template operator()<wide_shape>();
}

TEST(ExecutionBulkD1, MoveOnlyPolicyCanBeBoundFromAnRvalueAndBorrowed) {
    auto check = []<class Tag>(Tag) {
        policy_state state;
        auto bound = bulk_detail::__bind_bulk<Tag>(
            move_only_policy{state}, 1, nothrow_generic{});
        ASSERT_EQ(state.alive, 1);
        EXPECT_EQ(state.constructions[2], 1);
        auto s = ex::just(17) | std::move(bound);
        auto& [policy, shape, fn] = get<1>(s);
        static_assert(std::same_as<decltype(policy), const move_only_policy&>);
        EXPECT_EQ(std::addressof(policy), std::addressof(bound.__policy_));
        auto result = std::this_thread::sync_wait(std::move(s));
        ASSERT_TRUE(result);
        EXPECT_EQ(std::get<0>(*result), 17);
        EXPECT_EQ(state.alive, 1);
        EXPECT_EQ(state.constructions[2], 1);
    };
    check(ex::bulk);
    check(ex::bulk_chunked);
    check(ex::bulk_unchunked);
}
