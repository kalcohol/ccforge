#pragma once

// Fixtures of HELDOUT-B part D2 (domain routing of bulk senders through the
// public CPOs). They are written from the manifest's "Routing fixtures" and
// use public <execution> names only. The header has no test-framework
// dependency, so the configure probes share it with the runtime target.

#include <execution>

#include <array>
#include <concepts>
#include <cstddef>
#include <exception>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <vector>

namespace q2d2 {

namespace ex = std::execution;
using E0 = ex::env<>;

template<class T>
concept bulk_tag = std::same_as<T, ex::bulk_t> || std::same_as<T, ex::bulk_chunked_t> ||
    std::same_as<T, ex::bulk_unchunked_t>;

template<bulk_tag T>
inline constexpr int tag_index = std::same_as<T, ex::bulk_t> ? 0 : std::same_as<T, ex::bulk_chunked_t> ? 1 : 2;

template<class T>
concept has_tag = requires { typename ex::tag_of_t<T>; };

template<class...>
struct tl {};

// Handler sets: one bit per pair of pass and sender tag.
inline constexpr unsigned V_BULK = 1, V_CHUNK = 2, V_UNCH = 4, V_ALL = 7;
inline constexpr unsigned S_BULK = 8, S_CHUNK = 16, S_UNCH = 32, S_ALL = 56;

struct dom_counts {
    std::array<int, 3> value{};
    std::array<int, 3> start{};
    bool value_lvalue = false;
    bool value_const = false;
    bool start_lvalue = false;
    int value_tag = -1;
    int start_tag = -1;
    const std::type_info* policy = nullptr;
    bool policy_const = false;
    const void* policy_addr = nullptr;
    const std::type_info* shape_type = nullptr;
    long long shape = -1;
    const std::type_info* fn = nullptr;
};

// Domains are selected by type, so their records are keyed by an identifier.
template<int Id>
inline dom_counts counts_of{};

struct globals {
    int term_started = 0;
    int child_starts = 0;
    int copies = 0;
    int moves = 0;
    bool armed = false;
    bool conn_F = false;
    bool conn_H = false;
    int late_read = 0;
    // What the late child of B-D2-19 was given, recorded for the report only.
    std::size_t late_live = 0;
    std::size_t late_view_size = 0;
    bool late_view_ref = false;
    bool late_view_owns = false;
    std::vector<std::vector<long long>> log;
};
inline globals g;

inline void reset() {
    counts_of<0> = {};
    counts_of<1> = {};
    counts_of<2> = {};
    g = {};
}

// Program-defined queries.
struct MarkQ {
    template<class Env>
        requires requires(const Env& env, const MarkQ& self) { env.query(self); }
    decltype(auto) operator()(const Env& env) const noexcept { return env.query(*this); }
};

struct FwdQ {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
    template<class Env>
        requires requires(const Env& env, const FwdQ& self) { env.query(self); }
    decltype(auto) operator()(const Env& env) const noexcept { return env.query(*this); }
};

struct HidQ {
    template<class Env>
        requires requires(const Env& env, const HidQ& self) { env.query(self); }
    decltype(auto) operator()(const Env& env) const noexcept { return env.query(*this); }
};

template<class Env>
concept answers_mark = requires(const Env& env) { env.query(MarkQ{}); };
template<class Env>
concept answers_fwd = requires(const Env& env) { env.query(FwdQ{}); };
template<class Env>
concept answers_hid = requires(const Env& env) { env.query(HidQ{}); };

// The index recorder. Every argument is logged: the indices, then the datums.
struct Idx {
    template<class... A>
    void operator()(const A&... a) noexcept { g.log.push_back({static_cast<long long>(a)...}); }
};

// The calls [exec.bulk]/9 requires of a replacement, for one value completion.
template<class Kind, class Shape, class F, class... Vs>
inline constexpr bool nothrow_call = std::same_as<Kind, ex::bulk_chunked_t>
    ? std::is_nothrow_invocable_v<F&, Shape, Shape, Vs&...>
    : std::is_nothrow_invocable_v<F&, Shape, Vs&...>;

template<class Kind, class Shape, class F, class... Vs>
void do_calls(Shape shape, F& f, Vs&... vs) {
    if constexpr (std::same_as<Shape, bool>) {
        // A bool shape is not incremented.
        if (shape) {
            if constexpr (std::same_as<Kind, ex::bulk_chunked_t>) f(false, true, vs...);
            else f(false, vs...);
        }
    } else if constexpr (std::same_as<Kind, ex::bulk_chunked_t>) {
        if (Shape(0) < shape) f(Shape(0), Shape(shape), vs...);
    } else {
        for (Shape i = 0; i < shape; ++i) f(Shape(i), vs...);
    }
}

template<class Kind, class Shape, class F, class Sig>
inline constexpr bool sig_nothrow = true;
template<class Kind, class Shape, class F, class... Ts>
inline constexpr bool sig_nothrow<Kind, Shape, F, ex::set_value_t(Ts...)> = nothrow_call<Kind, Shape, F, Ts...>;

template<class CS, class Kind, class Shape, class F>
struct term_sigs;
template<class... Sigs, class Kind, class Shape, class F>
struct term_sigs<ex::completion_signatures<Sigs...>, Kind, Shape, F> {
    static constexpr bool nothrow = (sig_nothrow<Kind, Shape, F, Sigs> && ...);
    static constexpr bool has_eptr = (std::same_as<Sigs, ex::set_error_t(std::exception_ptr)> || ...);
    using type = std::conditional_t<nothrow || has_eptr, ex::completion_signatures<Sigs...>,
        ex::completion_signatures<Sigs..., ex::set_error_t(std::exception_ptr)>>;
};

// The terminal replacement. It is not decomposable, so it has no tag and no
// tag transform; its attributes are env<>.
template<class Kind, class Child, class Shape, class F>
class Term {
    Child child_;
    Shape shape_;
    F f_;

