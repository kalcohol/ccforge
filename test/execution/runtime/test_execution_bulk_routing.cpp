#include "../bulk_policy_probe.hpp"
#include "native_policy_config.hpp"

#include <gtest/gtest.h>

#include <array>
#include <concepts>
#include <exception>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

namespace ex = std::execution;
namespace bulk_detail = ex::__forge_bulk;

template<class T>
concept bulk_tag = std::same_as<T, ex::bulk_t> || std::same_as<T, ex::bulk_chunked_t> ||
    std::same_as<T, ex::bulk_unchunked_t>;

template<bulk_tag T>
constexpr int tag_index = std::same_as<T, ex::bulk_t> ? 0 : std::same_as<T, ex::bulk_chunked_t> ? 1 : 2;

using tag_counts = std::array<int, 3>;
constexpr tag_counts none{}, plain{1, 0, 0}, chunked{0, 1, 0}, unchunked{0, 0, 1};

struct route_counts {
    tag_counts value{};
    tag_counts terminal_connect{};
    tag_counts start{};
    bool value_received_lvalue = false;
    bool value_received_const = false;
    bool start_received_lvalue = false;
    int child_starts = 0;
    int item_calls = 0;
    int range_calls = 0;
    int visited = 0;
    const int* datum = nullptr;
    bool received_original = false;
    int values = 0;
    int result = 0;
    int errors = 0;
    int stops = 0;
};

// Domains are selected by type and default-constructed. The recording
// scheduler and its terminal replacement execute synchronously on this thread.
thread_local route_counts record;

struct typed_error { int value; };

using empty_value = ex::completion_signatures<ex::set_value_t()>;
using stoppable_value = ex::completion_signatures<ex::set_value_t(), ex::set_stopped_t()>;

template<bulk_tag Tag, bool Throws = false>
struct callback {
    template<class... Vs>
    void operator()(int index, Vs&... vs) & noexcept(!Throws)
        requires (!std::same_as<Tag, ex::bulk_chunked_t>) {
        visit(index, vs...);
    }

    template<class... Vs>
    void operator()(int first, int last, Vs&... vs) & noexcept(!Throws)
        requires std::same_as<Tag, ex::bulk_chunked_t> {
        ++record.range_calls;
        ASSERT_EQ(first, 0);
        ASSERT_EQ(last, 3);
        for (int i = first; i < last; ++i) visit(i, vs...);
    }

    template<class... Vs>
    static void visit(int index, Vs&... vs) noexcept {
        ++record.item_calls;
        ASSERT_GE(index, 0);
        ASSERT_LT(index, 3);
        record.visited |= 1 << index;
        update(index + 1, vs...);
    }
    static void update(int) noexcept {}
    static void update(int add, int& value) noexcept {
        record.datum = &value;
        value += add;
    }
};

struct terminal_tag {};

template<class Tag, bool StopOnEmpty, class Data, class R>
struct terminal_receiver {
    using receiver_concept = ex::receiver_tag;
    Data data;
    R dest;

    template<class... Vs>
    void set_value(Vs&&... values) && noexcept {
        auto& [policy, shape, fn] = data;
        if constexpr (StopOnEmpty) {
            if (shape == 0) {
                ex::set_stopped(std::move(dest));
                return;
            }
        }
        if constexpr (std::same_as<Tag, ex::bulk_chunked_t>) {
            static_assert(noexcept(fn(0, int(shape), values...)));
            if (shape > 0) fn(0, int(shape), values...);
        } else {
            static_assert(noexcept(fn(0, values...)));
            for (int i = 0; i < shape; ++i) fn(int(i), values...);
        }
        ex::set_value(std::move(dest), static_cast<Vs&&>(values)...);
    }
    template<class E>
    void set_error(E&& error) && noexcept {
        ex::set_error(std::move(dest), static_cast<E&&>(error));
    }
    void set_stopped() && noexcept { ex::set_stopped(std::move(dest)); }
    decltype(auto) get_env() const noexcept { return ex::get_env(dest); }
};

// This is not another bulk sender. Its tag has no transform, and it connects
// the child directly, so a recording transform cannot redispatch itself.
template<class Product, bool StopOnEmpty>
struct terminal_sender {
    using sender_concept = ex::sender_tag;
    using tag = ex::tag_of_t<Product>;
    using child = std::tuple_element_t<2, Product>;
    Product product;

