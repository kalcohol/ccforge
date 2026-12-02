// Shared fixtures of the HELDOUT-B part E2 controls (stage 2 qualification).
//
// Seam mapping (OWNER-RULINGS-E2-I2A, general rule for private seams):
//   backend seam  -> __forge_task_scheduler::__bulk_test_access (a friend the
//                    library declares and the test defines) reads the backend
//                    of a real task_scheduler; the slots are then called
//                    through the public base spi::parallel_scheduler_backend.
//   k seam        -> __forge_task_scheduler::__backend_for<Sch, Alloc, Config>
//                    with Config::__chunk_size, erased with __erase.
//   proxy env hook-> the exposition-only virtual __query_env of receiver_proxy.
#pragma once

#include <execution>

#include <gtest/gtest.h>

#include "native_policy_config.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace std::execution::__forge_task_scheduler {

struct __bulk_test_access {
    static task_scheduler __erase(std::shared_ptr<__backend> backend) noexcept {
        task_scheduler scheduler{inline_scheduler{}};
        scheduler.__backend_ = std::move(backend);
        return scheduler;
    }
    static std::shared_ptr<parallel_scheduler_replacement::parallel_scheduler_backend>
    __backend_of(const task_scheduler& scheduler) noexcept {
        return scheduler.__backend_;
    }
};

} // namespace std::execution::__forge_task_scheduler

namespace q2e2 {

namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;
namespace tsd = ex::__forge_task_scheduler;

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
inline constexpr bool pg_on = true;
#else
inline constexpr bool pg_on = false;
#endif

// The number of calls of the global allocation functions made by `body`, or
// nullopt where a sanitizer owns those functions or MSVC checked iterators allocate. Defined in the one
// translation unit that includes the repository's global allocation probe.
std::optional<std::size_t> global_allocations(const std::function<void()>& body);

inline constexpr std::size_t MAX = (std::numeric_limits<std::size_t>::max)();
using E0 = ex::env<>;
using TD = decltype(ex::get_completion_domain<ex::set_value_t>(std::declval<const ex::task_scheduler&>()));
using Est = decltype(ex::prop(std::get_stop_token, std::inplace_stop_token{}));
using interval = std::pair<std::size_t, std::size_t>;

enum class chan { none, value, error, stopped };

// ---- A test-driven agent: one thread that runs what the test hands it. ----
class agent {
    std::mutex mutex_;
    std::condition_variable cv_;
    std::function<void()> job_;
    bool busy_ = false;
    bool quit_ = false;
    std::thread thread_;

    void loop() {
        std::unique_lock lock(mutex_);
        for (;;) {
            cv_.wait(lock, [&] { return quit_ || job_; });
            if (!job_) return;
            auto job = std::exchange(job_, nullptr);
            lock.unlock();
            job();
            job = nullptr;
            lock.lock();
            busy_ = false;
            cv_.notify_all();
        }
    }

public:
    agent() : thread_([this] { loop(); }) {}
    ~agent() {
        {
            std::lock_guard lock(mutex_);
            quit_ = true;
        }
        cv_.notify_all();
        thread_.join();
    }
    void post(std::function<void()> job) {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [&] { return !busy_; });
        job_ = std::move(job);
        busy_ = true;
        cv_.notify_all();
    }
    void wait() {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [&] { return !busy_; });
    }
    void call(std::function<void()> job) {
        post(std::move(job));
        wait();
    }
    std::thread::id id() const noexcept { return thread_.get_id(); }
};

// ---- One synchronized, ordered event log. ----
struct event {
    std::string what; // execute-enter, execute-exit, terminal, or a fixture note
    std::size_t b = 0, e = 0;
    chan kind = chan::none;
    std::thread::id agent;
    std::exception_ptr error;
};

struct oplog {
    mutable std::mutex mutex;
    std::vector<event> events;