    // The callable and the receiver live in the operation: a receiver must be
    // nothrow-movable, and the callable need not be.
    template<class R>
    struct state {
        Shape shape;
        F f;
        R out;
    };

    template<class R>
    struct inner {
        using receiver_concept = ex::receiver_tag;
        state<R>* self;

        template<class... Vs>
        void set_value(Vs&&... vs) && noexcept {
            if constexpr (nothrow_call<Kind, Shape, F, Vs...>) {
                do_calls<Kind>(self->shape, self->f, vs...);
            } else {
                try {
                    do_calls<Kind>(self->shape, self->f, vs...);
                } catch (...) {
                    ex::set_error(std::move(self->out), std::current_exception());
                    return;
                }
            }
            ex::set_value(std::move(self->out), static_cast<Vs&&>(vs)...);
        }
        template<class E>
        void set_error(E&& error) && noexcept { ex::set_error(std::move(self->out), static_cast<E&&>(error)); }
        void set_stopped() && noexcept { ex::set_stopped(std::move(self->out)); }
        decltype(auto) get_env() const noexcept { return ex::get_env(self->out); }
    };

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        state<R> data;
        ex::connect_result_t<Child, inner<R>> child_op;

        op(Child&& child, Shape shape, F&& f, R&& rcvr)
            : data{shape, std::move(f), std::move(rcvr)},
              child_op(ex::connect(std::move(child), inner<R>{&data})) {}
        op(op&&) = delete;
        void start() & noexcept {
            ++g.term_started;
            ex::start(child_op);
        }
    };

public:
    using sender_concept = ex::sender_tag;

    template<class C, class Fn>
    Term(C&& child, Shape shape, Fn&& f)
        : child_(static_cast<C&&>(child)), shape_(shape), f_(static_cast<Fn&&>(f)) {}

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        return typename term_sigs<ex::completion_signatures_of_t<Child, Env>, Kind, Shape, F>::type{};
    }

    E0 get_env() const noexcept { return {}; }

    template<ex::receiver R>
    auto connect(R rcvr) && -> op<R> {
        return op<R>{std::move(child_), shape_, std::move(f_), std::move(rcvr)};
    }
};

