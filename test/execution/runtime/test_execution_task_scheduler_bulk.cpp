#include <execution>

#include <gtest/gtest.h>

#include "adversarial_schedulers.hpp"
#include "native_policy_config.hpp"
#include "terminal_only_token.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <exception>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace std::execution::__forge_task_scheduler {

struct __bulk_test_access {
    static task_scheduler __erase(std::shared_ptr<__backend> backend) noexcept {
        task_scheduler scheduler{inline_scheduler{}};
        scheduler.__backend_ = std::move(backend);
        return scheduler;
    }
};

} // namespace std::execution::__forge_task_scheduler

namespace {

namespace ex = std::execution;

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
struct receiver {
    using receiver_concept = ex::receiver_tag;
    unsigned* values;
    void set_value() && noexcept { ++*values; }
    void set_error(std::exception_ptr&&) && noexcept { ADD_FAILURE() << "unexpected error"; }
    void set_stopped() && noexcept { ADD_FAILURE() << "unexpected stop"; }
};

TEST(ExecutionTaskScheduler, E06_NativeParUsesDefaultSerialBulk) {
    for (int shape : {0, 3}) {
        SCOPED_TRACE(shape);
        ex::task_scheduler scheduler{ex::inline_scheduler{}};
        unsigned values = 0;
        unsigned calls = 0;
        std::array<unsigned, 3> visits{};
        std::array<int, 3> order{};
        const auto caller = std::this_thread::get_id();
        auto sender = ex::bulk(ex::schedule(scheduler), ex::par, shape, [&](int index) noexcept {
            EXPECT_EQ(std::this_thread::get_id(), caller);
            if (std::this_thread::get_id() != caller) return;
            EXPECT_GE(index, 0);
            EXPECT_LT(index, shape);
            if (index >= 0 && index < static_cast<int>(visits.size())) ++visits[index];
            if (calls < order.size()) order[calls] = index;
            ++calls;
        });
        auto op = ex::connect(std::move(sender), receiver{&values});
        ex::start(op);
        EXPECT_EQ(values, 1u);
        EXPECT_EQ(calls, static_cast<unsigned>(shape));
        EXPECT_EQ(visits, (shape == 0 ? std::array{0u, 0u, 0u} : std::array{1u, 1u, 1u}));
        if (shape) EXPECT_EQ(order, (std::array{0, 1, 2}));
    }
}

#endif

namespace spi = ex::parallel_scheduler_replacement;
namespace ts = ex::__forge_task_scheduler;
using interval = std::pair<std::size_t, std::size_t>;
enum class channel { none, value, error, stopped };

struct request_formation_error { int id; };
struct sender_copy_error { int id; };
struct child_connect_error { int id; };
struct datum_capture_error { int id; };
struct stop_cell_error { int id; };
struct callable_error { std::size_t id; };
struct backend_error { int id; };
struct child_error { int id; };

template<class Error, class Id>
void expect_error(const std::exception_ptr& ptr, Id id) {
    ASSERT_TRUE(ptr);
    try {
        std::rethrow_exception(ptr);
    } catch (const Error& error) {
        EXPECT_EQ(error.id, id);
    } catch (...) {
        ADD_FAILURE() << "unexpected exception type";
    }
}

struct allocation_log {
    unsigned attempts = 0;
    unsigned allocations = 0;
    unsigned releases = 0;
    std::exception_ptr failure;
};

template<class T>
struct retained_allocator {
    using value_type = T;
    allocation_log* log;

    template<class U>
    retained_allocator(const retained_allocator<U>& other) noexcept : log(other.log) {}
    explicit retained_allocator(allocation_log& observed) noexcept : log(&observed) {}

    T* allocate(std::size_t n) {
        ++log->attempts;
        if (log->failure) std::rethrow_exception(log->failure);
        auto* ptr = std::allocator<T>{}.allocate(n);
        ++log->allocations;
        return ptr;
    }

    void deallocate(T* ptr, std::size_t n) noexcept {
        ++log->releases;
        std::allocator<T>{}.deallocate(ptr, n);
    }

    template<class U>
    bool operator==(const retained_allocator<U>& other) const noexcept { return log == other.log; }
};

struct record {
    std::mutex mutex;
    std::array<interval, 40> items{};
    std::array<std::thread::id, 40> agents{};
    std::size_t entered = 0;
    std::size_t exited = 0;
    std::size_t exited_at_terminal = 0;
    unsigned terminals = 0;
    channel result = channel::none;
    std::thread::id terminal_agent;
    std::exception_ptr error;
    std::optional<std::inplace_stop_token> token;
    unsigned stop_queries = 0;
    unsigned live_at_terminal = 0;
    unsigned destroyed_at_terminal = 0;
    unsigned destroyed = 0;
    const allocation_log* storage = nullptr;
    void* released_owner = nullptr;
    void (*release_owner)(void*) noexcept = nullptr;
};

struct recorder final : spi::bulk_item_receiver_proxy {
    record* observed;
    explicit recorder(record& out) noexcept : observed(&out) {}

    void execute(std::size_t begin, std::size_t end) noexcept override {
        auto& out = *observed;
        std::lock_guard guard(out.mutex);
        EXPECT_EQ(out.terminals, 0u);
        const auto i = out.entered++;
        if (i < out.items.size()) {
            out.items[i] = {begin, end};
            out.agents[i] = std::this_thread::get_id();
        }
        ++out.exited;
    }

    bool __query_env(std::inplace_stop_token& token) const noexcept override {
        ++observed->stop_queries;
        if (!observed->token) return false;
        token = *observed->token;
        return true;
    }

    void finish(channel kind, std::exception_ptr error = {}) noexcept {
        auto& out = *observed;
        {
            std::lock_guard guard(out.mutex);
            ++out.terminals;
            out.result = kind;
            out.error = std::move(error);
            out.terminal_agent = std::this_thread::get_id();
            out.exited_at_terminal = out.exited;
            out.destroyed_at_terminal = out.destroyed;
            if (out.storage) out.live_at_terminal = out.storage->allocations - out.storage->releases;
        }
        if (out.release_owner) out.release_owner(out.released_owner);
    }

    void set_value() noexcept override { finish(channel::value); }
    void set_error(std::exception_ptr error) noexcept override { finish(channel::error, std::move(error)); }
    void set_stopped() noexcept override { finish(channel::stopped); }
};

void submit(spi::parallel_scheduler_backend& backend, bool chunked, std::size_t n,
            recorder& proxy, std::span<std::byte> storage) noexcept {
    if (chunked) backend.schedule_bulk_chunked(n, proxy, storage);
    else backend.schedule_bulk_unchunked(n, proxy, storage);
}

void check_completion(const record& out, channel kind, std::size_t count) {
    EXPECT_EQ(out.terminals, 1u);
    EXPECT_EQ(out.result, kind);
    EXPECT_EQ(out.entered, count);
    EXPECT_EQ(out.exited_at_terminal, count);
    EXPECT_EQ(out.live_at_terminal, 0u);
}

void check_intervals(const record& out, std::span<const interval> expected) {
    ASSERT_EQ(out.entered, expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) EXPECT_EQ(out.items[i], expected[i]);
}

struct release_submission {
    struct operation {
        alignas(64) std::byte span[1024]{};
        recorder proxy;
        explicit operation(record& out) noexcept : proxy(out) {}
    };

    std::unique_ptr<operation> op;
    std::shared_ptr<spi::parallel_scheduler_backend> backend;

    static void release(void* owner) noexcept {
        auto& self = *static_cast<release_submission*>(owner);
        self.op.reset();
        self.backend.reset();
    }
};

template<std::size_t Grain>
struct fixed_grain : ts::__bulk_config {
    static std::size_t __chunk_size(std::size_t shape) noexcept { return std::min(Grain, shape); }
};

TEST(ExecutionTaskSchedulerBulk, RealSlotsInlineAndBoundedSizeMax) {
    using alloc = retained_allocator<std::byte>;
    allocation_log allocations;
    ts::__backend_for<ex::inline_scheduler, alloc, fixed_grain<2>> backend{ex::inline_scheduler{},
                                                                         alloc{allocations}};
    for (bool chunked : {false, true}) {
        for (std::size_t n : {0u, 1u, 5u}) {
            SCOPED_TRACE(n);
            record out;
            recorder proxy{out};
            std::byte short_span[1]{};
            submit(backend, chunked, n, proxy, short_span);
            const auto grain = chunked ? 2u : 1u;
            const auto count = n / grain + (n % grain != 0);
            check_completion(out, channel::value, count);
            EXPECT_EQ(out.terminal_agent, std::this_thread::get_id());
            for (std::size_t i = 0; i < count; ++i) {
                EXPECT_EQ(out.items[i], interval(i * grain, std::min((i + 1) * grain, n)));
                EXPECT_EQ(out.agents[i], out.terminal_agent);
            }
        }
    }
    constexpr auto max = std::numeric_limits<std::size_t>::max();
    constexpr auto half = max / 2 + 1;
    ts::__backend_for<ex::inline_scheduler, alloc, fixed_grain<max>> one{ex::inline_scheduler{}, alloc{allocations}};
    ts::__backend_for<ex::inline_scheduler, alloc, fixed_grain<half>> two{ex::inline_scheduler{}, alloc{allocations}};
    for (auto [backend_ptr, shape, counts] : {std::tuple<spi::parallel_scheduler_backend*, std::size_t, std::size_t>{&one, 5, 1},
                                             {&one, max, 1}, {&two, max, 2}}) {
        record out;
        recorder proxy{out};
        // Large shape, bounded item count. execute only records endpoints.
        submit(*backend_ptr, true, shape, proxy, {});
        check_completion(out, channel::value, counts);
        if (counts == 1) check_intervals(out, std::array{interval{0, shape}});
        else check_intervals(out, std::array{interval{0, half}, interval{half, max}});
    }
#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    EXPECT_EQ(allocations.attempts, 0u);
#endif
}

TEST(ExecutionTaskSchedulerBulk, DefaultGrainCoversShapeExactly) {
    ts::__backend_for<ex::inline_scheduler, std::allocator<void>> backend{ex::inline_scheduler{}, {}};
    constexpr std::size_t shape = 33;
    record out;
    recorder proxy{out};
    submit(backend, true, shape, proxy, {});
    ASSERT_GT(out.entered, 0u);
    ASSERT_LE(out.entered, shape);
    const auto grain = out.items.front().second;
    ASSERT_GT(grain, 0u);
    ASSERT_LE(grain, shape);
    check_completion(out, channel::value, shape / grain + (shape % grain != 0));
    for (std::size_t i = 0; i < out.entered; ++i) {
        EXPECT_EQ(out.items[i], interval(i * grain, std::min((i + 1) * grain, shape)));
    }
}

struct queued_submit {
    using receiver_concept = ex::receiver_tag;
    spi::parallel_scheduler_backend* backend;
    recorder* proxy;
    std::size_t n;
    bool chunked;
    std::thread::id* worker;
    std::span<std::byte> span{};

    void set_value() && noexcept {
        *worker = std::this_thread::get_id();
        submit(*backend, chunked, n, *proxy, span);
    }

