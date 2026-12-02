#pragma once

// HELDOUT-B part I2a: senders, receivers, callables and routes shared by the
// runtime controls. Everything here uses public names, except the policy-free
// entry (I2a U1), which is the frontend's private replay seam.

#include "fixture.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <concepts>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace q2i {
// The marker policy of the policy-free replay's parallel rows. It is never
// passed to a public bulk function object.
struct replay_many {};
} // namespace q2i

template<>
inline constexpr bool
    std::execution::__forge_scheduler_bulk::__parallel_bulk_policy<q2i::replay_many> = true;

namespace q2i {

// ---------------------------------------------------------------- signatures

template<class T, class... Ts>
inline constexpr bool in_pack = (std::same_as<T, Ts> || ...);

template<class A, class B>
inline constexpr bool same_set = false;

template<class... As, class... Bs>
inline constexpr bool same_set<ex::completion_signatures<As...>, ex::completion_signatures<Bs...>> =
    sizeof...(As) == sizeof...(Bs) && (in_pack<As, Bs...> && ...) && (in_pack<Bs, As...> && ...);

template<class S, class Env, class... Sigs>
concept has_signatures = ex::sender_in<S, Env> &&
    same_set<ex::completion_signatures_of_t<S, Env>, ex::completion_signatures<Sigs...>>;

using E0 = ex::env<>;
using Eu = ex::env<>;

struct Est {
    std::inplace_stop_token token;
    std::inplace_stop_token query(std::get_stop_token_t) const noexcept { return token; }
};

// ------------------------------------------------------------------ type tags

#if defined(__SIZEOF_INT128__)
using u128 = unsigned __int128;
#endif

struct Trk;
struct TrkNC;
struct Dat;
struct MO;

template<class T>
std::string base_name() {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, int>) return "int";
    else if constexpr (std::same_as<U, long>) return "long";
    else if constexpr (std::same_as<U, std::size_t>) return "size_t";
    else if constexpr (std::same_as<U, unsigned char>) return "uchar";
    else if constexpr (std::same_as<U, std::exception_ptr>) return "exception_ptr";
    else if constexpr (std::same_as<U, Trk>) return "Trk";
    else if constexpr (std::same_as<U, TrkNC>) return "TrkNC";
    else if constexpr (std::same_as<U, Dat>) return "Dat";
    else if constexpr (std::same_as<U, MO>) return "MO";
    else if constexpr (std::same_as<U, std::vector<int>>) return "vector";
#if defined(__SIZEOF_INT128__)
    else if constexpr (std::same_as<U, u128>) return "u128";
#endif
    else return "?";
}

// T is the forwarded parameter type, so an lvalue shows "&" and an rvalue "&&".
template<class T>
std::string tag() {
    std::string out = std::is_const_v<std::remove_reference_t<T>> ? "const " : "";
    out += base_name<T>();
    out += std::is_lvalue_reference_v<T> ? "&" : "&&";
    return out;
}

template<class T>
std::string num(const T& value) {
#if defined(__SIZEOF_INT128__)
    if constexpr (std::same_as<T, u128>) {
        if (value == static_cast<u128>(std::numeric_limits<std::size_t>::max()) + 1) return "MAX+1";
        return std::to_string(static_cast<unsigned long long>(value));
    } else
#endif
    return std::to_string(static_cast<long long>(value));
}

// -------------------------------------------------------------------- datums

struct counts {
    int direct = 0;
    int copy = 0;
    int move = 0;
    int const_rvalue = 0;
    int destroyed = 0;
    bool operator==(const counts&) const = default;
};

struct life_event {
    char kind; // 'n' direct, 'c' copy, 'm' move, 'k' const&&, 'd' destroyed
    const void* address;
    const void* source;
};

// Construction and destruction addresses, for the temporary-chain control.
struct lifeline {
    static inline std::mutex mutex;
    static inline std::vector<life_event> events;
    static void add(char kind, const void* address, const void* source = nullptr) {
        std::lock_guard lock(mutex);
        events.push_back({kind, address, source});
    }
    static std::vector<life_event> snapshot() {
        std::lock_guard lock(mutex);
        return events;
    }
    static void reset() {
        std::lock_guard lock(mutex);
        events.clear();
    }
};