template<class T>
inline constexpr bool is_term = false;
template<class Kind, class Child, class Shape, class F>
inline constexpr bool is_term<Term<Kind, Child, Shape, F>> = true;

// Which handler built a replacement: the kind is the tag of the sender it got.
template<class T, class Kind>
inline constexpr bool is_term_of = false;
template<class Kind, class Child, class Shape, class F>
inline constexpr bool is_term_of<Term<Kind, Child, Shape, F>, Kind> = true;

// Decompose a bulk sender by structured bindings, optionally record what a
// value handler is required to record, and build the replacement.
template<class S>
auto make_term(S&& sndr, dom_counts* record) {
    using Tag = ex::tag_of_t<S>;
    auto&& [tag, data, child] = static_cast<S&&>(sndr);
    auto&& [policy, shape, f] = data;
    using Child = std::remove_cvref_t<decltype(child)>;
    using Shape = std::remove_cvref_t<decltype(shape)>;
    using Fn = std::remove_cvref_t<decltype(f)>;
    if (record) {
        record->policy = &typeid(std::remove_cvref_t<decltype((policy))>);
        record->policy_const = std::is_const_v<std::remove_reference_t<decltype((policy))>>;
        record->policy_addr = std::addressof(policy);
        record->shape_type = &typeid(Shape);
        record->shape = static_cast<long long>(shape);
        record->fn = &typeid(Fn);
    }
    (void)tag;
    return Term<Tag, Child, Shape, Fn>(std::forward_like<S>(child), shape, std::forward_like<S>(f));
}

template<class Attrs, class... Sigs>
struct Snd;

template<class D>
struct val_attrs {
    template<class... Envs>
    D query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
};

template<class DT, class DV>
struct tv_attrs {
    template<class... Envs>
    DT query(ex::get_completion_domain_t<void>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    DV query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
};

template<class D>
struct err_attrs {
    template<class... Envs>
    D query(ex::get_completion_domain_t<ex::set_error_t>, const Envs&...) const noexcept { return {}; }
};

template<class D, class... Sigs>
using RVal = Snd<val_attrs<D>, Sigs...>;

enum class mode { plain, rvalue_only, env_mark, to_other, identity, delegate, start_term };

template<unsigned Mask, class S, int Shift>
concept handles = bulk_tag<ex::tag_of_t<S>> && (((Mask >> (tag_index<ex::tag_of_t<S>> + Shift)) & 1u) != 0);

template<class S, class Tag>
concept tagged = bulk_tag<ex::tag_of_t<S>> && std::same_as<ex::tag_of_t<S>, Tag>;

// The recording domain. It does not derive from default_domain, and it has a
// handler only for the pairs in Mask; every other call is ill-formed.
template<unsigned Mask, int Id = 0, mode M = mode::plain>
struct Rec {
    template<class S, class Env>
        requires handles<Mask, S, 0> &&
            (M != mode::rvalue_only || !tagged<S, ex::bulk_t> ||
                (!std::is_reference_v<S> && !std::is_const_v<S>)) &&
            (M != mode::env_mark || answers_mark<Env>)
    decltype(auto) transform_sender(ex::set_value_t, S&& sndr, const Env& env) const {
        auto& record = counts_of<Id>;
        ++record.value[tag_index<ex::tag_of_t<S>>];
        record.value_tag = tag_index<ex::tag_of_t<S>>;
        record.value_lvalue = std::is_lvalue_reference_v<S>;
        record.value_const = std::is_const_v<std::remove_reference_t<S>>;
        if constexpr (M == mode::identity && tagged<S, ex::bulk_t>) {
            (void)env;
            return static_cast<S&&>(sndr);
        } else if constexpr (M == mode::delegate && tagged<S, ex::bulk_t>) {
            return ex::bulk.transform_sender(ex::set_value, static_cast<S&&>(sndr), env);
        } else if constexpr (M == mode::to_other && tagged<S, ex::bulk_t>) {
            (void)env;
            auto&& [tag, data, child] = static_cast<S&&>(sndr);
            auto&& [policy, shape, f] = data;
            (void)tag;
            (void)child;
            return ex::bulk_chunked(RVal<Rec<V_CHUNK, Id + 1>, ex::set_value_t()>{}, policy, shape, f);
        } else {
            (void)env;
            return make_term(static_cast<S&&>(sndr), &record);
        }
    }