    void add(event ev) {
        ev.agent = std::this_thread::get_id();
        std::lock_guard lock(mutex);
        events.push_back(std::move(ev));
    }
    void note(const char* what) { add({what}); }
    std::vector<event> snapshot() const {
        std::lock_guard lock(mutex);
        return events;
    }
    std::vector<interval> entered() const {
        std::vector<interval> out;
        for (auto& ev : snapshot())
            if (ev.what == "execute-enter") out.emplace_back(ev.b, ev.e);
        return out;
    }
    std::size_t count(const std::string& what) const {
        std::size_t n = 0;
        for (auto& ev : snapshot()) n += ev.what == what;
        return n;
    }
    std::ptrdiff_t index_of(const std::string& what) const {
        auto all = snapshot();
        for (std::size_t i = 0; i < all.size(); ++i)
            if (all[i].what == what) return static_cast<std::ptrdiff_t>(i);
        return -1;
    }
    event terminal() const {
        for (auto& ev : snapshot())
            if (ev.what == "terminal") return ev;
        return {};
    }
};

// Exactly one terminal of the stated kind; every execute-exit precedes it;
// nothing is logged after it.
inline void expect_one_terminal(const oplog& log, chan kind) {
    auto all = log.snapshot();
    std::size_t terminals = 0, enters = 0, exits = 0;
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i].what == "execute-enter") ++enters;
        if (all[i].what == "execute-exit") ++exits;
        if (all[i].what == "terminal") {
            ++terminals;
            EXPECT_EQ(all[i].kind, kind);
            EXPECT_EQ(enters, exits) << "an execute was still open at the terminal";
            EXPECT_EQ(i + 1, all.size()) << "an event follows the terminal: " << all.back().what;
        }
    }
    EXPECT_EQ(terminals, 1u);
}

// The chunk rule of B-E2-02 (T5 E-2, J-T5-4): nonempty, adjacent, ascending
// intervals that cover [0, n). With k the length of the first, 1 <= k <= n,
// every interval but the last has length k, the last has 0 < length <= k,
// and there are n / k + (n % k != 0) of them.
inline void expect_chunk_rule(const std::vector<interval>& got, std::size_t n) {
    if (n == 0) {
        EXPECT_TRUE(got.empty());
        return;
    }
    ASSERT_FALSE(got.empty());
    ASSERT_LT(got.front().first, got.front().second);
    const auto k = got.front().second - got.front().first;
    ASSERT_GE(k, 1u);
    ASSERT_LE(k, n);
    ASSERT_EQ(got.size(), n / k + (n % k != 0));
    std::size_t next = 0;
    for (std::size_t i = 0; i < got.size(); ++i) {
        EXPECT_EQ(got[i].first, next);
        ASSERT_LT(got[i].first, got[i].second);
        const auto length = got[i].second - got[i].first;
        if (i + 1 != got.size()) {
            EXPECT_EQ(length, k);
        } else {
            EXPECT_EQ(length, n - k * (got.size() - 1));
            EXPECT_LE(length, k);
        }
        next = got[i].second;
    }
    EXPECT_EQ(next, n);
}

// B-E2-02: the slot arithmetic for whatever chunk size the slot chose.
inline void expect_slot_arithmetic(const oplog& log, bool chunked, std::size_t n) {
    const auto got = log.entered();
    if (!chunked) {
        ASSERT_EQ(got.size(), n);
        for (std::size_t i = 0; i < n; ++i) EXPECT_EQ(got[i], interval(i, i + 1));
        return;
    }
    expect_chunk_rule(got, n);
}

// ---- Exceptions with a recognizable payload (no pointer identity across a rethrow). ----
struct tagged_logic : std::logic_error {
    int serial;
    tagged_logic(const char* what, int id) : std::logic_error(what), serial(id) {}
};
struct tagged_alloc : std::bad_alloc {
    int serial;
    explicit tagged_alloc(int id) noexcept : serial(id) {}
};
struct tagged_range : std::out_of_range {
    int serial;
    tagged_range(const char* what, int id) : std::out_of_range(what), serial(id) {}
};

template<class Error>
void expect_payload(const std::exception_ptr& error, int serial, const char* what = nullptr) {
    ASSERT_TRUE(error);
    try {
        std::rethrow_exception(error);
    } catch (const Error& caught) {
        EXPECT_EQ(caught.serial, serial);
        if (what) EXPECT_STREQ(caught.what(), what);
    } catch (...) {
        ADD_FAILURE() << "the exception was converted to another type";
    }
}

