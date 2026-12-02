// HELDOUT-B part D1 (stage-2 qualification): the must-fail translation units
// and their compiling positives.
//
//   FORGE_Q2_CASE    the challenge group (see each block)
//   FORGE_Q2_A       bulk, bulk_chunked or bulk_unchunked
//   FORGE_Q2_CHUNKED 1 when FORGE_Q2_A is bulk_chunked
//   FORGE_Q2_REJECT  absent or 0: the positive; n > 0: the n-th rejected form
//   FORGE_Q2_F       the callable of case 23
//   FORGE_Q2_MODE_M1 1 where the native policy objects are copyable
//
// A positive differs from its rejected forms only in the stated respect. A
// rejected form is satisfied by a substitution failure or a hard error.

#include <execution>

#include <exception>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#error "The D1 probes need native policy objects (M1 or M2)"
#endif
#if !defined(FORGE_Q2_REJECT)
#define FORGE_Q2_REJECT 0
#endif
#if !defined(FORGE_Q2_CHUNKED)
#define FORGE_Q2_CHUNKED 0
#endif
#if !defined(FORGE_Q2_A)
#define FORGE_Q2_A bulk
#endif

namespace ex = std::execution;
using E0 = ex::env<>;
inline constexpr auto& A = ex::FORGE_Q2_A;

// A receiver that accepts every completion; its environment is env<>.
struct accept_all {
    using receiver_concept = ex::receiver_tag;
    void set_value(auto&&...) && noexcept {}
    void set_error(auto&&) && noexcept {}
    void set_stopped() && noexcept {}
};

template<class R>
struct value_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest)); }
};

struct copyable_sender {
    using sender_concept = ex::sender_tag;
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return value_op<R>{std::move(r)}; }
};

struct move_only_sender {
    using sender_concept = ex::sender_tag;
    move_only_sender() = default;
    move_only_sender(const move_only_sender&) = delete;
    move_only_sender(move_only_sender&&) noexcept {}
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    template<ex::receiver R>
    auto connect(R r) && { return value_op<R>{std::move(r)}; }
};

struct counting_like {
    void operator()(auto&&...) {}
};

#if FORGE_Q2_CASE == 3
// B-D1-03: the participation rejections (T1 A3 to A6).
struct not_a_sender {};
enum E : int { three = 3 };
enum class SE : int { three = 3 };
struct to_int {
    operator int() const { return 3; }
};
struct move_only_fn {
    move_only_fn() = default;
    move_only_fn(const move_only_fn&) = delete;
    move_only_fn(move_only_fn&&) = default;
    void operator()(auto...) {}
};

