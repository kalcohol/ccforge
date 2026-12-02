// HELDOUT-B part E2: compile controls. FORGE_Q2_CASE selects the challenge,
// FORGE_Q2_REJECT its ill-formed arm; every arm differs from its compiling
// positive in the stated respect only. FORGE_Q2_TAG is the adaptor (a final tag,
// or bulk in cases 9 to 11), FORGE_Q2_POLICY the policy of cases 9 to 11 (par or
// seq, so that the one-item arm is covered too) and FORGE_Q2_CHILD the child of
// cases 10 and 11: 0 is V, 1 is VE, 2 is schedule(ts).
//
//   1  B-E2-07 (5)  a wrapped customization completing with set_error(int)
//   2  B-E2-16      the task transform on a bulk_t sender
//   3  B-E2-16      the task transform on a then sender
//   4  B-E2-16      the task transform with the start tag
//   5  B-E2-16      the untagged task transform
//   6  B-E2-16      the task transform on an lvalue with a move-only child
//   7  B-E2-18      TS-1: connect with no contextual scheduler
//   8  B-E2-18      TS-2: connect with another scheduler type
//   9  B-E2-24      D-6: connect with a move-only datum sent as an lvalue
//  10  B-E2-25      connect to a receiver without set_stopped
//  11  B-E2-25      connect to a receiver without set_error(exception_ptr)
//                   (10 and 11 share one positive: a receiver that accepts every
//                   completion of the bulk sender. Each unit forms the connect
//                   expression only and never starts the operation, so that a
//                   rejection can come from connect alone.)
//  12  B-E2-29      connect where the scheduler query sees no forwarded answer
#include <execution>

#include "native_policy_config.hpp"

#if !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#error "The part E2 public-route probes need native execution policy objects"
#endif

#include <exception>
#include <memory>
#include <type_traits>
#include <utility>

#ifndef FORGE_Q2_TAG
#define FORGE_Q2_TAG bulk_chunked
#endif
#ifndef FORGE_Q2_POLICY
#define FORGE_Q2_POLICY par
#endif
#ifndef FORGE_Q2_CHILD
#define FORGE_Q2_CHILD 0
#endif

namespace ex = std::execution;
using E0 = ex::env<>;

template<class S>
concept plain_bulk = requires { typename ex::tag_of_t<S>; } && std::same_as<ex::tag_of_t<S>, ex::bulk_t>;

#if FORGE_Q2_CASE == 1 && defined(FORGE_Q2_REJECT)
using wrapped_error = int;
#else
using wrapped_error = std::exception_ptr;
#endif

struct wrapped_domain {
    template<plain_bulk S, class Env>
    auto transform_sender(ex::set_value_t, S&&, const Env&) const -> decltype(ex::just_error(wrapped_error{})) {
        return ex::just_error(wrapped_error{});
    }
};

template<class Domain>
struct scheduler {
    using scheduler_concept = ex::scheduler_tag;
    struct sender {
        using sender_concept = ex::sender_tag;
        template<class R>
        struct operation {
            using operation_state_concept = ex::operation_state_tag;
            R receiver;
            void start() & noexcept { ex::set_value(std::move(receiver)); }
        };
        template<class Self, class Env>
        static constexpr auto get_completion_signatures() noexcept
            -> ex::completion_signatures<ex::set_value_t()> { return {}; }
        template<ex::receiver R>
        auto connect(R receiver) const noexcept -> operation<R> { return {std::move(receiver)}; }
        scheduler get_env() const noexcept { return {}; }
    };
    sender schedule() const noexcept { return {}; }
    Domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const scheduler&) const noexcept = default;
};

using TD = decltype(ex::get_completion_domain<ex::set_value_t>(std::declval<const ex::task_scheduler&>()));

struct work {
    template<class... Args>
    void operator()(Args&&...) noexcept {}
};

struct ts_attrs {
    ex::task_scheduler ts;
    template<class... Envs>
    ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept { return ts; }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};
struct domain_only_attrs {
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};
struct other_scheduler_attrs {
    template<class... Envs>
    ex::inline_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};

struct move_only {
    move_only() = default;
    move_only(move_only&&) = default;
    move_only& operator=(move_only&&) = default;
};