    template<class S, class Env>
        requires handles<Mask, S, 3> && (!(M == mode::start_term && tagged<S, ex::bulk_chunked_t>))
    S&& transform_sender(ex::start_t, S&& sndr, const Env&) const noexcept {
        auto& record = counts_of<Id>;
        ++record.start[tag_index<ex::tag_of_t<S>>];
        record.start_tag = tag_index<ex::tag_of_t<S>>;
        record.start_lvalue = std::is_lvalue_reference_v<S>;
        return static_cast<S&&>(sndr);
    }

    template<class S, class Env>
        requires handles<Mask, S, 3> && (M == mode::start_term) && tagged<S, ex::bulk_chunked_t>
    auto transform_sender(ex::start_t, S&& sndr, const Env&) const {
        auto& record = counts_of<Id>;
        ++record.start[1];
        record.start_tag = 1;
        record.start_lvalue = std::is_lvalue_reference_v<S>;
        return make_term(static_cast<S&&>(sndr), nullptr);
    }
};

template<class Sig, class... Sigs>
inline constexpr bool in_pack = (std::same_as<Sig, Sigs> || ...);

// A recording sender that is not a schedule-sender. It counts its copies and
// moves and completes as configured: how 0 value, 1 error, 2 stopped.
template<class Attrs, class... Sigs>
struct Snd {
    using sender_concept = ex::sender_tag;
    int how = 0;
    long payload = 0;

    Snd() = default;
    Snd(int h, long p) noexcept : how(h), payload(p) {}
    Snd(const Snd& other) noexcept : how(other.how), payload(other.payload) { ++g.copies; }
    Snd(Snd&& other) noexcept : how(other.how), payload(other.payload) { ++g.moves; }

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept { return ex::completion_signatures<Sigs...>{}; }

    Attrs get_env() const noexcept { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        int how;
        long payload;
        R rcvr;

        void start() & noexcept {
            ++g.child_starts;
            if (how == 0) {
                if constexpr (in_pack<ex::set_value_t(int), Sigs...>) {
                    int value = static_cast<int>(payload);
                    ex::set_value(std::move(rcvr), std::move(value));
                } else if constexpr (in_pack<ex::set_value_t(), Sigs...>) {
                    ex::set_value(std::move(rcvr));
                } else {
                    std::terminate();
                }
            } else if (how == 1) {
                if constexpr (in_pack<ex::set_error_t(int), Sigs...>) {
                    ex::set_error(std::move(rcvr), static_cast<int>(payload));
                } else if constexpr (in_pack<ex::set_error_t(long), Sigs...>) {
                    ex::set_error(std::move(rcvr), long(payload));
                } else {
                    std::terminate();
                }
            } else {
                if constexpr (in_pack<ex::set_stopped_t(), Sigs...>) ex::set_stopped(std::move(rcvr));
                else std::terminate();
            }
        }
    };