    void set_stopped() && noexcept { ADD_FAILURE() << "queue entry stopped"; }
};

TEST(ExecutionTaskSchedulerBulk, QueuedResourceAndOffResourceLimit) {
    using test_execution::adversarial_schedules;
    using test_execution::schedule_kind;
    for (bool chunked : {false, true}) {
        for (std::size_t n : {0u, 5u}) {
            adversarial_schedules queue({schedule_kind::other_thread});
            auto sched = queue.get_scheduler();
            ts::__backend_for<decltype(sched), std::allocator<void>, fixed_grain<2>> backend{sched, {}};
            record on, off;
            recorder on_proxy{on}, off_proxy{off};
            auto worker = std::thread::id{};
            auto enqueue = ex::connect(ex::schedule(sched), queued_submit{&backend, &on_proxy, n, chunked, &worker});
            ex::start(enqueue);
            queue.settle();
            const auto caller = std::this_thread::get_id();
            ASSERT_NE(worker, caller);
            const auto count = n == 0 ? 0u : chunked ? 3u : 5u;
            check_completion(on, channel::value, count);
            EXPECT_EQ(on.terminal_agent, worker);
            for (std::size_t i = 0; i < count; ++i) EXPECT_EQ(on.agents[i], worker);

            submit(backend, chunked, n, off_proxy, {});
            queue.settle();
            check_completion(off, channel::value, count);
            EXPECT_EQ(off.terminal_agent, caller);
            for (std::size_t i = 0; i < count; ++i) EXPECT_EQ(off.agents[i], caller);
            EXPECT_EQ(queue.steps(), 1u);
        }
    }
}

struct indirect_state {
    test_execution::adversarial_schedules resource;
    unsigned scheduled = 0;
    unsigned bulk = 0;
    unsigned lowered = 0;
    std::size_t count = 0;
    unsigned inner_value = 0;
    unsigned starts = 0;
    unsigned connections = 0;
    std::span<std::byte> supplied;
    bool started_in_span = false;
    std::inplace_stop_token seen;
    bool delay = false;
    bool partial = false;
    channel completion = channel::value;
    std::exception_ptr failure;
    std::exception_ptr backend_error;
    void* pending = nullptr;
    void (*run_pending)(void*) noexcept = nullptr;
    record* out = nullptr;
    // Separate slot count, execute intervals and user calls in E2.2.
    using slot_record = std::pair<bool, std::size_t>;
    std::vector<slot_record> task_slots;
    std::vector<interval> task_intervals;
    bool observe_frontend = false;
    bool concurrent = false;
    unsigned expected_schedules = 0;

    explicit indirect_state(test_execution::schedule_kind kind = test_execution::schedule_kind::inline_immediate)
        : resource({kind}) {}
};

template<bool PlainBulk>
struct recording_domain;

template<bool PlainBulk>
struct recording_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    indirect_state* state;

    struct schedule_sender;
    auto schedule() const noexcept -> schedule_sender;

    constexpr auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
        -> recording_domain<PlainBulk> { return {}; }

    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }

    bool operator==(const recording_scheduler&) const noexcept = default;
};

template<bool PlainBulk>
struct recording_scheduler<PlainBulk>::schedule_sender {
    using sender_concept = ex::sender_tag;
    using queue_sender = decltype(ex::schedule(
        std::declval<test_execution::adversarial_schedules::scheduler>()));
    recording_scheduler scheduler;
    queue_sender child;

    auto get_env() const noexcept -> recording_scheduler { return scheduler; }

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures_of_t<queue_sender, Env> { return {}; }

    template<ex::receiver R>
    auto connect(R receiver) const noexcept(noexcept(ex::connect(child, std::move(receiver))))
        -> ex::connect_result_t<const queue_sender&, R> {
        return ex::connect(child, std::move(receiver));
    }
};

template<bool PlainBulk>
auto recording_scheduler<PlainBulk>::schedule() const noexcept -> schedule_sender {
    ++state->scheduled;
    return {*this, ex::schedule(state->resource.get_scheduler())};
}

template<class Env>
concept asks_start_scheduler = requires(const Env& env) { ex::get_scheduler(env); };

template<class Env>
concept asks_allocator = requires(const Env& env) { std::get_allocator(env); };

struct child_receiver {
    using receiver_concept = ex::receiver_tag;
    indirect_state* state;
    void set_value() && noexcept { ++state->inner_value; }
};

template<class Child, class Fn>
struct recording_sender {
    using sender_concept = ex::sender_tag;
    indirect_state* state;
    Child child;
    Fn fn;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(), ex::set_error_t(std::exception_ptr),
                                         ex::set_stopped_t()>{};
    }

    template<class R>
    struct alignas(64) operation {
        using operation_state_concept = ex::operation_state_tag;
        indirect_state* state;
        R receiver;
        Child child;
        Fn fn;

        ~operation() { ++state->out->destroyed; }

        void start() & noexcept {
            ++state->starts;
            if (!state->supplied.empty()) {
                const auto less = std::less<const void*>{};
                const auto* begin = state->supplied.data();
                state->started_in_span = !less(this, begin) && less(this, begin + state->supplied.size());
            }
            state->seen = std::get_stop_token(ex::get_env(receiver));
            if (!state->delay) {
                run(this);
            } else {
                state->pending = this;
                state->run_pending = &run;
            }
        }

        static void run(void* pending) noexcept {
            auto& op = *static_cast<operation*>(pending);
            auto& state = *op.state;
            auto child_op = ex::connect(op.child, child_receiver{&state});
            const auto before = state.inner_value;
            ex::start(child_op);
            EXPECT_EQ(state.inner_value, before + 1);
            EXPECT_EQ(state.scheduled, state.expected_schedules);
            const auto count = state.partial ? std::min(state.count, std::size_t{1}) : state.count;
            if (state.concurrent && count == 2) {
                std::thread first([&op] { op.fn(0); });
                std::thread second([&op] { op.fn(1); });
                first.join();
                second.join();
            } else {
                for (std::size_t i = 0; i < count; ++i) op.fn(i);
            }
            if (state.completion == channel::value) {
                ex::set_value(std::move(op.receiver));
            } else if (state.completion == channel::stopped) {
                ex::set_stopped(std::move(op.receiver));
            } else {
                ex::set_error(std::move(op.receiver), state.backend_error);
            }
        }
    };

    template<class R>
    auto connect(R receiver) && -> operation<R> {
        static_assert(std::same_as<decltype(std::get_stop_token(ex::get_env(receiver))), std::inplace_stop_token>);
        auto env = ex::get_env(receiver);
        static_assert(std::same_as<decltype(ex::get_domain(env)), ex::default_domain>);
        static_assert(!asks_start_scheduler<decltype(env)>);
        static_assert(!asks_allocator<decltype(env)>);
        ++state->connections;
        if (state->failure) std::rethrow_exception(state->failure);
        return {state, std::move(receiver), std::move(child), std::move(fn)};
    }
};

template<class T, class... Context>
concept asks_value_scheduler = requires(const T& a, Context&&... context) {
    ex::get_completion_scheduler<ex::set_value_t>(a, std::forward<Context>(context)...);
};

template<bool PlainBulk, class S>
concept records_tag = requires { typename ex::tag_of_t<S>; } &&
    (std::same_as<ex::tag_of_t<S>, ex::bulk_chunked_t> ||
     (PlainBulk && std::same_as<ex::tag_of_t<S>, ex::bulk_t>));

template<class Fn>
struct is_default_lowering : std::false_type {};
template<class Shape, class Fn>
struct is_default_lowering<ex::__forge_bulk::__bulk_index_loop<Shape, Fn>> : std::true_type {};

struct execute_recorder : spi::bulk_item_receiver_proxy {
    spi::bulk_item_receiver_proxy& target;
    std::vector<interval>& intervals;

    execute_recorder(spi::bulk_item_receiver_proxy& proxy, std::vector<interval>& observed) noexcept
        : target(proxy), intervals(observed) {}

    bool __query_env(std::inplace_stop_token& token) const noexcept override {
        const auto value = target.try_query<std::inplace_stop_token>(std::get_stop_token);
        if (!value) return false;
        token = *value;
        return true;
    }
    void execute(std::size_t begin, std::size_t end) noexcept override {
        intervals.emplace_back(begin, end);
        target.execute(begin, end);
    }
    void set_value() noexcept override { target.set_value(); }
    void set_error(std::exception_ptr error) noexcept override { target.set_error(std::move(error)); }
    void set_stopped() noexcept override { target.set_stopped(); }
};

template<bool Lowered, class Fn>
struct replay_item {
    Fn fn;
    indirect_state* script;

    void operator()(std::size_t i) {
        if constexpr (Lowered) {
            auto replay = fn;
            execute(replay, replay.func, i);
        } else {
            auto replay = fn;
            execute(replay, replay, i);
        }
    }

    template<class Item>
    void execute(Fn& replay, Item& item, std::size_t i) {
        if constexpr (std::same_as<Item, ts::__chunk_item> || std::same_as<Item, ts::__unchunk_item>) {
            // Give each replay its own item so concurrent calls never rewrite
            // a shared target. The matrix uses ordered, single-agent replay.
            if (script->observe_frontend && !script->concurrent) {
                execute_recorder boundary{*item.__target, script->task_intervals};
                item.__target = &boundary;
                invoke(replay, i);
                return;
            }
        }
        invoke(replay, i);
    }

    static void invoke(Fn& replay, std::size_t i) {
        if constexpr (Lowered) replay(i, i + 1);
        else replay(i);
    }
};

struct serial_control_item : ts::__unchunk_item {};

template<bool PlainBulk>
struct recording_domain {
    template<class S, class Env>
        requires records_tag<PlainBulk, S>
    auto transform_sender(ex::set_value_t, S&& sender, const Env& env) const {
        auto [tag, data, child] = std::forward<S>(sender);
        auto& [policy, count, fn] = data;
        using policy_type = std::remove_cvref_t<decltype(policy)>;
        using item_type = std::decay_t<decltype(fn)>;
        if constexpr (std::same_as<item_type, serial_control_item> ||
                      std::same_as<item_type, ex::__forge_bulk::__bulk_index_loop<std::size_t, serial_control_item>>) {
            static_assert(std::same_as<policy_type, ex::__forge_bulk::__serial_policy>);
        } else {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
            static_assert(std::same_as<policy_type, ex::parallel_policy>);
            if constexpr (std::is_reference_v<decltype(policy)>) EXPECT_EQ(&policy, &ex::par);
#else
            static_assert(std::same_as<policy_type, ex::__forge_bulk::__serial_policy>);
#endif
        }
        static_assert(std::same_as<decltype(count), std::size_t>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(child), ex::env<>>,
                                   ex::completion_signatures<ex::set_value_t()>>);
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(child), Env>,
                                   ex::completion_signatures<ex::set_value_t()>>);
        const auto attrs = ex::get_env(child);
        static_assert(!asks_value_scheduler<decltype(attrs)>);
        static_assert(!asks_value_scheduler<recording_scheduler<PlainBulk>>);
        auto concrete = ex::get_completion_scheduler<ex::set_value_t>(attrs, env);
        static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(attrs, env)),
                                   recording_scheduler<PlainBulk>>);
        static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(concrete, env)),
                                   recording_scheduler<PlainBulk>>);
        auto* state = concrete.state;
        constexpr bool lowered = std::same_as<decltype(tag), ex::bulk_chunked_t>;
        if constexpr (lowered) {
            static_assert(is_default_lowering<std::decay_t<decltype(fn)>>::value);
            ++state->lowered;
        } else {
            ++state->bulk;
        }
        state->count = count;
        if (state->observe_frontend) {
            if constexpr (lowered) observe_slot(*state, fn.func, count);
            else observe_slot(*state, fn, count);
        }
        return recording_sender{state, std::move(child),
            replay_item<lowered, std::decay_t<decltype(fn)>>{std::move(fn), state}};
    }

    template<class Item>
    static void observe_slot(indirect_state& state, const Item& item, std::size_t count) {
        if constexpr (std::same_as<Item, ts::__chunk_item>) state.task_slots.emplace_back(true, item.__shape);
        else if constexpr (std::same_as<Item, ts::__unchunk_item>) state.task_slots.emplace_back(false, count);
    }
};

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<class Item, class Sch, class Signatures>
void check_isolated_request_signatures() {
    using request = decltype(ts::__bulk_config::__make_request(
        std::declval<Sch&>(), std::size_t{}, std::declval<Item>()));
    using env = ex::env_of_t<ts::__bulk_receiver>;
    static_assert(std::same_as<ex::completion_signatures_of_t<request, env>, Signatures>);
}
#endif