    template<std::size_t I> requires (I == 0)
    terminal_tag get() const noexcept { return {}; }

    auto get_env() const noexcept {
        return ex::env{ex::prop{ex::get_completion_domain<ex::set_value_t>, ex::default_domain{}}};
    }

    template<class, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        using child_signatures = ex::completion_signatures_of_t<child, Env>;
        if constexpr (StopOnEmpty) {
            static_assert(std::same_as<child_signatures, empty_value>);
            return stoppable_value{};
        } else {
            return child_signatures{};
        }
    }

    template<ex::receiver R>
    auto connect(R dest) && {
        ++record.terminal_connect[tag_index<tag>];
        auto&& [algo, data, source] = std::move(product);
        return ex::connect(std::move(source),
            terminal_receiver<tag, StopOnEmpty, std::remove_cvref_t<decltype(data)>, R>{
                std::move(data), std::move(dest)});
    }
};

enum class handling { replace, rvalue_only, empty_env_only, identity, delegate, stop_on_empty };

template<int Mask, handling Mode = handling::replace>
struct value_domain {
    template<class S, class Env>
        requires bulk_tag<ex::tag_of_t<S>> && ((Mask & (1 << tag_index<ex::tag_of_t<S>>)) != 0) &&
            (Mode != handling::rvalue_only || !std::is_lvalue_reference_v<S>) &&
            (Mode != handling::empty_env_only || std::same_as<Env, ex::env<>>)
    decltype(auto) transform_sender(ex::set_value_t, S&& source, const Env& env) const {
        ++record.value[tag_index<ex::tag_of_t<S>>];
        record.value_received_lvalue = std::is_lvalue_reference_v<S>;
        record.value_received_const = std::is_const_v<std::remove_reference_t<S>>;
        if constexpr (Mode == handling::identity) {
            return static_cast<S>(static_cast<S&&>(source));
        } else if constexpr (Mode == handling::delegate) {
            return ex::bulk.transform_sender(ex::set_value, static_cast<S&&>(source), env);
        } else {
            return terminal_sender<std::decay_t<S>, Mode == handling::stop_on_empty>{
                static_cast<S&&>(source)};
        }
    }
};

struct start_domain {
    template<class S, class Env> requires bulk_tag<ex::tag_of_t<S>>
    decltype(auto) transform_sender(ex::start_t, S&& source, const Env&) const {
        ++record.start[tag_index<ex::tag_of_t<S>>];
        record.start_received_lvalue = std::is_lvalue_reference_v<S>;
        return static_cast<S>(static_cast<S&&>(source));
    }
};

template<class Rec, bool Fallible = false>
struct recording_scheduler;

template<class Rec, bool Fallible>
struct scheduled {
    using sender_concept = ex::sender_tag;
    int outcome;

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (Fallible) {
            return ex::completion_signatures<ex::set_value_t(), ex::set_error_t(typed_error),
                ex::set_stopped_t()>{};
        } else {
            return ex::completion_signatures<ex::set_value_t()>{};
        }
    }

    auto get_env() const noexcept -> recording_scheduler<Rec, Fallible>;

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        int outcome;
        R dest;
        void start() & noexcept {
            ++record.child_starts;
            if constexpr (Fallible) {
                if (outcome == 0) {
                    ex::set_error(std::move(dest), typed_error{27});
                    return;
                }
                if (outcome < 0) {
                    ex::set_stopped(std::move(dest));
                    return;
                }
            }
            ex::set_value(std::move(dest));
        }
    };

    template<ex::receiver R>
    auto connect(R dest) const noexcept -> operation<R> { return {outcome, std::move(dest)}; }
};

