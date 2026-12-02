// HELDOUT-B part I2a: compile controls. FORGE_Q2_CASE selects the case,
// FORGE_Q2_ALGO the bulk function object (0 chunked, 1 unchunked, 2 bulk),
// FORGE_Q2_PF the policy-free replay, FORGE_Q2_SEQ the non-parallel policy class
// (ex::seq, or the serial policy of the replay), and FORGE_Q2_REJECT the
// ill-formed arm.
// Without FORGE_Q2_REJECT the unit is the paired positive: it differs from the
// rejected arm only in the stated respect, and it links.
//
//  1 ERASURE          B-I2A-08  task_scheduler{get_parallel_scheduler()}
//  2 TRANSFORM_BULK   B-I2A-09  PD::transform_sender(set_value, <bulk_t sender>, env<>)
//  3 TRANSFORM_THEN   B-I2A-09  PD::transform_sender(set_value, <then sender>, env<>)
//  4 TRANSFORM_START  B-I2A-09  PD::transform_sender(start, <final-tag sender>, env<>)
//  5 NOSCH            B-I2A-10  connect over a value child without a completion scheduler
//  6 OTHERSCH         B-I2A-10  connect over a value child naming another scheduler
//  7 RVALUE_INDEX     B-I2A-12  bulk_unchunked, parallel arm, callable taking size_t&&
//  8 DATUM            B-I2A-17  connect over a child sending MO&
//  9 NO_STOPPED       B-I2A-18  a receiver without set_stopped(), child sending int&
// 10 NO_ERROR         B-I2A-18  a receiver without set_error(exception_ptr), same child
//
// Cases 8 to 10 hold the connect expression only, in both arms, and are
// registered for each bulk function object, both policy classes and both
// routes. Their positive receiver accepts every completion of the bulk sender.

#include <execution>
#include "native_policy_config.hpp"

#include <cstddef>
#include <exception>
#include <memory>
#include <utility>

#if !defined(FORGE_Q2_CASE)
#error "FORGE_Q2_CASE selects the control"
#endif
#if !defined(FORGE_Q2_ALGO)
#define FORGE_Q2_ALGO 0
#endif
#if !defined(FORGE_Q2_PF)
#define FORGE_Q2_PF 0
#endif
#if !defined(FORGE_Q2_SEQ)
#define FORGE_Q2_SEQ 0
#endif

namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;

struct marker_policy {};
template<>
inline constexpr bool std::execution::__forge_scheduler_bulk::__parallel_bulk_policy<marker_policy> = true;

// The program-supplied provider: a backend that always succeeds, inline.
struct inline_backend final : spi::parallel_scheduler_backend {
    void schedule(spi::receiver_proxy& r, std::span<std::byte>) noexcept override { r.set_value(); }
    void schedule_bulk_chunked(std::size_t n, spi::bulk_item_receiver_proxy& r,
                               std::span<std::byte>) noexcept override {
        if (n) r.execute(0, n);
        r.set_value();
    }
    void schedule_bulk_unchunked(std::size_t n, spi::bulk_item_receiver_proxy& r,
                                 std::span<std::byte>) noexcept override {
        for (std::size_t i = 0; i != n; ++i) r.execute(i, i + 1);
        r.set_value();
    }
};

std::shared_ptr<spi::parallel_scheduler_backend>
std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    return std::make_shared<inline_backend>();
}

using PD = decltype(ex::get_domain(std::declval<ex::parallel_scheduler>()));

struct MO {
    MO() = default;
    MO(MO&&) noexcept = default;
    MO(const MO&) = delete;
};

// Accepts every completion used here.
struct full_receiver {
    using receiver_concept = ex::receiver_tag;
    template<class... Vs>
    void set_value(Vs&&...) && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
    void set_stopped() && noexcept {}
};

struct no_stopped_receiver {
    using receiver_concept = ex::receiver_tag;
    template<class... Vs>
    void set_value(Vs&&...) && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
};

struct no_error_receiver {
    using receiver_concept = ex::receiver_tag;
    template<class... Vs>
    void set_value(Vs&&...) && noexcept {}
    void set_stopped() && noexcept {}
};

struct quiet {
    template<class... Args>
    void operator()(Args&&...) const noexcept {}
};

struct rvalue_index_only {
    void operator()(std::size_t&&) const noexcept {}
};

struct nothing {
    void operator()() const noexcept {}
};

