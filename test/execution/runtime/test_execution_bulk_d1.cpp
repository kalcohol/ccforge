#include "test_bulk.hpp"
#include "../bulk_policy_probe.hpp"

#include <gtest/gtest.h>

#include <utility>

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
};
struct counted {
    construction_counts* counts;
    explicit counted(construction_counts& c) noexcept : counts(&c) {}
    counted(const counted& other) noexcept : counts(other.counts) { ++counts->copies; }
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

struct child : counted {
    using sender_concept = ex::sender_tag;
    using counted::counted;
};

template<class Tag, class Policy>
void check_products(Policy& policy) {
    auto& policy_counts = policy.state->constructions;
    construction_counts source_counts, fn_counts;
    auto sndr = bulk_detail::__make_bulk<Tag>(
        child{source_counts}, policy, 5, counted_fn<Tag>{fn_counts});
    using S = decltype(sndr);
    using D = element<S, 1>;
    using P = element<D, 0>;
    static_assert(std::same_as<ex::tag_of_t<S>, Tag>);
    static_assert(std::same_as<element<S, 2>, child>);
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

struct nothrow_generic {
    template<class... A> void operator()(A&&...) & noexcept {}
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