// The address of the exception object, or null. A rethrow may copy the object
// (MSVC), so the address is an identity only where the callers say so.
inline const void* caught_address(const std::exception_ptr& error) {
    if (!error) return nullptr;
    try {
        std::rethrow_exception(error);
    } catch (const std::exception& caught) {
        return &caught;
    } catch (...) {
        return nullptr;
    }
}

// ---- RecProxy: the public recording proxy. ----
struct RecProxy final : spi::bulk_item_receiver_proxy {
    oplog* log;
    bool answer = false;                   // false: "no token"
    std::inplace_stop_token token{};       // the engaged answer
    mutable std::atomic<unsigned> answered_none{0}, answered_token{0};
    std::function<void(std::size_t, std::size_t)> in_execute;
    std::function<void()> at_terminal;     // runs at terminal entry; may destroy *this

    explicit RecProxy(oplog& out) noexcept : log(&out) {}

    void execute(std::size_t b, std::size_t e) noexcept override {
        log->add({"execute-enter", b, e});
        if (in_execute) in_execute(b, e);
        log->add({"execute-exit", b, e});
    }

    bool __query_env(std::inplace_stop_token& out) const noexcept override {
        if (!answer) {
            ++answered_none;
            return false;
        }
        ++answered_token;
        out = token;
        return true;
    }

    void finish(chan kind, std::exception_ptr error) noexcept {
        log->add({"terminal", 0, 0, kind, {}, std::move(error)});
        // Move the action out: it may release this proxy.
        if (auto action = std::move(at_terminal)) action();
    }
    void set_value() noexcept override { finish(chan::value, {}); }
    void set_error(std::exception_ptr error) noexcept override { finish(chan::error, std::move(error)); }
    void set_stopped() noexcept override { finish(chan::stopped, {}); }
};

inline void call_slot(spi::parallel_scheduler_backend& backend, bool chunked, std::size_t n,
                      spi::bulk_item_receiver_proxy& proxy, std::span<std::byte> span) noexcept {
    if (chunked) backend.schedule_bulk_chunked(n, proxy, span);
    else backend.schedule_bulk_unchunked(n, proxy, span);
}

template<std::size_t K>
struct fixed_k : tsd::__bulk_config {
    static std::size_t __chunk_size(std::size_t) noexcept { return K; }
};

// ---- The wrapped scheduler's world: resource, counters, RecW record, WTerm script. ----
enum class resource { inline_, queue, two_agent };
enum class wmode { run, park, fail_early };

struct request_info {
    bool bulk_tag = false, chunked_tag = false;
    bool rvalue = false;        // the handler's Sndr is a non-const non-reference
    bool policy_par = false;    // the policy's type is parallel_policy
    bool policy_const = false;
    const void* policy_address = nullptr;
    bool shape_size_t = false;
    std::size_t shape = 0;
};

struct parked_base {
    virtual void run(std::size_t i) noexcept = 0;
    virtual void finish(chan kind, std::exception_ptr error = {}) noexcept = 0;
    virtual std::inplace_stop_token token() const noexcept = 0;

protected:
    ~parked_base() = default;
};

struct world {
    resource res = resource::inline_;
    int id = 0;
    std::atomic<unsigned> schedules{0}, enqueues{0};
    std::deque<std::function<void()>> items; // the queue resource's pending items
    oplog log;

    // RecW record.
    unsigned v_bulk = 0, v_chunked = 0, v_unchunked = 0;
    std::vector<request_info> requests;

    // WTerm script.
    wmode mode = wmode::run;
    std::vector<std::size_t> early;   // indices run before a fail-early completion
    std::exception_ptr early_error;   // empty: stopped
    std::exception_ptr handler_throw;
    std::exception_ptr connect_throw;
    unsigned wterm_starts = 0;
    unsigned bracket_schedules = 0, bracket_enqueues = 0;
    std::optional<std::inplace_stop_token> start_token;
    parked_base* parked = nullptr;

    // The records are reserved up front, so that a short run of the fixture
    // itself makes no global allocation inside a measured window.
    world() {
        log.events.reserve(256);
        requests.reserve(8);
    }

    unsigned requests_total() const { return v_bulk + v_chunked + v_unchunked; }
};

template<class D = ex::default_domain>
struct WSch {
    using scheduler_concept = ex::scheduler_tag;
    world* w;

