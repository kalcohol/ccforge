#include "test_bulk.hpp"

#include <gtest/gtest.h>

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

namespace {

namespace ex = std::execution;

struct forwarding_datum {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};

struct hidden_datum {
    constexpr bool query(std::forwarding_query_t) const noexcept { return false; }
};

template<class Env>
concept has_forwarding = requires(const Env& env) {
    { env.query(forwarding_datum{}) } -> std::same_as<const int&>;
};

template<class Env>
concept has_hidden = requires(const Env& env) {
    env.query(hidden_datum{});
};

struct receiver_env;
struct observations {
    receiver_env* live = nullptr;
    const int* borrowed_datum = nullptr;
    void (*complete)(void*) noexcept = nullptr;
    void* pending = nullptr;
    int copies = 0;
    int rvalue_connections = 0;
    int const_connections = 0;
    int starts = 0;
    int item_calls = 0;
    int channel = 0;
    int first = 4;
    long second = 6;
};

struct receiver_env {
    observations* seen;
    receiver_env* previous;
    int datum = 37;

    explicit receiver_env(observations* state) noexcept : seen(state), previous(state->live) {
        seen->live = this;
    }
    receiver_env(const receiver_env&) = delete;
    receiver_env(receiver_env&&) = delete;
    ~receiver_env() {
        // The CPO's temporary may be destroyed before the retained object.
        auto** link = &seen->live;
        while (*link != this) link = &(*link)->previous;
        *link = previous;
    }

    const int& query(forwarding_datum) const& noexcept { return datum; }
    int query(hidden_datum) const& noexcept { return -1; }
};

static_assert(has_forwarding<receiver_env>);
static_assert(has_hidden<receiver_env>);
static_assert(std::forwarding_query(forwarding_datum{}));
static_assert(!std::forwarding_query(hidden_datum{}));

struct receiver {
    using receiver_concept = ex::receiver_tag;
    observations* seen;

    auto get_env() const noexcept -> receiver_env { return receiver_env{seen}; }
    void set_value(int& value) && noexcept {
        EXPECT_EQ(&value, &seen->first);
        EXPECT_EQ(value, 5);
        seen->channel = 1;
    }
    void set_value(long& value) && noexcept {
        EXPECT_EQ(&value, &seen->second);
        EXPECT_EQ(value, 7);
        seen->channel = 2;
    }
};

struct wrong_environment {};
struct wrong_category {};

struct child {
    using sender_concept = ex::sender_tag;
    observations* seen;

    explicit child(observations& s) noexcept : seen(&s) {}
    child(const child& other) noexcept : seen(other.seen) { ++seen->copies; }
    child(child&&) noexcept = default;

    template<class Self>
    static constexpr bool as_rvalue =
        !std::is_lvalue_reference_v<Self> && !std::is_const_v<std::remove_reference_t<Self>>;

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (!has_forwarding<Env> || has_hidden<Env>) {
            return ex::completion_signatures<ex::set_value_t(wrong_environment)>{};
        } else if constexpr (as_rvalue<Self>) {
            return ex::completion_signatures<ex::set_value_t(int&)>{};
        } else if constexpr (std::same_as<Self, const child&>) {
            return ex::completion_signatures<ex::set_value_t(long&)>{};
        } else {
            return ex::completion_signatures<ex::set_value_t(wrong_category)>{};
        }
    }

    template<bool Rvalue, class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        observations* seen;
        R dest;
        ex::env_of_t<R> view;

        static void finish(void* pointer) noexcept {
            auto& op = *static_cast<operation*>(pointer);
            // Do not query a potentially dead view if the lifetime control
            // fails. The operation's live environment must own this datum.
            ASSERT_NE(op.seen->live, nullptr);
            ASSERT_EQ(std::addressof(op.seen->live->datum), op.seen->borrowed_datum);
            const auto& datum = op.view.query(forwarding_datum{});
            EXPECT_EQ(std::addressof(datum), op.seen->borrowed_datum);
            EXPECT_EQ(datum, 37);
            if constexpr (Rvalue) {
                ex::set_value(std::move(op.dest), op.seen->first);
            } else {
                ex::set_value(std::move(op.dest), op.seen->second);
            }
        }