    template<ex::receiver R>
    auto connect(R rcvr) const -> op<R> { return {how, payload, std::move(rcvr)}; }
};

// A neutral counting sender.
using CntS = Snd<E0, ex::set_value_t()>;

// B-D2-21: RVal<D, set_value_t()> made dependent. Only the environment form
// of the signature query exists, so in the draft's terms the sender has no
// environment-free signatures; in any environment it advertises set_value_t().
template<class D>
struct RDep {
    using sender_concept = ex::sender_tag;

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    val_attrs<D> get_env() const noexcept { return {}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        void start() & noexcept {
            ++g.child_starts;
            ex::set_value(std::move(rcvr));
        }
    };
    template<ex::receiver R>
    auto connect(R rcvr) const -> op<R> { return {std::move(rcvr)}; }
};

// The recording scheduler of a domain type.
struct sch_record {
    int schedules = 0;
};

template<class D>
struct RSnd;

template<class D>
struct RSch {
    using scheduler_concept = ex::scheduler_tag;
    sch_record* rec = nullptr;

    bool operator==(const RSch&) const noexcept = default;
    RSnd<D> schedule() const noexcept;

    template<class... Envs>
    D query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    RSch query(ex::get_completion_scheduler_t<ex::set_value_t>, const Envs&...) const noexcept { return *this; }
    // Required of every scheduler ([exec.sched]); it is not a domain query.
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

template<class D>
struct RAttrs {
    RSch<D> sch;

    template<class... Envs>
    D query(ex::get_completion_domain_t<ex::set_value_t>, const Envs&...) const noexcept { return {}; }
    template<class... Envs>
    RSch<D> query(ex::get_completion_scheduler_t<ex::set_value_t>, const Envs&...) const noexcept { return sch; }
};

template<class D>
struct RSnd {
    using sender_concept = ex::sender_tag;
    RSch<D> sch;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }
    RAttrs<D> get_env() const noexcept { return {sch}; }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        void start() & noexcept {
            ++g.child_starts;
            ex::set_value(std::move(rcvr));
        }
    };
    template<ex::receiver R>
    auto connect(R rcvr) const noexcept -> op<R> { return {std::move(rcvr)}; }
};

template<class D>
RSnd<D> RSch<D>::schedule() const noexcept {
    ++rec->schedules;
    return {*this};
}

// Recording receivers.
struct result {
    int values = 0;
    int errors = 0;
    int stops = 0;
    const std::type_info* type = nullptr;
    long long num = 0;
    std::exception_ptr ep;

    int total() const noexcept { return values + errors + stops; }
};

template<class... T>
void store(result&, const T&...) noexcept {}
inline void store(result& out, const int& v) noexcept { out.num = v; }
inline void store(result& out, const long& v) noexcept { out.num = v; }
inline void store(result& out, const std::exception_ptr& e) noexcept { out.ep = e; }

template<class Env = E0>
struct rcv {
    using receiver_concept = ex::receiver_tag;
    result* out;
    Env env{};

    template<class... Vs>
    void set_value(Vs&&... vs) && noexcept {
        ++out->values;
        out->type = &typeid(tl<Vs&&...>);
        store(*out, vs...);
    }
    template<class E>
    void set_error(E&& error) && noexcept {
        ++out->errors;
        out->type = &typeid(tl<E&&>);
        store(*out, error);
    }
    void set_stopped() && noexcept { ++out->stops; }
    Env get_env() const noexcept { return env; }
};

// The bulk contract's receiver of B-D2-18 without set_error(exception_ptr).
struct rcv_no_eptr {
    using receiver_concept = ex::receiver_tag;
    result* out;

    void set_value(int&& v) && noexcept {
        ++out->values;
        out->type = &typeid(tl<int&&>);
        out->num = v;
    }
    void set_error(long&& e) && noexcept {
        ++out->errors;
        out->type = &typeid(tl<long&&>);
        out->num = e;
    }
    void set_stopped() && noexcept { ++out->stops; }
    E0 get_env() const noexcept { return {}; }
};

// B-D2-18 callables. Both log every argument.
struct NT {
    template<class... A>
    void operator()(const A&... a) noexcept { g.log.push_back({static_cast<long long>(a)...}); }
};