template<class Rec, bool Fallible>
struct recording_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    int outcome = 1;
    auto operator==(const recording_scheduler&) const noexcept -> bool = default;
    auto schedule() const noexcept -> scheduled<Rec, Fallible> { return {outcome}; }

    // The scheduler is also the schedule sender's attributes. Provide only
    // the value-domain member so the bulk query must fall back from tagless.
    template<class... Envs>
    auto query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept -> Rec {
        return {};
    }
    template<class... Envs>
    auto query(ex::get_completion_scheduler_t<ex::set_value_t>, const Envs&...) const noexcept
        -> recording_scheduler { return *this; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept -> ex::forward_progress_guarantee {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

template<class Rec, bool Fallible>
auto scheduled<Rec, Fallible>::get_env() const noexcept -> recording_scheduler<Rec, Fallible> {
    return {outcome};
}

template<class S, class Env>
concept has_value_route = requires(const S& sender, const Env& env) {
    ex::get_completion_domain<>(ex::get_env(sender), env);
};

template<class Domain, class S, class Env>
concept value_route_is = requires(const S& sender, const Env& env) {
    { ex::get_completion_domain<>(ex::get_env(sender), env) } -> std::same_as<Domain>;
};

template<class S>
void check_scheduler(const S& scheduler) {
    static_assert(ex::scheduler<S>);
    auto attrs = ex::get_env(ex::schedule(scheduler));
    using D = decltype(ex::get_completion_domain<ex::set_value_t>(scheduler));
    static_assert(std::same_as<D, decltype(ex::get_completion_domain<ex::set_value_t>(attrs))>);
    static_assert(std::same_as<D, decltype(ex::get_completion_domain<ex::set_value_t>(attrs, ex::env<>{}))>);
    static_assert(std::same_as<D, decltype(ex::get_completion_domain<ex::set_value_t>(scheduler, ex::env<>{}))>);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(scheduler), scheduler);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(attrs), scheduler);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(scheduler, ex::env<>{}), scheduler);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(attrs, ex::env<>{}), scheduler);
}

using int_value = ex::completion_signatures<ex::set_value_t(int)>;
using fallible_value = ex::completion_signatures<ex::set_value_t(),
    ex::set_error_t(typed_error), ex::set_stopped_t()>;

template<class Env, class CS>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    Env env;
    auto get_env() const noexcept -> Env { return env; }
    void set_value() && noexcept requires (!std::same_as<CS, int_value>) { ++record.values; }
    void set_value(int&& value) && noexcept requires std::same_as<CS, int_value> {
        ++record.values;
        record.result = value;
        record.received_original = &value == record.datum;
    }
    void set_error(typed_error error) && noexcept { record.errors = error.value; }
    void set_error(std::exception_ptr) && noexcept { record.errors = -1; }
    void set_stopped() && noexcept { ++record.stops; }
};

struct expected_route {
    tag_counts value{};
    tag_counts terminal_connect{};
    tag_counts start{};
    bool value_lvalue = false;
    bool value_const = false;
};

struct expected_lowering {
    const bulk_policy_probe::policy_state* policy = nullptr;
    int count = 0;

    void check(int expected) const {
        if (policy) EXPECT_EQ(policy->constructions[0], expected);
    }
};

template<class CS, class S, class Env>
void check_run(S&& sender, Env env, expected_route route, expected_lowering lowering = {}) {
    static_assert(std::same_as<ex::completion_signatures_of_t<S, Env>, CS>);
    lowering.check(0);
    EXPECT_EQ(record.value, none);
    EXPECT_EQ(record.terminal_connect, none);
    EXPECT_EQ(record.start, none);
    auto op = ex::connect(static_cast<S&&>(sender), receiver<Env, CS>{env});
    lowering.check(lowering.count);
    EXPECT_EQ(record.value, route.value);
    EXPECT_EQ(record.terminal_connect, route.terminal_connect);
    EXPECT_EQ(record.start, route.start);
    EXPECT_EQ(record.value_received_lvalue, route.value_lvalue);
    EXPECT_EQ(record.value_received_const, route.value_const);
    EXPECT_FALSE(record.start_received_lvalue);
    EXPECT_EQ(record.child_starts, 0);
    EXPECT_EQ(record.item_calls, 0);
    ex::start(op);
    lowering.check(lowering.count);
    EXPECT_EQ(record.value, route.value);
    EXPECT_EQ(record.terminal_connect, route.terminal_connect);
    EXPECT_EQ(record.start, route.start);
}

void check_items(int expected_ranges) {
    EXPECT_EQ(record.values, 1);
    EXPECT_EQ(record.errors, 0);
    EXPECT_EQ(record.stops, 0);
    EXPECT_EQ(record.item_calls, 3);
    EXPECT_EQ(record.visited, 0b111);
    EXPECT_EQ(record.range_calls, expected_ranges);
}