struct ps_attrs {
    ex::parallel_scheduler scheduler;
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    ex::parallel_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>,
                                 const Envs&...) const noexcept { return scheduler; }
};
struct value_domain_attrs {
    explicit value_domain_attrs(const ex::parallel_scheduler&) noexcept {}
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
};
struct other_scheduler_attrs {
    explicit other_scheduler_attrs(const ex::parallel_scheduler&) noexcept {}
    template<class... Envs>
    PD query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    ex::inline_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>,
                               const Envs&...) const noexcept { return {}; }
};

// A child completing with set_value(), with the stated attributes.
template<class Attrs>
struct unit_child {
    using sender_concept = ex::sender_tag;
    ex::parallel_scheduler scheduler;
    Attrs get_env() const noexcept { return Attrs{scheduler}; }
    template<class Self, class Env>
    static constexpr ex::completion_signatures<ex::set_value_t()> get_completion_signatures() noexcept {
        return {};
    }
    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        void start() & noexcept { ex::set_value(std::move(rcvr)); }
    };
    template<class R>
    op<R> connect(R rcvr) const { return {std::move(rcvr)}; }
};

// A child sending its move-only datum as an lvalue (Ref) or as an rvalue.
template<bool Ref>
struct mo_child {
    using sender_concept = ex::sender_tag;
    ex::parallel_scheduler scheduler;
    ps_attrs get_env() const noexcept { return {scheduler}; }
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (Ref) return ex::completion_signatures<ex::set_value_t(MO&)>{};
        else return ex::completion_signatures<ex::set_value_t(MO)>{};
    }
    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        MO datum;
        void start() & noexcept {
            if constexpr (Ref) ex::set_value(std::move(rcvr), datum);
            else ex::set_value(std::move(rcvr), std::move(datum));
        }
    };
    template<class R>
    op<R> connect(R rcvr) const { return {std::move(rcvr), {}}; }
};

// A child of the parallel scheduler advertising exactly set_value_t(int&).
struct ref_child {
    using sender_concept = ex::sender_tag;
    ex::parallel_scheduler scheduler;
    ps_attrs get_env() const noexcept { return {scheduler}; }
    template<class Self, class Env>
    static constexpr ex::completion_signatures<ex::set_value_t(int&)> get_completion_signatures() noexcept {
        return {};
    }
    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        int datum;
        void start() & noexcept { ex::set_value(std::move(rcvr), datum); }
    };
    template<class R>
    op<R> connect(R rcvr) const { return {std::move(rcvr), 1}; }
};

#if FORGE_Q2_ALGO == 0
inline constexpr auto algo = ex::bulk_chunked;
#elif FORGE_Q2_ALGO == 1
inline constexpr auto algo = ex::bulk_unchunked;
#else
inline constexpr auto algo = ex::bulk;
#endif

#if FORGE_Q2_CASE != 1 && !FORGE_Q2_PF && !FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
#error "Without native policy objects only ERASURE and the policy-free replay exist"
#endif

// The selected route and policy class: the public direct form with ex::par
// or ex::seq, or the policy-free entry with the marker or the serial policy.
#if FORGE_Q2_PF || FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
template<class S, class Shape, class Fn>
auto parallel_bulk(S&& source, Shape shape, Fn fn) {
#if FORGE_Q2_PF && FORGE_Q2_SEQ
    return ex::__forge_bulk::__make_bulk<std::remove_cvref_t<decltype(algo)>>(
        std::forward<S>(source), ex::__forge_bulk::__serial_policy{}, shape, std::move(fn));
#elif FORGE_Q2_PF
    return ex::__forge_bulk::__make_bulk<std::remove_cvref_t<decltype(algo)>>(
        std::forward<S>(source), marker_policy{}, shape, std::move(fn));
#elif FORGE_Q2_SEQ
    return algo(std::forward<S>(source), ex::seq, shape, std::move(fn));
#else
    return algo(std::forward<S>(source), ex::par, shape, std::move(fn));
#endif
}
#endif

template<class S, class R>
void run(S&& sender, R receiver) {
    auto op = ex::connect(std::forward<S>(sender), std::move(receiver));
    ex::start(op);
}

// The connect expression alone: the operation is not started, so a rejection
// can only come from connect itself.
template<class S, class R>
void connect_only(S&& sender, R receiver) {
    (void)ex::connect(std::forward<S>(sender), std::move(receiver));
}

