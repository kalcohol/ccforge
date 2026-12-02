#pragma once

// Shared fixtures of the HELDOUT-B part D1 controls (stage-2 qualification).
// Black box: public <execution> names only.

#include <execution>

#include "native_policy_config.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <type_traits>
#include <typeindex>
#include <typeinfo>
#include <utility>
#include <vector>

// Host modes of the manifest.
//   M1: native policy objects that are copyable (a sender owns its policy).
//   M2: native policy objects that are neither copyable nor movable.
//   M3: no policy objects.
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#  if !defined(FORGE_TEST_EXPECT_POLICY_COPYABLE)
#    error "Give this target its policy mode with forge_policy_test_target()"
#  endif
#  if FORGE_TEST_EXPECT_POLICY_COPYABLE
#    define FORGE_Q2_M1 1
#    define FORGE_Q2_M2 0
#  else
#    define FORGE_Q2_M1 0
#    define FORGE_Q2_M2 1
#  endif
#  define FORGE_Q2_M3 0
#else
#  define FORGE_Q2_M1 0
#  define FORGE_Q2_M2 0
#  define FORGE_Q2_M3 1
#endif

namespace q2d1 {

namespace ex = std::execution;
using E0 = ex::env<>;

// ---------------------------------------------------------------------------
// Completion-signature sets.

template<class Sig, class CS>
inline constexpr bool has_sig = false;
template<class Sig, class... Sigs>
inline constexpr bool has_sig<Sig, ex::completion_signatures<Sigs...>> = (std::same_as<Sig, Sigs> || ...);

template<class A, class B>
inline constexpr bool same_set = false;
template<class... As, class... Bs>
inline constexpr bool same_set<ex::completion_signatures<As...>, ex::completion_signatures<Bs...>> =
    sizeof...(As) == sizeof...(Bs) && (has_sig<As, ex::completion_signatures<Bs...>> && ...);

template<class S, class... Sigs>
inline constexpr bool sigs_are =
    same_set<ex::completion_signatures_of_t<S, E0>, ex::completion_signatures<Sigs...>>;

template<class S, class Sig>
inline constexpr bool advertises = has_sig<Sig, ex::completion_signatures_of_t<S, E0>>;

// ---------------------------------------------------------------------------
// The recording receiver.

struct arg_info {
    std::type_index type = typeid(void);
    bool lvalue = false;
    bool is_const = false;
    const void* address = nullptr;
};

// T is spelled as the receiver saw the argument: int&&, long&&, int&, ...
template<class T>
bool is_arg(const arg_info& info) {
    return info.type == std::type_index(typeid(std::remove_cvref_t<T>)) &&
           info.lvalue == std::is_lvalue_reference_v<T> &&
           info.is_const == std::is_const_v<std::remove_reference_t<T>>;
}

struct record {
    int values = 0;
    int errors = 0;
    int stops = 0;
    std::vector<arg_info> args;
    long long number = 0;
    std::string text;
    std::exception_ptr exception;

    int completions() const { return values + errors + stops; }
};

template<class T>
void push_arg(record& out, T&& value) {
    using plain = std::remove_cvref_t<T>;
    out.args.push_back({std::type_index(typeid(plain)), std::is_lvalue_reference_v<T>,
                        std::is_const_v<std::remove_reference_t<T>>, std::addressof(value)});
    if constexpr (std::integral<plain>) {
        out.number = static_cast<long long>(value);
    } else if constexpr (std::same_as<plain, std::string>) {
        out.text = value;
    } else if constexpr (std::same_as<plain, std::exception_ptr>) {
        out.exception = value;
    }
}

template<class Env = E0>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    record* out;
    Env env{};

    template<class... As>
    void set_value(As&&... as) && noexcept {
        ++out->values;
        (push_arg(*out, std::forward<As>(as)), ...);
    }
    template<class E>
    void set_error(E&& e) && noexcept {
        ++out->errors;
        push_arg(*out, std::forward<E>(e));
    }
    void set_stopped() && noexcept { ++out->stops; }
    Env get_env() const noexcept { return env; }
};

// A receiver that has only set_value().
struct value_only_receiver {
    using receiver_concept = ex::receiver_tag;
    int* hits;
    void set_value() && noexcept { ++*hits; }
};

template<class S>
void run(S&& sender, record& out) {
    auto op = ex::connect(std::forward<S>(sender), receiver<>{&out});
    ex::start(op);
}

template<class S, class Env>
void run_in(S&& sender, record& out, Env env) {
    auto op = ex::connect(std::forward<S>(sender), receiver<Env>{&out, std::move(env)});
    ex::start(op);
}

template<class S>
concept connects_to_accept_all = requires(S&& s, record* out) {
    ex::connect(std::forward<S>(s), receiver<>{out});
};

template<class S, class R>
concept connects_to = requires(S&& s, R&& r) {
    ex::connect(std::forward<S>(s), std::forward<R>(r));
};