// A child that names its attributes and sends one value of type V (or none).
template<class Attrs, class Sig = ex::set_value_t(), class Guard = int>
struct child {
    using sender_concept = ex::sender_tag;
    Attrs attrs;
    Guard guard{};
    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept {} // the probes never start it
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept -> ex::completion_signatures<Sig> { return {}; }
    Attrs get_env() const noexcept { return attrs; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> { return {std::move(receiver)}; }
};

struct full_receiver {
    using receiver_concept = ex::receiver_tag;
    template<class... Vs> void set_value(Vs&&...) && noexcept {}
    void set_error(std::exception_ptr) && noexcept {}
    void set_stopped() && noexcept {}
};

// B-E2-25: the receiver of cases 10 and 11. The positive accepts every
// completion of the bulk sender over the selected child (the child's own
// set_error(long) for VE included); a rejected arm lacks exactly one member.
struct bulk_receiver {
    using receiver_concept = ex::receiver_tag;
    template<class... Vs> void set_value(Vs&&...) && noexcept {}
#if !(defined(FORGE_Q2_REJECT) && FORGE_Q2_CASE == 11)
    void set_error(std::exception_ptr) && noexcept {}
#endif
#if FORGE_Q2_CHILD == 1
    void set_error(long) && noexcept {}
#endif
#if !(defined(FORGE_Q2_REJECT) && FORGE_Q2_CASE == 10)
    void set_stopped() && noexcept {}
#endif
};

// B-E2-25: a child that names its attributes and advertises a signature set.
template<class Attrs, class Sigs>
struct sigs_child {
    using sender_concept = ex::sender_tag;
    Attrs attrs;
    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept {} // the probes never start it
    };
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept -> Sigs { return {}; }
    Attrs get_env() const noexcept { return attrs; }
    template<ex::receiver R>
    auto connect(R receiver) const -> operation<R> { return {std::move(receiver)}; }
};
using V = sigs_child<ts_attrs, ex::completion_signatures<ex::set_value_t(int&)>>;
using VE = sigs_child<ts_attrs, ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(long)>>;

struct datum {
    datum() = default;
    datum(datum&&) = default;
    datum(const datum&) = delete;
};

// B-E2-29: the scheduler is named only to an environment that answers the
// forwarding query and hides the other one.
struct FwdQ {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct HidQ {
    constexpr bool query(std::forwarding_query_t) const noexcept { return false; }
};
struct both_env {
    int query(FwdQ) const noexcept { return 1; }
    int query(HidQ) const noexcept { return 1; }
};
template<class Env>
concept answers_fwd = requires(const Env& env) { env.query(FwdQ{}); };
template<class Env>
concept answers_hid = requires(const Env& env) { env.query(HidQ{}); };
struct ctx_attrs {
    ex::task_scheduler ts;
    template<class Env>
        requires answers_fwd<Env> && (!answers_hid<Env>)
    ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, const Env&) const noexcept { return ts; }
    template<class... Envs>
    TD query(ex::get_completion_domain_t<ex::set_value_t>, Envs&&...) const noexcept { return {}; }
};
template<class Env>
struct env_receiver {
    using receiver_concept = ex::receiver_tag;
    Env get_env() const noexcept { return {}; }
    template<class... Vs> void set_value(Vs&&...) && noexcept {}
    void set_error(std::exception_ptr) && noexcept {}
    void set_stopped() && noexcept {}
};