int main() {
#if FORGE_Q2_REJECT == 0
    (void)A(ex::just(), ex::seq, 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 1 // (a) the sender replaced by 42
    (void)A(42, ex::seq, 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 2 // (b) an lvalue of a class with no sender interface
    not_a_sender plain;
    (void)A(plain, ex::seq, 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 3 // (c) the policy replaced by 0
    (void)A(ex::just(), 0, 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 4 // (d) the policy replaced by a reference_wrapper
    (void)A(ex::just(), std::cref(ex::seq), 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 5 // (e) the policy omitted
    (void)A(ex::just(), 3, [](auto...) {});
#elif FORGE_Q2_REJECT == 6 // (f) a floating-point shape
    (void)A(ex::just(), ex::seq, 3.0, [](auto...) {});
#elif FORGE_Q2_REJECT == 7 // (g) an unscoped enumeration shape
    (void)A(ex::just(), ex::seq, three, [](auto...) {});
#elif FORGE_Q2_REJECT == 8 // (h) a scoped enumeration shape
    (void)A(ex::just(), ex::seq, SE::three, [](auto...) {});
#elif FORGE_Q2_REJECT == 9 // (i) a class shape with a non-explicit conversion
    (void)A(ex::just(), ex::seq, to_int{}, [](auto...) {});
#elif FORGE_Q2_REJECT == 10 // (j) an rvalue of a move-only callable
    (void)A(ex::just(), ex::seq, 3, move_only_fn{});
#else
#error "unknown rejected form"
#endif
}

#elif FORGE_Q2_CASE == 4 || FORGE_Q2_CASE == 5 || FORGE_Q2_CASE == 6
// B-D1-04: volatile arguments.
struct VF {
    VF() = default;
    VF(VF&) = default;
    VF(const VF&) = default;
    VF(VF&&) = default;
    explicit VF(volatile VF&) {}
    void operator()(auto&&...) {}
};

#if FORGE_Q2_CASE == 4 // (a) the direct form copy-initializes the callable
int main() {
#if FORGE_Q2_REJECT
    volatile VF vf;
#else
    VF vf;
#endif
    (void)A(ex::just(), ex::seq, 3, vf);
}
#elif FORGE_Q2_CASE == 5 // (c) a volatile policy, direct form, unevaluated
#if FORGE_Q2_REJECT
using formed = decltype(A(ex::just(), std::declval<const volatile ex::sequenced_policy&>(), 3, VF{}));
#else
using formed = decltype(A(ex::just(), std::declval<const ex::sequenced_policy&>(), 3, VF{}));
#endif
int main() { return sizeof(formed) == 0; }
#else // (d) a volatile policy, bound form, unevaluated
#if FORGE_Q2_REJECT
using formed = decltype(A(std::declval<const volatile ex::sequenced_policy&>(), 3, VF{}));
#elif FORGE_Q2_MODE_M1
using formed = decltype(A(std::declval<const ex::sequenced_policy&>(), 3, VF{}));
#else
#error "In M2 the pairing positive of (d) is the direct form of (c)"
#endif
int main() { return sizeof(formed) == 0; }
#endif

#elif FORGE_Q2_CASE == 7
// B-D1-07: a noncopyable, nonmovable policy cannot be bound (M2 only).
#if FORGE_Q2_MODE_M1
#error "B-D1-07 applies in M2 only"
#endif
struct counter {
    using receiver_concept = ex::receiver_tag;
    int* values;
    void set_value() && noexcept { ++*values; }
};
int main() {
#if FORGE_Q2_REJECT
    (void)A(ex::seq, 3, [](auto...) noexcept {});
    return 0;
#else
    int values = 0;
    auto op = ex::connect(A(ex::just(), ex::seq, 3, [](auto...) noexcept {}), counter{&values});
    ex::start(op);
    return values == 1 ? 0 : 1;
#endif
}

#elif FORGE_Q2_CASE == 11
// B-D1-11: bulk's lowering is offered only for the bulk tag.
int main() {
    auto ch = ex::bulk_chunked(copyable_sender{}, ex::seq, 3, counting_like{});
    auto un = ex::bulk_unchunked(copyable_sender{}, ex::seq, 3, counting_like{});
    auto bk = ex::bulk(copyable_sender{}, ex::seq, 3, counting_like{});
    auto js = ex::just(1);
#if FORGE_Q2_REJECT == 0
    (void)ex::bulk.transform_sender(ex::set_value, bk, E0{});
#elif FORGE_Q2_REJECT == 1
    (void)ex::bulk.transform_sender(ex::set_value, ch, E0{});
#elif FORGE_Q2_REJECT == 2
    (void)ex::bulk.transform_sender(ex::set_value, un, E0{});
#elif FORGE_Q2_REJECT == 3
    (void)ex::bulk.transform_sender(ex::set_value, js, E0{});
#else
#error "unknown rejected form"
#endif
    (void)ch;
    (void)un;
    (void)bk;
    (void)js;
}

#elif FORGE_Q2_CASE == 14
// B-D1-14: an lvalue bulk sender with a noncopyable child cannot be lowered.
int main() {
    auto bk = ex::bulk(move_only_sender{}, ex::seq, 3, counting_like{});
#if FORGE_Q2_REJECT
    (void)ex::bulk.transform_sender(ex::set_value, bk, E0{});
#else
    (void)ex::bulk.transform_sender(ex::set_value, std::move(bk), E0{});
#endif
}

#elif FORGE_Q2_CASE == 21
// B-D1-21: a final-tag sender with a noncopyable child connects only as an rvalue.
int main() {
    auto m = A(move_only_sender{}, ex::seq, 2, counting_like{});
#if FORGE_Q2_REJECT
    auto op = ex::connect(m, accept_all{});
#else
    auto op = ex::connect(std::move(m), accept_all{});
#endif
    ex::start(op);
}

#elif FORGE_Q2_CASE == 23
// B-D1-23: a potentially throwing call adds set_error_t(exception_ptr), so a
// receiver without that completion cannot be connected.
template<class R>
struct multi_op {
    using operation_state_concept = ex::operation_state_tag;
    R dest;
    void start() & noexcept { ex::set_value(std::move(dest), 7); }
};
struct MultiS {
    using sender_concept = ex::sender_tag;
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(int), ex::set_value_t(std::string), ex::set_error_t(int)>{};
    }
    template<ex::receiver R>
    auto connect(R r) const { return multi_op<R>{std::move(r)}; }
};
#if FORGE_Q2_F == 1 // TH
struct F {
#if FORGE_Q2_CHUNKED
    void operator()(int, int, auto&) {}
#else
    void operator()(int, auto&) {}
#endif
};
#elif FORGE_Q2_F == 2 // Mixed
struct F {
#if FORGE_Q2_CHUNKED
    void operator()(int, int, int&) noexcept {}
    void operator()(int, int, std::string&) {}
#else
    void operator()(int, int&) noexcept {}
    void operator()(int, std::string&) {}
#endif
};
#else
#error "unknown callable"
#endif
struct RV {
    using receiver_concept = ex::receiver_tag;
    void set_value(int&&) && noexcept {}
    void set_value(std::string&&) && noexcept {}
    void set_error(int) && noexcept {}
#if !FORGE_Q2_REJECT
    // The positive is RE: it also accepts an exception_ptr.
    void set_error(std::exception_ptr) && noexcept {}
#endif
};
int main() {
    // Only the specified expression connect(S&&, RV). The operation is not
    // started: starting would instantiate the receiver's completions and hide
    // whether connect itself rejects the receiver.
    auto op = ex::connect(A(MultiS{}, ex::seq, 3, F{}), RV{});
    (void)op;
}

#elif FORGE_Q2_CASE == 24
// B-D1-24: with a non-dependent child, a callable that the child's values
// cannot call makes the complete program ill-formed (no phase asserted).
struct F {
#if FORGE_Q2_REJECT == 0
    void operator()(auto&&...) {}
#elif FORGE_Q2_REJECT == 1 // (a) too few parameters
    void operator()(int) {}
#elif FORGE_Q2_REJECT == 2 // (b) too many
    void operator()(int, int&, std::string&, int) {}
#elif FORGE_Q2_REJECT == 3 // (c) a datum is offered as an lvalue
    void operator()(int, int&&, std::string&) {}
#elif FORGE_Q2_REJECT == 4 // (d) the index is not convertible
    void operator()(std::string, int&, std::string&) {}
#elif FORGE_Q2_REJECT == 5 // (e) one index instead of two (bulk_chunked)
    void operator()(int, int&, std::string&) {}
#elif FORGE_Q2_REJECT == 6 // (f) two indices instead of one (bulk, bulk_unchunked)
    void operator()(int, int, int&, std::string&) {}
#else
#error "unknown rejected form"
#endif
};
int main() {
    auto s = A(ex::just(1, std::string("x")), ex::seq, 3, F{});
    auto op = ex::connect(std::move(s), accept_all{});
    ex::start(op);
}

#elif FORGE_Q2_CASE == 30
// B-D1-30: bool as a shape; the positive is the same unit with bulk_chunked.
int main() {
    auto s = A(ex::just(), ex::seq, true, [](auto...) {});
    auto op = ex::connect(std::move(s), accept_all{});
    ex::start(op);
}

#else
#error "unknown FORGE_Q2_CASE"
#endif