    struct sender {
        using sender_concept = ex::sender_tag;
        world* w;

        template<class R>
        struct operation {
            using operation_state_concept = ex::operation_state_tag;
            world* w;
            R receiver;
            void start() & noexcept {
                if (w->res == resource::inline_) {
                    ex::set_value(std::move(receiver));
                } else {
                    ++w->enqueues;
                    w->items.push_back([this] { ex::set_value(std::move(receiver)); });
                }
            }
        };

        template<class Self, class Env>
        static constexpr auto get_completion_signatures() noexcept
            -> ex::completion_signatures<ex::set_value_t()> { return {}; }
        template<ex::receiver R>
        auto connect(R receiver) const noexcept -> operation<R> { return {w, std::move(receiver)}; }
        WSch get_env() const noexcept { return {w}; }
    };

    sender schedule() const noexcept {
        ++w->schedules;
        return {w};
    }
    template<class... Envs>
    WSch query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept { return *this; }
    template<class... Envs>
    D query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const WSch&) const noexcept = default;
};

// A type with a non-explicit noexcept conversion to exception_ptr (B-E2-07 (4)).
struct EP {
    std::exception_ptr held;
    operator std::exception_ptr() const noexcept { return held; }
};

struct wterm_child_receiver {
    using receiver_concept = ex::receiver_tag;
    world* w;
    void set_value() && noexcept { w->log.note("child-value"); }
};

// The operation of the replacement a RecW handler returns.
template<class R, class Child, class Fn, bool Chunked, int Err>
struct wterm_operation final : parked_base {
    using operation_state_concept = ex::operation_state_tag;
    world* w;
    R receiver;
    std::size_t count;
    Fn fn;
    ex::connect_result_t<const Child&, wterm_child_receiver> child;

    wterm_operation(world* out, R&& rcvr, std::size_t n, Fn&& work, const Child& source)
        : w(out), receiver(std::move(rcvr)), count(n), fn(std::move(work)),
          child(ex::connect(source, wterm_child_receiver{out})) {}
    wterm_operation(const wterm_operation&) = delete;
    ~wterm_operation() { w->log.note("wterm-destroyed"); }

    void item(std::size_t i) noexcept {
        if constexpr (Chunked) fn(i, i + 1);
        else fn(i);
    }

    void start() & noexcept {
        static_assert(std::same_as<decltype(std::get_stop_token(ex::get_env(receiver))), std::inplace_stop_token>);
        ++w->wterm_starts;
        w->start_token = std::get_stop_token(ex::get_env(receiver));
        const unsigned schedules = w->schedules, enqueues = w->enqueues;
        w->log.note("before");
        ex::start(child);
        w->log.note("after");
        w->bracket_schedules = w->schedules - schedules;
        w->bracket_enqueues = w->enqueues - enqueues;
        if (w->mode == wmode::park) {
            w->parked = this;
        } else if (w->mode == wmode::run) {
            if constexpr (Chunked) {
                if (count) fn(std::size_t{0}, count);
            } else {
                for (std::size_t i = 0; i < count; ++i) fn(i);
            }
            ex::set_value(std::move(receiver)); // may destroy *this
        } else {
            for (auto i : w->early) item(i);
            auto error = w->early_error;
            if constexpr (Err == 1) {
                ex::set_error(std::move(receiver), EP{std::move(error)});
            } else {
                if (error) ex::set_error(std::move(receiver), std::move(error));
                else ex::set_stopped(std::move(receiver));
            }
        }
    }

    void run(std::size_t i) noexcept override { item(i); }
    void finish(chan kind, std::exception_ptr error) noexcept override {
        w->parked = nullptr;
        if (kind == chan::value) {
            ex::set_value(std::move(receiver));
        } else if (kind == chan::stopped) {
            ex::set_stopped(std::move(receiver));
        } else {
            if constexpr (Err == 1) ex::set_error(std::move(receiver), EP{std::move(error)});
            else ex::set_error(std::move(receiver), std::move(error));
        }
    }
    std::inplace_stop_token token() const noexcept override { return std::get_stop_token(ex::get_env(receiver)); }
};