template<bulk_tag Tag, int Mask, handling Mode = handling::replace, class Env = ex::env<>>
void check_serial_route(Env env, tag_counts value, int lowerings, tag_counts start = none) {
    SCOPED_TRACE(::testing::Message() << "tag: " << tag_index<Tag> << ", mask: " << Mask
        << ", mode: " << static_cast<int>(Mode));
    using Rec = value_domain<Mask, Mode>;
    bulk_policy_probe::policy_state captures;
    auto sender = bulk_detail::__make_bulk<Tag>(ex::schedule(recording_scheduler<Rec>{}),
        bulk_policy_probe::copyable_policy{captures}, 3, callback<Tag>{});
    static_assert(value_route_is<Rec, decltype(sender), Env>);
    record = {};
    captures.constructions = {};
    // Only the lowering copies its decomposed policy from a mutable lvalue.
    // Form the sender before resetting the counts, and connect the named
    // sender to also distinguish the original category from the new prvalue.
    check_run<empty_value>(sender, env,
        {.value = value, .terminal_connect = value, .start = start,
         .value_lvalue = value[tag_index<Tag>] != 0}, {&captures, lowerings});
    EXPECT_EQ(record.child_starts, 1);
    check_items(std::same_as<Tag, ex::bulk_chunked_t> ? 1 : 0);
}

template<bulk_tag Tag>
constexpr tag_counts matching_handler = std::same_as<Tag, ex::bulk_t> ? plain :
    std::same_as<Tag, ex::bulk_chunked_t> ? chunked : unchunked;

template<bulk_tag Tag, class Rec, class CS, class S>
void check_root_sender(S sender, tag_counts handler = matching_handler<Tag>) {
    static_assert(std::same_as<ex::tag_of_t<S>, Tag>);
    static_assert(has_value_route<S, ex::env<>>);
    static_assert(value_route_is<Rec, S, ex::env<>>);
    record = {};
    check_run<CS>(std::move(sender), ex::env<>{}, {.value = handler, .terminal_connect = handler});
    EXPECT_EQ(record.child_starts, 1);
    check_items(std::same_as<Tag, ex::bulk_chunked_t> ? 1 : 0);
    if constexpr (std::same_as<CS, int_value>) {
        EXPECT_EQ(record.result, 16);
        EXPECT_TRUE(record.received_original);
    }
}

struct map_value {
    int operator()() const noexcept { return 10; }
};

template<bulk_tag Tag>
constexpr auto serial_api() noexcept {
    if constexpr (std::same_as<Tag, ex::bulk_t>) return test_bulk::bulk;
    else if constexpr (std::same_as<Tag, ex::bulk_chunked_t>) return test_bulk::bulk_chunked;
    else return test_bulk::bulk_unchunked;
}

template<bulk_tag Tag, class Rec, class CS, class Root, class Closure>
void check_pipe_forms(const Root& root, Closure bound, tag_counts handler) {
    {
        SCOPED_TRACE("lvalue pipe");
        check_root_sender<Tag, Rec, CS>(Root(root) | bound, handler);
    }
    {
        SCOPED_TRACE("const lvalue pipe");
        check_root_sender<Tag, Rec, CS>(Root(root) | std::as_const(bound), handler);
    }
    {
        SCOPED_TRACE("const rvalue pipe");
        check_root_sender<Tag, Rec, CS>(Root(root) | std::move(std::as_const(bound)), handler);
    }
    {
        SCOPED_TRACE("rvalue pipe");
        check_root_sender<Tag, Rec, CS>(Root(root) | std::move(bound), handler);
    }
}

template<class Rec, class CS, class Root>
void check_serial_root(const Root& root) {
    check_root_sender<ex::bulk_t, Rec, CS>(test_bulk::bulk(Root(root), 3, callback<ex::bulk_t>{}));
    check_root_sender<ex::bulk_chunked_t, Rec, CS>(
        test_bulk::bulk_chunked(Root(root), 3, callback<ex::bulk_chunked_t>{}));
    check_root_sender<ex::bulk_unchunked_t, Rec, CS>(
        test_bulk::bulk_unchunked(Root(root), 3, callback<ex::bulk_unchunked_t>{}));
}

