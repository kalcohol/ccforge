#include <execution>

#include <concepts>
#include <utility>

#include <gtest/gtest.h>

#include "../scheduler_fixture.hpp"

namespace {
namespace ex = std::execution;
using value_query = ex::get_completion_scheduler_t<ex::set_value_t>;
using error_query = ex::get_completion_scheduler_t<ex::set_error_t>;
constexpr auto resolve = ex::get_completion_scheduler<ex::set_error_t>;

struct counts {
    int copies = 0;
    int moves = 0;
    int assignments = 0;
    int terminal = 0;
    int first = 0;
    int next = 0;
    int environment = 0;
};

template<class S>
struct scheduler {
    using scheduler_concept = ex::scheduler_tag;
    constexpr auto schedule() const noexcept -> scheduler_fixture::schedule_sender<S> {
        return {static_cast<const S&>(*this)};
    }
    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

struct terminal : scheduler<terminal> {
    counts* trace;
    int id;
    constexpr terminal(counts* c, int n) noexcept : trace(c), id(n) {}
    terminal(const terminal& other) noexcept(false) : terminal(other.trace, other.id) {
        ++trace->copies;
    }
    terminal(terminal&& other) noexcept : terminal(other.trace, other.id) { ++trace->moves; }
    terminal& operator=(const terminal&) = default;
    terminal& operator=(terminal&&) = default;
    constexpr auto operator==(const terminal& other) const noexcept -> bool { return id == other.id; }
};

struct terminal_source {
    counts* trace;
    constexpr auto query(error_query) const noexcept -> terminal {
        if (trace) ++trace->terminal;
        return {trace, 1};
    }
};

constexpr auto constexpr_terminal = resolve(terminal_source{nullptr});
static_assert(constexpr_terminal.id == 1); // terminal's move is not constexpr.

struct distinct : scheduler<distinct> {
    using scheduler<distinct>::query;
    counts* trace;
    constexpr bool operator==(const distinct& rhs) const noexcept { return trace == rhs.trace; }
    auto query(value_query, const ex::env<>&) const noexcept -> terminal {
        ++trace->next;
        return {trace, 2};
    }
};
struct distinct_source {
    counts* trace;
    auto query(error_query, const ex::env<>&) const noexcept -> distinct {
        ++trace->first;
        return {{}, trace};
    }
};
auto counted_environment(counts& trace) -> ex::env<> { ++trace.environment; return {}; }

TEST(ConnectCC1Resolver, TerminalAndDistinctChainAreDirectlyConstructed) {
    counts trace;
    EXPECT_EQ(resolve(terminal_source{&trace}).id, 1);
    EXPECT_EQ(trace.terminal, 1);
    EXPECT_EQ(resolve(terminal_source{&trace}, ex::env<>{}).id, 1);
    EXPECT_EQ(trace.terminal, 2);
    EXPECT_EQ(resolve(distinct_source{&trace}, counted_environment(trace)).id, 2);
    EXPECT_EQ(trace.first, 1);
    EXPECT_EQ(trace.next, 1);
    EXPECT_EQ(trace.environment, 1);
    EXPECT_EQ(trace.moves, 0);
    EXPECT_EQ(trace.copies, 0);
}

struct by_value : scheduler<by_value> {
    using scheduler<by_value>::query;
    counts* trace;
    int id;
    int target;
    by_value(counts* c, int n, int t) noexcept : trace(c), id(n), target(t) {}
    by_value(const by_value& rhs) noexcept : by_value(rhs.trace, rhs.id, rhs.target) { ++trace->copies; }
    by_value(by_value&& rhs) noexcept : by_value(rhs.trace, rhs.id, rhs.target) { ++trace->moves; }
    by_value& operator=(const by_value&) = default;
    by_value& operator=(by_value&& rhs) noexcept {
        ++trace->assignments;
        id = rhs.id;
        target = rhs.target;
        return *this;
    }
    bool operator==(const by_value& rhs) const noexcept { return id == rhs.id; }
    auto query(value_query) const noexcept -> by_value {
        ++trace->next;
        return {trace, target, target};
    }
};
struct by_value_source {
    counts* trace;
    int target;
    auto query(error_query) const noexcept -> by_value {
        ++trace->first;
        return {trace, 1, target};
    }
};

TEST(ConnectCC1Resolver, SameTypeLoopConstructionAndAssignment) {
    for (int target : {1, 2}) {
        counts trace;
        const auto answer = resolve(by_value_source{&trace, target});
        EXPECT_EQ(answer.id, target);
        EXPECT_EQ(trace.first, 1);
        EXPECT_EQ(trace.next, target);
        EXPECT_EQ(trace.assignments, target - 1);
        EXPECT_EQ(trace.copies, 0);
        EXPECT_LE(trace.moves, 1);
    }
}

template<bool MixedCv>
struct by_reference : scheduler<by_reference<MixedCv>> {
    using scheduler<by_reference<MixedCv>>::query;
    counts* trace;
    int id;
    by_reference* next;
    bool operator==(const by_reference& rhs) const noexcept { return id == rhs.id; }
    auto query(value_query) const noexcept -> by_reference& {
        ++trace->next;
        return *next;
    }
};
template<bool MixedCv>
struct reference_source {
    by_reference<MixedCv>* first;
    auto query(error_query) const noexcept
        -> std::conditional_t<MixedCv, const by_reference<MixedCv>&, by_reference<MixedCv>&> {
        ++first->trace->first;
        return *first;
    }
};

TEST(ConnectCC1Resolver, ReferencesAndBothMixedAnswerResiduals) {
    counts trace;
    by_reference<false> equal{{}, &trace, 2, nullptr};
    by_reference<false> last{{}, &trace, 2, &equal};
    by_reference<false> first{{}, &trace, 1, &last};
    static_assert(std::same_as<decltype(resolve(reference_source<false>{&first})), by_reference<false>&>);
    EXPECT_EQ(&resolve(reference_source<false>{&first}), &last);
    EXPECT_EQ(trace.first, 1);
    EXPECT_EQ(trace.next, 2);

    by_reference<true> cv_next{{}, &trace, 3, nullptr};
    by_reference<true> cv_first{{}, &trace, 3, &cv_next};
    static_assert(std::same_as<decltype(resolve(reference_source<true>{&cv_first})), by_reference<true>>);
    EXPECT_EQ(resolve(reference_source<true>{&cv_first}).id, 3);

    struct mixed_category_source {
        by_value* first;
        auto query(error_query) const noexcept -> by_value& { return *first; }
    };
    by_value current{&trace, 4, 4};
    static_assert(std::same_as<decltype(resolve(mixed_category_source{&current})), by_value>);
    EXPECT_EQ(resolve(mixed_category_source{&current}).id, 4);
}

struct volatile_link : scheduler<volatile_link> {
    using scheduler<volatile_link>::query;
    counts* trace;
    bool operator==(const volatile_link& rhs) const noexcept { return trace == rhs.trace; }
    auto query(value_query) const volatile noexcept -> terminal {
        ++trace->next;
        return {trace, 5};
    }
};
template<class R>
struct volatile_source {
    volatile_link* link;
    auto query(error_query) const noexcept -> R { return static_cast<R>(*link); }
};

TEST(ConnectCC1Resolver, VolatileXvalueIsTerminalAndFallbackCopies) {
    counts trace;
    volatile_link link{{}, &trace};
    using xvalue_source = volatile_source<volatile volatile_link&&>;
    using lvalue_source = volatile_source<volatile volatile_link&>;
    static_assert(std::same_as<decltype(resolve(xvalue_source{&link})), volatile volatile_link&&>);
    static_assert(std::same_as<decltype(resolve(lvalue_source{&link})), terminal>);
    auto&& resolved = resolve(xvalue_source{&link});
    EXPECT_EQ(&resolved, &link);
    EXPECT_EQ(resolve(lvalue_source{&link}).id, 5);
    EXPECT_EQ(trace.next, 1);
    EXPECT_EQ(trace.moves, 0);

    terminal original{&trace, 6};
    static_assert(!noexcept(resolve(original, ex::env<>{})));
    static_assert(!noexcept(terminal(original)));
    static_assert(std::same_as<decltype(resolve(original, ex::env<>{})), terminal>);
    EXPECT_EQ(resolve(original, ex::env<>{}).id, 6);
    EXPECT_EQ(trace.copies, 1);
}
} // namespace