template<class Req, int Err>
struct WTerm {
    using sender_concept = ex::sender_tag;
    world* w;
    Req request;

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (Err == 1) {
            return ex::completion_signatures<ex::set_value_t(), ex::set_error_t(EP), ex::set_stopped_t()>{};
        } else {
            return ex::completion_signatures<ex::set_value_t(), ex::set_error_t(std::exception_ptr),
                                             ex::set_stopped_t()>{};
        }
    }

    template<ex::receiver R>
    auto connect(R receiver) && {
        auto& [tag, data, source] = request;
        auto& [policy, shape, fn] = data;
        if (w->connect_throw) std::rethrow_exception(w->connect_throw);
        using child_type = std::remove_cvref_t<decltype(source)>;
        using fn_type = std::remove_cvref_t<decltype(fn)>;
        constexpr bool chunked = std::same_as<ex::tag_of_t<Req>, ex::bulk_chunked_t>;
        return wterm_operation<R, child_type, fn_type, chunked, Err>(
            w, std::move(receiver), static_cast<std::size_t>(shape), std::move(fn), source);
    }
};

enum : unsigned { hb = 1, hc = 2, hu = 4 };

template<class S>
concept tagged_sender = requires { typename ex::tag_of_t<S>; };

template<unsigned H, class S>
concept rec_handles = tagged_sender<S> &&
    (((H & hb) != 0 && std::same_as<ex::tag_of_t<S>, ex::bulk_t>) ||
     ((H & hc) != 0 && std::same_as<ex::tag_of_t<S>, ex::bulk_chunked_t>) ||
     ((H & hu) != 0 && std::same_as<ex::tag_of_t<S>, ex::bulk_unchunked_t>));

template<class Child>
world* world_of(const Child& child) noexcept {
    return ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(child), E0{}).w;
}

// The recording domain. It does not derive from default_domain.
template<unsigned H, int Err = 0>
struct RecW {
    template<class Sndr, class Env>
        requires rec_handles<H, Sndr>
    auto transform_sender(ex::set_value_t, Sndr&& sndr, const Env&) const -> WTerm<std::decay_t<Sndr>, Err> {
        // T3 P4: naming the signature type runs no handler and moves no counter.
        using signatures = ex::completion_signatures_of_t<Sndr, E0>;
        static_assert(sizeof(signatures) > 0);
        auto& [tag, data, source] = sndr;
        auto& [policy, shape, fn] = data;
        world& w = *world_of(source);
        using tag_type = ex::tag_of_t<Sndr>;
        request_info info;
        info.bulk_tag = std::same_as<tag_type, ex::bulk_t>;
        info.chunked_tag = std::same_as<tag_type, ex::bulk_chunked_t>;
        info.rvalue = !std::is_reference_v<Sndr> && !std::is_const_v<Sndr>;
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
        info.policy_par = std::same_as<std::remove_cvref_t<decltype(policy)>, ex::parallel_policy>;
#endif
        info.policy_const = std::is_const_v<std::remove_reference_t<decltype((policy))>>;
        info.policy_address = std::addressof(policy);
        info.shape_size_t = std::same_as<std::remove_cvref_t<decltype(shape)>, std::size_t>;
        info.shape = static_cast<std::size_t>(shape);
        if (info.bulk_tag) ++w.v_bulk;
        else if (info.chunked_tag) ++w.v_chunked;
        else ++w.v_unchunked;
        w.requests.push_back(info);
        if (w.handler_throw) std::rethrow_exception(w.handler_throw);
        return WTerm<std::decay_t<Sndr>, Err>{&w, std::forward<Sndr>(sndr)};
    }
};

// ---- A counting allocator carrying an ID. ----
struct alloc_stats {
    unsigned allocations = 0, deallocations = 0;
    std::size_t bytes = 0;
    std::exception_ptr fail_next;
    unsigned outstanding() const { return allocations - deallocations; }
};
inline alloc_stats& stats_of(int id) {
    static std::array<alloc_stats, 16> all;
    return all.at(static_cast<std::size_t>(id));
}