using all_handlers = value_domain<7>;
using final_handlers = value_domain<6>;

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
static_assert(std::copy_constructible<ex::parallel_policy> == bool(FORGE_TEST_EXPECT_POLICY_COPYABLE));

using raw_bulk = decltype(ex::bulk(ex::just(1), ex::seq, 3, [](int, int, int&) {}));
using loop_bulk = decltype(ex::bulk(ex::just(1), ex::seq, 3, [](int, int&) {}));
static_assert(std::same_as<ex::completion_signatures_of_t<raw_bulk>,
    ex::completion_signatures<ex::set_value_t(int)>>);
static_assert(!ex::sender_in<raw_bulk, ex::env<>>);
static_assert(std::same_as<ex::completion_signatures_of_t<loop_bulk>,
    ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(std::exception_ptr)>>);
static_assert(std::same_as<ex::completion_signatures_of_t<loop_bulk>,
    ex::completion_signatures_of_t<loop_bulk, ex::env<>>>);

template<bulk_tag Tag, class Rec, class CS, class Root, class Policy>
void check_public_forms(const Root& root, const Policy& policy, tag_counts handler = matching_handler<Tag>) {
    SCOPED_TRACE(::testing::Message() << "public tag: " << tag_index<Tag>);
    Tag algo;
    {
        SCOPED_TRACE("direct call");
        check_root_sender<Tag, Rec, CS>(algo(Root(root), policy, 3, callback<Tag>{}), handler);
    }
    if constexpr (std::copy_constructible<Policy>) {
        check_pipe_forms<Tag, Rec, CS>(root, algo(policy, 3, callback<Tag>{}), handler);
    }
}

template<class CS>
void check_public_pair(const auto& full, const auto& no_plain) {
    check_public_forms<ex::bulk_t, all_handlers, CS>(full, ex::par, plain);
    check_public_forms<ex::bulk_t, final_handlers, CS>(no_plain, ex::par, chunked);
    check_public_forms<ex::bulk_chunked_t, all_handlers, CS>(full, ex::par);
    check_public_forms<ex::bulk_unchunked_t, all_handlers, CS>(full, ex::par);
}
#endif

struct start_scheduler_domain : all_handlers, start_domain {
    using all_handlers::transform_sender;
    using start_domain::transform_sender;
};

struct start_scheduler_only {
    auto query(ex::get_start_scheduler_t) const noexcept -> recording_scheduler<start_scheduler_domain> {
        return {};
    }
};

struct wrong_env {};

template<class Domain, class S, class Env>
void check_factory_sender(S sender, Env env, tag_counts start, expected_lowering lowering = {}) {
    // The inline factory reports the receiver domain through bulk.
    static_assert(value_route_is<Domain, S, Env>);
    static_assert(std::same_as<decltype(ex::get_domain(env)), Domain>);
    record = {};
    if constexpr (std::same_as<Domain, start_scheduler_domain>) {
        check_run<int_value>(std::move(sender), env, {.value = plain, .terminal_connect = plain});
    } else {
        check_run<int_value>(std::move(sender), env, {.start = start}, lowering);
    }
    EXPECT_EQ(record.result, 16);
    EXPECT_TRUE(record.received_original);
    check_items(0);
}

template<class Domain = ex::default_domain, class Env>
void check_factory(Env env, tag_counts start = none) {
    bulk_policy_probe::policy_state captures;
    auto sender = bulk_detail::__make_bulk<ex::bulk_t>(ex::just(10),
        bulk_policy_probe::copyable_policy{captures}, 3, callback<ex::bulk_t>{});
    captures.constructions = {};
    check_factory_sender<Domain>(std::move(sender), env, start, {&captures, 1});
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    check_factory_sender<Domain>(ex::bulk(ex::just(10), ex::par, 3, callback<ex::bulk_t>{}), env, start);
#endif
}