void check_no_routing(const indirect_state& script) {
    EXPECT_EQ(script.bulk, 0u);
    EXPECT_EQ(script.lowered, 0u);
    EXPECT_EQ(script.count, 0u);
    EXPECT_EQ(script.starts, 0u);
    EXPECT_EQ(script.connections, 0u);
    EXPECT_EQ(script.scheduled, 0u);
    EXPECT_EQ(script.inner_value, 0u);
    EXPECT_EQ(script.resource.steps(), 0u);
}

template<bool PlainBulk>
void check_recording_domain() {
    for (bool chunked : {false, true}) {
        for (std::size_t n : {0u, 1u, 5u}) {
            SCOPED_TRACE(n);
            record out;
            recorder proxy{out};
            indirect_state script;
            script.out = &out;
            using sched = recording_scheduler<PlainBulk>;
            sched concrete{&script};
            ts::__backend_for<sched, std::allocator<void>, fixed_grain<2>> backend{concrete, {}};
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
            using signatures = ex::completion_signatures<
                ex::set_value_t(), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
            if (chunked) check_isolated_request_signatures<ts::__chunk_item, sched, signatures>();
            else check_isolated_request_signatures<ts::__unchunk_item, sched, signatures>();
#endif
            check_no_routing(script);
            alignas(64) std::byte storage[1024];
            submit(backend, chunked, n, proxy, storage);
            const auto count = chunked ? n / 2 + (n % 2 != 0) : n;
            check_completion(out, channel::value, count);
            EXPECT_EQ(script.scheduled, 0u);
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
            EXPECT_EQ(script.bulk, PlainBulk ? 1u : 0u);
            EXPECT_EQ(script.lowered, PlainBulk ? 0u : 1u);
            EXPECT_EQ(script.count, count);
            EXPECT_EQ(script.starts, 1u);
            EXPECT_EQ(script.connections, 1u);
            EXPECT_EQ(script.inner_value, 1u);
#else
            check_no_routing(script);
#endif
        }
    }
}

TEST(ExecutionTaskSchedulerBulk, WrappedPlainBulkWinsEvenAtZero) { check_recording_domain<true>(); }
TEST(ExecutionTaskSchedulerBulk, WrappedChunkedSeesDefaultLoweringEvenAtZero) { check_recording_domain<false>(); }

struct queue_observer {
    using receiver_concept = ex::receiver_tag;
    std::thread::id* agent;
    void set_value() && noexcept { *agent = std::this_thread::get_id(); }
};

TEST(ExecutionTaskSchedulerBulk, RecordingScheduleSenderMatchesSchedulerAndUsesQueue) {
    indirect_state script(test_execution::schedule_kind::other_thread);
    using sched = recording_scheduler<true>;
    sched concrete{&script};
    auto sender = ex::schedule(concrete);
    const auto attrs = ex::get_env(sender);
    const auto& scheduler_query = ex::get_completion_scheduler<ex::set_value_t>;
    const auto& domain_query = ex::get_completion_domain<ex::set_value_t>;
    static_assert(!asks_value_scheduler<sched> && !asks_value_scheduler<decltype(attrs)>);
    static_assert(std::same_as<decltype(scheduler_query(concrete, ex::env<>{})), sched>);
    static_assert(std::same_as<decltype(scheduler_query(attrs, ex::env<>{})), sched>);
    static_assert(std::same_as<decltype(domain_query(concrete)), recording_domain<true>>);
    static_assert(std::same_as<decltype(domain_query(attrs)), recording_domain<true>>);
    static_assert(std::same_as<decltype(domain_query(concrete, ex::env<>{})), recording_domain<true>>);
    static_assert(std::same_as<decltype(domain_query(attrs, ex::env<>{})), recording_domain<true>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), ex::env<>>,
                               ex::completion_signatures<ex::set_value_t()>>);
    EXPECT_EQ(scheduler_query(attrs, ex::env<>{}), scheduler_query(concrete, ex::env<>{}));
    auto agent = std::thread::id{};
    auto op = ex::connect(std::move(sender), queue_observer{&agent});
    ex::start(op);
    script.resource.settle();
    EXPECT_NE(agent, std::thread::id{});
    EXPECT_NE(agent, std::this_thread::get_id());
    EXPECT_EQ(script.scheduled, 1u);
    EXPECT_EQ(script.resource.steps(), 1u);
}

struct serial_control_receiver {
    using receiver_concept = ex::receiver_tag;
    recorder* proxy;

    struct env {
        std::inplace_stop_token query(std::get_stop_token_t) const noexcept { return {}; }
    };
    env get_env() const noexcept { return {}; }
    void set_value() && noexcept { proxy->set_value(); }
    void set_error(std::exception_ptr error) && noexcept { proxy->set_error(std::move(error)); }
    void set_stopped() && noexcept { proxy->set_stopped(); }
};

template<bool PlainBulk>
void check_serial_control() {
    record out;
    recorder proxy{out};
    indirect_state script;
    script.out = &out;
    recording_scheduler<PlainBulk> concrete{&script};
    auto request = ex::__forge_bulk::__serial_bulk_t<false, true>{}(
        ts::__bulk_just{&concrete}, std::size_t{2}, serial_control_item{{&proxy}});
    auto op = ex::connect(std::move(request), serial_control_receiver{&proxy});
    ex::start(op);
    check_completion(out, channel::value, 2);
    EXPECT_EQ(script.bulk, PlainBulk ? 1u : 0u);
    EXPECT_EQ(script.lowered, PlainBulk ? 0u : 1u);
    EXPECT_EQ(script.starts, 1u);
    EXPECT_EQ(script.connections, 1u);
}

TEST(ExecutionTaskSchedulerBulk, RecorderHandlersWorkWithoutNativePolicy) {
    check_serial_control<true>();
    check_serial_control<false>();
}

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
TEST(ExecutionTaskSchedulerBulk, PolicyFreeDoesNotConsultStopOrAllocate) {
    allocation_log allocations;
    allocations.failure = std::make_exception_ptr(std::bad_alloc{});
    std::inplace_stop_source source;
    source.request_stop();
    for (bool chunked : {true, false}) {
        record out;
        out.token = source.get_token();
        recorder proxy{out};
        indirect_state script;
        script.out = &out;
        using sched = recording_scheduler<true>;
        ts::__backend_for<sched, retained_allocator<std::byte>, fixed_grain<2>> backend{
            sched{&script}, retained_allocator<std::byte>{allocations}};
        submit(backend, chunked, 5, proxy, {});
        check_completion(out, channel::value, chunked ? 3u : 5u);
        EXPECT_EQ(out.stop_queries, 0u);
        EXPECT_EQ(script.bulk + script.lowered + script.starts, 0u);
        EXPECT_EQ(allocations.attempts, 0u);
    }
}

TEST(ExecutionTaskSchedulerBulk, PolicyFreeTerminalCanReleaseBothOwners) {
    for (bool chunked : {true, false}) {
        using backend_type = ts::__backend_for<ex::inline_scheduler, std::allocator<void>, fixed_grain<2>>;
        record out;
        release_submission owner{std::make_unique<release_submission::operation>(out),
            std::make_shared<backend_type>(ex::inline_scheduler{}, std::allocator<void>{})};
        out.released_owner = &owner;
        out.release_owner = &release_submission::release;
        submit(*owner.backend, chunked, 5, owner.op->proxy, owner.op->span);
        check_completion(out, channel::value, chunked ? 3u : 5u);
        EXPECT_FALSE(owner.op);
        EXPECT_FALSE(owner.backend);
    }
}
#endif

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
struct query_endpoint {
    using scheduler_concept = ex::scheduler_tag;
    int identity;
    constexpr auto schedule() const noexcept { return ex::inline_scheduler{}.schedule(); }
    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const query_endpoint&) const noexcept = default;
};

struct query_log {
    unsigned unary = 0;
    unsigned contextual = 0;
    unsigned resolved = 0;
    const void* first = nullptr;
    const void* second = nullptr;
};

struct context_domain;

struct self_query_endpoint : query_endpoint {
    query_log* observed = nullptr;

    template<class... Envs>
    constexpr const self_query_endpoint& query(ex::get_completion_scheduler_t<ex::set_value_t>,
                                               Envs&&...) const noexcept {
        if (observed) ++observed->resolved;
        return *this;
    }

    auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept -> context_domain;

    using query_endpoint::query;
};

struct context_scheduler : query_endpoint {
    self_query_endpoint unary{{1}}, contextual{{2}};
    query_log* observed = nullptr;

    constexpr const self_query_endpoint& query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept {
        if (observed) ++observed->unary;
        return unary;
    }

    constexpr const self_query_endpoint& query(ex::get_completion_scheduler_t<ex::set_value_t>,
                                          const ex::env<>& first, ex::env<>&& second) const noexcept {
        if (observed) {
            ++observed->contextual;
            observed->first = &first;
            observed->second = &second;
        }
        return contextual;
    }

    using query_endpoint::query;
};

constexpr bool check_constexpr_query() {
    context_scheduler sch{};
    const auto attrs = ex::get_env(ts::__bulk_just{&sch});
    const auto& query = ex::get_completion_scheduler<ex::set_value_t>;
    return &query(attrs) == &query(sch) &&
           &query(attrs, ex::env<>{}, ex::env<>{}) == &query(sch, ex::env<>{}, ex::env<>{});
}
static_assert(check_constexpr_query());

template<class Attrs>
void observe_context_query(const context_scheduler& concrete, const Attrs& attrs) {
    auto& calls = *concrete.observed;
    const auto& query = ex::get_completion_scheduler<ex::set_value_t>;
    auto first = ex::env<>{}, second = ex::env<>{};
    static_assert(std::same_as<decltype(query(concrete)), decltype(query(attrs))>);
    static_assert(std::same_as<decltype(query(concrete, first, std::move(second))),
                               decltype(query(attrs, first, std::move(second)))>);
    static_assert(noexcept(query(concrete)) == noexcept(query(attrs)));
    static_assert(noexcept(query(concrete, first, std::move(second))) ==
                  noexcept(query(attrs, first, std::move(second))));
    EXPECT_EQ(&query(attrs), &concrete.unary);
    EXPECT_EQ(&query(attrs, first, std::move(second)), &concrete.contextual);
    EXPECT_EQ(calls.unary, 1u);
    EXPECT_EQ(calls.contextual, 1u);
    EXPECT_EQ(calls.resolved, 2u);
    EXPECT_EQ(calls.first, &first);
    EXPECT_EQ(calls.second, &second);
}

struct context_domain {
    template<class S, class Env>
        requires records_tag<true, S> && std::same_as<ex::tag_of_t<S>, ex::bulk_t>
    auto transform_sender(ex::set_value_t tag, S&& sender, const Env& env) const {
        const auto attrs = ex::get_env(sender.template get<2>());
        observe_context_query(*attrs.__scheduler, attrs);
        return ex::default_domain::transform_sender(tag, std::forward<S>(sender), env);
    }
};

auto self_query_endpoint::query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
    -> context_domain { return {}; }

TEST(ExecutionTaskSchedulerBulk, JustLikeQueryMatchesStoredScheduler) {
    context_scheduler concrete{};
    query_log calls;
    concrete.observed = &calls;
    concrete.unary.observed = &calls;
    concrete.contextual.observed = &calls;
    ts::__backend_for<context_scheduler, std::allocator<void>> backend{concrete, {}};
    record out;
    recorder proxy{out};
    submit(backend, false, 1, proxy, {});
    check_completion(out, channel::value, 1);
    EXPECT_EQ(calls.unary, 1u);
    EXPECT_EQ(calls.contextual, 1u);
    EXPECT_EQ(calls.resolved, 2u);
}

struct value_query_calls {
    unsigned copies = 0;
    unsigned moves = 0;
};

struct by_value_scheduler : query_endpoint {
    value_query_calls* calls;

