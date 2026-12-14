#include <execution>

#include <type_traits>
#include <utility>

namespace {

namespace ex = std::execution;
namespace bulk = ex::__forge_bulk;

struct enabled_query {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct alternate_enabled_query {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct enabled_env {
    int query(enabled_query) const noexcept { return 1; }
};
struct snapshot_env {
    int value = 1;

    snapshot_env() = default;
    // A query-forwarding wrapper would also satisfy this implicit conversion.
    template<class Env>
        requires requires(const Env& env) { { env.query(enabled_query{}) } -> std::same_as<int>; }
    snapshot_env(const Env& env) noexcept : value(env.query(enabled_query{})) {}

    int query(enabled_query) const noexcept { return value; }
};
struct nonconverting_env {
    int query(alternate_enabled_query) const noexcept { return 1; }
};
struct local_query {};
struct local_env {
    int query(local_query) const noexcept { return 1; }
};
static_assert(std::is_convertible_v<const enabled_env&, snapshot_env>);
static_assert(!std::is_convertible_v<const nonconverting_env&, snapshot_env>);

using domain = decltype(ex::get_completion_domain<ex::set_value_t>(
    std::declval<const ex::task_scheduler&>()));

struct datum {
    datum() = default;
    datum(datum&&) = default;
};
struct opaque;
struct complete {};

template<class Env, class Query>
concept child_enabled = std::same_as<Query, void> ||
    requires(const Env& env) { env.query(Query{}); } ||
    (std::same_as<Query, enabled_query> &&
        requires(const Env& env) { env.query(alternate_enabled_query{}); });

template<class Value, int Scheduler, bool Copy, class CompletionDomain = domain, class Query = enabled_query>
struct source {
    using sender_concept = ex::sender_tag;
    ex::task_scheduler scheduler;

    explicit source(ex::task_scheduler selected) noexcept : scheduler(selected) {}
    source(source&&) noexcept = default;
    source(const source& other) noexcept(false) requires Copy : scheduler(other.scheduler) {}

    struct attrs {
        ex::task_scheduler scheduler;
        CompletionDomain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
        ex::task_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept
            requires (Scheduler == 0) { return scheduler; }
        ex::inline_scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept
            requires (Scheduler == 2) { return {}; }
    };
    attrs get_env() const noexcept { return {scheduler}; }

    template<class Self, class Env>
        requires child_enabled<Env, Query>
    static constexpr auto get_completion_signatures() noexcept {
        if constexpr (std::same_as<Value, void>) return ex::completion_signatures<ex::set_stopped_t()>{};
        else return ex::completion_signatures<ex::set_value_t(Value)>{};
    }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        std::conditional_t<std::same_as<Value, void>, datum, std::remove_reference_t<Value>> value;
        void start() & noexcept {
            if constexpr (std::same_as<Value, void>) ex::set_stopped(std::move(receiver));
            else ex::set_value(std::move(receiver), static_cast<Value&&>(value));
        }
    };
    template<ex::receiver R>
        requires child_enabled<ex::env_of_t<R>, Query>
    auto connect(R receiver) && noexcept -> operation<R> { return {std::move(receiver), {}}; }

    template<ex::receiver R>
        requires Copy && child_enabled<ex::env_of_t<R>, Query>
    auto connect(R receiver) const& noexcept -> operation<R> { return {std::move(receiver), {}}; }
};

template<class Env>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    Env get_env() const noexcept { return {}; }
    void set_value(datum&&) && noexcept {}
    void set_value(datum&) && noexcept {}
    void set_value(complete&&) && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
    void set_stopped() && noexcept {}
};

struct work {
    template<class T> void operator()(std::size_t, T&) const noexcept {}
    template<class T> void operator()(std::size_t, std::size_t, T&) const noexcept {}
};

struct rvalue_index {
    void operator()(std::size_t&&) const noexcept {}
    void operator()(std::size_t&&, std::size_t&&) const noexcept {}
};

struct discard_datum {
    void operator()(datum&&) const noexcept {}
};

struct selective_work {
    void operator()(int, datum&) const noexcept {}
    void operator()(int, int, datum&) const noexcept {}
};

template<class... Values>
struct alternatives_source {
    using sender_concept = ex::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept -> ex::completion_signatures<ex::set_value_t(Values)...> {
        return {};
    }
};

template<bool Lvalue>
struct category_source {
    using sender_concept = ex::sender_tag;