struct Trk {
    static inline counts n;
    int payload;
    explicit Trk(int value) : payload(value) { ++n.direct; lifeline::add('n', this); }
    Trk(const Trk& other) : payload(other.payload) { ++n.copy; lifeline::add('c', this, &other); }
    Trk(Trk&& other) noexcept : payload(other.payload) { ++n.move; lifeline::add('m', this, &other); }
    Trk(const Trk&& other) : payload(other.payload) { ++n.const_rvalue; lifeline::add('k', this, &other); }
    ~Trk() { ++n.destroyed; lifeline::add('d', this); }
};

// As Trk, without a const&& constructor.
struct TrkNC {
    static inline counts n;
    int payload;
    explicit TrkNC(int value) : payload(value) { ++n.direct; }
    TrkNC(const TrkNC& other) : payload(other.payload) { ++n.copy; }
    TrkNC(TrkNC&& other) noexcept : payload(other.payload) { ++n.move; }
    ~TrkNC() { ++n.destroyed; }
};

// The exception of an armed datum: an unlisted payload ([exec.bulk]/9 names
// only the callable's exceptions, bad_alloc and runtime_error) with a serial
// number, so that a delivered error can be matched to the throw without
// comparing exception pointers across a rethrow.
struct cap_error : std::logic_error {
    int serial;
    explicit cap_error(int number) : std::logic_error("cap"), serial(number) {}
};

// A counting datum whose copy and move can be armed to throw.
struct Dat {
    static inline counts n;
    static inline int armed_id = -1;  // -1: never; -2: every object; else that id
    static inline int owned_live = 0; // objects made by a copy or a move, still alive
    static inline int thrown = 0;     // serial of the last cap_error thrown
    int id;
    bool owned = false;
    explicit Dat(int value = 0) : id(value) { ++n.direct; }
    Dat(const Dat& other) : id(other.id), owned(true) {
        check(other);
        ++n.copy;
        ++owned_live;
    }
    Dat(Dat&& other) : id(other.id), owned(true) {
        check(other);
        ++n.move;
        ++owned_live;
    }
    ~Dat() {
        ++n.destroyed;
        if (owned) --owned_live;
    }
    static void check(const Dat& other) {
        if (armed_id == -2 || armed_id == other.id) throw cap_error(++thrown);
    }
    static void reset() {
        n = {};
        armed_id = -1;
        owned_live = 0;
        thrown = 0;
    }
};

struct MO {
    int value;
    explicit MO(int v) : value(v) {}
    MO(MO&&) noexcept = default;
    MO(const MO&) = delete;
};

// ------------------------------------------------------------------ receiver

struct outcome {
    explicit outcome(journal* out = nullptr) : log(out) {}
    journal* log = nullptr;
    int completions = 0;
    term channel = term::value;
    std::thread::id agent;
    std::exception_ptr error;
    long number = -1;                    // an int or long value or error
    std::vector<int> payloads;           // Trk, TrkNC, Dat, MO values in order
    std::vector<int> vector;             // a std::vector<int> value
    std::vector<const void*> addresses;  // every value argument
    int owned_dat_live_at_entry = -1;
    int owned_dat_made_at_entry = -1;    // successful Dat copies and moves so far
};

template<class T>
void absorb(outcome&, const T&) {} // other types are identified by their tags
inline void absorb(outcome& out, const int& v) { out.number = v; }
inline void absorb(outcome& out, const long& v) { out.number = v; }
inline void absorb(outcome& out, const Trk& v) { out.payloads.push_back(v.payload); }
inline void absorb(outcome& out, const TrkNC& v) { out.payloads.push_back(v.payload); }
inline void absorb(outcome& out, const Dat& v) { out.payloads.push_back(v.id); }
inline void absorb(outcome& out, const MO& v) { out.payloads.push_back(v.value); }
inline void absorb(outcome& out, const std::vector<int>& v) { out.vector = v; }

template<class... Ts>
std::string tags() {
    std::string out;
    ((out += tag<Ts>(), out += ","), ...);
    if (!out.empty()) out.pop_back();
    return out;
}