    constexpr explicit by_value_scheduler(value_query_calls* observed = nullptr) noexcept
        : query_endpoint{42}, calls(observed) {}
    constexpr by_value_scheduler(const by_value_scheduler& other) noexcept
        : query_endpoint{other}, calls(other.calls) {
        if (calls) ++calls->copies;
    }
    // Deliberately not constexpr. The attribute itself must only copy.
    by_value_scheduler(by_value_scheduler&& other) noexcept
        : query_endpoint{other}, calls(other.calls) {
        if (calls) ++calls->moves;
    }
    by_value_scheduler& operator=(const by_value_scheduler&) noexcept = default;
    by_value_scheduler& operator=(by_value_scheduler&&) noexcept = default;

    constexpr auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
        -> recording_domain<true> { return {}; }
    using query_endpoint::query;
    bool operator==(const by_value_scheduler&) const noexcept = default;
};

constexpr bool check_constexpr_value_copy() {
    by_value_scheduler scheduler;
    const auto attrs = ex::get_env(ts::__bulk_just{&scheduler});
    const auto& query = ex::get_completion_scheduler<ex::set_value_t>;
    return attrs.query(query, ex::env<>{}).identity == query(scheduler, ex::env<>{}).identity;
}
static_assert(check_constexpr_value_copy());

TEST(ExecutionTaskSchedulerBulk, JustLikeByValueFallbackCopiesWithoutAddingAMove) {
    value_query_calls calls;
    by_value_scheduler scheduler{&calls};
    const auto attrs = ex::get_env(ts::__bulk_just{&scheduler});
    const auto& query = ex::get_completion_scheduler<ex::set_value_t>;
    const ex::env<> env;
    static_assert(!asks_value_scheduler<by_value_scheduler> && !asks_value_scheduler<decltype(attrs)>);
    static_assert(std::same_as<decltype(query(scheduler, env)), by_value_scheduler>);
    static_assert(std::same_as<decltype(query(attrs, env)), by_value_scheduler>);
    static_assert(noexcept(query(scheduler, env)) == noexcept(query(attrs, env)));
    EXPECT_EQ(query(scheduler, env).identity, scheduler.identity);
    EXPECT_EQ(calls.copies, 1u);
    EXPECT_EQ(calls.moves, 0u);
    calls = {};
    EXPECT_EQ(attrs.query(query, env).identity, scheduler.identity);
    EXPECT_EQ(calls.copies, 1u);
    EXPECT_EQ(calls.moves, 0u);
    calls = {};
    // Isolate the move inherited from the shared resolver. Keep this control
    // valid if the shared resolver later stops moving by-value answers.
    EXPECT_EQ(ex::__forge_env_detail::__resolve_scheduler(
        [&]() noexcept { return query(scheduler, env); }, env).identity, scheduler.identity);
    const auto resolver_moves = calls.moves;
    calls = {};
    EXPECT_EQ(query(attrs, env).identity, scheduler.identity);
    EXPECT_EQ(calls.copies, 1u);
    EXPECT_EQ(calls.moves, resolver_moves);
}

struct lvalue_only_domain {
    template<class S, class Env>
        requires records_tag<true, S>
    auto transform_sender(ex::set_value_t tag, S&& sender, const Env& env) const {
        auto attrs = ex::get_env(sender.template get<2>());
        static_assert(!ex::__forge_env_detail::__try_queryable<
            ex::get_completion_domain_t<ex::set_value_t>, decltype(attrs), const Env&>);
        if constexpr (std::same_as<ex::tag_of_t<S>, ex::bulk_t>) ++attrs.__scheduler->state->bulk;
        else ++attrs.__scheduler->state->lowered;
        return ex::default_domain::transform_sender(tag, std::forward<S>(sender), env);
    }
};