template<class T>
struct IdAlloc {
    using value_type = T;
    int id = 0;
    IdAlloc() = default;
    explicit IdAlloc(int i) noexcept : id(i) {}
    template<class U>
    IdAlloc(const IdAlloc<U>& other) noexcept : id(other.id) {}
    T* allocate(std::size_t n) {
        auto& stats = stats_of(id);
        if (auto fail = std::exchange(stats.fail_next, nullptr)) std::rethrow_exception(fail);
        ++stats.allocations;
        stats.bytes += n * sizeof(T);
        return std::allocator<T>{}.allocate(n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        auto& stats = stats_of(id);
        ++stats.deallocations;
        stats.bytes -= n * sizeof(T);
        std::allocator<T>{}.deallocate(p, n);
    }
    template<class U>
    bool operator==(const IdAlloc<U>& other) const noexcept { return id == other.id; }
};

// ---- Recording receivers of the public route. ----
template<class T> struct tname { static constexpr const char* value = "?"; };
template<> struct tname<int> { static constexpr const char* value = "int"; };
template<> struct tname<long> { static constexpr const char* value = "long"; };
template<> struct tname<std::string> { static constexpr const char* value = "string"; };
template<> struct tname<std::exception_ptr> { static constexpr const char* value = "eptr"; };

template<class V>
std::string category_name() {
    std::string out = tname<std::remove_cvref_t<V>>::value;
    if (std::is_const_v<std::remove_reference_t<V>>) out = "const " + out;
    out += std::is_lvalue_reference_v<V> ? "&" : "&&";
    return out;
}

struct outcome {
    std::atomic<int> completions{0};
    chan kind = chan::none;
    std::vector<std::string> types;
    std::vector<const void*> addresses;
    std::vector<long long> ints;
    std::string text;
    std::exception_ptr error;
    std::thread::id agent;
    oplog* log = nullptr;
    std::function<void()> at_entry; // runs first inside every completion

    void enter(chan k) {
        if (auto action = std::move(at_entry)) action();
        kind = k;
        agent = std::this_thread::get_id();
        if (log) log->add({"receiver", 0, 0, k});
        ++completions;
    }
};

inline void capture(outcome& o, const int& v) { o.ints.push_back(v); }
inline void capture(outcome& o, const long& v) { o.ints.push_back(v); }
inline void capture(outcome& o, const std::string& v) { o.text = v; }
inline void capture(outcome& o, const std::exception_ptr& v) { o.error = v; }
template<class T>
    requires requires(const T& v) { v.payload; }
void capture(outcome& o, const T& v) { o.ints.push_back(v.payload); }
template<class T>
void capture(outcome&, const T&) {}

template<class Env = E0>
struct rcv {
    using receiver_concept = ex::receiver_tag;
    outcome* o;
    Env env{};

    Env get_env() const noexcept { return env; }
    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        auto* out = o;
        // Read the arguments before anything the test hooks at entry.
        (out->types.push_back(category_name<Vs&&>()), ...);
        (out->addresses.push_back(std::addressof(vs)), ...);
        (capture(*out, vs), ...);
        out->enter(chan::value);
    }
    template<class E>
    void set_error(E&& error) && noexcept {
        auto* out = o;
        out->types.push_back(category_name<E&&>());
        capture(*out, error);
        out->enter(chan::error);
    }
    void set_stopped() && noexcept { o->enter(chan::stopped); }
};

// Accepts set_error only as an exception_ptr rvalue.
template<class Env = E0>
struct rv_rcv {
    using receiver_concept = ex::receiver_tag;
    outcome* o;
    Env env{};

    Env get_env() const noexcept { return env; }
    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        auto* out = o;
        (out->types.push_back(category_name<Vs&&>()), ...);
        (capture(*out, vs), ...);
        out->enter(chan::value);
    }
    void set_error(std::exception_ptr&& error) && noexcept {
        auto* out = o;
        out->error = std::move(error);
        out->enter(chan::error);
    }
    void set_stopped() && noexcept { o->enter(chan::stopped); }
};

// ---- Callables that record every call. ----
struct call {
    int indices = 0;
    unsigned long long a = 0, b = 0, b_high = 0;
    char a_form = ' ', b_form = ' ';
    std::vector<const void*> datums;
    std::thread::id agent;
};