using dispose = void (*)(void*) noexcept;

// The recording receiver. It accepts an exception_ptr error only as an
// rvalue. With a disposer it destroys its own operation: at entry for error
// and stopped, and after reading the values for set_value.
template<class Env = E0>
struct recorder {
    using receiver_concept = ex::receiver_tag;
    outcome* out;
    Env env{};
    void* storage = nullptr;
    dispose destroy = nullptr;

    Env get_env() const noexcept { return env; }

    template<class... Vs>
    void set_value(Vs&&... values) && noexcept {
        auto* seen = out;
        auto* target = storage;
        auto drop = destroy;
        seen->owned_dat_live_at_entry = Dat::owned_live;
        seen->channel = term::value;
        seen->agent = std::this_thread::get_id();
        (seen->addresses.push_back(std::addressof(values)), ...);
        (absorb(*seen, values), ...);
        if (drop) drop(target);
        ++seen->completions;
        if (seen->log) seen->log->add("R:value(" + tags<Vs&&...>() + ")");
    }

    void finish(term selected, std::string text) noexcept {
        auto* seen = out;
        auto* target = storage;
        auto drop = destroy;
        if (drop) drop(target);
        seen->channel = selected;
        seen->agent = std::this_thread::get_id();
        ++seen->completions;
        if (seen->log) seen->log->add(std::move(text));
    }

    void set_error(std::exception_ptr&& error) && noexcept {
        out->owned_dat_live_at_entry = Dat::owned_live;
        out->owned_dat_made_at_entry = Dat::n.copy + Dat::n.move;
        out->error = std::move(error);
        finish(term::error, "R:error(exception_ptr&&)");
    }

    template<class E>
        requires (!std::same_as<std::remove_cvref_t<E>, std::exception_ptr>)
    void set_error(E&& error) && noexcept {
        absorb(*out, error);
        finish(term::error, "R:error(" + tag<E&&>() + ")");
    }

    void set_stopped() && noexcept { finish(term::stopped, "R:stopped()"); }
};

// What an exception_ptr holds, without comparing pointers across a rethrow.
inline std::string what_of(const std::exception_ptr& error) {
    if (!error) return "<null>";
    try {
        std::rethrow_exception(error);
    } catch (const cap_error& e) {
        return "cap_error#" + std::to_string(e.serial) + ":" + e.what();
    } catch (const std::range_error& e) {
        return std::string("range_error:") + e.what();
    } catch (const std::out_of_range& e) {
        return std::string("out_of_range:") + e.what();
    } catch (const std::logic_error& e) {
        return std::string("logic_error:") + e.what();
    } catch (const int& e) {
        return "int:" + std::to_string(e);
    } catch (...) {
        return "<other>";
    }
}

// ------------------------------------------------------------------ children

using PD = decltype(ex::get_domain(std::declval<ex::parallel_scheduler>()));

// Attributes naming the parallel scheduler and its domain, with and without
// an environment argument.
struct ps_attrs {
    ex::parallel_scheduler scheduler;
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    ex::parallel_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>,
                                 const Envs&...) const noexcept {
        return scheduler;
    }
};

// The domain for the value channel, and no completion scheduler.
struct value_domain_attrs {
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
};

// The domain for the value channel, and an unrelated inline scheduler.
struct other_scheduler_attrs {
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    ex::inline_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>,
                               const Envs&...) const noexcept {
        return {};
    }
};

// The domain by the tagless query only: for a child with no value signature.
struct tagless_domain_attrs {
    template<class... Envs>
    PD query(ex::get_completion_domain_t<>, const Envs&...) const noexcept { return {}; }
};

// A program-defined child: Sigs in every environment, Emit completes it.
template<class Sigs, class Emit, class Attrs = ps_attrs>
struct child {
    using sender_concept = ex::sender_tag;
    Attrs attrs;
    Emit emit;

    Attrs get_env() const noexcept { return attrs; }

    template<class Self, class Env>
    static constexpr Sigs get_completion_signatures() noexcept { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        Emit emit;
        void start() & noexcept { emit(rcvr); }
    };

    template<class R>
    op<R> connect(R rcvr) const { return {std::move(rcvr), emit}; }
};