struct lvalue_only_scheduler : recording_scheduler<true> {
    auto schedule() & noexcept { return recording_scheduler::schedule(); }
    auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept -> lvalue_only_domain {
        return {};
    }
    // MSVC does not reliably hide the base's completion-domain query behind a
    // using-declaration, so the one other inherited query is forwarded explicitly.
    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept
        -> ex::forward_progress_guarantee {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

TEST(ExecutionTaskSchedulerBulk, LvalueOnlySchedulerStillOffersItsDomain) {
    indirect_state script;
    lvalue_only_scheduler concrete{{&script}};
    static_assert(ex::scheduler<lvalue_only_scheduler&> && !ex::scheduler<lvalue_only_scheduler>);
    ts::__backend_for<lvalue_only_scheduler, std::allocator<void>, fixed_grain<2>> backend{concrete, {}};
    record out;
    recorder proxy{out};
    submit(backend, true, 5, proxy, {});
    check_completion(out, channel::value, 3);
    EXPECT_EQ(script.bulk, 1u);
    EXPECT_EQ(script.lowered, 1u);
    EXPECT_EQ(script.scheduled, 0u);
}

struct competing_unary_domain {};

struct contextual_bulk_domain {
    template<class S, class Env>
        requires records_tag<true, S> && std::same_as<ex::tag_of_t<S>, ex::bulk_t>
    auto transform_sender(ex::set_value_t, S&& sender, const Env& env) const {
        const auto& data = sender.template get<1>();
        const auto attrs = ex::get_env(sender.template get<2>());
        static_assert(!asks_value_scheduler<decltype(attrs)>);
        static_assert(!ex::__forge_env_detail::__try_queryable<
            ex::get_completion_domain_t<ex::set_value_t>, decltype(attrs), const Env&>);
        static_assert(std::same_as<decltype(ex::get_completion_domain<ex::set_value_t>(attrs, env)),
                                   contextual_bulk_domain>);
        const auto& endpoint = ex::get_completion_scheduler<ex::set_value_t>(attrs, env);
        ++endpoint.state->bulk;
        endpoint.state->count = data.template get<1>();
        return ex::just_stopped();
    }
};

template<class Scheduler, class Child>
struct attributed_schedule_sender {
    using sender_concept = ex::sender_tag;
    Scheduler scheduler;
    Child child;

    auto get_env() const noexcept -> Scheduler { return scheduler; }

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures_of_t<Child, Env> { return {}; }

    template<ex::receiver R>
    auto connect(R receiver) const noexcept(noexcept(ex::connect(child, std::move(receiver))))
        -> ex::connect_result_t<const Child&, R> {
        return ex::connect(child, std::move(receiver));
    }
};

struct contextual_bulk_scheduler : query_endpoint {
    indirect_state* state;
    auto schedule() const noexcept { return attributed_schedule_sender{*this, query_endpoint::schedule()}; }
    contextual_bulk_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
    // MSVC mishandles hiding through chained using-declarations of query, so the
    // one inherited query this fixture needs is forwarded explicitly.
    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept
        -> ex::forward_progress_guarantee {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const contextual_bulk_scheduler&) const noexcept = default;
};

struct competing_domain_scheduler : lvalue_only_scheduler {
    contextual_bulk_scheduler endpoint;

    auto schedule() & noexcept { return attributed_schedule_sender{*this, recording_scheduler::schedule().child}; }
    competing_unary_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }

    const contextual_bulk_scheduler& query(ex::get_completion_scheduler_t<ex::set_value_t>,
                                           const ex::env_of_t<ts::__bulk_receiver>&) const noexcept {
        return endpoint;
    }
    // MSVC mishandles hiding through chained using-declarations of query, so the
    // one inherited query this fixture needs is forwarded explicitly.
    constexpr auto query(ex::get_forward_progress_guarantee_t) const noexcept
        -> ex::forward_progress_guarantee {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

template<class Domain, class Answer, class Scheduler>
void check_competing_schedule_queries(Scheduler& concrete) {
    using env = ex::env_of_t<ts::__bulk_receiver>;
    const env context{};
    const auto sender = ex::schedule(concrete);
    const auto attrs = ex::get_env(sender);
    const auto& scheduler_query = ex::get_completion_scheduler<ex::set_value_t>;
    const auto& domain_query = ex::get_completion_domain<ex::set_value_t>;
    static_assert(!asks_value_scheduler<Scheduler> && !asks_value_scheduler<decltype(attrs)>);
    static_assert(std::same_as<decltype(scheduler_query(concrete, context)), Answer>);
    static_assert(std::same_as<decltype(scheduler_query(attrs, context)), Answer>);
    static_assert(std::same_as<decltype(domain_query(concrete)), Domain>);
    static_assert(std::same_as<decltype(domain_query(attrs)), Domain>);
    static_assert(std::same_as<decltype(domain_query(concrete, context)), Domain>);
    static_assert(std::same_as<decltype(domain_query(attrs, context)), Domain>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), ex::env<>>,
                               ex::completion_signatures<ex::set_value_t()>>);
    EXPECT_EQ(scheduler_query(attrs, context), scheduler_query(concrete, context));
}

TEST(ExecutionTaskSchedulerBulk, ContextualSchedulerDomainWinsOverUnaryDomain) {
    using sched = competing_domain_scheduler;
    using signatures = ex::completion_signatures<ex::set_stopped_t()>;
    static_assert(ex::scheduler<sched&> && !ex::scheduler<sched>);
    {
        indirect_state source, endpoint;
        sched concrete{{{&source}}, {{1}, &endpoint}};
        check_competing_schedule_queries<competing_unary_domain, const contextual_bulk_scheduler&>(concrete);
        check_competing_schedule_queries<contextual_bulk_domain, contextual_bulk_scheduler>(concrete.endpoint);
    }
    for (bool chunked : {false, true}) {
        for (std::size_t n : {0u, 5u}) {
            SCOPED_TRACE(n);
            record out;
            recorder proxy{out};
            indirect_state source, endpoint;
            sched concrete{{{&source}}, {{1}, &endpoint}};
            ts::__backend_for<sched, std::allocator<void>, fixed_grain<2>> backend{concrete, {}};
            if (chunked) check_isolated_request_signatures<ts::__chunk_item, sched, signatures>();
            else check_isolated_request_signatures<ts::__unchunk_item, sched, signatures>();
            check_no_routing(source);
            check_no_routing(endpoint);
            submit(backend, chunked, n, proxy, {});
            check_completion(out, channel::stopped, 0);
            EXPECT_EQ(endpoint.bulk, 1u);
            EXPECT_EQ(endpoint.count, chunked ? n / 2 + (n % 2 != 0) : n);
            check_no_routing(source);
        }
    }
}

using storage_sched = recording_scheduler<true>;
using storage_alloc = retained_allocator<std::byte>;
template<class Item>
using storage_operation = ex::connect_result_t<decltype(ts::__bulk_config::__make_request(
    std::declval<storage_sched&>(), std::size_t{}, std::declval<Item>())), ts::__bulk_receiver>;

struct throw_at_request : fixed_grain<2> {
    template<class Sch, class Item>
    static auto __make_request(Sch& sch, std::size_t count, Item item)
        -> decltype(ts::__bulk_config::__make_request(sch, count, item)) {
        std::rethrow_exception(sch.state->failure);
    }
};

enum class span_case { suitable, short_span, misaligned_short, misaligned_large, empty };

template<class Config = fixed_grain<2>>
void check_storage(bool chunked, span_case chosen, unsigned spills,
                   std::exception_ptr expected = {}, std::exception_ptr allocation_failure = {},
                   bool fail_connect = false) {
    allocation_log allocations;
    allocations.failure = allocation_failure;
    record out;
    out.storage = &allocations;
    recorder proxy{out};
    indirect_state script;
    script.out = &out;
    if (fail_connect) script.failure = expected;
    using chunk_op = storage_operation<ts::__chunk_item>;
    using unchunk_op = storage_operation<ts::__unchunk_item>;
    constexpr auto bytes = std::max(sizeof(chunk_op) + alignof(chunk_op),
                                    sizeof(unchunk_op) + alignof(unchunk_op));
    alignas(chunk_op) alignas(unchunk_op) std::byte raw[bytes]{};
    const auto exact = chunked ? sizeof(chunk_op) : sizeof(unchunk_op);
    const auto alignment = chunked ? alignof(chunk_op) : alignof(unchunk_op);
    std::span<std::byte> span;
    switch (chosen) {
    case span_case::suitable: span = {raw, exact}; break;
    case span_case::short_span: span = {raw, 1}; break;
    case span_case::misaligned_short: span = {raw + 1, exact}; break;
    case span_case::misaligned_large: span = {raw + 1, alignment - 1 + exact}; break;
    case span_case::empty: break;
    }
    script.supplied = span;

    ts::__backend_for<storage_sched, storage_alloc, Config> backend{storage_sched{&script}, storage_alloc{allocations}};
    submit(backend, chunked, 5, proxy, span);
    check_completion(out, expected ? channel::error : channel::value, expected ? 0u : chunked ? 3u : 5u);
    if (!expected) {
        EXPECT_FALSE(out.error);
    } else if (allocation_failure) {
        ASSERT_TRUE(out.error);
        EXPECT_THROW(std::rethrow_exception(out.error), std::bad_alloc);
    } else {
        expect_error<request_formation_error>(out.error, 17);
    }
    EXPECT_EQ(out.terminal_agent, std::this_thread::get_id());
    EXPECT_EQ(script.starts, expected ? 0u : 1u);
    const bool failed_allocation = expected && expected == allocation_failure;
    EXPECT_EQ(script.connections, (!failed_allocation && !std::same_as<Config, throw_at_request>) ? 1u : 0u);
    EXPECT_EQ(script.started_in_span, !expected && spills == 0);
    EXPECT_EQ(out.destroyed_at_terminal, expected ? 0u : 1u);
    EXPECT_EQ(allocations.attempts, spills + unsigned(failed_allocation));
    EXPECT_EQ(allocations.allocations, spills);
    EXPECT_EQ(allocations.releases, spills);
}

TEST(ExecutionTaskSchedulerBulk, SpansAndRetainedAllocatorBalance) {
    const auto failing_allocator = std::make_exception_ptr(std::bad_alloc{});
    for (bool chunked : {false, true}) {
        check_storage(chunked, span_case::suitable, 0);
        check_storage(chunked, span_case::suitable, 0, {}, failing_allocator);
        check_storage(chunked, span_case::short_span, 1);
        check_storage(chunked, span_case::misaligned_short, 1);
        check_storage(chunked, span_case::misaligned_large, 0, {}, failing_allocator);
        check_storage(chunked, span_case::empty, 1);
    }
}

TEST(ExecutionTaskSchedulerBulk, FormationFailuresReachErrorBeforeAnyStart) {
    const auto unlisted = std::make_exception_ptr(request_formation_error{17});
    const auto listed = std::make_exception_ptr(std::bad_alloc{});
    for (bool chunked : {false, true}) {
        check_storage<throw_at_request>(chunked, span_case::empty, 0, unlisted, {}, true);
        check_storage(chunked, span_case::suitable, 0, unlisted, {}, true);
        check_storage(chunked, span_case::empty, 0, listed, listed);
        check_storage(chunked, span_case::empty, 1, unlisted, {}, true);
    }
}

struct run_pending {
    using receiver_concept = ex::receiver_tag;
    indirect_state* state;
    void set_value() && noexcept {
        auto* pending = std::exchange(state->pending, nullptr);
        state->run_pending(pending);
    }
};

TEST(ExecutionTaskSchedulerBulk, InlineDelayedAndPartialTerminalsCanReleaseTheirOwners) {
    using test_execution::schedule_kind;
    const auto error = std::make_exception_ptr(std::logic_error("wrapped terminal"));
    for (bool chunked : {false, true}) {
        for (auto terminal : {channel::value, channel::error, channel::stopped}) {
            for (bool delay : {false, true}) {
                for (bool partial : {false, true}) {
                    if (partial && terminal == channel::value) continue;
                    SCOPED_TRACE(static_cast<int>(terminal));
                    SCOPED_TRACE(delay);
                    SCOPED_TRACE(partial);
                    record out;
                    allocation_log allocations;
                    out.storage = &allocations;
                    indirect_state script(delay ? schedule_kind::other_thread : schedule_kind::inline_immediate);
                    script.out = &out;
                    script.delay = delay;
                    script.partial = partial;
                    script.completion = terminal;
                    script.backend_error = error;
                    release_submission owner{std::make_unique<release_submission::operation>(out),
                        std::make_shared<ts::__backend_for<storage_sched, storage_alloc, fixed_grain<2>>>(
                            storage_sched{&script}, storage_alloc{allocations})};
                    out.released_owner = &owner;
                    out.release_owner = &release_submission::release;
                    const auto worker = script.resource.get_scheduler();
                    std::thread::id submit_agent;
                    const auto span = partial ? std::span<std::byte>{} : std::span<std::byte>{owner.op->span};
                    if (delay) {
                        auto enqueue = ex::connect(ex::schedule(worker),
                            queued_submit{owner.backend.get(), &owner.op->proxy, 5, chunked, &submit_agent, span});
                        ex::start(enqueue);
                        script.resource.settle();
                        EXPECT_EQ(out.terminals, 0u);
                        EXPECT_EQ(out.entered, 0u);
                        EXPECT_NE(submit_agent, std::this_thread::get_id());
                        ASSERT_NE(script.pending, nullptr);
                        auto dispatch = ex::connect(ex::schedule(worker), run_pending{&script});
                        ex::start(dispatch);
                        script.resource.settle();
                    } else {
                        submit_agent = std::this_thread::get_id();
                        submit(*owner.backend, chunked, 5, owner.op->proxy, span);
                    }
                    const auto count = partial ? 1u : chunked ? 3u : 5u;
                    check_completion(out, terminal, count);
                    EXPECT_EQ(script.starts, 1u);
                    EXPECT_EQ(script.resource.steps(), delay ? 2u : 0u);
                    EXPECT_EQ(out.destroyed_at_terminal, 1u);
                    EXPECT_EQ(out.terminal_agent, submit_agent);
                    EXPECT_EQ(out.error, terminal == channel::error ? error : std::exception_ptr{});
                    EXPECT_FALSE(owner.op);
                    EXPECT_FALSE(owner.backend);
                    EXPECT_EQ(allocations.allocations, unsigned(partial));
                    EXPECT_EQ(allocations.releases, allocations.allocations);
                    for (std::size_t i = 0; i < count; ++i) {
                        EXPECT_EQ(out.agents[i], submit_agent);
                        const auto grain = chunked ? 2u : 1u;
                        EXPECT_EQ(out.items[i], interval(i * grain, std::min((i + 1) * grain, std::size_t{5})));
                    }
                }
            }
        }
    }
}

TEST(ExecutionTaskSchedulerBulk, WrappedReceiverHasOnlyTheFixedStopQuery) {
    std::inplace_stop_source source;
    for (auto answer : {std::optional<std::inplace_stop_token>{},
                        std::optional{std::inplace_stop_token{}}, std::optional{source.get_token()}}) {
        record out;
        out.token = answer;
        recorder proxy{out};
        indirect_state script;
        script.out = &out;
        script.delay = true;
        ts::__backend_for<storage_sched, std::allocator<void>> backend{storage_sched{&script}, {}};
        submit(backend, false, 1, proxy, {});
        EXPECT_GT(out.stop_queries, 0u);
        EXPECT_EQ(script.seen.stop_possible(), answer && answer->stop_possible());
        EXPECT_EQ(script.seen, answer.value_or(std::inplace_stop_token{}));
        EXPECT_FALSE(script.seen.stop_requested());
        if (script.seen.stop_possible()) {
            source.request_stop();
            EXPECT_TRUE(script.seen.stop_requested());
        }
        ASSERT_NE(script.pending, nullptr);
        script.run_pending(script.pending);
        check_completion(out, channel::value, 1);
    }
}
#endif

using task_domain = decltype(ex::get_completion_domain<ex::set_value_t>(
    std::declval<const ex::task_scheduler&>()));

struct frontend_result {
    unsigned terminals = 0;
    channel result = channel::none;
    std::exception_ptr error;
    const void* child_error_address = nullptr;
    bool rvalue_error = false;
    std::array<int, 5> values{};
    const unsigned* destroyed_datums = nullptr;
    unsigned destroyed_at_terminal = 0;
    void* owner = nullptr;
    void (*release)(void*) noexcept = nullptr;

    void finish(channel selected) noexcept {
        ++terminals;
        result = selected;
        if (destroyed_datums) destroyed_at_terminal = *destroyed_datums;
        if (release) release(owner);
    }

    template<class S, class R>
    void start_and_release(S&& sender, R receiver) {
        using operation = ex::connect_result_t<S, R>;
        std::unique_ptr<operation> op(new operation(ex::connect(std::forward<S>(sender), std::move(receiver))));
        owner = &op;
        release = &reset<operation>;
        ex::start(*op);
        EXPECT_FALSE(op);
        release = nullptr;
    }

    template<class Op>
    static void reset(void* ptr) noexcept { static_cast<std::unique_ptr<Op>*>(ptr)->reset(); }
};

struct forwarded_marker {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct hidden_marker {};

struct contextual_input {
    ex::task_scheduler* actual = nullptr;
    ex::task_scheduler* decoy = nullptr;
    unsigned contextual = 0;
    unsigned raw = 0;
    unsigned child_env = 0;
    channel completes = channel::value;
    std::exception_ptr child_error;
    std::exception_ptr connect_error;
    std::exception_ptr copy_error;
    std::exception_ptr datum_error;
    bool child_returned = false;
    bool borrowed_destroyed = false;
    bool second_alternative = false;
    unsigned copies = 0;
    unsigned moves = 0;
    unsigned const_moves = 0;
    unsigned captured_destroyed = 0;
    unsigned throw_on_copy = 1;
    const void* borrowed_address = nullptr;
};

template<class Token>
struct frontend_env {
    contextual_input* context;
    Token token;
    frontend_env(contextual_input* input, Token stop) noexcept : context(input), token(stop) {}
    frontend_env(const frontend_env&) = delete;
    frontend_env(frontend_env&&) = delete;

    contextual_input* query(forwarded_marker) const noexcept { return context; }
    int query(hidden_marker) const noexcept { return 7; }
    Token query(std::get_stop_token_t) const noexcept { return token; }
};

struct tracked_datum {
    contextual_input* context;
    int value;
    bool borrowed = false;
    bool captured = false;

    tracked_datum(contextual_input* input, int n, bool is_borrowed = false) noexcept
        : context(input), value(n), borrowed(is_borrowed) {}
    tracked_datum(const tracked_datum& other) : context(other.context), value(other.value), captured(true) {
        ++context->copies;
        if (context->datum_error && context->copies == context->throw_on_copy)
            std::rethrow_exception(context->datum_error);
    }
    tracked_datum(tracked_datum&& other) noexcept : context(other.context), value(other.value), captured(true) {
        ++context->moves;
    }
    tracked_datum(const tracked_datum&& other) noexcept : context(other.context), value(other.value), captured(true) {
        ++context->const_moves;
    }
    ~tracked_datum() {
        if (borrowed) context->borrowed_destroyed = true;
        if (captured) ++context->captured_destroyed;
    }
};

template<class Token = std::never_stop_token>
struct frontend_receiver {
    using receiver_concept = ex::receiver_tag;
    frontend_result* out;
    contextual_input* context = nullptr;
    Token stop{};

    auto get_env() const noexcept -> frontend_env<Token> { return {context, stop}; }
    void set_value() && noexcept { out->finish(channel::value); }
    void set_value(int&& n) && noexcept {
        out->values[0] = n;
        out->finish(channel::value);
    }
    void set_value(tracked_datum&& a, tracked_datum&& b, tracked_datum&& c, tracked_datum&& d,
                   std::unique_ptr<int>&& ptr) && noexcept {
        auto owned = std::move(ptr);
        out->values = {a.value, b.value, c.value, d.value, *owned};
        out->finish(channel::value);
    }
    void set_error(std::exception_ptr&& error) && noexcept {
        out->rvalue_error = true;
        out->error = std::move(error);
        out->finish(channel::error);
    }
    void set_error(std::exception_ptr& error) && noexcept {
        out->child_error_address = &error;
        out->error = error;
        out->finish(channel::error);
    }
    void set_stopped() && noexcept { out->finish(channel::stopped); }
};

template<class Env>
concept sees_hidden_marker = requires(const Env& env) { env.query(hidden_marker{}); };

template<bool Datums = false, bool ExtraChannels = true>
struct contextual_source {
    using sender_concept = ex::sender_tag;
    contextual_input* input;

    explicit contextual_source(contextual_input& state) noexcept : input(&state) {}
    contextual_source(contextual_source&&) noexcept = default;
    contextual_source(const contextual_source& other) : input(other.input) {
        if (input->copy_error) std::rethrow_exception(input->copy_error);
    }

    struct attrs {
        contextual_input* input;
        task_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }

        template<class Env>
        ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, const Env& env) const noexcept {
            if constexpr (requires { env.query(forwarded_marker{}); } && !sees_hidden_marker<Env>) {
                ++input->contextual;
                if (auto* context = env.query(forwarded_marker{})) return *context->actual;
            }
            ++input->raw;
            return *input->decoy;
        }
    };
    attrs get_env() const noexcept { return {input}; }

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (Datums) return ex::completion_signatures<
            ex::set_value_t(tracked_datum&, const tracked_datum&, const tracked_datum&&,
                tracked_datum&&, std::unique_ptr<int>),
            ex::set_value_t(int), ex::set_error_t(std::exception_ptr&), ex::set_stopped_t()>{};
        else if constexpr (ExtraChannels) return ex::completion_signatures<ex::set_value_t(),
            ex::set_error_t(std::exception_ptr&), ex::set_stopped_t()>{};
        else return ex::completion_signatures<ex::set_value_t()>{};
    }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        contextual_input* input;
        R receiver;
        void start() & noexcept {
            // The receiver may delete the operation in any of these calls.
            auto* state = input;
            const auto env = ex::get_env(receiver);
            static_assert(!sees_hidden_marker<decltype(env)>);
            EXPECT_EQ(env.query(forwarded_marker{}), state);
            ++state->child_env;
            if constexpr (ExtraChannels) {
                if (state->completes == channel::error) {
                    ex::set_error(std::move(receiver), state->child_error);
                    state->child_returned = true;
                    return;
                }
                if (state->completes == channel::stopped) {
                    ex::set_stopped(std::move(receiver));
                    state->child_returned = true;
                    return;
                }
            }
            if constexpr (Datums) {
                if (state->second_alternative) {
                    ex::set_value(std::move(receiver), 70);
                } else {
                    tracked_datum a{state, 5, true};
                    const tracked_datum b{state, 6}, c{state, 7};
                    tracked_datum d{state, 8};
                    state->borrowed_address = &a;
                    ex::set_value(std::move(receiver), a, b, std::move(c), std::move(d),
                        std::make_unique<int>(9));
                }
            } else {
                ex::set_value(std::move(receiver));
            }
            state->child_returned = true;
        }
    };

    template<ex::receiver R>
    auto connect(R receiver) && -> operation<R> {
        if (input->connect_error) std::rethrow_exception(input->connect_error);
        return {input, std::move(receiver)};
    }
};

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS

