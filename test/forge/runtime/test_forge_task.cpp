#include <forge/execution_extensions.hpp>
#include <gtest/gtest.h>
#include "completion_agent.hpp"
#include "operation_destroy.hpp"
#include <forge/scope_exit.hpp>
#include <forge/task.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <execution>
#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L

namespace {

template<class Pred>
bool wait_until(Pred pred) {
    for (int i = 0; i < 200; ++i) {
        if (pred()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

struct task_marker_error {};

struct deref_unique {
    int operator()(std::unique_ptr<int> value) const noexcept {
        return *value;
    }
};

struct pending_state {
    std::atomic<bool> started{false};
    std::atomic<bool> destroyed{false};
};

template<class R>
struct pending_op {
    using operation_state_concept = std::execution::operation_state_tag;

    R rcvr;
    std::shared_ptr<pending_state> state;

    ~pending_op() {
        state->destroyed.store(true, std::memory_order_release);
    }

    void start() & noexcept {
        state->started.store(true, std::memory_order_release);
    }
};

struct pending_sender {
    using sender_concept = std::execution::sender_tag;

    std::shared_ptr<pending_state> state;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t()> {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    auto connect(R r) && -> pending_op<R> {
        return pending_op<R>{std::move(r), std::move(state)};
    }

    template<std::execution::receiver R>
    auto connect(R r) const& -> pending_op<R> {
        return pending_op<R>{std::move(r), state};
    }
};

struct recording_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::atomic<bool>* completed = nullptr;

    template<class... Vs>
    void set_value(Vs&&...) && noexcept {
        completed->store(true, std::memory_order_release);
    }

    template<class E>
    void set_error(E&&) && noexcept {
        completed->store(true, std::memory_order_release);
    }

    void set_stopped() && noexcept {
        completed->store(true, std::memory_order_release);
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }
};

struct error_category_state {
    bool completed = false;
    bool rvalue_error = false;
    std::exception_ptr error;
};

struct error_category_receiver {
    using receiver_concept = std::execution::receiver_tag;

    error_category_state* state;

    template<class... Vs>
    void set_value(Vs&&...) && noexcept {
        state->completed = true;
    }

    void set_error(std::exception_ptr&& error) && noexcept {
        state->error = std::move(error);
        state->rvalue_error = true;
        state->completed = true;
    }

    void set_error(const std::exception_ptr& error) && noexcept {
        state->error = error;
        state->completed = true;
    }

    void set_stopped() && noexcept {
        state->completed = true;
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }
};

struct task_receiver_env {
    std::inplace_stop_token token;
    std::execution::run_loop::scheduler scheduler;
    int* live;

    task_receiver_env(std::inplace_stop_token token,
                      std::execution::run_loop::scheduler scheduler,
                      int* live) noexcept
        : token(token), scheduler(scheduler), live(live) {
        ++*live;
    }

    task_receiver_env(const task_receiver_env&) = delete;
    task_receiver_env(task_receiver_env&&) = delete;

    ~task_receiver_env() { --*live; }

    auto query(std::get_stop_token_t) const noexcept {
        return token;
    }

    auto query(std::execution::get_start_scheduler_t) const noexcept {
        return scheduler;
    }
};

template<bool Borrowed>
struct task_env_receiver : error_category_receiver {
    const task_receiver_env* env;

    decltype(auto) get_env() const noexcept {
        if constexpr (Borrowed) {
            return (*env);
        } else {
            return task_receiver_env{env->token, env->scheduler, env->live};
        }
    }
};

static_assert(!std::is_copy_constructible_v<task_receiver_env>);
static_assert(!std::is_move_constructible_v<task_receiver_env>);
static_assert(std::execution::receiver<task_env_receiver<true>>);
static_assert(std::execution::receiver<task_env_receiver<false>>);
static_assert(std::is_same_v<
    std::execution::env_of_t<task_env_receiver<true>>, const task_receiver_env&>);
static_assert(std::is_same_v<
    std::execution::env_of_t<task_env_receiver<false>>, task_receiver_env>);

template<class T>
forge::task<T> observe_receiver_environment(
    bool* stop_requested, forge::any_scheduler* scheduler) {
    auto token = co_await std::execution::read_env(std::get_stop_token);
    *stop_requested = token.stop_requested();
    *scheduler = co_await std::execution::read_env(
        std::execution::get_start_scheduler);
    if constexpr (std::is_void_v<T>) {
        co_return;
    } else {
        co_return 42;
    }
}

template<class T, bool Borrowed>
void check_receiver_environment_capture() {
    std::execution::run_loop loop;
    std::inplace_stop_source source;
    error_category_state state;
    bool stop_requested = false;
    forge::any_scheduler scheduler;
    int live = 0;

    {
        // External storage remains stable across every receiver move.
        const task_receiver_env env{source.get_token(), loop.get_scheduler(), &live};
        auto op = std::execution::connect(
            observe_receiver_environment<T>(&stop_requested, &scheduler),
            task_env_receiver<Borrowed>{{&state}, &env});
        EXPECT_EQ(live, 1);
        EXPECT_FALSE(state.completed);

        source.request_stop();
        std::execution::start(op);

        EXPECT_TRUE(state.completed);
        EXPECT_FALSE(state.error);
        EXPECT_TRUE(stop_requested);
        EXPECT_EQ(live, 1);
    }
    EXPECT_EQ(live, 0);

    // Query results remain usable after the receiver environment is destroyed.
    error_category_state scheduled;
    auto op = std::execution::connect(
        std::execution::schedule(scheduler), error_category_receiver{&scheduled});
    std::execution::start(op);
    EXPECT_FALSE(scheduled.completed);
    loop.finish();
    loop.run();
    EXPECT_TRUE(scheduled.completed);
    EXPECT_FALSE(scheduled.error);
}

template<class T>
forge::task<T> throwing_task() {
    throw task_marker_error{};
    if constexpr (std::is_void_v<T>) {
        co_return;
    } else {
        co_return 0;
    }
}

template<class R>
struct never_started_op {
    using operation_state_concept = std::execution::operation_state_tag;
    void start() & noexcept {}
};

struct throwing_connect_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(),
            std::execution::set_error_t(std::exception_ptr)> {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    auto connect(R) && -> never_started_op<R> {
        throw std::runtime_error{"connect failed"};
    }
};

struct inline_completion_state {
    bool start_returned = false;
    bool resumed_before_start_returned = false;
};

template<class R>
struct inline_completion_op {
    using operation_state_concept = std::execution::operation_state_tag;

    R rcvr;
    inline_completion_state* state = nullptr;

    void start() & noexcept {
        std::execution::set_value(std::move(rcvr));
        state->start_returned = true;
    }
};

struct inline_completion_sender {
    using sender_concept = std::execution::sender_tag;

    inline_completion_state* state = nullptr;

    template<class Self, class Env = std::execution::env<>>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t()> {
        return {};
    }

    auto get_env() const noexcept -> forge::empty_env {
        return {};
    }

    template<std::execution::receiver R>
    auto connect(R rcvr) && -> inline_completion_op<R> {
        return inline_completion_op<R>{std::move(rcvr), state};
    }
};

// The receiver itself and the promise result are destroyed with the heap op.
struct destroying_completion_state {
    void* operation = nullptr;
    void (*destroy)(void*) noexcept = nullptr;
    int completions = 0;
    int channel = 0;
    int value = 0;
    int live_results = 0;
    bool after_await = false;
};

struct destruction_result {
    destroying_completion_state* state;
    int value = 42;

    explicit destruction_result(destroying_completion_state* state) : state(state) {
        ++state->live_results;
    }
    destruction_result(destruction_result&& other) noexcept
        : state(other.state), value(other.value) {
        ++state->live_results;
    }
    ~destruction_result() { --state->live_results; }
};

struct destroying_task_receiver {
    using receiver_concept = std::execution::receiver_tag;
    destroying_completion_state* state;

    void finish(int channel) && noexcept {
        auto* saved = state;
        auto* operation = saved->operation;
        auto destroy = saved->destroy;
        saved->operation = nullptr;
        destroy(operation);
        // Only external storage is accessed after deleting this receiver.
        EXPECT_EQ(saved->live_results, 0);
        saved->channel = channel;
        ++saved->completions;
    }
    void set_value(destruction_result&& result) && noexcept {
        state->value = result.value;
        EXPECT_EQ(state->live_results, 1);
        std::move(*this).finish(1);
    }
    void set_value() && noexcept { std::move(*this).finish(1); }
    void set_error(std::exception_ptr&& error) && noexcept {
        EXPECT_THROW(std::rethrow_exception(error), task_marker_error);
        std::move(*this).finish(2);
    }
    void set_stopped() && noexcept { std::move(*this).finish(3); }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

template<class T>
forge::task<T> destroying_completion_task(
    destroying_completion_state* state, int channel,
    std::execution::run_loop::scheduler scheduler, bool asynchronous) {
    if (asynchronous) {
        co_await std::execution::schedule(scheduler);
    }
    if (channel == 2) {
        co_await std::execution::just_error(task_marker_error{});
        state->after_await = true;
    }
    if (channel == 3) {
        co_await std::execution::just_stopped();
        state->after_await = true;
    }
    if constexpr (std::is_void_v<T>) {
        co_return;
    } else {
        co_return destruction_result{state};
    }
}

template<class T>
void check_destroying_completions(bool asynchronous) {
    for (int channel : {1, 2, 3}) {
        SCOPED_TRACE(channel);
        std::execution::run_loop loop;
        destroying_completion_state state;
        using operation = decltype(std::execution::connect(
            destroying_completion_task<T>(&state, channel, loop.get_scheduler(), asynchronous),
            destroying_task_receiver{&state}));
        auto* op = new operation(std::execution::connect(
            destroying_completion_task<T>(&state, channel, loop.get_scheduler(), asynchronous),
            destroying_task_receiver{&state}));
        state.operation = op;
        state.destroy = [](void* pointer) noexcept { delete static_cast<operation*>(pointer); };
        std::execution::start(*op);
        if (asynchronous) {
            EXPECT_EQ(state.completions, 0);
            loop.finish();
            std::thread runner{[&loop] { loop.run(); }};
            runner.join();
        }
        EXPECT_EQ(state.operation, nullptr);
        EXPECT_EQ(state.completions, 1);
        EXPECT_EQ(state.channel, channel);
        EXPECT_EQ(state.live_results, 0);
        EXPECT_FALSE(state.after_await);
        if constexpr (!std::is_void_v<T>) {
            if (channel == 1) EXPECT_EQ(state.value, 42);
        }
    }
}

struct stopped_task_state {
    void* operation = nullptr;
    void (*destroy)(void*) noexcept = nullptr;
    int completions = 0;
    int channel = 0;
    int live_frames = 0;
    int after_await = 0;
};

struct stopped_frame_guard {
    stopped_task_state* state;
    explicit stopped_frame_guard(stopped_task_state* state) : state(state) {
        ++state->live_frames;
    }
    ~stopped_frame_guard() { --state->live_frames; }
};

struct stopped_task_receiver {
    using receiver_concept = std::execution::receiver_tag;
    stopped_task_state* state;
    void finish(int channel) noexcept {
        auto* saved = state;
        ++saved->completions;
        saved->channel = channel;
        if (auto destroy = saved->destroy) {
            auto* operation = std::exchange(saved->operation, nullptr);
            destroy(operation);
        }
    }
    template<class... Vs> void set_value(Vs&&...) && noexcept { finish(1); }
    void set_error(std::exception_ptr) && noexcept { finish(2); }
    void set_stopped() && noexcept { finish(3); }
    auto get_env() const noexcept -> forge::empty_env { return {}; }
};

template<class T>
forge::task<T> stopped_source_task(stopped_task_state* state, int source,
    forge::bounded_channel<int>* channel,
    std::execution::run_loop::scheduler scheduler, bool asynchronous) {
    stopped_frame_guard guard{state};
    if (asynchronous) co_await std::execution::schedule(scheduler);
    if (source == 0) {
        co_await std::execution::just_stopped();
    } else if (source == 1) {
        (void)co_await channel->async_recv();
    } else {
        co_await stopped_source_task<int>(state, 0, channel, scheduler, false);
    }
    ++state->after_await;
    if constexpr (std::is_void_v<T>) {
        co_return;
    } else {
        co_return 42;
    }
}

template<class T>
void check_stopped_sources() {
    for (int source : {0, 1, 2}) {
        for (bool asynchronous : {false, true}) {
            for (bool destroy_in_completion : {false, true}) {
                SCOPED_TRACE(source);
                SCOPED_TRACE(asynchronous);
                SCOPED_TRACE(destroy_in_completion);
                forge::bounded_channel<int> channel{1};
                channel.close();
                std::execution::run_loop loop;
                stopped_task_state state;
                using operation = std::execution::connect_result_t<forge::task<T>, stopped_task_receiver>;
                auto* op = new operation(std::execution::connect(
                    stopped_source_task<T>(&state, source, &channel, loop.get_scheduler(), asynchronous),
                    stopped_task_receiver{&state}));
                state.operation = op;
                if (destroy_in_completion) {
                    state.destroy = [](void* p) noexcept { delete static_cast<operation*>(p); };
                }
                std::execution::start(*op);
                if (asynchronous) {
                    EXPECT_EQ(state.completions, 0);
                    loop.finish();
                    std::thread runner{[&loop] { loop.run(); }};
                    runner.join();
                }
                EXPECT_EQ(state.completions, 1);
                EXPECT_EQ(state.channel, 3);
                EXPECT_EQ(state.after_await, 0);
                if (destroy_in_completion) {
                    EXPECT_EQ(state.operation, nullptr);
                } else {
                    // Stopped skips final_suspend: the owner still owns the
                    // abandoned frame and all locals at the awaiting point.
                    EXPECT_EQ(state.live_frames, source == 2 ? 2 : 1);
                    delete op;
                }
                EXPECT_EQ(state.live_frames, 0);
            }
        }
    }
}

// A coroutine parameter lives until frame destruction. Locals unwind earlier
// on value and error, but a stopped await leaves the coroutine suspended.
struct task_trace {
    std::string events;
    forge::bounded_channel<int> input{1};
    std::inplace_stop_source stop;

    void record(const char* event) noexcept {
        if (!events.empty()) events += ' ';
        events += event;
    }
};

template<class T, class Parameter>
forge::task<T> trace_task(task_trace& trace, bool fail, Parameter) {
    trace.record("enter");
    forge::scope_exit local{[&]() noexcept {
        trace.record(std::uncaught_exceptions() ? "unwind" : "leave");
    }};
    int value = co_await trace.input.async_recv();
    trace.record("resume");
    if (fail) throw task_marker_error{};
    if constexpr (std::is_void_v<T>) co_return;
    else co_return value;
}

struct trace_receiver {
    using receiver_concept = std::execution::receiver_tag;
    task_trace* trace;
    forge_test::destroy_context_base* dispose;

    auto get_env() const noexcept {
        return std::execution::prop(std::get_stop_token, trace->stop.get_token());
    }
    void finish(const char* result) noexcept {
        auto* saved = trace;
        saved->record(result);
        if (dispose) dispose->destroy();
        // The receiver can be gone. The trace belongs to the caller.
        saved->record("return");
    }
    void set_value() && noexcept { finish("value"); }
    void set_value(int value) && noexcept {
        EXPECT_EQ(value, 42);
        finish("value");
    }
    void set_error(std::exception_ptr error) && noexcept {
        EXPECT_THROW(std::rethrow_exception(error), task_marker_error);
        finish("error");
    }
    void set_stopped() && noexcept { finish("stop"); }
};

enum class input_action { send, fail, close, cancel };
enum class input_time { unconnected, unstarted, ready, waiting, worker };

template<class T>
void drive_task(task_trace& trace, input_time when, input_action action, bool destroy_inside) {
    auto task = trace_task<T>(trace, action == input_action::fail,
        forge::scope_exit{[&]() noexcept { trace.record("release"); }});
    if (when == input_time::unconnected) return;

    using op = std::execution::connect_result_t<forge::task<T>, trace_receiver>;
    bool disposed = false;
    forge_test::operation_destroy_context<op> storage{&disposed};
    storage.emplace_from([&] {
        return std::execution::connect(std::move(task),
            trace_receiver{&trace, destroy_inside ? &storage : nullptr});
    });
    EXPECT_TRUE(trace.events.empty());
    if (when == input_time::unstarted) return;

    auto complete = [&] {
        if (action == input_action::close) trace.input.close();
        else if (action == input_action::cancel) EXPECT_TRUE(trace.stop.request_stop());
        else EXPECT_TRUE(trace.input.try_send(42));
    };
    if (when == input_time::ready) complete();
    std::execution::start(storage.get());
    if (when != input_time::ready) EXPECT_EQ(trace.events, "enter");
    if (when == input_time::waiting) complete();
    if (when == input_time::worker) std::thread{complete}.join();
    EXPECT_EQ(disposed, destroy_inside);
}

template<class T>
void check_task_lifetimes() {
    using enum input_action;
    using enum input_time;
    auto observe = [](input_time when, input_action action, bool destroy_inside) {
        task_trace trace;
        trace.events.reserve(64);
        drive_task<T>(trace, when, action, destroy_inside);
        return trace.events;
    };

    EXPECT_EQ(observe(unconnected, send, false), "release");
    EXPECT_EQ(observe(unstarted, send, false), "release");
    for (auto when : {ready, waiting, worker}) {
        SCOPED_TRACE(static_cast<int>(when));
        EXPECT_EQ(observe(when, send, true), "enter resume leave value release return");
        EXPECT_EQ(observe(when, send, false), "enter resume leave value return release");
        EXPECT_EQ(observe(when, fail, true), "enter resume unwind error release return");
        EXPECT_EQ(observe(when, fail, false), "enter resume unwind error return release");
        for (auto stop : {close, cancel}) {
            SCOPED_TRACE(static_cast<int>(stop));
            EXPECT_EQ(observe(when, stop, true), "enter stop leave release return");
            EXPECT_EQ(observe(when, stop, false), "enter stop return leave release");
        }
    }
}

TEST(TaskTest, ValueTaskSeparatesLocalAndParameterDestruction) {
    check_task_lifetimes<int>();
}

TEST(TaskTest, VoidTaskSeparatesLocalAndParameterDestruction) {
    check_task_lifetimes<void>();
}

} // namespace

TEST(TaskTest, ValueTaskAbandonsStoppedAwaitAndCompletesExactlyOnce) {
    check_stopped_sources<int>();
}

TEST(TaskTest, VoidTaskAbandonsStoppedAwaitAndCompletesExactlyOnce) {
    check_stopped_sources<void>();
}

forge::task<int> simple_task() {
    co_return 42;
}

forge::task<int> await_early_completion_task(
    forge_test::completion_agent_state* state,
    forge_test::completion_kind kind, bool* after_await) {
    try {
        co_await forge_test::early_completion_sender{state, kind};
        *after_await = true;
    } catch (...) {
    }
    state->resumed_on = std::this_thread::get_id();
    ++state->resumptions;
    co_return 7;
}

forge::task<int> await_just_task() {
    auto value = co_await std::execution::just(41);
    co_return value + 1;
}

forge::task<int> await_move_only_lvalue_sender_task() {
    auto sndr = std::execution::just(std::make_unique<int>(53))
        | std::execution::then(deref_unique{});
    auto value = co_await std::move(sndr);
    co_return value;
}

forge::task<void> void_task(int* result) {
    *result = 77;
    co_return;
}

forge::task<int> await_run_loop_task(
    std::execution::run_loop::scheduler scheduler,
    std::atomic<int>* phase) {
    phase->store(1, std::memory_order_release);
    co_await std::execution::schedule(scheduler);
    phase->store(2, std::memory_order_release);
    co_return 99;
}

forge::task<int> await_thread_pool_task(
    forge::static_thread_pool::scheduler scheduler, bool* after_await = nullptr) {
    co_await std::execution::schedule(scheduler);
    if (after_await) *after_await = true;
    co_return 123;
}

forge::task<int> await_error_task(bool* after_await) {
    co_await std::execution::just_error(task_marker_error{});
    *after_await = true;
    co_return 1;
}

forge::task<int> await_stopped_task(bool* after_await) {
    co_await std::execution::just_stopped();
    *after_await = true;
    co_return 1;
}

forge::task<void> await_inline_completion_task(inline_completion_state* state) {
    co_await inline_completion_sender{state};
    state->resumed_before_start_returned = !state->start_returned;
}

forge::task<void> await_pending_task(std::shared_ptr<pending_state> state) {
    co_await pending_sender{std::move(state)};
}

forge::task<int> await_throwing_connect_task(bool* after_await) {
    co_await throwing_connect_sender{};
    *after_await = true;
    co_return 1;
}

// task<T> supports throwing-move T: __complete hands the stored result to
// the receiver by reference, and receivers that materialize the value (e.g.
// sync_wait) do so inside their own try/catch, routing a throw to the error
// channel. The move allowance below lets the co_return-to-variant move
// succeed and makes the receiver-side move throw.
struct throwing_move_result {
    explicit throwing_move_result(int allowed) noexcept
        : moves_allowed(allowed) {}

    throwing_move_result(throwing_move_result&& other)
        : moves_allowed(other.moves_allowed - 1) {
        if (other.moves_allowed <= 0) {
            throw task_marker_error{};
        }
    }

    throwing_move_result(const throwing_move_result&) = delete;
    auto operator=(const throwing_move_result&)
        -> throwing_move_result& = delete;
    auto operator=(throwing_move_result&&)
        -> throwing_move_result& = delete;

    int moves_allowed;
};

forge::task<std::thread::id> await_scope_join_task(
    std::execution::simple_counting_scope* scope) {
    co_await scope->join();
    co_return std::this_thread::get_id();
}

forge::task<void> await_scope_join_record_thread_task(
    std::execution::simple_counting_scope* scope,
    std::atomic<std::thread::id>* resumed_on) {
    co_await scope->join();
    resumed_on->store(std::this_thread::get_id(), std::memory_order_release);
}

TEST(TaskTest, ReceiverDestroysValueOperationSynchronously) {
    check_destroying_completions<destruction_result>(false);
}

TEST(TaskTest, ReceiverDestroysVoidOperationSynchronously) {
    check_destroying_completions<void>(false);
}

TEST(TaskTest, ReceiverDestroysValueOperationOnRunLoop) {
    check_destroying_completions<destruction_result>(true);
}

TEST(TaskTest, ReceiverDestroysVoidOperationOnRunLoop) {
    check_destroying_completions<void>(true);
}

TEST(TaskTest, IntTask) {
    auto t = simple_task();
    auto result = forge::sync_wait(std::move(t));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(TaskTest, CoAwaitJustStillWorks) {
    auto result = forge::sync_wait(await_just_task());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(TaskTest, InlineSenderResumesAfterStartReturns) {
    inline_completion_state state;

    auto result = forge::sync_wait(await_inline_completion_task(&state));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(state.start_returned);
    EXPECT_FALSE(state.resumed_before_start_returned);
}

TEST(TaskTest, EarlyCrossThreadCompletionKeepsCompletionAgent) {
    for (auto kind : {forge_test::completion_kind::value,
                      forge_test::completion_kind::error,
                      forge_test::completion_kind::stopped}) {
        forge_test::completion_agent_state state;
        bool after_await = false;
        auto result = forge::sync_wait(
            await_early_completion_task(&state, kind, &after_await));
        EXPECT_EQ(after_await, kind == forge_test::completion_kind::value);
        if (kind == forge_test::completion_kind::stopped) {
            EXPECT_EQ(state.resumptions, 0);
        } else {
            EXPECT_EQ(state.resumed_on, state.completed_on);
            EXPECT_NE(state.resumed_on, std::this_thread::get_id());
            EXPECT_EQ(state.resumptions, 1);
        }
        EXPECT_EQ(result.has_value(), kind != forge_test::completion_kind::stopped);
    }
}

TEST(TaskTest, CoAwaitNonCopyableLvalueSenderRequiresMove) {
    auto result = forge::sync_wait(await_move_only_lvalue_sender_task());
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 53);
}

TEST(TaskTest, VoidTask) {
    int val = 0;
    auto t = void_task(&val);
    forge::sync_wait(std::move(t));
    EXPECT_EQ(val, 77);
}

TEST(TaskTest, CoAwaitRunLoopSuspendsUntilLoopRuns) {
    std::execution::run_loop loop;
    std::atomic<int> phase{0};
    std::atomic<bool> completed{false};
    std::optional<std::tuple<int>> result;
    std::exception_ptr failure;

    auto task = await_run_loop_task(loop.get_scheduler(), &phase);
    std::thread waiter{[&] {
        try {
            result = forge::sync_wait(std::move(task));
            completed.store(true, std::memory_order_release);
        } catch (...) {
            failure = std::current_exception();
            completed.store(true, std::memory_order_release);
        }
    }};

    ASSERT_TRUE(wait_until([&] {
        return phase.load(std::memory_order_acquire) == 1;
    }));
    EXPECT_FALSE(completed.load(std::memory_order_acquire));

    std::thread runner{[&] { loop.run(); }};
    ASSERT_TRUE(wait_until([&] {
        return phase.load(std::memory_order_acquire) == 2;
    }));
    loop.finish();
    runner.join();
    waiter.join();

    if (failure) {
        std::rethrow_exception(failure);
    }
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 99);
}

TEST(TaskTest, CoAwaitStaticThreadPoolResumesAsynchronously) {
    forge::static_thread_pool pool{1};

    auto result = forge::sync_wait(
        await_thread_pool_task(pool.get_scheduler()));
    pool.wait();

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 123);
}

TEST(TaskTest, ReceiverStopTokenReachesAwaitedSender) {
    forge::static_thread_pool pool{1};
    std::inplace_stop_source source;
    source.request_stop();
    auto env = std::execution::env{
        std::execution::prop(
            std::get_stop_token_t{}, source.get_token())};

    bool after_await = false;
    auto result = forge::sync_wait(
        std::execution::write_env(
            await_thread_pool_task(pool.get_scheduler(), &after_await), env));
    pool.wait();

    EXPECT_FALSE(result.has_value());
    EXPECT_FALSE(after_await);
}

TEST(TaskTest, ValueTaskCapturesBorrowedNoncopyableEnvironment) {
    check_receiver_environment_capture<int, true>();
}

TEST(TaskTest, VoidTaskCapturesBorrowedNoncopyableEnvironment) {
    check_receiver_environment_capture<void, true>();
}

TEST(TaskTest, ValueTaskCapturesOwnedImmovableEnvironment) {
    check_receiver_environment_capture<int, false>();
}

TEST(TaskTest, VoidTaskCapturesOwnedImmovableEnvironment) {
    check_receiver_environment_capture<void, false>();
}

TEST(TaskTest, ConnectingMovedFromTaskThrows) {
    auto empty = simple_task();
    auto live = std::move(empty);

    EXPECT_THROW(
        (void)forge::sync_wait(std::move(empty)),
        std::logic_error);

    auto result = forge::sync_wait(std::move(live));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(TaskTest, CoAwaitErrorPropagates) {
    bool after_await = false;
    EXPECT_THROW((void)forge::sync_wait(await_error_task(&after_await)), task_marker_error);
    EXPECT_FALSE(after_await);
}

TEST(TaskTest, ValueTaskDeliversStoredErrorAsRvalue) {
    error_category_state state;
    auto op = std::execution::connect(
        throwing_task<int>(), error_category_receiver{&state});

    std::execution::start(op);

    ASSERT_TRUE(state.completed);
    EXPECT_TRUE(state.rvalue_error);
    ASSERT_TRUE(state.error);
    EXPECT_THROW(std::rethrow_exception(state.error), task_marker_error);
}

TEST(TaskTest, VoidTaskDeliversStoredErrorAsRvalue) {
    error_category_state state;
    auto op = std::execution::connect(
        throwing_task<void>(), error_category_receiver{&state});

    std::execution::start(op);

    ASSERT_TRUE(state.completed);
    EXPECT_TRUE(state.rvalue_error);
    ASSERT_TRUE(state.error);
    EXPECT_THROW(std::rethrow_exception(state.error), task_marker_error);
}

TEST(TaskTest, CoAwaitStoppedPropagates) {
    bool after_await = false;
    auto result = forge::sync_wait(await_stopped_task(&after_await));

    EXPECT_FALSE(result.has_value());
    EXPECT_FALSE(after_await);
}

TEST(TaskTest, CoAwaitThrowingConnectPropagatesException) {
    bool after_await = false;
    EXPECT_THROW(
        (void)forge::sync_wait(await_throwing_connect_task(&after_await)),
        std::runtime_error);
    EXPECT_FALSE(after_await);
}

TEST(TaskTest, CoAwaitDrainedScopeJoinCompletesInsideTask) {
    std::execution::simple_counting_scope scope;

    auto result = forge::sync_wait(await_scope_join_task(&scope));

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), std::this_thread::get_id());
}

TEST(TaskTest, CoAwaitPendingScopeJoinResumesOnStartScheduler) {
    std::execution::simple_counting_scope scope;
    auto token = scope.get_token();
    using association_t = decltype(token.try_associate());
    auto assoc = std::make_shared<std::optional<association_t>>(
        token.try_associate());
    ASSERT_TRUE(assoc->has_value());

    std::thread releaser{[assoc] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        assoc->reset();
    }};

    // sync_wait's environment advertises its run_loop as the start
    // scheduler; the task forwards it, so join's completion must hop back
    // onto the loop drained by this thread instead of resuming the
    // coroutine on the releasing thread.
    auto result = forge::sync_wait(await_scope_join_task(&scope));
    releaser.join();

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), std::this_thread::get_id());
}