template<class I>
constexpr char index_form() {
    using T = std::remove_cvref_t<I>;
    const bool lvalue = std::is_lvalue_reference_v<I>;
    if (std::same_as<T, std::size_t>) return lvalue ? 'S' : 's';
    if (std::same_as<T, int>) return lvalue ? 'I' : 'i';
    if (std::same_as<T, unsigned char>) return lvalue ? 'C' : 'c';
    if (sizeof(T) > sizeof(std::size_t)) return lvalue ? 'W' : 'w';
    return '?';
}

struct calls {
    mutable std::mutex mutex;
    std::vector<call> all;
    std::function<void(const call&)> after; // may throw: the callable's failure

    void add(call c) {
        c.agent = std::this_thread::get_id();
        {
            std::lock_guard lock(mutex);
            all.push_back(c);
        }
        if (after) after(c);
    }
    std::size_t size() const {
        std::lock_guard lock(mutex);
        return all.size();
    }
    std::vector<unsigned long long> firsts() const {
        std::lock_guard lock(mutex);
        std::vector<unsigned long long> out;
        for (auto& c : all) out.push_back(c.a);
        return out;
    }
    std::vector<interval> pairs() const {
        std::lock_guard lock(mutex);
        std::vector<interval> out;
        for (auto& c : all) out.emplace_back(c.a, c.b);
        return out;
    }
};

template<class I>
unsigned long long high_bits(const I& value) {
    if constexpr (sizeof(I) > sizeof(unsigned long long)) return static_cast<unsigned long long>(value >> 64);
    else return 0;
}

// One leading index, then the datums as lvalues.
template<bool Nothrow = false>
struct Idx1 {
    calls* log;
    template<class I, class... D>
    void operator()(I&& i, D&... datums) noexcept(Nothrow) {
        call c;
        c.indices = 1;
        c.a = static_cast<unsigned long long>(i);
        c.a_form = index_form<I&&>();
        (c.datums.push_back(std::addressof(datums)), ...);
        log->add(std::move(c));
    }
};

// Two leading indices, then the datums as lvalues.
template<bool Nothrow = false>
struct Idx2 {
    calls* log;
    template<class B, class E, class... D>
    void operator()(B&& b, E&& e, D&... datums) noexcept(Nothrow) {
        call c;
        c.indices = 2;
        c.a = static_cast<unsigned long long>(b);
        c.b = static_cast<unsigned long long>(e);
        c.b_high = high_bits(e);
        c.a_form = index_form<B&&>();
        c.b_form = index_form<E&&>();
        (c.datums.push_back(std::addressof(datums)), ...);
        log->add(std::move(c));
    }
};

// ---- Children of the public route that name a task_scheduler and its domain. ----
struct ts_attrs {
    ex::task_scheduler ts;
    template<class... Envs>
    ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept {
        return ts;
    }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};

struct move_only_tag {
    move_only_tag() = default;
    move_only_tag(move_only_tag&&) = default;
    move_only_tag& operator=(move_only_tag&&) = default;
};

inline int child_connect_throw = 0; // nonzero: TsChild::connect throws this int

// Sigs is a completion_signatures type; Fire is default-constructed in the
// operation state and completes the receiver from start().
template<class Sigs, class Fire, bool Copyable = true>
struct TsChild {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler ts;
    [[no_unique_address]] std::conditional_t<Copyable, std::monostate, move_only_tag> copy_guard{};

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        Fire fire{};
        void start() & noexcept { fire(receiver); }
    };

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept -> Sigs { return {}; }
    ts_attrs get_env() const noexcept { return {ts}; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> {
        if (child_connect_throw) throw int{child_connect_throw};
        return {std::move(receiver)};
    }
};

inline ex::task_scheduler erase_backend(std::shared_ptr<tsd::__backend> backend) {
    return tsd::__bulk_test_access::__erase(std::move(backend));
}

template<class Sig, class CS>
inline constexpr bool has_signature = false;
template<class Sig, class... S>
inline constexpr bool has_signature<Sig, ex::completion_signatures<S...>> = (std::same_as<Sig, S> || ...);

template<class CS, class... Sigs>
inline constexpr bool exactly_signatures = false;
template<class... S, class... Sigs>
inline constexpr bool exactly_signatures<ex::completion_signatures<S...>, Sigs...> =
    sizeof...(S) == sizeof...(Sigs) && (has_signature<Sigs, ex::completion_signatures<S...>> && ...);

} // namespace q2e2