int main() {
    ex::task_scheduler ts{scheduler<ex::default_domain>{}};
#if FORGE_Q2_CASE == 1
    // The erased slots are instantiated with the eraser.
    ex::task_scheduler wrapped{scheduler<wrapped_domain>{}};
    (void)wrapped;
#elif FORGE_Q2_CASE == 2
    auto b = ex::FORGE_Q2_TAG(ex::schedule(ts), ex::seq, 3, work{});
    auto k = ex::bulk(ex::schedule(ts), ex::seq, 3, work{});
    (void)TD::transform_sender(ex::set_value, b, E0{});
#  if defined(FORGE_Q2_REJECT)
    (void)TD::transform_sender(ex::set_value, k, E0{});
#  endif
    (void)k;
#elif FORGE_Q2_CASE == 3
    auto b = ex::FORGE_Q2_TAG(ex::schedule(ts), ex::seq, 3, work{});
    auto t = ex::then(ex::schedule(ts), work{});
    (void)TD::transform_sender(ex::set_value, b, E0{});
#  if defined(FORGE_Q2_REJECT)
    (void)TD::transform_sender(ex::set_value, t, E0{});
#  endif
    (void)t;
#elif FORGE_Q2_CASE == 4
    auto b = ex::FORGE_Q2_TAG(ex::schedule(ts), ex::seq, 3, work{});
#  if defined(FORGE_Q2_REJECT)
    (void)TD::transform_sender(ex::start, b, E0{});
#  else
    (void)TD::transform_sender(ex::set_value, b, E0{});
#  endif
#elif FORGE_Q2_CASE == 5
    auto b = ex::FORGE_Q2_TAG(ex::schedule(ts), ex::seq, 3, work{});
#  if defined(FORGE_Q2_REJECT)
    (void)TD::transform_sender(b, E0{});
#  else
    (void)TD::transform_sender(ex::set_value, b, E0{});
#  endif
#elif FORGE_Q2_CASE == 6
    auto m = ex::FORGE_Q2_TAG(child<ts_attrs, ex::set_value_t(), move_only>{{ts}}, ex::seq, 3, work{});
#  if defined(FORGE_Q2_REJECT)
    (void)TD::transform_sender(ex::set_value, m, E0{});
#  else
    (void)TD::transform_sender(ex::set_value, std::move(m), E0{});
#  endif
#elif FORGE_Q2_CASE == 7 || FORGE_Q2_CASE == 8
#  if !defined(FORGE_Q2_REJECT)
    auto b = ex::FORGE_Q2_TAG(child<ts_attrs>{{ts}}, ex::par, 4, work{});
#  elif FORGE_Q2_CASE == 7
    auto b = ex::FORGE_Q2_TAG(child<domain_only_attrs>{}, ex::par, 4, work{});
#  else
    auto b = ex::FORGE_Q2_TAG(child<other_scheduler_attrs>{}, ex::par, 4, work{});
#  endif
    auto op = ex::connect(std::move(b), full_receiver{});
    (void)op;
#elif FORGE_Q2_CASE == 9
#  if defined(FORGE_Q2_REJECT)
    auto b = ex::FORGE_Q2_TAG(child<ts_attrs, ex::set_value_t(datum&)>{{ts}}, ex::FORGE_Q2_POLICY, 3, work{});
#  else
    auto b = ex::FORGE_Q2_TAG(child<ts_attrs, ex::set_value_t(datum)>{{ts}}, ex::FORGE_Q2_POLICY, 3, work{});
#  endif
    auto op = ex::connect(std::move(b), full_receiver{});
    (void)op;
#elif FORGE_Q2_CASE == 10 || FORGE_Q2_CASE == 11
#  if FORGE_Q2_CHILD == 0
    auto b = ex::FORGE_Q2_TAG(V{{ts}}, ex::FORGE_Q2_POLICY, 3, work{});
#  elif FORGE_Q2_CHILD == 1
    auto b = ex::FORGE_Q2_TAG(VE{{ts}}, ex::FORGE_Q2_POLICY, 3, work{});
#  elif FORGE_Q2_CHILD == 2
    auto b = ex::FORGE_Q2_TAG(ex::schedule(ts), ex::FORGE_Q2_POLICY, 3, work{});
#  else
#    error "Unknown FORGE_Q2_CHILD"
#  endif
    // The connect expression only: the operation is never started.
    auto op = ex::connect(std::move(b), bulk_receiver{});
    (void)op;
#elif FORGE_Q2_CASE == 12
    auto b = ex::FORGE_Q2_TAG(child<ctx_attrs>{{ts}}, ex::par, 2, work{});
#  if defined(FORGE_Q2_REJECT)
    auto op = ex::connect(std::move(b), env_receiver<E0>{});
#  else
    auto op = ex::connect(std::move(b), env_receiver<both_env>{});
#  endif
    (void)op;
#else
#  error "Unknown FORGE_Q2_CASE"
#endif
    (void)ts;
}