TEST(TaskTest, ScopeJoinWithoutStartSchedulerFallsBackToInlineCompletion) {
    std::execution::simple_counting_scope scope;
    auto token = scope.get_token();
    using association_t = decltype(token.try_associate());
    auto assoc = std::make_shared<std::optional<association_t>>(
        token.try_associate());
    ASSERT_TRUE(assoc->has_value());

    std::atomic<bool> completed{false};
    std::atomic<std::thread::id> resumed_on{};

    auto task = await_scope_join_record_thread_task(&scope, &resumed_on);
    auto op = std::execution::connect(
        std::move(task), recording_receiver{&completed});
    std::execution::start(op);
    EXPECT_FALSE(completed.load(std::memory_order_acquire));

    std::atomic<std::thread::id> releaser_id{};
    std::thread releaser{[&] {
        releaser_id.store(
            std::this_thread::get_id(), std::memory_order_release);
        assoc->reset();
    }};
    releaser.join();

    // recording_receiver has an empty environment, so the task supplies the
    // inline fallback scheduler and the join completion stays on the thread
    // that released the last association.
    EXPECT_TRUE(completed.load(std::memory_order_acquire));
    EXPECT_EQ(
        resumed_on.load(std::memory_order_acquire),
        releaser_id.load(std::memory_order_acquire));
}