    template<class Self, class...>
        requires (Lvalue ? std::same_as<Self, const category_source&> : !std::is_lvalue_reference_v<Self>)
    static constexpr auto get_completion_signatures() noexcept -> ex::completion_signatures<ex::set_value_t(datum)> {
        return {};
    }
};

struct unqueryable_env { ~unqueryable_env() = delete; };

template<class Env>
struct empty_receiver {
    using receiver_concept = ex::receiver_tag;
    Env get_env() const noexcept { return {}; }
    void set_value() && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
    void set_stopped() && noexcept {}
};

struct no_signatures {
    using sender_concept = ex::sender_tag;
};

template<class S>
concept final_bulk = std::same_as<ex::tag_of_t<S>, ex::bulk_chunked_t> ||
    std::same_as<ex::tag_of_t<S>, ex::bulk_unchunked_t>;

template<bool Usable>
struct alternate_domain {
    using env_type = std::conditional_t<Usable, ex::env<>, enabled_env>;

    template<final_bulk S>
    auto transform_sender(ex::set_value_t, S&&, const env_type&) const noexcept {
        if constexpr (Usable) return ex::just();
        else return no_signatures{};
    }
};

template<class Tag, class Child, class Fn = work>
auto make_product(Child child, Fn fn = {}) {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    return Tag{}(std::move(child), ex::seq, 3, std::move(fn));
#else
    return bulk::__make_bulk<Tag>(std::move(child), bulk::__serial_policy{}, 3, std::move(fn));
#endif
}

template<class S, class Env>
concept directly_transformable = requires(S&& product, const Env& env) {
    domain::transform_sender(ex::set_value, static_cast<S&&>(product), env);
};

template<auto& Completion, class S, class Env>
concept directly_transformable_with = requires(S&& product) {
    domain::transform_sender(Completion, static_cast<S&&>(product), Env{});
};

template<class S, class Env, class R = receiver<Env>>
concept connectable = requires(S&& product, R rcvr) {
    ex::connect(static_cast<S&&>(product), std::move(rcvr));
};

template<class S, class Env>
using task_transform_t = decltype(domain::transform_sender(
    ex::set_value, std::declval<S>(), std::declval<const Env&>()));

template<class S, class Env>
using public_transform_t = decltype(ex::transform_sender(
    std::declval<S>(), std::declval<const Env&>()));

template<class R, class S>
void connect_and_start(S&& product) {
    auto op = ex::connect(static_cast<S&&>(product), R{});
    ex::start(op);
}

struct derived_domain : domain {};

struct forwarding_domain {
    template<class S, class Env>
        requires final_bulk<S> && directly_transformable<S, Env>
    static constexpr decltype(auto) transform_sender(ex::set_value_t tag, S&& product, const Env& env)
        noexcept(noexcept(domain::transform_sender(tag, static_cast<S&&>(product), env))) {
        return domain::transform_sender(tag, static_cast<S&&>(product), env);
    }
};

struct snapshot_domain {
    template<final_bulk S>
        requires directly_transformable<S, snapshot_env>
    static constexpr auto transform_sender(ex::set_value_t tag, S&& product, const snapshot_env& env)
        noexcept(noexcept(domain::transform_sender(tag, static_cast<S&&>(product), env))) {
        return domain::transform_sender(tag, static_cast<S&&>(product), env);
    }
};

struct fallback_domain {
    template<final_bulk S>
        requires directly_transformable<S, enabled_env>
    static constexpr auto transform_sender(ex::set_value_t tag, S&& product, const enabled_env& env)
        noexcept(noexcept(domain::transform_sender(tag, static_cast<S&&>(product), env))) {
        return domain::transform_sender(tag, static_cast<S&&>(product), env);
    }

    template<final_bulk S, class Env>
    static auto transform_sender(ex::set_value_t, S&&, const Env&) noexcept {
        return no_signatures{};
    }
};

struct guarded_domain {
    template<final_bulk S>
        requires directly_transformable<S, ex::env<>>
    static constexpr auto transform_sender(ex::set_value_t tag, S&& product, const ex::env<>& env)
        noexcept(noexcept(domain::transform_sender(tag, static_cast<S&&>(product), env))) {
        return domain::transform_sender(tag, static_cast<S&&>(product), env);
    }