struct frontend_backend {
    record observations;
    indirect_state script;
    ex::task_scheduler scheduler;

    static ex::task_scheduler make_scheduler(indirect_state& script, bool fixed_chunks) {
        using sched = recording_scheduler<true>;
        using backend = ts::__backend_for<sched, std::allocator<void>, fixed_grain<2>>;
        if (fixed_chunks) return ts::__bulk_test_access::__erase(std::make_shared<backend>(sched{&script},
            std::allocator<void>{}));
        return ex::task_scheduler{sched{&script}};
    }

    explicit frontend_backend(bool fixed_chunks = false)
        : scheduler(make_scheduler(script, fixed_chunks)) {
        script.out = &observations;
        script.observe_frontend = true;
    }

    auto schedule() noexcept {
        ++script.expected_schedules;
        return ex::schedule(scheduler);
    }

    void resume() {
        ASSERT_NE(script.pending, nullptr);
        script.run_pending(std::exchange(script.pending, nullptr));
    }
};

enum class task_bulk_form { plain, chunked, unchunked };
enum class index_kind { shape_rvalue, narrow_lvalue, size_lvalue };
using index_call = std::pair<index_kind, std::size_t>;

struct task_calls {
    std::vector<index_call> indices;
    std::vector<interval> chunks;
    std::vector<interval> one_item_chunks;
};

template<class Shape>
struct record_index {
    task_calls* calls;
    void operator()(Shape&& index) const noexcept { record(index_kind::shape_rvalue, index); }
    void operator()(short& index) const noexcept { record(index_kind::narrow_lvalue, index); }
    void operator()(std::size_t& index) const noexcept { record(index_kind::size_lvalue, index); }

    void record(index_kind kind, std::size_t index) const noexcept { calls->indices.emplace_back(kind, index); }
};

template<class Shape>
struct record_chunk {
    task_calls* calls;
    void operator()(Shape&&, Shape&&) const noexcept { ADD_FAILURE() << "unexpected prvalue endpoints"; }
    void operator()(int&& b, Shape& e) const noexcept { calls->one_item_chunks.emplace_back(b, e); }
    void operator()(std::size_t& b, std::size_t& e) const noexcept { calls->chunks.emplace_back(b, e); }
};

template<class Shape, class Policy>
void check_task_matrix(const Policy& policy, bool parallel, std::initializer_list<Shape> shapes) {
    for (Shape shape : shapes) {
        SCOPED_TRACE(shape);
        for (auto form : {task_bulk_form::plain, task_bulk_form::chunked, task_bulk_form::unchunked}) {
            SCOPED_TRACE(static_cast<int>(form));
            frontend_backend backend(true);
            frontend_result result;
            task_calls calls;
            const auto child = backend.schedule();
            if (form == task_bulk_form::chunked) {
                auto sender = ex::bulk_chunked(child, policy, shape, record_chunk<Shape>{&calls});
                result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            } else if (form == task_bulk_form::unchunked) {
                auto sender = ex::bulk_unchunked(child, policy, shape, record_index<Shape>{&calls});
                result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            } else {
                auto sender = ex::bulk(child, policy, shape, record_index<Shape>{&calls});
                result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            }
            const auto n = static_cast<std::size_t>((std::max)(Shape{0}, shape));
            const bool chunked = form != task_bulk_form::unchunked;
            const auto count = parallel ? n : 1;
            EXPECT_EQ(backend.script.task_slots, (std::vector<indirect_state::slot_record>{{chunked, count}}));
            std::vector<interval> intervals;
            const auto grain = chunked ? (std::min)(std::size_t{2}, count) : 1;
            for (std::size_t i = 0; i < count; i += grain) {
                intervals.emplace_back(i, (std::min)(i + grain, count));
            }
            EXPECT_EQ(backend.script.task_intervals, intervals);
            EXPECT_EQ(backend.script.starts, 1u);
            EXPECT_EQ(result.terminals, 1u);
            EXPECT_EQ(result.result, channel::value);
            if (form == task_bulk_form::chunked) {
                EXPECT_EQ(calls.chunks, parallel ? intervals : std::vector<interval>{});
                EXPECT_EQ(calls.one_item_chunks,
                    parallel ? std::vector<interval>{} : (std::vector<interval>{{0, n}}));
            } else {
                const auto kind = form == task_bulk_form::plain ? index_kind::shape_rvalue :
                    parallel || std::same_as<Shape, std::size_t> ? index_kind::size_lvalue : index_kind::narrow_lvalue;
                std::vector<index_call> expected;
                for (std::size_t i = 0; i < n; ++i) expected.emplace_back(kind, i);
                EXPECT_EQ(calls.indices, expected);
            }
        }
    }
}

template<class Policy>
void check_task_matrix(const Policy& policy, bool parallel) {
    check_task_matrix<short>(policy, parallel, {-3, 0, 1, 5, 33});
    check_task_matrix<std::size_t>(policy, parallel, {0, 1, 5, 33});
}

TEST(ExecutionTaskSchedulerBulk, FrontendPolicyShapeAndLiteralIndices) {
    check_task_matrix(ex::seq, false);
    check_task_matrix(ex::par, true);
    check_task_matrix(ex::par_unseq, true);
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
    check_task_matrix(ex::unseq, false);
#endif
}

struct mutate_datums {
    contextual_input* state;
    void operator()(int, tracked_datum&, const tracked_datum&, const tracked_datum&, tracked_datum&,
                    std::unique_ptr<int>&) const noexcept { ADD_FAILURE() << "source datums escaped"; }
    void operator()(int, tracked_datum& a, tracked_datum& b, tracked_datum& c, tracked_datum& d,
                    std::unique_ptr<int>& ptr) const noexcept {
        EXPECT_TRUE(state->borrowed_destroyed);
        EXPECT_NE(static_cast<const void*>(&a), state->borrowed_address);
        ++a.value;
        ++b.value;
        ++c.value;
        ++d.value;
        ++*ptr;
    }
    void operator()(int, int& value) const noexcept { ++value; }
};

TEST(ExecutionTaskSchedulerBulk, FrontendContextAndDelayedOwnedAlternative) {
    for (bool alternative : {false, true}) {
        frontend_backend actual, decoy;
        actual.script.delay = true;
        contextual_input input{&actual.scheduler, &decoy.scheduler};
        input.second_alternative = alternative;
        frontend_result result;
        auto sender = ex::bulk_unchunked(contextual_source<true>{input}, ex::par, 3, mutate_datums{&input});
        using sender_t = decltype(sender);
        using expected = ex::__forge_meta::__concat_unique_cs_t<ex::completion_signatures<
            ex::set_value_t(tracked_datum, tracked_datum, tracked_datum, tracked_datum,
                std::unique_ptr<int>),
            ex::set_error_t(std::exception_ptr), ex::set_stopped_t(), ex::set_value_t(int),
            ex::set_error_t(std::exception_ptr&)>>;
        static_assert(std::same_as<ex::completion_signatures_of_t<sender_t,
            frontend_env<std::never_stop_token>>, expected>);
        using receiver_t = frontend_receiver<>;
        using operation = ex::connect_result_t<sender_t, receiver_t>;
        std::unique_ptr<operation> op(new operation(ex::connect(std::move(sender), receiver_t{&result, &input})));
        result.owner = &op;
        result.release = &frontend_result::reset<operation>;
        ex::start(*op);
        EXPECT_TRUE(input.child_returned);
        EXPECT_EQ(input.child_env, 1u);
        EXPECT_EQ(input.contextual, 1u);
        EXPECT_EQ(input.raw, 0u);
        EXPECT_EQ(input.copies, alternative ? 0u : 2u);
        EXPECT_EQ(input.moves, alternative ? 0u : 1u);
        EXPECT_EQ(input.const_moves, alternative ? 0u : 1u);
        EXPECT_EQ(result.terminals, 0u);
        check_no_routing(decoy.script);
        actual.resume();
        EXPECT_FALSE(op);
        EXPECT_EQ(result.terminals, 1u);
        EXPECT_EQ(result.result, channel::value);
        EXPECT_EQ(result.values, (alternative ? std::array{73, 0, 0, 0, 0} : std::array{8, 9, 10, 11, 12}));
    }
}
TEST(ExecutionTaskSchedulerBulk, FrontendChildTerminalsBypassSubmission) {
    for (auto terminal : {channel::error, channel::stopped}) {
        frontend_backend backend;
        contextual_input input{&backend.scheduler, &backend.scheduler};
        input.completes = terminal;
        input.child_error = std::make_exception_ptr(child_error{18});
        for (bool chunked : {false, true}) {
            frontend_result result;
            if (chunked) {
                auto sender = ex::bulk_chunked(contextual_source{input}, ex::par, 5,
                    [](std::size_t, std::size_t) noexcept { ADD_FAILURE() << "unexpected execution"; });
                result.start_and_release(std::move(sender), frontend_receiver<>{&result, &input});
            } else {
                auto sender = ex::bulk_unchunked(contextual_source{input}, ex::par, 5,
                    [](std::size_t) noexcept { ADD_FAILURE() << "unexpected execution"; });
                result.start_and_release(std::move(sender), frontend_receiver<>{&result, &input});
            }
            EXPECT_EQ(result.terminals, 1u);
            EXPECT_EQ(result.result, terminal);
            if (terminal == channel::error) {
                expect_error<child_error>(result.error, 18);
                EXPECT_EQ(result.child_error_address, &input.child_error);
                EXPECT_FALSE(result.rvalue_error);
            }
            check_no_routing(backend.script);
        }
    }
}