TEST(TaskTest, ThrowingMoveResultRoutesToErrorChannel) {
    auto make = [](int allowed) -> forge::task<throwing_move_result> {
        co_return throwing_move_result{allowed};
    };

    // Allowance 1: the move into the promise variant succeeds, the move
    // inside sync_wait's receiver throws and lands in the error channel.
    EXPECT_THROW(
        (void)forge::sync_wait(make(1)),
        task_marker_error);

    // A generous allowance completes normally, proving task<T> accepts and
    // delivers potentially-throwing-move result types.
    auto result = forge::sync_wait(make(8));
    ASSERT_TRUE(result.has_value());
    EXPECT_GE(std::get<0>(*result).moves_allowed, 0);
}

TEST(TaskTest, DestroyingStartedTaskDestroysAwaitedOperation) {
    auto state = std::make_shared<pending_state>();
    std::atomic<bool> completed{false};

    {
        auto task = await_pending_task(state);
        auto op = std::execution::connect(std::move(task), recording_receiver{&completed});
        std::execution::start(op);

        EXPECT_TRUE(state->started.load(std::memory_order_acquire));
        EXPECT_FALSE(completed.load(std::memory_order_acquire));
    }

    EXPECT_TRUE(state->destroyed.load(std::memory_order_acquire));
    EXPECT_FALSE(completed.load(std::memory_order_acquire));
}

#else
TEST(TaskTest, CoroutinesNotAvailable) {
    GTEST_SKIP() << "C++20 coroutines not available on this toolchain";
}
#endif