    template<final_bulk S, class Env>
    static auto transform_sender(ex::set_value_t, S&&, const Env&) noexcept {
        return ex::just();
    }
};

template<class Tag, class Domain>
void check_delegated_domain() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto product = make_product<Tag>(source<datum, 0, true, Domain>{scheduler});
    using product_t = decltype(product)&;
    static_assert(directly_transformable<product_t, enabled_env>);
    static_assert(!directly_transformable<product_t, ex::env<>>);
    static_assert(ex::sender_in<product_t, enabled_env>);
    static_assert(std::same_as<public_transform_t<product_t, enabled_env>, task_transform_t<product_t, enabled_env>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<product_t, enabled_env>,
        ex::completion_signatures<ex::set_value_t(datum), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>>);
    static_assert(!ex::sender_in<product_t, ex::env<>>);
    static_assert(!connectable<product_t, ex::env<>>);
    connect_and_start<receiver<enabled_env>>(product);
}

template<class Tag>
void check_snapshot_domain() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto product = make_product<Tag>(source<datum, 0, true, snapshot_domain>{scheduler});
    using product_t = decltype(product)&;
    using task_t = task_transform_t<product_t, snapshot_env>;
    static_assert(ex::sender_in<product_t, enabled_env>); // Row 5: implicit conversion.
    static_assert(std::same_as<public_transform_t<product_t, enabled_env>, task_t>);
    static_assert(directly_transformable<product_t, nonconverting_env>); // Row 6: RAW holds.
    static_assert(ex::sender_in<product_t, nonconverting_env>);
    static_assert(std::same_as<public_transform_t<product_t, nonconverting_env>, product_t>);
    static_assert(std::same_as<ex::completion_signatures_of_t<product_t, nonconverting_env>,
        ex::completion_signatures<ex::set_value_t(datum)>>);
    static_assert(!ex::sender_in<product_t, ex::env<>>); // Neither conversion nor RAW.
    static_assert(directly_transformable<product_t, snapshot_env>);
    static_assert(ex::sender_in<decltype(product)&, snapshot_env>); // Row 19: the exact public call.
    static_assert(std::same_as<public_transform_t<product_t, snapshot_env>, task_t>);
    auto exact = make_product<Tag>(source<datum, 0, true>{scheduler});
    static_assert(ex::sender_in<decltype(exact)&, snapshot_env>);
    static_assert(std::same_as<public_transform_t<decltype(exact)&, snapshot_env>,
        task_transform_t<decltype(exact)&, snapshot_env>>);
    connect_and_start<receiver<enabled_env>>(product);
    connect_and_start<receiver<nonconverting_env>>(product);
    connect_and_start<receiver<snapshot_env>>(product);
    connect_and_start<receiver<snapshot_env>>(exact);
}

template<class Tag>
void check_independent_domain() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto raw_valid = make_product<Tag>(source<datum, 0, true, alternate_domain<false>>{scheduler});
    auto raw_invalid = make_product<Tag>(source<datum, 0, true, alternate_domain<true>>{scheduler});
    using valid_t = decltype(raw_valid)&;
    using invalid_t = decltype(raw_invalid)&;
    static_assert(directly_transformable<valid_t, enabled_env>); // Row 7: public rejects.
    static_assert(std::same_as<public_transform_t<valid_t, enabled_env>, no_signatures>);
    static_assert(!ex::sender_in<valid_t, enabled_env>);
    static_assert(!connectable<valid_t, enabled_env>);
    static_assert(!directly_transformable<invalid_t, ex::env<>>); // Row 8: public accepts.
    using attrs = ex::env_of_t<invalid_t>;
    static_assert(std::same_as<std::invoke_result_t<ex::get_completion_domain_t<>, attrs, ex::env<>>,
                               alternate_domain<true>>);
    static_assert(!std::invocable<ex::get_completion_domain_t<ex::set_value_t>, attrs, ex::env<>>);
    static_assert(std::same_as<public_transform_t<invalid_t, ex::env<>>, decltype(ex::just())>);
    static_assert(ex::sender_in<invalid_t, ex::env<>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<invalid_t, ex::env<>>,
        ex::completion_signatures<ex::set_value_t()>>);
    connect_and_start<empty_receiver<ex::env<>>>(raw_invalid);
