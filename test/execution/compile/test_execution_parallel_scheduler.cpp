#include <execution>
#include <exception>
#include <memory>
#include <utility>

namespace ex = std::execution;
using sch = ex::parallel_scheduler;
using domain = decltype(ex::get_domain(std::declval<sch>()));

struct empty_receiver {
    using receiver_concept = ex::receiver_tag;
    void set_value() && noexcept {}
    void set_value(std::unique_ptr<int>&&) && noexcept {}
    void set_stopped() && noexcept {}
    void set_error(std::exception_ptr&&) && noexcept {}
};

struct invalid_env { ~invalid_env() = delete; };
struct opaque_tagged {
    using sender_concept = ex::sender_tag;
    template<std::size_t I, class T = std::enable_if_t<I == 0>>
    ex::bulk_chunked_t get() const noexcept { return {}; }
};

struct absent {};
template<class Scheduler>
struct attrs {
    Scheduler scheduler;
    domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept { return {}; }
    template<class... Envs>
    Scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>, const Envs&...) const noexcept
        requires (!std::same_as<Scheduler, absent>) { return scheduler; }
};

template<class Scheduler, class Values = ex::completion_signatures<ex::set_value_t()>>
struct child {
    using sender_concept = ex::sender_tag;
    Scheduler scheduler;
    attrs<Scheduler> get_env() const noexcept { return {scheduler}; }
    template<class Self, class...>
        requires (!std::is_void_v<Values>)
    static constexpr auto get_completion_signatures() noexcept -> Values { return {}; }
    template<class R> auto connect(R r) const {
        if constexpr (std::same_as<Values, ex::completion_signatures<ex::set_value_t()>>) {
            return ex::connect(ex::just(), std::move(r));
        } else {
            // This branch only verifies connect participation, never runs.
            return ex::connect(ex::just(std::unique_ptr<int>{}), std::move(r));
        }
    }
};

struct work {
    work() = default;
    work(const work&) noexcept(false) {}
    work(work&&) noexcept = default;
    template<class... Args>
    void operator()(Args&&...) const noexcept {}
};

template<class S, class Env>
concept transforms = requires(S&& sender, const Env& env) {
    domain::transform_sender(ex::set_value_t{}, std::forward<S>(sender), env);
};

template<class Product>
concept connects = requires(Product&& product) {
    ex::connect(std::forward<Product>(product), empty_receiver{});
};

template<class Tag, class Child>
auto product(Child&& c) {
    return ex::__forge_bulk::__make_bulk<Tag>(
        std::forward<Child>(c), ex::__forge_bulk::__serial_policy{}, 1, work{});
}

struct foreign_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    auto schedule() const volatile noexcept { return ex::just(); }
    ex::forward_progress_guarantee query(ex::get_forward_progress_guarantee_t) const volatile noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    friend bool operator==(const foreign_scheduler&, const foreign_scheduler&) = default;
};

struct converting_foreign_scheduler : foreign_scheduler {
    template<class T>
    operator T() const volatile noexcept(noexcept(T::from_foreign(*this))) {
        return T::from_foreign(*this);
    }
};

struct foreign_conversion_target {
    static foreign_conversion_target from_foreign(const volatile converting_foreign_scheduler&) noexcept {
        return {};
    }
};

static_assert(std::is_nothrow_convertible_v<const volatile converting_foreign_scheduler&, foreign_conversion_target>);

template<class Tag, class Scheduler>
void check_foreign_scheduler(Scheduler& scheduler) {
    using attrs_t = attrs<Scheduler&>;
    static_assert(ex::scheduler<Scheduler&>);
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(
        std::declval<attrs_t>(), ex::env<>{})), Scheduler&>);
    auto foreign = product<Tag>(child<Scheduler&>{scheduler});
    static_assert(transforms<decltype(foreign), ex::env<>>);
    using sentinel = decltype(domain::transform_sender(
        ex::set_value_t{}, std::move(foreign), ex::env<>{}));
    static_assert(std::same_as<sentinel, ex::__forge_scheduler_bulk::__not_a_bulk_sender>);
    static_assert(ex::sender<sentinel>);
    static_assert(!ex::sender_in<sentinel, ex::env<>>);
    static_assert(!connects<sentinel>);
    static_assert(!connects<decltype(foreign)>);
}