template<handling Mode, class Env>
void check_explicit_bulk_handler(Env env, tag_counts start) {
    using Rec = value_domain<1, Mode>;
    using delegated = ex::completion_signatures<ex::set_value_t(), ex::set_error_t(typed_error),
        ex::set_stopped_t(), ex::set_error_t(std::exception_ptr)>;
    using expected = std::conditional_t<Mode == handling::identity, fallible_value, delegated>;
    for (int outcome = -1; outcome <= (Mode == handling::delegate ? 1 : 0); ++outcome) {
        bulk_policy_probe::policy_state captures;
        auto sender = bulk_detail::__make_bulk<ex::bulk_t>(ex::schedule(recording_scheduler<Rec, true>{outcome}),
            bulk_policy_probe::copyable_policy{captures}, 3, callback<ex::bulk_t, true>{});
        // The untransformed query accounts for the default loop. Only the
        // contextual identity route omits its exception channel.
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender)>, delegated>);
        record = {};
        captures.constructions = {};
        check_run<expected>(std::move(sender), env, {.value = plain, .start = start},
            {&captures, Mode == handling::delegate ? 1 : 0});
        EXPECT_EQ(record.child_starts, 1);
        EXPECT_EQ(record.errors, outcome == 0 ? 27 : 0);
        EXPECT_EQ(record.stops, outcome == -1 ? 1 : 0);
        EXPECT_EQ(record.values, outcome == 1 ? 1 : 0);
        EXPECT_EQ(record.item_calls, outcome == 1 ? 3 : 0);
        EXPECT_EQ(record.visited, outcome == 1 ? 0b111 : 0);
    }
}

template<bulk_tag Tag, class Rec>
void check_replacement_channels() {
    for (int outcome : {0, -1}) {
        auto sender = serial_api<Tag>()(ex::schedule(recording_scheduler<Rec, true>{outcome}),
            3, callback<Tag>{});
        record = {};
        constexpr tag_counts handler = std::same_as<Tag, ex::bulk_t> && std::same_as<Rec, value_domain<2>>
            ? chunked : matching_handler<Tag>;
        check_run<fallible_value>(std::move(sender), ex::env<>{}, {.value = handler, .terminal_connect = handler});
        EXPECT_EQ(record.child_starts, 1);
        EXPECT_EQ(record.errors, outcome == 0 ? 27 : 0);
        EXPECT_EQ(record.stops, outcome == -1 ? 1 : 0);
        EXPECT_EQ(record.values, 0);
        EXPECT_EQ(record.item_calls, 0);
        EXPECT_EQ(record.range_calls, 0);
    }
}

} // namespace

TEST(ExecutionBulkRouting, ValuePassSelectsTheMatchingHandlerOrTheDefault) {
    check_serial_route<ex::bulk_t, 1>(ex::env<>{}, plain, 0);              // R1
    check_serial_route<ex::bulk_t, 2>(ex::env<>{}, chunked, 1);            // R2
    check_serial_route<ex::bulk_t, 0>(ex::env<>{}, none, 1);               // R3
    check_serial_route<ex::bulk_t, 4>(ex::env<>{}, none, 1);               // R4
    check_serial_route<ex::bulk_chunked_t, 7>(ex::env<>{}, chunked, 0);    // R5
    check_serial_route<ex::bulk_chunked_t, 5>(ex::env<>{}, none, 0);       // R6
    check_serial_route<ex::bulk_unchunked_t, 7>(ex::env<>{}, unchunked, 0); // R7
    check_serial_route<ex::bulk_unchunked_t, 3>(ex::env<>{}, none, 0);      // R8
}

TEST(ExecutionBulkRouting, NonviableHandlerFallsBackForCategoryOrEnvironment) {
    check_serial_route<ex::bulk_t, 1, handling::rvalue_only>(ex::env<>{}, none, 1);
    check_serial_route<ex::bulk_t, 1, handling::empty_env_only>(wrong_env{}, none, 1);

    // Positive controls for the very same two constrained handlers.
    auto rvalue = test_bulk::bulk(ex::schedule(recording_scheduler<value_domain<1, handling::rvalue_only>>{}),
        3, callback<ex::bulk_t>{});
    record = {};
    check_run<empty_value>(std::move(rvalue), ex::env<>{}, {.value = plain, .terminal_connect = plain});
    check_items(0);
    check_serial_route<ex::bulk_t, 1, handling::empty_env_only>(ex::env<>{}, plain, 0);
}

TEST(ExecutionBulkRouting, StartPassSeesTheLoweredChunkedTag) {
    check_serial_route<ex::bulk_t, 0>(ex::env{ex::prop{ex::get_domain, start_domain{}}},
        none, 1, chunked);
}