#if defined(FORGE_E22_REJECT_DOMAIN)
    (void)domain::transform_sender(ex::set_value, raw_invalid, ex::env<>{});
#else
    (void)domain::transform_sender(ex::set_value, raw_valid, enabled_env{});
#endif
}

template<class Tag>
void check_guarded_domains() {
    check_delegated_domain<Tag, fallback_domain>(); // Row 9: concrete overload beats the generic fallback.
    using fallback_product = decltype(make_product<Tag>(std::declval<source<datum, 0, true, fallback_domain>>()));
    static_assert(std::same_as<public_transform_t<fallback_product&, ex::env<>>, no_signatures>);
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    using empty_env = ex::env<>;
    auto product = make_product<Tag>(source<datum, 0, true, guarded_domain>{scheduler});
    using product_t = decltype(product)&;
    static_assert(!directly_transformable<product_t, empty_env>);
    static_assert(std::same_as<public_transform_t<product_t, empty_env>, decltype(ex::just())>);
    static_assert(ex::sender_in<product_t, empty_env>); // Row 17: the fallback is publicly usable.
    connect_and_start<empty_receiver<empty_env>>(product);

    auto enabled = make_product<Tag>(source<datum, 0, true, guarded_domain, void>{scheduler});
    using enabled_t = decltype(enabled)&;
    static_assert(directly_transformable<enabled_t, empty_env>);
    static_assert(std::same_as<public_transform_t<enabled_t, empty_env>, task_transform_t<enabled_t, empty_env>>);
    static_assert(ex::sender_in<enabled_t, empty_env>);
    connect_and_start<receiver<empty_env>>(enabled);
}

template<class Tag>
void check_raw_signatures() {
    using empty_env = ex::env<>;
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    using ambiguous = ex::indeterminate_domain<domain, ex::default_domain>;
    auto indeterminate = make_product<Tag>(source<datum, 0, true, ambiguous>{scheduler});
    using indeterminate_t = decltype(indeterminate)&;
    static_assert(!directly_transformable<indeterminate_t, empty_env>);
    static_assert(std::same_as<public_transform_t<indeterminate_t, empty_env>, indeterminate_t>);
    static_assert(!ex::sender_in<indeterminate_t, empty_env>); // Row 10.
    static_assert(!connectable<indeterminate_t, empty_env>);

    using local_source = source<datum, 0, true, domain, local_query>;
    static_assert(ex::sender_in<const local_source&, local_env>);
    auto local = make_product<Tag>(local_source{scheduler});
    using local_t = decltype(local)&;
    static_assert(!directly_transformable<local_t, local_env>); // Row 12: the query is not forwarded.
    static_assert(!ex::sender_in<local_t, local_env>);
    static_assert(!connectable<local_t, local_env>);

    auto serial = make_product<Tag>(source<datum, 0, true, ex::default_domain>{scheduler});
    using serial_t = decltype(serial)&;
    static_assert(directly_transformable<serial_t, enabled_env>);
    static_assert(std::same_as<public_transform_t<serial_t, enabled_env>, serial_t>);
    static_assert(ex::sender_in<serial_t, enabled_env>);
    connect_and_start<receiver<enabled_env>>(serial);

    auto lvalue = make_product<Tag>(category_source<true>{});
    auto rvalue = make_product<Tag>(category_source<false>{});
    static_assert(directly_transformable<decltype(lvalue)&, empty_env>);
    static_assert(directly_transformable<const decltype(lvalue)&&, empty_env>);
    static_assert(!directly_transformable<decltype(lvalue), empty_env>);
    static_assert(!directly_transformable<decltype(rvalue)&, empty_env>);
    static_assert(directly_transformable<decltype(rvalue), empty_env>);
    static_assert(!directly_transformable<decltype(rvalue), unqueryable_env>);

    auto good = make_product<Tag>(alternatives_source<datum, const datum&>{}, work{});
    auto bad = make_product<Tag>(alternatives_source<datum, complete>{}, selective_work{});
    auto good_selective = make_product<Tag>(alternatives_source<datum>{}, selective_work{});
    static_assert(directly_transformable<decltype(good)&, empty_env>);
    static_assert(directly_transformable<decltype(good_selective)&, empty_env>);
    static_assert(ex::sender_in<decltype(good_selective)&, empty_env>);
    static_assert(!directly_transformable<decltype(bad)&, empty_env>);
    static_assert(!ex::sender_in<decltype(bad)&, empty_env>);
}