// ---------------------------------------------------------------------------
// Cnt, the counting callable.

struct counts {
    int copies = 0;
    int moves = 0;
    int const_rvalues = 0;
    void reset() { *this = {}; }
};

struct call_entry {
    int id;      // the object that was called
    int call_no; // how many calls that object's state had seen before
    std::vector<long long> indices;
};

inline counts cnt_counts;
inline int cnt_next_id = 0;
inline std::vector<call_entry> cnt_log;

template<class T>
void add_index(call_entry& entry, const T& value) {
    if constexpr (std::integral<T>) entry.indices.push_back(static_cast<long long>(value));
}

struct Cnt {
    // Every object has its own identity. The call count is state that a copy
    // or a move carries on, so two objects that are called apart keep apart
    // counts: that is what tells a copy from a shared callable.
    int id = ++cnt_next_id;
    int calls = 0;

    Cnt() = default;
    Cnt(const Cnt& other) : calls(other.calls) { ++cnt_counts.copies; }
    Cnt(Cnt&& other) noexcept : calls(other.calls) { ++cnt_counts.moves; }
    Cnt(const Cnt&& other) : calls(other.calls) { ++cnt_counts.const_rvalues; }

    void operator()(auto&&... xs) {
        call_entry entry{id, calls++, {}};
        (add_index(entry, xs), ...);
        cnt_log.push_back(std::move(entry));
    }
};
static_assert(std::copy_constructible<Cnt>);

inline std::vector<long long> flat_cnt_log() {
    std::vector<long long> all;
    for (const auto& entry : cnt_log) all.insert(all.end(), entry.indices.begin(), entry.indices.end());
    return all;
}

inline std::vector<int> cnt_call_numbers() {
    std::vector<int> all;
    for (const auto& entry : cnt_log) all.push_back(entry.call_no);
    return all;
}

// The index arguments an adaptor's default makes for a positive shape.
template<class A>
std::vector<long long> expected_indices(long long shape) {
    std::vector<long long> all;
    if (shape <= 0) return all;
    if constexpr (std::same_as<A, ex::bulk_chunked_t>) {
        all = {0, shape};
    } else {
        for (long long i = 0; i != shape; ++i) all.push_back(i);
    }
    return all;
}

template<class A>
inline constexpr bool is_chunked = std::same_as<A, ex::bulk_chunked_t>;

// ---------------------------------------------------------------------------
// CntS and CntSMoveOnly, the counting senders.

template<class R>
struct value_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest)); }
};

inline counts snd_counts;

struct CntS {
    using sender_concept = ex::sender_tag;

    CntS() = default;
    CntS(const CntS&) { ++snd_counts.copies; }
    CntS(CntS&&) noexcept { ++snd_counts.moves; }

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return value_op<R>{std::move(r)}; }
};

struct CntSMoveOnly {
    using sender_concept = ex::sender_tag;

    CntSMoveOnly() = default;
    CntSMoveOnly(const CntSMoveOnly&) = delete;
    CntSMoveOnly(CntSMoveOnly&&) noexcept { ++snd_counts.moves; }

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    template<ex::receiver R>
    auto connect(R r) && { return value_op<R>{std::move(r)}; }
};

inline void reset_counters() {
    cnt_counts.reset();
    snd_counts.reset();
    cnt_log.clear();
}

// ---------------------------------------------------------------------------
// CatS, the category-recording sender.

inline std::string cat_letters;
inline counts cat_counts;

template<class R, class V>
struct cat_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest), V(1)); }
};

struct CatS {
    using sender_concept = ex::sender_tag;

    CatS() = default;
    CatS(const CatS&) { ++cat_counts.copies; }
    CatS(CatS&&) noexcept { ++cat_counts.moves; }

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (std::is_const_v<std::remove_reference_t<Self>>) {
            return ex::completion_signatures<ex::set_value_t(long)>{};
        } else if constexpr (std::is_lvalue_reference_v<Self>) {
            return ex::completion_signatures<ex::set_value_t(char)>{};
        } else {
            return ex::completion_signatures<ex::set_value_t(int)>{};
        }
    }

    template<ex::receiver R>
    auto connect(R r) && {
        cat_letters += 'R';
        return cat_op<R, int>{std::move(r)};
    }
    template<ex::receiver R>
    auto connect(R r) const& {
        cat_letters += 'C';
        return cat_op<R, long>{std::move(r)};
    }
    template<ex::receiver R>
    auto connect(R r) & {
        cat_letters += 'L';
        return cat_op<R, char>{std::move(r)};
    }
};

// Generic callables that do nothing. They stand for the manifest's lambdas
// [](auto&&...) noexcept {} and [](auto&&...) {}, so their call operators are
// const, as a lambda's is.
struct noop_fn {
    void operator()(auto&&...) const noexcept {}
};
struct any_fn {
    void operator()(auto&&...) const {}
};

} // namespace q2d1