TEST(ExecutionBulkRouting, IdentityAndDelegationLeaveDifferentTagsForStart) {
    auto start_env = ex::env{ex::prop{ex::get_domain, start_domain{}}};
    check_explicit_bulk_handler<handling::identity>(ex::env<>{}, none);
    check_explicit_bulk_handler<handling::identity>(start_env, plain);
    check_explicit_bulk_handler<handling::delegate>(ex::env<>{}, none);
    check_explicit_bulk_handler<handling::delegate>(start_env, chunked);
}

TEST(ExecutionBulkRouting, TerminalReplacementRunsTheChildAndForwardsNonValueChannels) {
    check_replacement_channels<ex::bulk_t, value_domain<1>>();
    check_replacement_channels<ex::bulk_t, value_domain<2>>();
    check_replacement_channels<ex::bulk_chunked_t, value_domain<2>>();
    check_replacement_channels<ex::bulk_unchunked_t, value_domain<4>>();
}

TEST(ExecutionBulkRouting, ContextualSignaturesIncludeTheTerminalReplacementStoppedChannel) {
    using Rec = value_domain<1, handling::stop_on_empty>;
    for (int shape : {0, 3}) {
        SCOPED_TRACE(::testing::Message() << "shape: " << shape);
        auto sender = test_bulk::bulk(ex::schedule(recording_scheduler<Rec>{}), shape, callback<ex::bulk_t>{});
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender)>, empty_value>);
        record = {};
        check_run<stoppable_value>(std::move(sender), ex::env<>{}, {.value = plain, .terminal_connect = plain});
        EXPECT_EQ(record.child_starts, 1);
        if (shape == 0) {
            EXPECT_EQ(record.stops, 1);
            EXPECT_EQ(record.values, 0);
            EXPECT_EQ(record.errors, 0);
            EXPECT_EQ(record.item_calls, 0);
        } else {
            check_items(0);
        }
    }

    // Without the replacement, the same empty shape completes successfully.
    auto serial = test_bulk::bulk(ex::schedule(recording_scheduler<value_domain<0>>{}), 0, callback<ex::bulk_t>{});
    record = {};
    check_run<empty_value>(std::move(serial), ex::env<>{}, {});
    EXPECT_EQ(record.child_starts, 1);
    EXPECT_EQ(record.values, 1);
    EXPECT_EQ(record.stops, 0);
    EXPECT_EQ(record.item_calls, 0);
}

TEST(ExecutionBulkRouting, RecordingRootAttributesAreAvailableWithoutRepair) {
    const recording_scheduler<all_handlers> scheduler;
    check_scheduler(scheduler);
    check_serial_root<all_handlers, empty_value>(ex::schedule(scheduler));
    check_serial_root<all_handlers, int_value>(ex::then(ex::schedule(scheduler), map_value{}));
    check_serial_root<all_handlers, int_value>(ex::continues_on(ex::just(10), scheduler));
}

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
TEST(ExecutionBulkRouting, PublicDirectAndSupportedPipeFormsUseTheRecordingDomain) {
    const recording_scheduler<all_handlers> full;
    const recording_scheduler<final_handlers> no_plain;
    {
        SCOPED_TRACE("D-a: schedule");
        check_public_pair<empty_value>(ex::schedule(full), ex::schedule(no_plain));
    }
    {
        SCOPED_TRACE("D-b: then");
        check_public_pair<int_value>(ex::then(ex::schedule(full), map_value{}),
            ex::then(ex::schedule(no_plain), map_value{}));
    }
    {
        SCOPED_TRACE("D-c: continues_on");
        check_public_pair<int_value>(ex::continues_on(ex::just(10), full),
            ex::continues_on(ex::just(10), no_plain));
    }
}
#endif

TEST(ExecutionBulkRouting, FactoryRootAndStartSchedulerOnlyUseTheDefault) {
    check_factory(ex::env<>{});
    const start_scheduler_only env;
    EXPECT_EQ(ex::get_start_scheduler(env), recording_scheduler<start_scheduler_domain>{});
    check_factory(env);
    check_factory<start_domain>(ex::env{ex::prop{ex::get_domain, start_domain{}}}, chunked);
    check_factory<start_scheduler_domain>(ex::env{ex::prop{ex::get_domain, start_scheduler_domain{}}});
}