struct inf_sch {
    using scheduler_concept = ex::scheduler_tag;
    struct sender {
        using sender_concept = ex::sender_tag;
        template<class Self, class... Env>
        static constexpr ex::completion_signatures<ex::set_value_t()> get_completion_signatures() noexcept {
            return {};
        }
        struct attrs {
            inf_sch query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept { return {}; }
        };
        attrs get_env() const noexcept { return {}; }
        template<class R>
        struct op {
            using operation_state_concept = ex::operation_state_tag;
            R rcvr;
            void start() & noexcept { ex::set_value(std::move(rcvr)); }
        };
        template<class R>
        op<R> connect(R rcvr) const { return {std::move(rcvr)}; }
    };
    sender schedule() const noexcept { return {}; }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    bool operator==(const inf_sch&) const noexcept { return true; }
};

int main() {
#if FORGE_Q2_CASE == 1
#  if defined(FORGE_Q2_REJECT)
    ex::task_scheduler erased{ex::get_parallel_scheduler()};
#  else
    ex::task_scheduler erased{inf_sch{}};
#  endif
    run(ex::schedule(erased), full_receiver{});
#else
    auto ps = ex::get_parallel_scheduler();
#  if FORGE_Q2_CASE == 2
#    if defined(FORGE_Q2_REJECT)
    auto x = ex::bulk(ex::schedule(ps), ex::seq, 3, quiet{});
#    else
    auto x = algo(ex::schedule(ps), ex::seq, 3, quiet{});
#    endif
    (void)PD::transform_sender(ex::set_value, x, ex::env<>{});
#  elif FORGE_Q2_CASE == 3
#    if defined(FORGE_Q2_REJECT)
    auto x = ex::then(ex::schedule(ps), nothing{});
#    else
    auto x = algo(ex::schedule(ps), ex::seq, 3, quiet{});
#    endif
    (void)PD::transform_sender(ex::set_value, x, ex::env<>{});
#  elif FORGE_Q2_CASE == 4
    auto x = algo(ex::schedule(ps), ex::seq, 3, quiet{});
#    if defined(FORGE_Q2_REJECT)
    (void)PD::transform_sender(ex::start, x, ex::env<>{});
#    else
    (void)PD::transform_sender(ex::set_value, x, ex::env<>{});
#    endif
#  elif FORGE_Q2_CASE == 5
#    if defined(FORGE_Q2_REJECT)
    run(parallel_bulk(unit_child<value_domain_attrs>{ps}, 3, quiet{}), full_receiver{});
#    else
    run(parallel_bulk(ex::schedule(ps), 3, quiet{}), full_receiver{});
#    endif
#  elif FORGE_Q2_CASE == 6
#    if defined(FORGE_Q2_REJECT)
    run(parallel_bulk(unit_child<other_scheduler_attrs>{ps}, 3, quiet{}), full_receiver{});
#    else
    run(parallel_bulk(ex::schedule(ps), 3, quiet{}), full_receiver{});
#    endif
#  elif FORGE_Q2_CASE == 7
    // The recorded wording conflict: the parallel arm names a size_t lvalue.
#    if defined(FORGE_Q2_REJECT)
    run(parallel_bulk(ex::schedule(ps), std::size_t{3}, rvalue_index_only{}), full_receiver{});
#    else
    // The same callable under the serial default (a just() child).
    run(parallel_bulk(ex::just(), std::size_t{3}, rvalue_index_only{}), full_receiver{});
#    endif
#  elif FORGE_Q2_CASE == 8
#    if defined(FORGE_Q2_REJECT)
    connect_only(parallel_bulk(mo_child<true>{ps}, 3, quiet{}), full_receiver{});
#    else
    connect_only(parallel_bulk(mo_child<false>{ps}, 3, quiet{}), full_receiver{});
#    endif
#  elif FORGE_Q2_CASE == 9
#    if defined(FORGE_Q2_REJECT)
    connect_only(parallel_bulk(ref_child{ps}, 3, quiet{}), no_stopped_receiver{});
#    else
    connect_only(parallel_bulk(ref_child{ps}, 3, quiet{}), full_receiver{});
#    endif
#  elif FORGE_Q2_CASE == 10
#    if defined(FORGE_Q2_REJECT)
    connect_only(parallel_bulk(ref_child{ps}, 3, quiet{}), no_error_receiver{});
#    else
    connect_only(parallel_bulk(ref_child{ps}, 3, quiet{}), full_receiver{});
#    endif
#  else
#    error "unknown FORGE_Q2_CASE"
#  endif
#endif
}