template<class Tag>
void check() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto product = make_product<Tag>(source<datum, 0, true>{scheduler});
    using product_t = decltype(product);
    static_assert(directly_transformable<product_t, enabled_env>);
    static_assert(directly_transformable<product_t&, enabled_env>);
    static_assert(!noexcept(domain::transform_sender(ex::set_value, product, enabled_env{})));
    static_assert(noexcept(domain::transform_sender(ex::set_value, std::move(product), enabled_env{})));
    static_assert(ex::sender_in<product_t, enabled_env>);
    static_assert(connectable<product_t, enabled_env>);
    static_assert(connectable<product_t&, enabled_env>);
    static_assert(!directly_transformable<product_t, ex::env<>>);
    static_assert(!ex::sender_in<product_t, ex::env<>>);
    static_assert(!connectable<product_t, ex::env<>>);

    auto owned = make_product<Tag>(source<datum, 0, false>{scheduler});
    using owned_t = decltype(owned);
    static_assert(directly_transformable<owned_t, enabled_env>);
    static_assert(!directly_transformable<owned_t&, enabled_env>);
    static_assert(!directly_transformable<const owned_t&, enabled_env>);
    static_assert(ex::sender_in<owned_t, enabled_env>);
    static_assert(!ex::sender_in<owned_t&, enabled_env>);
    static_assert(!ex::sender_in<const owned_t&, enabled_env>);
    static_assert(connectable<owned_t, enabled_env>);
    static_assert(!connectable<owned_t&, enabled_env>);
    static_assert(!connectable<const owned_t&, enabled_env>);

    auto borrowed = make_product<Tag>(source<datum&, 0, true>{scheduler});
    auto missing = make_product<Tag>(source<datum, 1, true>{scheduler});
    auto other = make_product<Tag>(source<datum, 2, true>{scheduler});
    auto stopped = make_product<Tag>(source<void, 1, true>{scheduler});
    auto incomplete = make_product<Tag>(source<opaque&, 0, true>{scheduler});
    auto capturable = make_product<Tag>(source<complete&, 0, true>{scheduler});
    using borrowed_t = decltype(borrowed);
    using missing_t = decltype(missing);
    using other_t = decltype(other);
    using stopped_t = decltype(stopped);
    static_assert(directly_transformable<borrowed_t&, enabled_env>); // Row 18: RAW does not decay datums.
    static_assert(!ex::sender_in<borrowed_t&, enabled_env>);
    static_assert(!connectable<borrowed_t&, enabled_env>);
    static_assert(directly_transformable<missing_t&, enabled_env>);
    static_assert(directly_transformable<other_t&, enabled_env>);
    using missing_sentinel = task_transform_t<missing_t&, enabled_env>;
    using other_sentinel = task_transform_t<other_t&, enabled_env>;
    static_assert(ex::sender<missing_sentinel> && ex::sender<other_sentinel>);
    static_assert(!ex::sender_in<missing_sentinel, enabled_env> && !ex::sender_in<other_sentinel, enabled_env>);
    static_assert(!connectable<missing_sentinel, enabled_env> && !connectable<other_sentinel, enabled_env>);
    static_assert(!ex::sender_in<missing_t&, enabled_env>);
    static_assert(!ex::sender_in<other_t&, enabled_env>);
    static_assert(!connectable<missing_t&, enabled_env>);
    static_assert(!connectable<other_t&, enabled_env>);
    static_assert(directly_transformable<stopped_t, enabled_env>);
    using stopped_attrs = ex::env_of_t<stopped_t>;
    static_assert(std::same_as<std::invoke_result_t<ex::get_completion_domain_t<>, stopped_attrs, enabled_env>,
                               domain>);
    static_assert(!std::invocable<ex::get_completion_domain_t<ex::set_value_t>, stopped_attrs, enabled_env>);
    static_assert(!ex::sender_in<stopped_t, enabled_env>);
    static_assert(!connectable<stopped_t, enabled_env>);
    static_assert(!ex::sender_in<decltype(incomplete), enabled_env>);
    static_assert(!connectable<decltype(incomplete), enabled_env>);
    static_assert(ex::sender_in<decltype(capturable), enabled_env>);
    static_assert(connectable<decltype(capturable), enabled_env>);

    auto then = ex::then(source<datum, 0, true>{scheduler}, discard_datum{});
    static_assert(!directly_transformable<decltype(then)&, enabled_env>);
    static_assert(std::same_as<public_transform_t<decltype(then)&, enabled_env>, decltype(then)&>);
    static_assert(ex::sender_in<decltype(then)&, enabled_env>);

    auto nested = make_product<Tag>(product);
    using nested_t = decltype(nested)&;
    static_assert(directly_transformable<nested_t, enabled_env>);
    static_assert(!directly_transformable<nested_t, ex::env<>>);
    static_assert(ex::sender_in<nested_t, enabled_env>);
    static_assert(!ex::sender_in<nested_t, ex::env<>>);
    static_assert(!connectable<nested_t, ex::env<>>);