        void start() & noexcept {
            ++seen->starts;
            seen->pending = this;
            seen->complete = &finish;
        }
    };

    template<bool Rvalue, class R>
    auto connect_child(R dest) const noexcept {
        auto view = ex::get_env(dest);
        static_assert(has_forwarding<decltype(view)>);
        static_assert(!has_hidden<decltype(view)>);
        const auto& datum = view.query(forwarding_datum{});
        EXPECT_EQ(datum, 37);
        seen->borrowed_datum = std::addressof(datum);
        return operation<Rvalue, R>{seen, std::move(dest), view};
    }

    template<ex::receiver R>
    auto connect(R dest) && noexcept {
        ++seen->rvalue_connections;
        return connect_child<true>(std::move(dest));
    }

    template<ex::receiver R>
    auto connect(R dest) const& noexcept {
        ++seen->const_connections;
        return connect_child<false>(std::move(dest));
    }

    template<ex::receiver R> void connect(R) & = delete;
    template<ex::receiver R> void connect(R) const&& = delete;
};

static_assert(std::same_as<ex::completion_signatures_of_t<child, receiver_env>,
    ex::completion_signatures<ex::set_value_t(wrong_environment)>>);

template<bool Chunked>
struct callback {
    observations* seen;
    template<class T> requires (!Chunked)
    void operator()(int, T& value) const noexcept {
        ++seen->item_calls;
        ++value;
    }
    template<class T> requires Chunked
    void operator()(int first, int last, T& value) const noexcept {
        EXPECT_EQ(first, 0);
        EXPECT_EQ(last, 1);
        ++seen->item_calls;
        ++value;
    }
};

enum class category { lvalue, const_lvalue, rvalue, const_rvalue };

template<category Cat, class S>
decltype(auto) as_category(S& sender) {
    if constexpr (Cat == category::lvalue) return (sender);
    else if constexpr (Cat == category::const_lvalue) return std::as_const(sender);
    else if constexpr (Cat == category::rvalue) return std::move(sender);
    else return std::move(std::as_const(sender));
}

template<category Cat, bool Lowered, bool Chunked, class Algo>
void check_context(Algo algo) {
    SCOPED_TRACE(::testing::Message() << "category: " << static_cast<int>(Cat)
        << ", plain: " << Lowered << ", chunked: " << Chunked);
    observations seen;
    auto sender = algo(child{seen}, 1, callback<Chunked>{&seen});
    using S = decltype(as_category<Cat>(sender));
    constexpr bool rvalue_child = Lowered || Cat == category::rvalue;
    using signature = std::conditional_t<rvalue_child, ex::set_value_t(int&), ex::set_value_t(long&)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<S, receiver_env>,
        ex::completion_signatures<signature>>);
    seen.copies = 0;
    {
        auto op = ex::connect(as_category<Cat>(sender), receiver{&seen});
        // Plain bulk lowers to a mutable sender. Final tags keep const through
        // both default-domain passes, which borrow lvalues and copy const rvalues.
        constexpr int copies = Lowered ? (Cat != category::rvalue ? 1 : 0)
                                       : (Cat == category::const_rvalue ? 2 : 0);
        EXPECT_EQ(seen.copies, copies);
        EXPECT_EQ(seen.rvalue_connections, rvalue_child ? 1 : 0);
        EXPECT_EQ(seen.const_connections, rvalue_child ? 0 : 1);
        ASSERT_NE(seen.live, nullptr);
        EXPECT_EQ(seen.live->previous, nullptr);
        EXPECT_EQ(seen.borrowed_datum, std::addressof(seen.live->datum));
        ex::start(op);
        ASSERT_NE(seen.complete, nullptr);
        EXPECT_EQ(seen.starts, 1);
        EXPECT_EQ(seen.channel, 0);
        EXPECT_EQ(seen.item_calls, 0);
        seen.complete(seen.pending);
        EXPECT_EQ(seen.channel, rvalue_child ? 1 : 2);
        EXPECT_EQ(seen.item_calls, 1);
    }
    EXPECT_EQ(seen.live, nullptr);
}

template<bool Lowered, bool Chunked, class Algo>
void check_categories(Algo algo) {
    check_context<category::lvalue, Lowered, Chunked>(algo);
    check_context<category::const_lvalue, Lowered, Chunked>(algo);
    check_context<category::rvalue, Lowered, Chunked>(algo);
    check_context<category::const_rvalue, Lowered, Chunked>(algo);
}

} // namespace

TEST(ExecutionBulkEnvironment, PlainBulkLowersBeforeConnectingToTheForwardedEnvironment) {
    check_categories<true, false>(test_bulk::bulk);
}

TEST(ExecutionBulkEnvironment, FinalTagsPreserveChildCategoryAndRetainTheView) {
    check_categories<false, true>(test_bulk::bulk_chunked);
    check_categories<false, false>(test_bulk::bulk_unchunked);
}
