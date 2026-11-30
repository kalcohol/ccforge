#include <execution>

#include <type_traits>
#include <utility>

namespace {

namespace ex = std::execution;
namespace bulk = ex::__forge_bulk;

struct enabled_query {
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};
struct enabled_env {
    int query(enabled_query) const noexcept { return 1; }
};
using domain = decltype(ex::get_completion_domain<ex::set_value_t>(
    std::declval<const ex::task_scheduler&>()));

struct datum {
    datum() = default;
    datum(datum&&) = default;
};
struct opaque;
struct complete {};

template<class Value, int Scheduler, bool Copy, class CompletionDomain = domain>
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
        requires requires(const Env& env) { env.query(enabled_query{}); }
    static auto get_completion_signatures() noexcept {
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
        requires requires(const ex::env_of_t<R>& env) { env.query(enabled_query{}); }
    auto connect(R receiver) && noexcept -> operation<R> { return {std::move(receiver), {}}; }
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

struct empty_receiver {
    using receiver_concept = ex::receiver_tag;
    enabled_env get_env() const noexcept { return {}; }
    void set_value() && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
    void set_stopped() && noexcept {}
};

struct no_signatures {
    using sender_concept = ex::sender_tag;
};

template<bool Usable>
struct alternate_domain {
    template<class S, class Env>
        requires std::same_as<ex::tag_of_t<S>, ex::bulk_unchunked_t>
    auto transform_sender(ex::set_value_t, S&&, const Env&) const noexcept {
        if constexpr (Usable) return ex::just();
        else return no_signatures{};
    }
};

template<class Tag, class Child>
auto make_product(Child child) {
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS
    return Tag{}(std::move(child), ex::seq, 3, work{});
#else
    return bulk::__make_bulk<Tag>(std::move(child), bulk::__serial_policy{}, 3, work{});
#endif
}

template<class S, class Env>
concept directly_transformable = requires(S&& product, const Env& env) {
    domain::transform_sender(ex::set_value, static_cast<S&&>(product), env);
};

template<class S, class Env, class R = receiver<Env>>
concept connectable = requires(S&& product, R rcvr) {
    ex::connect(static_cast<S&&>(product), std::move(rcvr));
};

struct derived_domain : domain {};

struct forwarding_domain {
    template<class S, class Env>
        requires directly_transformable<S, Env>
    static constexpr decltype(auto) transform_sender(ex::set_value_t tag, S&& product, const Env& env)
        noexcept(noexcept(domain::transform_sender(tag, static_cast<S&&>(product), env))) {
        return domain::transform_sender(tag, static_cast<S&&>(product), env);
    }
};

template<class Domain>
void check_delegated_domain() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto product = make_product<ex::bulk_unchunked_t>(source<datum, 0, true, Domain>{scheduler});
    using product_t = decltype(product)&;
    static_assert(ex::sender_in<product_t, enabled_env>);
    static_assert(std::same_as<ex::completion_signatures_of_t<product_t, enabled_env>,
        ex::completion_signatures<ex::set_value_t(datum), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>>);
    static_assert(!ex::sender_in<product_t, ex::env<>>);
}

void check_independent_domain() {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto rejected = make_product<ex::bulk_unchunked_t>(source<datum, 0, true, alternate_domain<false>>{scheduler});
    auto control = make_product<ex::bulk_unchunked_t>(source<datum, 0, true, alternate_domain<true>>{scheduler});
    static_assert(!ex::sender_in<decltype(rejected), enabled_env>);
    static_assert(!directly_transformable<decltype(rejected), enabled_env>);
    static_assert(!connectable<decltype(rejected), enabled_env, empty_receiver>);
    static_assert(ex::sender_in<decltype(control), enabled_env>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(control), enabled_env>,
        ex::completion_signatures<ex::set_value_t()>>);
    static_assert(directly_transformable<decltype(control), enabled_env>);
    auto op = ex::connect(std::move(control), empty_receiver{});
    ex::start(op);
#if defined(FORGE_E22_REJECT_DOMAIN)
    (void)domain::transform_sender(ex::set_value, std::move(rejected), enabled_env{});
#endif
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
    static_assert(connectable<owned_t, enabled_env>);
    static_assert(!connectable<owned_t&, enabled_env>);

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
    static_assert(!ex::sender_in<borrowed_t, enabled_env>);
    static_assert(!connectable<borrowed_t, enabled_env>);
    static_assert(directly_transformable<missing_t, enabled_env>);
    static_assert(directly_transformable<other_t, enabled_env>);
    using missing_sentinel = decltype(domain::transform_sender(ex::set_value, std::move(missing), enabled_env{}));
    using other_sentinel = decltype(domain::transform_sender(ex::set_value, std::move(other), enabled_env{}));
    static_assert(ex::sender<missing_sentinel> && ex::sender<other_sentinel>);
    static_assert(!ex::sender_in<missing_sentinel, enabled_env> && !ex::sender_in<other_sentinel, enabled_env>);
    static_assert(!connectable<missing_sentinel, enabled_env> && !connectable<other_sentinel, enabled_env>);
    static_assert(!ex::sender_in<missing_t, enabled_env>);
    static_assert(!ex::sender_in<other_t, enabled_env>);
    static_assert(!connectable<missing_t, enabled_env>);
    static_assert(!connectable<other_t, enabled_env>);
    static_assert(directly_transformable<stopped_t, enabled_env>);
    static_assert(!ex::sender_in<stopped_t, enabled_env>);
    static_assert(!connectable<stopped_t, enabled_env>);
    static_assert(!ex::sender_in<decltype(incomplete), enabled_env>);
    static_assert(!connectable<decltype(incomplete), enabled_env>);
    static_assert(ex::sender_in<decltype(capturable), enabled_env>);
    static_assert(connectable<decltype(capturable), enabled_env>);

#if defined(FORGE_E22_REJECT_TAG)
    auto wrong_tag = make_product<ex::bulk_t>(source<datum, 0, true>{scheduler});
    (void)domain::transform_sender(ex::set_value, std::move(wrong_tag), enabled_env{});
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
    auto moved = ex::connect(std::move(owned), receiver<enabled_env>{});
    ex::start(moved);
    auto copied = ex::connect(product, receiver<enabled_env>{});
    ex::start(copied);
    auto capture = ex::connect(std::move(capturable), receiver<enabled_env>{});
    ex::start(capture);
    auto nested = make_product<Tag>(product);
    static_assert(ex::sender_in<decltype(nested)&, enabled_env>);
    auto nested_op = ex::connect(nested, receiver<enabled_env>{});
    ex::start(nested_op);
#if defined(FORGE_E22_REJECT_INDEX)
    auto erasing = ex::schedule(scheduler);
    (void)ex::connect(bulk::__make_bulk<Tag>(std::move(erasing), bulk::__serial_policy{},
        std::size_t{3}, rvalue_index{}), empty_receiver{});
#else
    auto serial = ex::connect(bulk::__make_bulk<Tag>(ex::just(), bulk::__serial_policy{},
        std::size_t{3}, rvalue_index{}), empty_receiver{});
    ex::start(serial);
#endif
#endif
}

} // namespace

int main() {
    check_independent_domain();
    check_delegated_domain<domain>();
    check_delegated_domain<derived_domain>();
    check_delegated_domain<forwarding_domain>();
    check<ex::bulk_chunked_t>();
    check<ex::bulk_unchunked_t>();
}