struct TH {
    bool chunked = false;
    template<class First, class... A>
    void operator()(const First& first, const A&... a) {
        g.log.push_back({static_cast<long long>(first), static_cast<long long>(a)...});
        if (g.armed && (chunked || first == 1)) throw std::out_of_range("boom");
    }
};

// B-D2-19: an environment whose liveness is observable.
inline std::set<const void*> live_envs;
inline int live_violations = 0;

struct PEnv {
    int stamp;
    int* cell;

    PEnv(int s, int* c) : stamp(s), cell(c) { live_envs.insert(this); }
    PEnv(const PEnv& other) : stamp(other.stamp), cell(other.cell) { live_envs.insert(this); }
    ~PEnv() {
        live_envs.erase(this);
        stamp = -1;
    }
    int query(FwdQ) const noexcept {
        if (!live_envs.contains(this)) {
            ++live_violations;
            return -1;
        }
        return stamp * 1000 + *cell;
    }
};

struct rcv_penv {
    using receiver_concept = ex::receiver_tag;
    result* out;
    int* cell;

    void set_value() && noexcept { ++out->values; }
    void set_error(std::exception_ptr) && noexcept { ++out->errors; }
    void set_stopped() && noexcept { ++out->stops; }
    // A prvalue on every call.
    PEnv get_env() const noexcept { return PEnv{7, cell}; }
};

struct late_base {
    virtual void fire() noexcept = 0;

protected:
    ~late_base() = default;
};
inline late_base* late_slot = nullptr;

// A child that keeps the environment view of its receiver and completes late.
struct LateS {
    using sender_concept = ex::sender_tag;

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }

    template<class R>
    struct op final : late_base {
        using operation_state_concept = ex::operation_state_tag;
        using env_t = decltype(ex::get_env(std::declval<const R&>()));
        // A reference result is kept as a pointer to its referent, a prvalue
        // view is kept as the object get_env returned.
        using view_t = std::conditional_t<std::is_reference_v<env_t>,
            std::add_pointer_t<std::remove_reference_t<env_t>>, env_t>;
        R rcvr;
        view_t view;

        static view_t take(const R& r) {
            if constexpr (std::is_reference_v<env_t>) return std::addressof(ex::get_env(r));
            else return ex::get_env(r);
        }
        explicit op(R r) : rcvr(std::move(r)), view(take(rcvr)) {
            g.late_view_ref = std::is_reference_v<env_t>;
            g.late_view_size = sizeof(view_t);
            g.late_view_owns = std::same_as<std::remove_cvref_t<env_t>, PEnv>;
        }
        op(op&&) = delete;

        void start() & noexcept {
            ++g.child_starts;
            late_slot = this;
        }
        void fire() noexcept override {
            g.late_live = live_envs.size();
            if constexpr (std::is_reference_v<env_t>) g.late_read = std::as_const(*view).query(FwdQ{});
            else g.late_read = std::as_const(view).query(FwdQ{});
            ex::set_value(std::move(rcvr));
        }
    };

    template<ex::receiver R>
    auto connect(R rcvr) const -> op<R> { return op<R>{std::move(rcvr)}; }

    static void fire() noexcept { std::exchange(late_slot, nullptr)->fire(); }
};

// B-D2-20: a contextual child. Its signatures and its connection each record
// whether the environment they are given answers the forwarding query (F) and
// the hidden query (H).
template<bool F, bool H>
struct Seen {};

struct CtxS {
    using sender_concept = ex::sender_tag;

    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(Seen<answers_fwd<Env>, answers_hid<Env>>)>{};
    }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        using env = std::remove_cvref_t<ex::env_of_t<R>>;
        R rcvr;
        void start() & noexcept {
            ++g.child_starts;
            // Well-formed only if the connected receiver accepts this type.
            ex::set_value(std::move(rcvr), Seen<answers_fwd<env>, answers_hid<env>>{});
        }
    };
    template<ex::receiver R>
    auto connect(R rcvr) const -> op<R> {
        using env = std::remove_cvref_t<ex::env_of_t<R>>;
        g.conn_F = answers_fwd<env>;
        g.conn_H = answers_hid<env>;
        return {std::move(rcvr)};
    }
};