#if defined(FORGE_E22_REJECT_TAG)
    auto wrong_tag = make_product<ex::bulk_t>(source<datum, 0, true>{scheduler});
    (void)domain::transform_sender(ex::set_value, std::move(wrong_tag), enabled_env{});
#elif defined(FORGE_E22_REJECT_THEN)
    (void)domain::transform_sender(ex::set_value, then, enabled_env{});
#elif defined(FORGE_E22_REJECT_START)
    (void)domain::transform_sender(ex::start, product, enabled_env{});
#elif defined(FORGE_E22_REJECT_ENV)
    (void)domain::transform_sender(ex::set_value, std::move(product), ex::env<>{});
#elif defined(FORGE_E22_REJECT_COPY)
    (void)domain::transform_sender(ex::set_value, owned, enabled_env{});
#elif defined(FORGE_E22_REJECT_DATUM)
    (void)ex::connect(std::move(borrowed), receiver<enabled_env>{});
#elif defined(FORGE_E22_REJECT_MISSING)
    (void)ex::connect(std::move(missing), receiver<enabled_env>{});
#elif defined(FORGE_E22_REJECT_OTHER)
    (void)ex::connect(std::move(other), receiver<enabled_env>{});
#elif defined(FORGE_E22_REJECT_OPAQUE)
    (void)ex::connect(std::move(incomplete), receiver<enabled_env>{});
#else
    static_assert(!directly_transformable_with<ex::start, product_t&, enabled_env>);
    connect_and_start<receiver<enabled_env>>(std::move(owned));
    connect_and_start<receiver<enabled_env>>(product);
    connect_and_start<receiver<enabled_env>>(std::move(capturable));
    connect_and_start<receiver<enabled_env>>(nested);
    connect_and_start<empty_receiver<enabled_env>>(then);
    auto indexed = bulk::__make_bulk<Tag>(ex::schedule(scheduler), bulk::__serial_policy{},
        std::size_t{3}, rvalue_index{});
    static_assert(directly_transformable<decltype(indexed), enabled_env>);
#if defined(FORGE_E22_REJECT_INDEX)
    (void)ex::connect(std::move(indexed), empty_receiver<enabled_env>{});
#else
    connect_and_start<empty_receiver<enabled_env>>(bulk::__make_bulk<Tag>(
        ex::just(), bulk::__serial_policy{}, std::size_t{3}, rvalue_index{}));
#endif
#endif
}

template<class Tag>
void check_tag() {
    check_delegated_domain<Tag, domain>();
    check_delegated_domain<Tag, derived_domain>();
    check_delegated_domain<Tag, forwarding_domain>();
    check_snapshot_domain<Tag>();
    check_independent_domain<Tag>();
    check_guarded_domains<Tag>();
    check_raw_signatures<Tag>();
    check<Tag>();
}

} // namespace

int main() {
    check_tag<ex::bulk_chunked_t>();
    check_tag<ex::bulk_unchunked_t>();
}