struct never_called {
    template<class... Ts>
    void operator()(Ts&&...) const noexcept { ADD_FAILURE() << "unexpected work"; }
};

TEST(ExecutionTaskSchedulerBulk, FrontendConnectFailuresEscapeAndCaptureFailureCompletes) {
    frontend_backend backend;
    contextual_input input{&backend.scheduler, &backend.scheduler};
    frontend_result result;
    auto sender = ex::bulk_chunked(contextual_source<true>{input}, ex::par, 5, never_called{});
    input.copy_error = std::make_exception_ptr(sender_copy_error{21});
    try {
        (void)ex::connect(sender, frontend_receiver<>{&result, &input});
        ADD_FAILURE() << "sender copy should throw";
    } catch (...) {
        expect_error<sender_copy_error>(std::current_exception(), 21);
    }
    input.copy_error = {};
    input.connect_error = std::make_exception_ptr(child_connect_error{22});
    try {
        (void)ex::connect(sender, frontend_receiver<>{&result, &input});
        ADD_FAILURE() << "child connect should throw";
    } catch (...) {
        expect_error<child_connect_error>(std::current_exception(), 22);
    }
    input.connect_error = {};
    EXPECT_EQ(result.terminals, 0u);
    EXPECT_EQ(input.child_env, 0u);
    input.datum_error = std::make_exception_ptr(datum_capture_error{23});
    input.throw_on_copy = 2;
    result.destroyed_datums = &input.captured_destroyed;
    result.start_and_release(std::move(sender), frontend_receiver<>{&result, &input});
    EXPECT_TRUE(input.borrowed_destroyed);
    EXPECT_EQ(input.copies, 2u);
    EXPECT_GE(result.destroyed_at_terminal, 1u);
    EXPECT_EQ(input.captured_destroyed, result.destroyed_at_terminal);
    EXPECT_EQ(result.terminals, 1u);
    EXPECT_EQ(result.result, channel::error);
    expect_error<datum_capture_error>(result.error, 23);
    EXPECT_TRUE(result.rvalue_error);
    check_no_routing(backend.script);
}

struct possibly_throwing_chunk {
    std::vector<interval>* called;
    bool should_throw;
    void operator()(int&&, int&&) const noexcept { ADD_FAILURE() << "default bulk route"; }
    void operator()(std::size_t& begin, std::size_t& end) const {
        called->emplace_back(begin, end);
        if (should_throw) throw callable_error{begin};
    }
};

TEST(ExecutionTaskSchedulerBulk, FrontendSplitPrecedenceAndSignatures) {
    for (const bool callable_throws : {false, true}) {
        for (const bool stoppable : {false, true}) {
            for (const auto terminal : {channel::value, channel::error, channel::stopped}) {
                frontend_backend backend;
                contextual_input input{&backend.scheduler, &backend.scheduler};
                backend.script.completion = terminal;
                backend.script.backend_error = std::make_exception_ptr(backend_error{31});
                frontend_result result;
                std::vector<interval> called;
                auto sender = ex::bulk_chunked(contextual_source<false, false>{input}, ex::par, 2,
                    possibly_throwing_chunk{&called, callable_throws});
                // A standalone fixture with a value-only child proves that
                // bulk adds both channels rather than inheriting stopped.
                using cs = ex::completion_signatures<ex::set_value_t(),
                    ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
                using fixed_capable = frontend_env<std::inplace_stop_token>;
                static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), ex::env<>>, cs>);
                static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), fixed_capable>, cs>);
                if (stoppable) {
                    std::inplace_stop_source source;
                    result.start_and_release(std::move(sender),
                        frontend_receiver<std::inplace_stop_token>{&result, &input, source.get_token()});
                } else {
                    result.start_and_release(std::move(sender), frontend_receiver<>{&result, &input});
                }
                EXPECT_EQ(result.terminals, 1u);
                EXPECT_EQ(result.result, callable_throws ? channel::error : terminal);
                EXPECT_EQ(result.rvalue_error, terminal == channel::error || callable_throws);
                if (terminal == channel::error) {
                    EXPECT_EQ(result.error, backend.script.backend_error);
                } else if (callable_throws) {
                    // Both items failed with different IDs, in execute order.
                    expect_error<callable_error>(result.error, 0u);
                } else {
                    EXPECT_FALSE(result.error);
                }
                EXPECT_EQ(called, (std::vector<interval>{{0, 1}, {1, 2}}));
            }
        }
    }
}

TEST(ExecutionTaskSchedulerBulk, FrontendIndexLoopsEndOnlyTheirOwnItem) {
    for (const auto form : {task_bulk_form::plain, task_bulk_form::unchunked, task_bulk_form::chunked}) {
        frontend_backend backend;
        frontend_result result;
        std::vector<int> called;
        auto work = [&](int i) {
            called.push_back(i);
            if (i == 0) throw callable_error{0};
        };
        auto slot = backend.schedule();
        if (form == task_bulk_form::plain) {
            auto sender = ex::bulk(slot, ex::par, 33, work);
            result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            std::vector<int> expected{0};
            for (int i = 2; i < 33; ++i) expected.push_back(i);
            EXPECT_EQ(called, expected);
        } else if (form == task_bulk_form::unchunked) {
            auto sender = ex::bulk_unchunked(slot, ex::seq, 5, work);
            result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            EXPECT_EQ(called, (std::vector{0}));
        } else {
            auto sender = ex::bulk_chunked(slot, ex::seq, -1, [&](int begin, int end) {
                EXPECT_EQ(end, 0);
                work(begin);
            });
            result.start_and_release(std::move(sender), frontend_receiver<>{&result});
            EXPECT_EQ(called, (std::vector{0}));
        }
        EXPECT_EQ(result.terminals, 1u);
        EXPECT_EQ(result.result, channel::error);
        expect_error<callable_error>(result.error, 0u);
        EXPECT_TRUE(result.rvalue_error);
    }
}

TEST(ExecutionTaskSchedulerBulk, FrontendConcurrentCallableFailuresKeepOne) {
    frontend_backend backend;
    backend.script.concurrent = true;
    frontend_result result;
    std::array<bool, 2> entered{};
    auto sender = ex::bulk_unchunked(backend.schedule(), ex::par, 2, [&](std::size_t i) {
        entered[i] = true;
        throw callable_error{i};
    });
    result.start_and_release(std::move(sender), frontend_receiver<>{&result});
    EXPECT_EQ(entered, (std::array{true, true}));
    EXPECT_EQ(result.terminals, 1u);
    EXPECT_EQ(result.result, channel::error);
    EXPECT_TRUE(result.rvalue_error);
    ASSERT_TRUE(result.error);
    try {
        std::rethrow_exception(result.error);
    } catch (const callable_error& error) {
        EXPECT_LT(error.id, entered.size());
    } catch (...) {
        ADD_FAILURE() << "unexpected exception type";
    }
}

template<class Wide>
void check_task_wide_shape() {
    if constexpr (std::integral<Wide> && std::numeric_limits<Wide>::digits >
                  std::numeric_limits<std::size_t>::digits) {
        const auto wide = static_cast<Wide>((std::numeric_limits<std::size_t>::max)()) + 1;
        {
            frontend_backend backend;
            frontend_result representable;
            std::vector<std::size_t> calls;
            auto sender = ex::bulk_unchunked(backend.schedule(), ex::par, Wide{5}, [&](auto&& i) -> void {
                EXPECT_TRUE((std::same_as<decltype(i), std::size_t&>));
                calls.push_back(static_cast<std::size_t>(i));
            });
            representable.start_and_release(std::move(sender), frontend_receiver<>{&representable});
            EXPECT_EQ(representable.terminals, 1u);
            EXPECT_EQ(representable.result, channel::value);
            EXPECT_EQ(backend.script.task_slots, (std::vector<indirect_state::slot_record>{{false, 5}}));
            EXPECT_EQ(calls, (std::vector<std::size_t>{0, 1, 2, 3, 4}));
        }
        frontend_backend backend;
        contextual_input input{&backend.scheduler, &backend.scheduler};
        input.datum_error = std::make_exception_ptr(datum_capture_error{24});
        frontend_result parallel;
        auto oversized = ex::bulk_unchunked(contextual_source<true>{input}, ex::par, wide, never_called{});
        parallel.start_and_release(std::move(oversized), frontend_receiver<>{&parallel, &input});
        EXPECT_EQ(parallel.terminals, 1u);
        EXPECT_EQ(parallel.result, channel::error);
        EXPECT_TRUE(parallel.rvalue_error);
        ASSERT_TRUE(parallel.error);
        EXPECT_THROW(std::rethrow_exception(parallel.error), std::range_error);
        check_no_routing(backend.script);

        input.child_error = std::make_exception_ptr(child_error{19});
        for (auto terminal : {channel::error, channel::stopped}) {
            input.completes = terminal;
            frontend_result bypass;
            auto sender = ex::bulk_unchunked(contextual_source<true>{input}, ex::par, wide, never_called{});
            bypass.start_and_release(std::move(sender), frontend_receiver<>{&bypass, &input});
            EXPECT_EQ(bypass.terminals, 1u);
            EXPECT_EQ(bypass.result, terminal);
            EXPECT_FALSE(bypass.rvalue_error);
            if (terminal == channel::error) {
                expect_error<child_error>(bypass.error, 19);
                EXPECT_EQ(bypass.child_error_address, &input.child_error);
            } else {
                EXPECT_FALSE(bypass.error);
            }
            check_no_routing(backend.script);
        }
        EXPECT_EQ(input.copies, 0u);
        EXPECT_EQ(input.moves, 0u);
        EXPECT_EQ(input.const_moves, 0u);

        frontend_result one_item;
        unsigned called = 0;
        auto sender = ex::bulk_unchunked(backend.schedule(), ex::seq, wide, [&](auto&& i) -> void {
            EXPECT_TRUE((std::same_as<decltype(i), Wide&>));
            EXPECT_TRUE(i == 0);
            ++called;
            throw callable_error{41};
        });
        one_item.start_and_release(std::move(sender), frontend_receiver<>{&one_item});
        EXPECT_EQ(called, 1u);
        EXPECT_EQ(backend.script.task_slots, (std::vector<indirect_state::slot_record>{{false, 1}}));
        EXPECT_EQ(one_item.terminals, 1u);
        EXPECT_EQ(one_item.result, channel::error);
        EXPECT_TRUE(one_item.rvalue_error);
        expect_error<callable_error>(one_item.error, 41u);
    } else {
        GTEST_SKIP() << "No integral Shape wider than size_t in this mode";
    }
}

TEST(ExecutionTaskSchedulerBulk, FrontendRangeCheckPrecedesCaptureAndOnlyAppliesToRealCount) {
#if defined(__SIZEOF_INT128__)
    using wide_shape = std::conditional_t<
        (std::numeric_limits<std::uint64_t>::digits > std::numeric_limits<std::size_t>::digits),
        std::uint64_t, __uint128_t>;
#else
    using wide_shape = std::uint64_t;
#endif
    check_task_wide_shape<wide_shape>();
}
#endif

template<class Tag, class S, class Shape, class Fn>
auto one_item_bulk(S&& source, Shape shape, Fn work) {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    return Tag{}(std::forward<S>(source), ex::seq, shape, work);
#else
    return ex::__forge_bulk::__make_bulk<Tag>(std::forward<S>(source),
        ex::__forge_bulk::__serial_policy{}, shape, work);
#endif
}