struct Eb {
    int query(FwdQ) const noexcept { return 1; }
    int query(HidQ) const noexcept { return 2; }
};
struct Ef {
    int query(FwdQ) const noexcept { return 1; }
};

struct Nop {
    template<class... A>
    void operator()(A&&...) noexcept {}
};

// B-D2-21: a bool-shape callable.
struct BoolF {
    void operator()(bool b) noexcept { g.log.push_back({b}); }
    void operator()(bool b, bool e) noexcept { g.log.push_back({b, e}); }
};

// B-D2-22: failures while the operation is being formed.
struct ThrowCopyF {
    ThrowCopyF() = default;
    ThrowCopyF(const ThrowCopyF&) {
        if (g.armed) throw int{31};
    }
    ThrowCopyF(ThrowCopyF&&) noexcept = default;
    template<class... A>
    void operator()(const A&... a) noexcept { g.log.push_back({static_cast<long long>(a)...}); }
};

struct ThrowMoveF {
    ThrowMoveF() = default;
    ThrowMoveF(const ThrowMoveF&) = default;
    ThrowMoveF(ThrowMoveF&&) {
        if (g.armed) throw int{32};
    }
    template<class... A>
    void operator()(const A&... a) noexcept { g.log.push_back({static_cast<long long>(a)...}); }
};

struct ThrowMoveS {
    using sender_concept = ex::sender_tag;

    ThrowMoveS() = default;
    ThrowMoveS(const ThrowMoveS&) = default;
    ThrowMoveS(ThrowMoveS&&) {
        if (g.armed) throw int{33};
    }

    template<class Self, class... Env>
    static constexpr auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t()>{};
    }

    template<class R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R rcvr;
        void start() & noexcept {
            ++g.child_starts;
            ex::set_value(std::move(rcvr));
        }
    };
    template<ex::receiver R>
    auto connect(R rcvr) const -> op<R> { return {std::move(rcvr)}; }
};

// Type-level helpers for the assertions.
template<class CS, class Sig>
inline constexpr bool has_sig = false;
template<class... Sigs, class Sig>
inline constexpr bool has_sig<ex::completion_signatures<Sigs...>, Sig> = in_pack<Sig, Sigs...>;

template<class Sig>
inline constexpr bool is_value_sig = false;
template<class... Ts>
inline constexpr bool is_value_sig<ex::set_value_t(Ts...)> = true;

template<class CS>
inline constexpr int value_count = -1;
template<class... Sigs>
inline constexpr int value_count<ex::completion_signatures<Sigs...>> = (0 + ... + int(is_value_sig<Sigs>));

template<class A, class B>
inline constexpr bool same_set = false;
template<class... A, class... B>
inline constexpr bool same_set<ex::completion_signatures<A...>, ex::completion_signatures<B...>> =
    sizeof...(A) == sizeof...(B) && (in_pack<A, B...> && ...);

// Check (a) of T1 section R, always inside a requires-expression.
template<class S, class Env>
concept has_a = requires(const S& sndr, const Env& env) { ex::get_completion_domain<>(ex::get_env(sndr), env); };

template<class S, class Env, class D>
concept a_names = requires(const S& sndr, const Env& env) {
    requires std::same_as<std::decay_t<decltype(ex::get_completion_domain<>(ex::get_env(sndr), env))>, D>;
};

template<class Env>
concept has_scheduler = requires(const Env& env) { ex::get_scheduler(env); };

template<bulk_tag Tag>
constexpr auto cpo() noexcept {
    if constexpr (std::same_as<Tag, ex::bulk_t>) return ex::bulk;
    else if constexpr (std::same_as<Tag, ex::bulk_chunked_t>) return ex::bulk_chunked;
    else return ex::bulk_unchunked;
}

} // namespace q2d2