template<class... Sigs>
using sigs = ex::completion_signatures<Sigs...>;

struct send_nothing {
    template<class R> void operator()(R& r) const noexcept { ex::set_value(std::move(r)); }
};

template<class T>
struct send_copy { // a prvalue made from the stored value
    T value;
    template<class R> void operator()(R& r) const { ex::set_value(std::move(r), T(value)); }
};

template<class T>
struct send_lvalue { // the referent itself
    T* referent;
    template<class R> void operator()(R& r) const noexcept { ex::set_value(std::move(r), *referent); }
};

template<class E>
struct send_error {
    E error;
    template<class R> void operator()(R& r) const noexcept { ex::set_error(std::move(r), E(error)); }
};

struct send_stopped {
    template<class R> void operator()(R& r) const noexcept { ex::set_stopped(std::move(r)); }
};

// ------------------------------------------------------------------- routes

enum class algo { chunked, unchunked, lowered };

template<algo Kind>
constexpr auto cpo() {
    if constexpr (Kind == algo::chunked) return ex::bulk_chunked;
    else if constexpr (Kind == algo::unchunked) return ex::bulk_unchunked;
    else return ex::bulk;
}

inline const char* algo_name(algo kind) {
    return kind == algo::chunked ? "bulk_chunked" : kind == algo::unchunked ? "bulk_unchunked" : "bulk";
}

// The policy-free entry: the serial policy exercises the p == false rows and
// the marker policy the p == true rows (I2a U1).
struct pf_route {
    static constexpr const char* name = "policy-free replay";
    template<algo Kind, bool Many, class S, class Shape, class Fn>
    static auto make(S&& source, Shape shape, Fn fn) {
        using policy = std::conditional_t<Many, replay_many, ex::__forge_bulk::__serial_policy>;
        return ex::__forge_bulk::__make_bulk<decltype(cpo<Kind>())>(
            std::forward<S>(source), policy{}, shape, std::move(fn));
    }
};

#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
// The public direct form. Unseq selects par_unseq and unseq.
template<bool Unseq>
struct public_route {
    static constexpr const char* name = Unseq ? "public par_unseq/unseq" : "public par/seq";

    template<bool Many>
    static decltype(auto) policy() noexcept {
        if constexpr (Many) {
            if constexpr (Unseq) return (ex::par_unseq);
            else return (ex::par);
        } else {
#if FORGE_NATIVE_EXECUTION_POLICY_UNSEQ
            if constexpr (Unseq) return (ex::unseq);
            else return (ex::seq);
#else
            return (ex::seq);
#endif
        }
    }

    template<algo Kind, bool Many, class S, class Shape, class Fn>
    static auto make(S&& source, Shape shape, Fn fn) {
        return cpo<Kind>()(std::forward<S>(source), policy<Many>(), shape, std::move(fn));
    }
};
#endif

template<class F>
void each_route(F body) {
    {
        SCOPED_TRACE(pf_route::name);
        body(pf_route{});
    }
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    {
        SCOPED_TRACE(public_route<false>::name);
        body(public_route<false>{});
    }
    {
        SCOPED_TRACE(public_route<true>::name);
        body(public_route<true>{});
    }
#endif
}

// ----------------------------------------------------------------- one run

// A recording backend, installed while the scheduler is taken.
struct rig {
    journal log;
    std::shared_ptr<RB> rb = std::make_shared<RB>(&log);
    ex::parallel_scheduler ps = take(rb);

    static ex::parallel_scheduler take(std::shared_ptr<spi::parallel_scheduler_backend> backend) {
        install(std::move(backend));
        auto scheduler = ex::get_parallel_scheduler();
        clear_slot();
        return scheduler;
    }

    long bulk_virtuals() const { return log.count_prefix("V:chunked") + log.count_prefix("V:unchunked"); }
};

using strings = std::vector<std::string>;

inline strings join(std::initializer_list<strings> parts) {
    strings out;
    for (const auto& part : parts) out.insert(out.end(), part.begin(), part.end());
    return out;
}

// The two events of an inline schedule(ps) child.
inline strings schedule_events() { return {"V:schedule", "T:value"}; }

} // namespace q2i