template<class Tag>
void test_tag(sch scheduler) {
    auto valid = product<Tag>(child<sch>{scheduler});
    static_assert(transforms<decltype(valid), ex::env<>>);
    static_assert(noexcept(domain::transform_sender(ex::set_value_t{}, valid, ex::env<>{})));
    static_assert(noexcept(domain::transform_sender(ex::set_value_t{}, std::move(valid), ex::env<>{})));
    static_assert(ex::sender_in<decltype(valid), ex::env<>>);
    static_assert(connects<decltype(valid)>);

    auto missing_signatures = product<Tag>(child<sch, void>{scheduler});
    static_assert(transforms<decltype(missing_signatures), ex::env<>>);
    using transformed = decltype(domain::transform_sender(
        ex::set_value_t{}, std::move(missing_signatures), ex::env<>{}));
    static_assert(!ex::sender_in<transformed, ex::env<>>);
    static_assert(!connects<decltype(missing_signatures)>);

    const foreign_scheduler foreign{};
    const volatile foreign_scheduler volatile_foreign{};
    check_foreign_scheduler<Tag>(foreign);
    check_foreign_scheduler<Tag>(volatile_foreign);
#if !defined(_MSC_VER) || defined(__clang__)
    // MSVC instantiates the templated conversion's exception specification
    // while checking ex::scheduler for this fixture, so it is not a scheduler
    // there and the control applies to the other front ends only.
    const volatile converting_foreign_scheduler converting_foreign{};
    check_foreign_scheduler<Tag>(converting_foreign);
#endif

#if defined(FORGE_I2A_REJECT_TAG)
    auto wrong_tag = product<ex::bulk_t>(child<sch>{scheduler});
    (void)domain::transform_sender(ex::set_value_t{}, std::move(wrong_tag), ex::env<>{});
#elif defined(FORGE_I2A_REJECT_ENV)
    const auto& env = *static_cast<invalid_env*>(nullptr);
    (void)domain::transform_sender(ex::set_value_t{}, std::move(valid), env);
#elif defined(FORGE_I2A_REJECT_ABSENT)
    auto invalid = product<Tag>(child<absent>{{}});
    (void)ex::connect(std::move(invalid), empty_receiver{});
#elif defined(FORGE_I2A_REJECT_WRONG)
    auto invalid = product<Tag>(child<ex::inline_scheduler>{{}});
    (void)ex::connect(std::move(invalid), empty_receiver{});
#elif defined(FORGE_I2A_REJECT_DATUM)
    using datum = std::unique_ptr<int>&;
    auto data = product<Tag>(child<sch, ex::completion_signatures<ex::set_value_t(datum)>>{scheduler});
    (void)ex::connect(std::move(data), empty_receiver{});
#else
    using datum = std::unique_ptr<int>;
    auto data = product<Tag>(child<sch, ex::completion_signatures<ex::set_value_t(datum)>>{scheduler});
    (void)ex::connect(std::move(data), empty_receiver{});
#endif
}

static_assert(transforms<opaque_tagged, ex::env<>>);

using schedule_attrs = ex::env_of_t<decltype(ex::schedule(std::declval<sch>()))>;

template<class Tag, class Attrs>
concept contextual_completion_scheduler = requires(const Attrs& attrs) {
    ex::get_completion_scheduler<Tag>(attrs, ex::env<>{});
};

template<class Tag, class Attrs>
concept contextual_completion_domain = requires(const Attrs& attrs) {
    ex::get_completion_domain<Tag>(attrs, ex::env<>{});
};

static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(
    std::declval<const sch&>(), ex::env<>{})), sch>);
static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(
    std::declval<const schedule_attrs&>(), ex::env<>{})), sch>);
static_assert(std::same_as<decltype(ex::get_completion_domain<ex::set_value_t>(
    std::declval<const sch&>(), ex::env<>{})), domain>);
static_assert(std::same_as<decltype(ex::get_completion_domain<ex::set_value_t>(
    std::declval<const schedule_attrs&>(), ex::env<>{})), domain>);
static_assert(!contextual_completion_scheduler<ex::set_error_t, sch>);
static_assert(!contextual_completion_scheduler<ex::set_error_t, schedule_attrs>);
static_assert(!contextual_completion_scheduler<ex::set_stopped_t, sch>);
static_assert(!contextual_completion_scheduler<ex::set_stopped_t, schedule_attrs>);
static_assert(!contextual_completion_domain<ex::set_error_t, sch>);
static_assert(!contextual_completion_domain<ex::set_error_t, schedule_attrs>);
static_assert(!contextual_completion_domain<ex::set_stopped_t, sch>);
static_assert(!contextual_completion_domain<ex::set_stopped_t, schedule_attrs>);

void controls(sch scheduler) {
    test_tag<ex::bulk_chunked_t>(scheduler);
    test_tag<ex::bulk_unchunked_t>(scheduler);
#if defined(FORGE_I2A_REJECT_ERASURE)
    (void)ex::task_scheduler{ex::get_parallel_scheduler()};
#else
    (void)ex::task_scheduler{ex::inline_scheduler{}};
#endif
}

#if defined(__cpp_lib_parallel_scheduler)
#error "I2a must not define __cpp_lib_parallel_scheduler"
#endif

int main() {}