struct stopped_only_source {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler scheduler;

    struct attrs {
        ex::task_scheduler scheduler;
        task_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
        ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept {
            return scheduler;
        }
    };

    attrs get_env() const noexcept { return {scheduler}; }

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept -> ex::completion_signatures<ex::set_stopped_t()> {
        return {};
    }

    template<class R>
    auto connect(R rcvr) const { return ex::connect(ex::just_stopped(), std::move(rcvr)); }
};

struct unused_work {
    template<class... Args>
    void operator()(Args&&...) const noexcept { std::terminate(); }
};

TEST(ExecutionTaskSchedulerBulk, StoppedOnlyChildDoesNotInstantiateStopTranslation) {
    indirect_state script;
    record observations;
    script.out = &observations;
    script.observe_frontend = true;
    const ex::task_scheduler scheduler{recording_scheduler<true>{&script}};
    auto run = [&](auto tag) {
        using token = scheduler_bulk_test::terminal_only_token;
        auto sender = one_item_bulk<decltype(tag)>(stopped_only_source{scheduler}, 5, unused_work{});
        using sigs = ex::completion_signatures<ex::set_stopped_t()>;
        static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), frontend_env<token>>, sigs>);
        frontend_result result;
        result.start_and_release(std::move(sender), frontend_receiver<token>{&result});
        EXPECT_EQ(result.terminals, 1u);
        EXPECT_EQ(result.result, channel::stopped);
        check_no_routing(script);
    };
    run(ex::bulk_chunked);
    run(ex::bulk_unchunked);
}

struct translated_token {
    std::inplace_stop_token token;
    template<class F> using callback_type = std::inplace_stop_callback<F>;

    operator std::inplace_stop_token() const noexcept { return token; }
    bool stop_requested() const noexcept { return token.stop_requested(); }
    bool stop_possible() const noexcept { return token.stop_possible(); }
    bool operator==(const translated_token&) const noexcept = default;
};

// Observe the translated token at the SPI entry, including when the real
// backend uses its policy-free loop rather than a wrapped sender.
struct stop_observing_backend : ts::__backend {
    std::shared_ptr<ts::__backend> wrapped;
    std::size_t count = 0;
    unsigned submissions = 0;
    bool requested = false;

    explicit stop_observing_backend(std::shared_ptr<ts::__backend> backend) noexcept
        : wrapped(std::move(backend)) {}

    const void* __type() const noexcept override { return wrapped->__type(); }
    const void* __scheduler_address() const noexcept override { return wrapped->__scheduler_address(); }
    bool __equals(const void* rhs) const noexcept override { return wrapped->__equals(rhs); }
    ex::forward_progress_guarantee __progress() noexcept override { return wrapped->__progress(); }
    auto __make_stop_cell() const -> std::shared_ptr<ts::__stop::__proxy_stop_cell> override {
        return wrapped->__make_stop_cell();
    }

    void schedule(spi::receiver_proxy& receiver, std::span<std::byte> storage) noexcept override {
        wrapped->schedule(receiver, storage);
    }
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy& receiver,
                               std::span<std::byte>) noexcept override {
        ADD_FAILURE() << "unexpected chunked slot";
        receiver.set_stopped();
    }
    void schedule_bulk_unchunked(std::size_t n, spi::bulk_item_receiver_proxy& receiver,
                                 std::span<std::byte> storage) noexcept override {
        count = n;
        ++submissions;
        const auto token = receiver.try_query<std::inplace_stop_token>(std::get_stop_token);
        requested = token && token->stop_requested();
        wrapped->schedule_bulk_unchunked(n, receiver, storage);
    }
};

TEST(ExecutionTaskSchedulerBulk, FrontendTranslationCellUsesRetainedAllocatorAtConnect) {
    allocation_log allocations;
    using alloc = retained_allocator<std::byte>;
    {
        auto backend = std::make_shared<stop_observing_backend>(
            ts::__make_backend(ex::inline_scheduler{}, alloc{allocations}));
        auto scheduler = ts::__bulk_test_access::__erase(backend);
        contextual_input input{&scheduler, &scheduler};
        std::inplace_stop_source stop;
        stop.request_stop();
        frontend_result result;
        auto sender = one_item_bulk<ex::bulk_unchunked_t>(contextual_source{input}, 0,
            [](int) noexcept { ADD_FAILURE() << "unexpected work"; });
        using receiver_t = frontend_receiver<translated_token>;
        static_assert(std::stoppable_token<translated_token>);
        const receiver_t receiver{&result, &input, {stop.get_token()}};
        allocations.failure = std::make_exception_ptr(stop_cell_error{25});
        try {
            (void)ex::connect(sender, receiver);
            ADD_FAILURE() << "stop-cell allocation should throw";
        } catch (...) {
            expect_error<stop_cell_error>(std::current_exception(), 25);
        }
        EXPECT_EQ(result.terminals, 0u);
        EXPECT_EQ(input.child_env, 0u);
        EXPECT_EQ(backend->submissions, 0u);
        EXPECT_EQ(allocations.attempts, 2u);
        EXPECT_EQ(allocations.allocations, 1u);
        allocations.failure = {};
        using operation = ex::connect_result_t<decltype(sender), receiver_t>;
        std::unique_ptr<operation> op(new operation(ex::connect(std::move(sender), receiver)));
        EXPECT_EQ(allocations.allocations, 2u);
        result.owner = &op;
        result.release = &frontend_result::reset<operation>;
        ex::start(*op);
        EXPECT_FALSE(op);
        EXPECT_EQ(backend->submissions, 1u);
        EXPECT_EQ(backend->count, 1u);
        EXPECT_TRUE(backend->requested);
        EXPECT_EQ(result.terminals, 1u);
        EXPECT_EQ(result.result, channel::value);
        EXPECT_EQ(allocations.releases + 1, allocations.allocations);
    }
    EXPECT_EQ(allocations.allocations, allocations.releases);
}

struct cv_forwarding {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};

struct cv_env {
    int query(cv_forwarding) const& noexcept { return 7; }
    double query(cv_forwarding) const volatile& noexcept { return 2.5; }
};

struct cv_source {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler scheduler;

    ex::task_scheduler get_env() const noexcept { return scheduler; }

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t(decltype(std::declval<const Env&>().query(cv_forwarding{})))> {
        return {};
    }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept {
            ex::set_value(std::move(receiver), ex::get_env(receiver).query(cv_forwarding{}));
        }
    };

    template<ex::receiver R>
    auto connect(R receiver) && noexcept -> operation<R> { return {std::move(receiver)}; }
};

template<class Env, class Value, class Wrong>
struct cv_receiver {
    using receiver_concept = ex::receiver_tag;
    Env* environment;
    Value* observed;

    Env& get_env() const noexcept { return *environment; }
    void set_value(Value&& value) && noexcept { *observed = value; }
    void set_value(Wrong&&) && = delete;
    void set_error(std::exception_ptr&&) && noexcept { ADD_FAILURE() << "unexpected error"; }
    void set_stopped() && noexcept { ADD_FAILURE() << "unexpected stop"; }
};

template<class Value>
struct cv_work {
    void operator()(int, Value& value) const noexcept { ++value; }
};

template<class Value, class Wrong, class Env>
void check_cv_source(Env& environment, Value expected) {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto sender = one_item_bulk<ex::bulk_unchunked_t>(cv_source{scheduler}, 1, cv_work<Value>{});
    using signatures = ex::completion_signatures<ex::set_value_t(Value),
        ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender), Env&>, signatures>);
    Value observed{};
    auto op = ex::connect(std::move(sender), cv_receiver<Env, Value, Wrong>{&environment, &observed});
    ex::start(op);
    EXPECT_EQ(observed, expected);
}

TEST(ExecutionTaskSchedulerBulk, FrontendSignaturesAndConnectionPreserveVolatileEnvironment) {
    const cv_env ordinary;
    volatile cv_env qualified;
    check_cv_source<int, double>(ordinary, 8);
    check_cv_source<double, int>(qualified, 3.5);
}

template<class Tag>
struct tagged_datum_source {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler scheduler;

    ex::task_scheduler get_env() const noexcept { return scheduler; }

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t(Tag&, const int&)> { return {}; }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept {
            Tag tag{};
            const int value = 42;
            ex::set_value(std::move(receiver), tag, value);
        }
    };

    template<ex::receiver R>
    auto connect(R receiver) && noexcept -> operation<R> { return {std::move(receiver)}; }
};

template<class Tag>
struct tagged_datum_receiver {
    using receiver_concept = ex::receiver_tag;
    int* observed;
    void set_value(Tag&&, int&& value) && noexcept { *observed = value; }
    void set_error(std::exception_ptr&&) && noexcept { ADD_FAILURE() << "unexpected error"; }
    void set_stopped() && noexcept { ADD_FAILURE() << "unexpected stop"; }
};

template<class Tag>
struct tagged_datum_work {
    unsigned* calls;
    void operator()(int, Tag&, const int&) const noexcept { ADD_FAILURE() << "datum was not captured"; }
    void operator()(int i, Tag&, int& value) const noexcept {
        EXPECT_EQ(i, 0);
        EXPECT_EQ(value, 42);
        ++*calls;
    }
};

template<class Tag>
void check_tagged_datum() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    unsigned calls = 0;
    int observed = 0;
    auto sender = one_item_bulk<ex::bulk_unchunked_t>(tagged_datum_source<Tag>{scheduler}, 1,
        tagged_datum_work<Tag>{&calls});
    auto op = ex::connect(std::move(sender), tagged_datum_receiver<Tag>{&observed});
    ex::start(op);
    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(observed, 42);
}

TEST(ExecutionTaskSchedulerBulk, FrontendCapturesAllocatorArgAsAnOrdinaryDatum) {
    struct ordinary_tag {};
    check_tagged_datum<ordinary_tag>();
    check_tagged_datum<std::allocator_arg_t>();
}

struct pointer_chunk {
    unsigned* calls;
    void operator()(short&&, short&&) const noexcept { ADD_FAILURE() << "unexpected serial route"; }
    void operator()(int* begin, short& end) const noexcept {
        EXPECT_EQ(begin, nullptr);
        EXPECT_EQ(end, 5);
        ++*calls;
    }
};

TEST(ExecutionTaskSchedulerBulk, FrontendChunkAcceptsLiteralNullPointerConstant) {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    unsigned calls = 0;
    frontend_result result;
    static_assert(!std::is_invocable_v<pointer_chunk&, int, short&>);
    auto sender = one_item_bulk<ex::bulk_chunked_t>(ex::schedule(scheduler), short{5}, pointer_chunk{&calls});
    static_assert(ex::sender_in<decltype(sender), ex::env<>>);
    result.start_and_release(std::move(sender), frontend_receiver<>{&result});
    EXPECT_EQ(calls, 1u);
    EXPECT_EQ(result.terminals, 1u);
    EXPECT_EQ(result.result, channel::value);
}

struct private_path_receiver {
    using receiver_concept = ex::receiver_tag;
    int* result;
    void set_value(int&& value) && noexcept { *result = value; }
    void set_error(std::exception_ptr&&) && noexcept { ADD_FAILURE() << "unexpected bulk error"; }
    void set_stopped() && noexcept { ADD_FAILURE() << "unexpected stop"; }
};

TEST(ExecutionTaskSchedulerBulk, FrontendPolicyFreeOneItemReplay) {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    int result = 0;
    auto source = ex::then(ex::schedule(scheduler), []() noexcept { return 5; });
    auto work = [](auto&& index, int& value) noexcept {
        EXPECT_TRUE((std::same_as<decltype(index), int&>));
        value += index + 1;
    };
    auto sender = ex::__forge_bulk::__make_bulk<ex::bulk_unchunked_t>(
        std::move(source), ex::__forge_bulk::__serial_policy{}, 3, work);
    auto op = ex::connect(std::move(sender), private_path_receiver{&result});
    ex::start(op);
    EXPECT_EQ(result, 11);
}

} // namespace
