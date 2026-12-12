#include "../scheduler_fixture.hpp"

#include <gtest/gtest.h>
#include <execution>
#include <cstddef>
#include <concepts>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

struct domain_probe_query_t {
    template<class Env>
    auto operator()(const Env& env) const noexcept
        -> decltype(env.query(*this)) {
        return env.query(*this);
    }
};

inline constexpr domain_probe_query_t domain_probe_query{};

struct transformed_env_query_t {
    template<class Env>
    auto operator()(const Env& env) const noexcept
        -> decltype(env.query(*this)) {
        return env.query(*this);
    }
};

inline constexpr transformed_env_query_t transformed_env_query{};

template<class Env = std::execution::env<>>
struct int_receiver {
    using receiver_concept = std::execution::receiver_tag;

    int* value = nullptr;
    bool* completed = nullptr;
    Env env{};

    void set_value(int v) && noexcept {
        if (value) *value = v;
        if (completed) *completed = true;
    }

    template<class E>
    void set_error(E&&) && noexcept {}

    void set_stopped() && noexcept {}

    auto get_env() const noexcept -> Env {
        return env;
    }
};

template<class R>
struct int_op {
    using operation_state_concept = std::execution::operation_state_tag;

    R rcvr;
    int value;

    int_op(R r, int v) : rcvr(std::move(r)), value(v) {}
    int_op(const int_op&) = delete;
    int_op& operator=(const int_op&) = delete;

    void start() & noexcept {
        std::execution::set_value(std::move(rcvr), value);
    }
};

struct direct_value_sender {
    using sender_concept = std::execution::sender_tag;

    int value = 42;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(int)> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }

    template<std::execution::receiver R>
    auto connect(R r) && -> int_op<R> {
        return int_op<R>{std::move(r), value};
    }

    template<std::execution::receiver R>
    auto connect(R r) const& -> int_op<R> {
        return int_op<R>{std::move(r), value};
    }
};

struct tracking_domain {
    static inline bool transformed = false;

    template<class Tag, class Sender, class Env>
    Sender&& transform_sender(Tag, Sender&& sndr, const Env&) const noexcept {
        transformed = true;
        return static_cast<Sender&&>(sndr);
    }
};

struct queried_domain {
    int identity = 17;
};

struct runtime_domain_query_env {
    static inline int calls = 0;

    auto query(std::execution::get_domain_t) const -> queried_domain {
        ++calls;
        throw 42;
    }
};

struct runtime_completion_domain_attrs {
    static inline int calls = 0;

    template<class Env>
    auto query(
        std::execution::get_completion_domain_t<>,
        const Env&) const -> queried_domain {
        ++calls;
        throw 42;
    }
};

struct value_completion_attrs {
    static inline int calls = 0;

    template<class Env>
    auto query(std::execution::get_completion_domain_t<std::execution::set_value_t>,
               const Env&) const -> queried_domain {
        ++calls;
        throw 42;
    }
};

struct envless_completion_attrs {
    static inline int calls = 0;

    auto query(std::execution::get_completion_domain_t<std::execution::set_value_t>)
        const -> queried_domain {
        ++calls;
        throw 42;
    }
};

struct explicit_void_completion_attrs : value_completion_attrs {
    using value_completion_attrs::query;
    auto query(std::execution::get_completion_domain_t<>,
               const std::execution::env<>&) const
        -> std::execution::default_domain { throw 42; }
};

struct invalid_void_completion_attrs : value_completion_attrs {
    using value_completion_attrs::query;
    void query(std::execution::get_completion_domain_t<>,
               const std::execution::env<>&) const noexcept {}
};

struct completion_domain_scheduler : value_completion_attrs {
    using value_completion_attrs::query;
    using scheduler_concept = std::execution::scheduler_tag;
    constexpr auto query(std::execution::get_forward_progress_guarantee_t) const noexcept
        -> std::execution::forward_progress_guarantee {
        return std::execution::forward_progress_guarantee::weakly_parallel;
    }

    constexpr auto query(std::execution::get_completion_scheduler_t<std::execution::set_value_t>)
        const noexcept -> completion_domain_scheduler { return *this; }

    constexpr auto schedule() const noexcept
        -> scheduler_fixture::schedule_sender<completion_domain_scheduler> { return {*this}; }
    constexpr bool operator==(const completion_domain_scheduler&) const noexcept { return true; }
};

// Exercise the completion-domain fallback through a scheduler on plain attributes.
struct completion_scheduler_attrs {
    auto query(std::execution::get_completion_scheduler_t<std::execution::set_value_t>)
        const noexcept -> completion_domain_scheduler { return {}; }
};

struct explicit_scheduler_domain {};
struct explicit_domain_scheduler : completion_domain_scheduler {
    using completion_domain_scheduler::query;
    static inline int domain_queries = 0;

    auto query(std::execution::get_domain_t) const -> explicit_scheduler_domain {
        ++domain_queries;
        throw 42;
    }

    constexpr auto query(std::execution::get_completion_scheduler_t<std::execution::set_value_t>)
        const noexcept -> explicit_domain_scheduler { return *this; }

    constexpr auto schedule() const noexcept
        -> scheduler_fixture::schedule_sender<explicit_domain_scheduler> { return {*this}; }
    constexpr bool operator==(const explicit_domain_scheduler&) const noexcept = default;
};

static_assert(scheduler_fixture::agrees_with_schedule(completion_domain_scheduler{}));
static_assert(scheduler_fixture::agrees_with_schedule(completion_domain_scheduler{}, std::execution::env<>{}));
static_assert(scheduler_fixture::agrees_with_schedule(explicit_domain_scheduler{}));
static_assert(scheduler_fixture::agrees_with_schedule(explicit_domain_scheduler{}, std::execution::env<>{}));

template<class ExpectedDomain>
struct domain_type_query {
    template<class Env>
    int operator()(const Env& env) const noexcept {
        return std::same_as<
            decltype(std::execution::get_domain(env)), ExpectedDomain> ? 1 : 0;
    }
};

template<class Completion, class Domain, class... Args>
concept completion_domain_is = requires(Args&&... args) {
    { std::execution::get_completion_domain<Completion>(
        static_cast<Args&&>(args)...) } -> std::same_as<Domain>;
};

struct non_default_domain {
    explicit non_default_domain(int) noexcept {}
};

struct non_default_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> non_default_domain;
};

struct throwing_default_domain {
    throwing_default_domain() noexcept(false) {}
};

struct throwing_default_completion_attrs {
    template<class Env>
    auto query(
        std::execution::get_completion_domain_t<>,
        const Env&) const noexcept -> throwing_default_domain;
};

template<class Env>
concept has_domain_query = requires(const Env& env) {
    std::execution::get_domain(env);
};

template<class Attrs>
concept has_completion_domain_query = requires(const Attrs& attrs) {
    std::execution::get_completion_domain<>(
        attrs, std::execution::env<>{});
};

static_assert(!has_domain_query<non_default_domain_env>);

struct receiver_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> tracking_domain {
        return {};
    }
};

struct sender_tracking_domain {
    static inline bool transformed = false;

    template<class Tag, class Sender, class Env>
    Sender&& transform_sender(Tag, Sender&& sndr, const Env&) const noexcept {
        transformed = true;
        return static_cast<Sender&&>(sndr);
    }
};

struct sender_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> sender_tracking_domain {
        return {};
    }
};

struct sender_domain_sender : direct_value_sender {
    auto get_env() const noexcept -> sender_domain_env {
        return {};
    }
};

struct transform_only_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(int)> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct transformed_sender : direct_value_sender {
    explicit transformed_sender(int v) noexcept {
        value = v;
    }
};

struct signature_source_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(double), std::execution::set_stopped_t()> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct signature_transformed_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(double)> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct signature_transform_domain {
    template<class Env>
    auto transform_sender(std::execution::start_t, signature_source_sender&&, const Env&) const noexcept
        -> signature_transformed_sender {
        return {};
    }
};

struct signature_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> signature_transform_domain {
        return {};
    }
};

struct rawless_signature_source_sender {
    using sender_concept = std::execution::sender_tag;

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct rawless_signature_transformed_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(double)> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct rawless_signature_transform_domain {
    template<class Env>
    auto transform_sender(
        std::execution::start_t,
        rawless_signature_source_sender&&,
        const Env&) const noexcept
            -> rawless_signature_transformed_sender {
        return {};
    }
};

struct rawless_signature_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> rawless_signature_transform_domain {
        return {};
    }
};

struct explicit_empty_signature_source;

struct explicit_empty_signature_domain {
    template<class Env>
    auto transform_sender(
        std::execution::set_value_t,
        explicit_empty_signature_source&&,
        const Env&) const noexcept -> signature_transformed_sender {
        return {};
    }
};

struct explicit_empty_signature_attributes {
    template<class Env>
    auto query(std::execution::get_completion_domain_t<>, const Env&) const noexcept -> explicit_empty_signature_domain {
        return {};
    }
};

struct explicit_empty_signature_source {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(double), std::execution::set_stopped_t()> {
        return {};
    }

    auto get_env() const noexcept -> explicit_empty_signature_attributes {
        return {};
    }
};

struct rescue_domain {
    static inline bool transformed = false;

    template<class Tag, class Sender, class Env>
    auto transform_sender(Tag, Sender&&, const Env&) const noexcept -> transformed_sender {
        transformed = true;
        return transformed_sender{77};
    }
};

struct rescue_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> rescue_domain {
        return {};
    }
};

struct receiver_env_probe_domain {
    static inline int observed = 0;

    template<class Tag, class Sender, class Env>
    Sender&& transform_sender(Tag, Sender&& sndr, const Env& env) const noexcept {
        observed = domain_probe_query(env);
        return static_cast<Sender&&>(sndr);
    }
};

struct receiver_env_probe {
    int marker = 0;

    auto query(std::execution::get_domain_t) const noexcept
        -> receiver_env_probe_domain {
        return {};
    }

    int query(domain_probe_query_t) const noexcept {
        return this->marker;
    }
};

struct injected_env {
    int value = 0;

    int query(transformed_env_query_t) const noexcept {
        return this->value;
    }
};

struct env_observing_sender {
    using sender_concept = std::execution::sender_tag;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(int)> {
        return {};
    }

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }

    template<class R>
    struct op {
        using operation_state_concept = std::execution::operation_state_tag;

        R rcvr;

        void start() & noexcept {
            auto value = transformed_env_query(std::execution::get_env(rcvr));
            std::execution::set_value(std::move(rcvr), value);
        }
    };

    template<std::execution::receiver R>
    auto connect(R r) && -> op<R> {
        return op<R>{std::move(r)};
    }
};

struct env_transform_domain {
    template<class Env>
    auto transform_sender(std::execution::start_t, direct_value_sender&&, const Env&) const noexcept {
        return std::execution::write_env(env_observing_sender{}, injected_env{123});
    }
};

struct env_transform_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> env_transform_domain {
        return {};
    }
};

struct scheduler_domain {
    static inline bool transformed = false;

    template<class Tag, class Sender, class Env>
    Sender&& transform_sender(Tag, Sender&& sndr, const Env&) const noexcept {
        transformed = true;
        return static_cast<Sender&&>(sndr);
    }
};

struct late_domain_scheduler {
    using scheduler_concept = std::execution::scheduler_tag;
    constexpr auto query(std::execution::get_forward_progress_guarantee_t) const noexcept
        -> std::execution::forward_progress_guarantee {
        return std::execution::forward_progress_guarantee::weakly_parallel;
    }

    constexpr bool operator==(const late_domain_scheduler&) const noexcept = default;

    constexpr auto query(std::execution::get_completion_scheduler_t<std::execution::set_value_t>)
        const noexcept -> late_domain_scheduler { return *this; }

    template<class Env>
    auto query(std::execution::get_completion_domain_t<std::execution::set_value_t>, const Env&) const noexcept
        -> scheduler_domain { return {}; }

    constexpr auto schedule() const noexcept
        -> scheduler_fixture::schedule_sender<late_domain_scheduler> { return {*this}; }
};

struct scheduler_domain_env {
    auto query(std::execution::get_scheduler_t) const noexcept
        -> late_domain_scheduler {
        return {};
    }


};

static_assert(scheduler_fixture::agrees_with_schedule(late_domain_scheduler{}));
static_assert(scheduler_fixture::agrees_with_schedule(late_domain_scheduler{}, std::execution::env<>{}));
static_assert(scheduler_fixture::agrees_with_schedule(late_domain_scheduler{},
    std::execution::__forge_domain::__hide_scheduler<scheduler_domain_env>{nullptr}));

struct completion_domain_two_env;

struct second_completion_domain {
    static inline bool transformed = false;

    template<class Sender, class Env>
    auto transform_sender(std::execution::set_value_t, Sender&&, const Env&) const noexcept
        -> transformed_sender {
        transformed = true;
        return transformed_sender{88};
    }
};

struct completion_domain_two_env {
    template<class Env>
    auto query(std::execution::get_completion_domain_t<>, const Env&) const noexcept
        -> second_completion_domain {
        return {};
    }
};

struct completion_mid_sender : direct_value_sender {
    auto get_env() const noexcept -> completion_domain_two_env {
        return {};
    }
};

struct first_completion_domain {
    static inline bool transformed = false;

    template<class Sender, class Env>
    auto transform_sender(std::execution::set_value_t, Sender&&, const Env&) const noexcept
        -> completion_mid_sender {
        transformed = true;
        completion_mid_sender sndr{};
        sndr.value = 66;
        return sndr;
    }
};

struct completion_domain_one_env {
    template<class Env>
    auto query(std::execution::get_completion_domain_t<>, const Env&) const noexcept
        -> first_completion_domain {
        return {};
    }
};

struct completion_domain_source : direct_value_sender {
    auto get_env() const noexcept -> completion_domain_one_env {
        return {};
    }
};

struct start_mid_sender : direct_value_sender {};

struct start_seed_sender : direct_value_sender {};

struct recursive_start_domain {
    static inline bool first = false;
    static inline bool second = false;

    template<class Env>
    auto transform_sender(std::execution::start_t, start_seed_sender&&, const Env&) const noexcept
        -> start_mid_sender {
        first = true;
        start_mid_sender sndr{};
        sndr.value = 71;
        return sndr;
    }

    template<class Env>
    auto transform_sender(std::execution::start_t, start_mid_sender&&, const Env&) const noexcept
        -> transformed_sender {
        second = true;
        return transformed_sender{99};
    }
};

struct recursive_start_domain_env {
    auto query(std::execution::get_domain_t) const noexcept
        -> recursive_start_domain {
        return {};
    }
};

struct exact_receiver {
    using receiver_concept = std::execution::receiver_tag;

    bool* completed = nullptr;

    void set_value(int) && noexcept {
        if (completed) *completed = true;
    }

    template<class E>
    void set_error(E&&) && noexcept {}

    void set_stopped() && noexcept {}

    auto get_env() const noexcept -> std::execution::env<> {
        return {};
    }
};

struct exact_receiver_sender : direct_value_sender {
    template<class R>
        requires std::same_as<std::remove_cvref_t<R>, exact_receiver>
    auto connect(R r) && -> int_op<R> {
        return int_op<R>{std::move(r), value};
    }
};

struct public_transform_tag {
    static inline bool transformed = false;

    template<class Sender, class Env>
    auto transform_sender(
        std::execution::set_value_t,
        Sender&&,
        const Env&) const noexcept -> transformed_sender {
        transformed = true;
        return transformed_sender{121};
    }
};

struct sender_tag_transform_source : direct_value_sender {
    template<std::size_t I>
    auto get() const noexcept -> public_transform_tag {
        static_assert(I == 0);
        return {};
    }
};

struct sender_tag_signature_source : sender_tag_transform_source {
    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<
            std::execution::set_value_t(int),
            std::execution::set_error_t(std::exception_ptr)> {
        return {};
    }
};

struct start_transform_tag {
    template<class Sender, class Env>
    auto transform_sender(
        std::execution::start_t, Sender&&, const Env&) const noexcept {
        return transformed_sender{131};
    }
};

struct start_tag_transform_source : direct_value_sender {
    template<std::size_t I>
    auto get() const noexcept -> start_transform_tag {
        static_assert(I == 0);
        return {};
    }
};

struct identity_transform_tag {
    static inline int calls = 0;
    static inline const void* source_address = nullptr;

    template<class Tag, class Sender, class Env>
    auto transform_sender(Tag, Sender&& sender, const Env&) const noexcept
        -> Sender&& {
        ++calls;
        source_address = std::addressof(sender);
        return static_cast<Sender&&>(sender);
    }
};

struct identity_tagged_sender : direct_value_sender {
    static inline int copy_or_move_count = 0;

    identity_tagged_sender() = default;

    identity_tagged_sender(const identity_tagged_sender& other)
        : direct_value_sender(other) { ++copy_or_move_count; }

    identity_tagged_sender(identity_tagged_sender&& other) noexcept
        : direct_value_sender(std::move(other)) { ++copy_or_move_count; }

    template<std::size_t I>
    auto get() const noexcept -> identity_transform_tag {
        static_assert(I == 0);
        return {};
    }
};

template<class Base, bool Movable>
struct noncopyable_sender : Base {
    noncopyable_sender() = default;
    noncopyable_sender(noncopyable_sender&&) requires Movable = default;
};

struct noncopyable_env {
    noncopyable_env() = default;
    noncopyable_env(const noncopyable_env&) = delete;
};

struct borrowed_env_receiver : int_receiver<> {
    const noncopyable_env* environment;

    auto get_env() const noexcept -> const noncopyable_env& {
        return *environment;
    }
};

// Member connect can borrow each source, but the CPO requires a sender.
using immovable_sender = noncopyable_sender<direct_value_sender, false>;
using immovable_tagged_sender = noncopyable_sender<identity_tagged_sender, false>;
using move_only_tagged_sender = noncopyable_sender<identity_tagged_sender, true>;
static_assert(!std::invocable<std::execution::connect_t,
    immovable_sender&, int_receiver<>>);
static_assert(!std::invocable<std::execution::connect_t,
    immovable_tagged_sender&, borrowed_env_receiver>);
static_assert(!std::invocable<std::execution::connect_t,
    move_only_tagged_sender&, borrowed_env_receiver>);
static_assert(std::invocable<std::execution::connect_t,
    move_only_tagged_sender, borrowed_env_receiver>);
static_assert(!std::invocable<std::execution::connect_t,
    const move_only_tagged_sender&, borrowed_env_receiver>);
static_assert(std::invocable<std::execution::connect_t,
    direct_value_sender&, int_receiver<>>);
static_assert(std::invocable<std::execution::connect_t,
    identity_tagged_sender&, borrowed_env_receiver>);

struct apply_probe_tag {
    static inline int tag_calls = 0;

    template<class Sender>
    int apply_sender(Sender&& sndr, int offset) const noexcept {
        ++tag_calls;
        return sndr.value + offset;
    }
};

struct apply_probe_domain {
    static inline int domain_calls = 0;

    template<class Sender>
    long apply_sender(apply_probe_tag, Sender&& sndr, int offset) const noexcept {
        ++domain_calls;
        return static_cast<long>(sndr.value + offset + 1000);
    }
};

struct unavailable_apply_tag {};

struct throwing_apply_tag {
    template<class Sender>
    int apply_sender(Sender&&, int) const noexcept(false) {
        return 0;
    }
};

struct apply_category_tag {
    int apply_sender(direct_value_sender&, int) const noexcept {
        return 1;
    }

    int apply_sender(direct_value_sender&&, int) const noexcept {
        return 2;
    }
};

template<class Domain, class Tag, class Sender>
concept can_apply_sender = requires(Domain domain, Tag tag, Sender&& sndr) {
    std::execution::apply_sender(
        domain, tag, static_cast<Sender&&>(sndr), 3);
};

} // namespace

// Domain dispatch tests

TEST(DefaultDomainTest, GetDomainFromEmptyEnv) {
    std::execution::env<> env{};
    auto domain = std::execution::get_domain(env);
    static_assert(std::is_same_v<decltype(domain), std::execution::default_domain>);
    SUCCEED();
}

TEST(DefaultDomainTest, QuerySelectsTypeWithoutEvaluatingQueryValue) {
    runtime_domain_query_env::calls = 0;

    auto domain = std::execution::get_domain(runtime_domain_query_env{});

    static_assert(noexcept(std::execution::get_domain(
        std::declval<const runtime_domain_query_env&>())));
    EXPECT_EQ(runtime_domain_query_env::calls, 0);
    EXPECT_EQ(domain.identity, 17);
}

TEST(DefaultDomainTest, CompletionQuerySelectsTypeWithoutEvaluatingQueryValue) {
    runtime_completion_domain_attrs::calls = 0;

    auto domain = std::execution::get_completion_domain<>(
        runtime_completion_domain_attrs{}, std::execution::env<>{});

    static_assert(noexcept(std::execution::get_completion_domain<>(
        std::declval<const runtime_completion_domain_attrs&>(),
        std::execution::env<>{})));
    EXPECT_EQ(runtime_completion_domain_attrs::calls, 0);
    EXPECT_EQ(domain.identity, 17);
}

TEST(CompletionDomainTest, VoidTagFallsBackToValueTag) {
    EXPECT_TRUE((completion_domain_is<void, queried_domain,
        value_completion_attrs, std::execution::env<>>));
}

TEST(CompletionDomainTest, SupportsEnvlessQueriesAndTheirFallback) {
    EXPECT_TRUE((completion_domain_is<std::execution::set_value_t,
        queried_domain, envless_completion_attrs>));
    EXPECT_TRUE((completion_domain_is<void, queried_domain,
        envless_completion_attrs>));
    EXPECT_TRUE((completion_domain_is<void, queried_domain,
        envless_completion_attrs, std::execution::env<>>));
}

TEST(CompletionDomainTest, FallsBackThroughCompletionScheduler) {
    EXPECT_TRUE((completion_domain_is<void, queried_domain,
        completion_scheduler_attrs,
        std::execution::env<>>));
}

TEST(CompletionDomainTest, DefaultDomainRequiresSchedulerAndEnvironment) {
    EXPECT_TRUE((completion_domain_is<void, std::execution::default_domain,
        std::execution::inline_scheduler, std::execution::env<>>));
    EXPECT_FALSE((completion_domain_is<void, std::execution::default_domain,
        std::execution::inline_scheduler>));
    EXPECT_FALSE((completion_domain_is<void, std::execution::default_domain,
        std::execution::env<>, std::execution::env<>>));
    EXPECT_FALSE((completion_domain_is<int, queried_domain,
        value_completion_attrs, std::execution::env<>>));
}

TEST(CompletionDomainTest, FallbackDoesNotEvaluateQueriesOrOverrideDirectVoidTag) {
    value_completion_attrs::calls = 0;
    envless_completion_attrs::calls = 0;
    auto value_domain = std::execution::get_completion_domain<>(
        value_completion_attrs{}, std::execution::env<>{});
    auto envless_domain = std::execution::get_completion_domain<>(
        envless_completion_attrs{});
    auto explicit_domain = std::execution::get_completion_domain<>(
        explicit_void_completion_attrs{}, std::execution::env<>{});
    static_assert(std::same_as<decltype(explicit_domain),
        std::execution::default_domain>);
    EXPECT_EQ(value_domain.identity, queried_domain{}.identity);
    EXPECT_EQ(envless_domain.identity, queried_domain{}.identity);
    EXPECT_EQ(value_completion_attrs::calls, 0);
    EXPECT_EQ(envless_completion_attrs::calls, 0);
    EXPECT_FALSE((completion_domain_is<void, queried_domain,
        invalid_void_completion_attrs, std::execution::env<>>));
}

struct throwing_connect_domain_source {
    using sender_concept = std::execution::sender_tag;
    using source = decltype(std::execution::read_env(std::execution::get_domain));
    template<class Self, class Env>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures_of_t<source, Env> { return {}; }
    template<class R>
    auto connect(R receiver) const noexcept(false) -> std::execution::connect_result_t<source, R> {
        return std::execution::connect(std::execution::read_env(std::execution::get_domain),
            std::move(receiver));
    }
};

namespace {
struct starts_on_outer_env {
    std::execution::run_loop::scheduler scheduler;

    auto query(std::execution::get_scheduler_t) const noexcept { return scheduler; }
    auto query(std::execution::get_start_scheduler_t) const noexcept {
        return std::execution::inline_scheduler{};
    }
    auto query(std::execution::get_domain_t) const noexcept { return queried_domain{}; }
};

struct inspect_starts_on_env {
    template<class Env>
        requires requires(const Env& env) { std::execution::get_scheduler(env); }
    auto operator()(const Env& env) const noexcept {
        return std::tuple<decltype(std::execution::get_scheduler(env)),
                          decltype(env.query(std::execution::get_start_scheduler)),
                          decltype(std::execution::get_domain(env))>{
            std::execution::get_scheduler(env), env.query(std::execution::get_start_scheduler),
            std::execution::get_domain(env)};
    }
};

using observed_starts_on_env = std::tuple<std::execution::run_loop::scheduler,
    completion_domain_scheduler, queried_domain>;
} // namespace

TEST(CompletionDomainTest, StartsOnChildForwardsReceiverSchedulerAndDomain) {
    value_completion_attrs::calls = 0;
    const completion_domain_scheduler target;
    static_assert(std::same_as<decltype(std::execution::get_domain(target)),
        std::execution::default_domain>);

    // [exec.let]/8.2 can forward get_scheduler only when the outer env answers it.
    // SCHED-ENV supplies get_start_scheduler and a direct get_domain, per [exec.snd.expos]/10.
    auto inspect = std::execution::starts_on(target, std::execution::read_env(inspect_starts_on_env{}));
    static_assert(!std::execution::sender_in<decltype(inspect), std::execution::env<>>);
    static_assert(std::same_as<std::execution::completion_signatures_of_t<decltype(inspect), starts_on_outer_env>,
        std::execution::completion_signatures<std::execution::set_value_t(observed_starts_on_env)>>);

    auto sndr = std::execution::starts_on(target, std::execution::read_env(std::execution::get_domain));
    static_assert(std::same_as<std::execution::completion_signatures_of_t<decltype(sndr), std::execution::env<>>,
        std::execution::completion_signatures<std::execution::set_value_t(std::execution::default_domain)>>);
    static_assert(std::same_as<std::execution::completion_signatures_of_t<decltype(sndr), starts_on_outer_env>,
        std::execution::completion_signatures<std::execution::set_value_t(queried_domain)>>);

    using throwing = decltype(std::execution::starts_on(target, throwing_connect_domain_source{}));
    static_assert(std::same_as<std::execution::completion_signatures_of_t<throwing, std::execution::env<>>,
        std::execution::completion_signatures<std::execution::set_value_t(std::execution::default_domain),
            std::execution::set_error_t(std::exception_ptr)>>);
    static_assert(std::same_as<std::execution::completion_signatures_of_t<throwing, starts_on_outer_env>,
        std::execution::completion_signatures<std::execution::set_value_t(queried_domain),
            std::execution::set_error_t(std::exception_ptr)>>);

    std::execution::run_loop loop;
    const starts_on_outer_env outer{loop.get_scheduler()};
    EXPECT_TRUE(scheduler_fixture::agrees_with_schedule(target, outer));
    const auto result = std::this_thread::sync_wait(std::execution::write_env(
        std::move(inspect), outer));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(std::get<0>(*result)), loop.get_scheduler());
    EXPECT_EQ(std::get<1>(std::get<0>(*result)), target);
    EXPECT_EQ(value_completion_attrs::calls, 0);
}

TEST(CompletionDomainTest, FirstFormOnUsesStartsOnChildEnvironment) {
    value_completion_attrs::calls = 0;
    std::execution::run_loop loop;
    const starts_on_outer_env outer{loop.get_scheduler()};
    const completion_domain_scheduler target;
    // [exec.on]/6's first form wraps starts_on in the return hop.
    const auto result = std::this_thread::sync_wait(std::execution::write_env(
        std::execution::on(target, std::execution::read_env(inspect_starts_on_env{})),
        outer));
    static_assert(std::same_as<typename decltype(result)::value_type,
        std::tuple<observed_starts_on_env>>);
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(std::get<0>(*result)), loop.get_scheduler());
    EXPECT_EQ(std::get<1>(std::get<0>(*result)), target);
    EXPECT_EQ(value_completion_attrs::calls, 0);
}

TEST(CompletionDomainTest, NestedLetForwardsStartsOnReceiverDomain) {
    value_completion_attrs::calls = 0;
    std::execution::run_loop loop;
    const starts_on_outer_env outer{loop.get_scheduler()};
    auto check = [&outer](auto child) {
        int value = 0;
        bool completed = false;
        auto op = std::execution::connect(
            std::execution::starts_on(completion_domain_scheduler{}, std::move(child)),
            int_receiver<starts_on_outer_env>{&value, &completed, outer});
        std::execution::start(op);
        EXPECT_TRUE(completed);
        EXPECT_EQ(value, 1);
    };
    auto inner = [] {
        return std::execution::read_env(domain_type_query<queried_domain>{});
    };

    check(std::execution::let_value(std::execution::just(), inner));
    check(std::execution::let_error(std::execution::just_error(42),
        [inner](int&) { return inner(); }));
    check(std::execution::let_stopped(std::execution::just_stopped(), inner));
    EXPECT_EQ(value_completion_attrs::calls, 0);
}

TEST(CompletionDomainTest, NestedLetWithSchedulerWithoutDirectDomainUsesDefaultDomain) {
    value_completion_attrs::calls = 0;
    int value = 0;
    bool completed = false;
    // [exec.let]/2.1 selects SCHED-ENV. Its scheduler only answers a
    // completion-domain query, so [exec.let]/8.2 and [exec.snd.expos]/10
    // leave get_domain to the forwarded receiver environment.
    auto op = std::execution::connect(
        std::execution::starts_on(
            std::execution::inline_scheduler{},
            std::execution::let_value(
                std::execution::schedule(completion_domain_scheduler{}), [] {
                    return std::execution::read_env(
                        domain_type_query<std::execution::default_domain>{});
                })),
        int_receiver<>{&value, &completed});
    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 1);
    EXPECT_EQ(value_completion_attrs::calls, 0);
}

TEST(CompletionDomainTest, StartsOnAndLetPreserveDirectSchedulerDomainPriority) {
    explicit_domain_scheduler::domain_queries = 0;
    value_completion_attrs::calls = 0;
    auto env = std::execution::prop(std::execution::get_domain, queried_domain{});
    auto check = [&env](auto child) {
        int value = 0;
        bool completed = false;
        auto op = std::execution::connect(
            std::move(child), int_receiver<decltype(env)>{&value, &completed, env});
        std::execution::start(op);
        EXPECT_TRUE(completed);
        EXPECT_EQ(value, 1);
    };

    check(std::execution::starts_on(
        explicit_domain_scheduler{},
        std::execution::read_env(domain_type_query<explicit_scheduler_domain>{})));
    check(std::execution::starts_on(
        std::execution::inline_scheduler{},
        std::execution::let_value(
            std::execution::schedule(explicit_domain_scheduler{}), [] {
                return std::execution::read_env(domain_type_query<explicit_scheduler_domain>{});
            })));
    EXPECT_EQ(explicit_domain_scheduler::domain_queries, 0);
    EXPECT_EQ(value_completion_attrs::calls, 0);
}

TEST(CompletionDomainTest, DefaultSchedulerDoesNotSynthesizeDomainOverride) {
    int value = 0;
    bool completed = false;
    auto op = std::execution::connect(
        std::execution::starts_on(
            std::execution::inline_scheduler{},
            std::execution::read_env(domain_type_query<std::execution::default_domain>{})),
        int_receiver<>{&value, &completed});
    std::execution::start(op);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 1);

    auto env = std::execution::prop(std::execution::get_domain, queried_domain{});
    value = 0;
    completed = false;
    auto inherited_op = std::execution::connect(
        std::execution::starts_on(
            std::execution::inline_scheduler{},
            std::execution::read_env(domain_type_query<queried_domain>{})),
        int_receiver<decltype(env)>{&value, &completed, env});
    std::execution::start(inherited_op);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 1);
}

TEST(DefaultDomainTest, TransformSenderIsIdentity) {
    auto sndr = std::execution::just(42);
    std::execution::env<> env{};
    std::execution::default_domain domain{};
    auto& result = domain.transform_sender(std::execution::set_value, sndr, env);
    static_assert(std::same_as<
        decltype(std::execution::transform_sender(sndr, env)),
        decltype(sndr)&>);
    static_assert(noexcept(std::execution::transform_sender(sndr, env)));
    EXPECT_EQ(std::addressof(result), std::addressof(sndr));
    auto& tagged_result = domain.transform_sender(std::execution::start, sndr, env);
    static_assert(std::same_as<decltype(tagged_result), decltype(sndr)&>);
    EXPECT_EQ(std::addressof(tagged_result), std::addressof(sndr));
}

TEST(DefaultDomainTest, PublicTransformUsesSenderTagCustomization) {
    public_transform_tag::transformed = false;

    auto transformed = std::execution::transform_sender(
        sender_tag_transform_source{}, std::execution::env<>{});

    static_assert(std::same_as<decltype(transformed), transformed_sender>);
    EXPECT_TRUE(public_transform_tag::transformed);
    EXPECT_EQ(transformed.value, 121);
}

TEST(DefaultDomainTest, ConnectUsesSenderTagCustomization) {
    public_transform_tag::transformed = false;
    int value = 0;
    bool completed = false;
    auto operation = std::execution::connect(
        sender_tag_transform_source{}, int_receiver<>{&value, &completed});
    std::execution::start(operation);

    EXPECT_TRUE(public_transform_tag::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 121);
}

TEST(DefaultDomainTest, ExplicitEnvSignaturesUseSenderTagCustomization) {
    using raw_cs = std::execution::completion_signatures_of_t<
        sender_tag_signature_source>;
    using transformed_cs = std::execution::completion_signatures_of_t<
        sender_tag_signature_source, std::execution::env<>>;
    static_assert(std::same_as<raw_cs, std::execution::completion_signatures<
        std::execution::set_value_t(int),
        std::execution::set_error_t(std::exception_ptr)>>);
    EXPECT_TRUE((std::same_as<transformed_cs,
        std::execution::completion_signatures<std::execution::set_value_t(int)>>));
}

TEST(DefaultDomainTest, ConnectUsesStartTagCustomization) {
    int value = 0;
    bool completed = false;
    auto operation = std::execution::connect(
        start_tag_transform_source{}, int_receiver<>{&value, &completed});
    std::execution::start(operation);

    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 131);
}

TEST(DefaultDomainTest, IdentityTagTransformPreservesBorrowedObjects) {
    noncopyable_env environment;
    identity_tagged_sender sender;
    static_assert(std::same_as<decltype(
        std::execution::default_domain::transform_sender(
            std::execution::start_t{}, sender, environment)), identity_tagged_sender&>);
    static_assert(std::same_as<decltype(
        std::execution::default_domain::transform_sender(
            std::execution::start_t{}, std::declval<direct_value_sender&>(),
            environment)), direct_value_sender&>);
    identity_transform_tag::calls = 0;
    identity_transform_tag::source_address = nullptr;
    identity_tagged_sender::copy_or_move_count = 0;
    int value = 0;
    bool completed = false;
    auto operation = std::execution::connect(
        sender, borrowed_env_receiver{{&value, &completed}, &environment});
    EXPECT_EQ(identity_tagged_sender::copy_or_move_count, 0);
    std::execution::start(operation);

    EXPECT_EQ(identity_transform_tag::calls, 2);
    EXPECT_EQ(identity_transform_tag::source_address, std::addressof(sender));
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 42);
}

TEST(DefaultDomainTest, PublicTransformRunsCompletionThenStartRecursion) {
    first_completion_domain::transformed = false;
    second_completion_domain::transformed = false;
    recursive_start_domain::first = false;
    recursive_start_domain::second = false;

    auto completion_transformed = std::execution::transform_sender(
        completion_domain_source{}, std::execution::env<>{});
    auto start_transformed = std::execution::transform_sender(
        start_seed_sender{}, recursive_start_domain_env{});

    static_assert(std::same_as<
        decltype(completion_transformed), transformed_sender>);
    static_assert(std::same_as<
        decltype(start_transformed), transformed_sender>);
    EXPECT_TRUE(first_completion_domain::transformed);
    EXPECT_TRUE(second_completion_domain::transformed);
    EXPECT_EQ(completion_transformed.value, 88);
    EXPECT_TRUE(recursive_start_domain::first);
    EXPECT_TRUE(recursive_start_domain::second);
    EXPECT_EQ(start_transformed.value, 99);
}

TEST(DefaultDomainTest, PublicTransformCanRescueRawSourceSender) {
    auto transformed = std::execution::transform_sender(
        rawless_signature_source_sender{}, rawless_signature_domain_env{});

    static_assert(std::same_as<
        decltype(transformed), rawless_signature_transformed_sender>);
}

TEST(DefaultDomainTest, ApplySenderPrefersExplicitDomain) {
    apply_probe_tag::tag_calls = 0;
    apply_probe_domain::domain_calls = 0;

    auto result = std::execution::apply_sender(
        apply_probe_domain{}, apply_probe_tag{}, direct_value_sender{7}, 5);

    static_assert(std::same_as<decltype(result), long>);
    static_assert(noexcept(std::execution::apply_sender(
        apply_probe_domain{}, apply_probe_tag{}, direct_value_sender{}, 1)));
    EXPECT_EQ(result, 1012);
    EXPECT_EQ(apply_probe_domain::domain_calls, 1);
    EXPECT_EQ(apply_probe_tag::tag_calls, 0);
}

TEST(DefaultDomainTest, ApplySenderFallsBackToTagCustomization) {
    apply_probe_tag::tag_calls = 0;

    auto result = std::execution::apply_sender(
        std::execution::default_domain{},
        apply_probe_tag{},
        direct_value_sender{9},
        4);

    static_assert(std::same_as<decltype(result), int>);
    static_assert(!noexcept(std::execution::apply_sender(
        std::execution::default_domain{},
        throwing_apply_tag{},
        direct_value_sender{},
        1)));
    static_assert(!can_apply_sender<
        std::execution::default_domain,
        unavailable_apply_tag,
        direct_value_sender>);
    EXPECT_EQ(result, 13);
    EXPECT_EQ(apply_probe_tag::tag_calls, 1);
}

TEST(DefaultDomainTest, ApplySenderPreservesSenderValueCategory) {
    direct_value_sender sndr{};

    EXPECT_EQ(std::execution::apply_sender(
        std::execution::default_domain{}, apply_category_tag{}, sndr, 0), 1);
    EXPECT_EQ(std::execution::apply_sender(
        std::execution::default_domain{},
        apply_category_tag{},
        direct_value_sender{},
        0), 2);
}

TEST(DefaultDomainTest, DefaultDomainFastPathKeepsReceiverType) {
    bool completed = false;

    auto op = std::execution::connect(exact_receiver_sender{}, exact_receiver{&completed});
    std::execution::start(op);

    EXPECT_TRUE(completed);
}

TEST(DefaultDomainTest, ConnectUsesReceiverEnvDomainTransform) {
    tracking_domain::transformed = false;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        direct_value_sender{42},
        int_receiver<receiver_domain_env>{&value, &completed, receiver_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(tracking_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 42);
}

TEST(DefaultDomainTest, ReceiverDomainBeatsSenderEnvDomain) {
    tracking_domain::transformed = false;
    sender_tracking_domain::transformed = false;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        sender_domain_sender{},
        int_receiver<receiver_domain_env>{&value, &completed, receiver_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(tracking_domain::transformed);
    EXPECT_FALSE(sender_tracking_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 42);
}

TEST(DefaultDomainTest, SenderEnvDomainIgnoredWhenReceiverUsesDefaultDomain) {
    sender_tracking_domain::transformed = false;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        sender_domain_sender{},
        int_receiver<>{&value, &completed, {}});
    std::execution::start(op);

    EXPECT_FALSE(sender_tracking_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 42);
}

TEST(DefaultDomainTest, TransformSenderCanMakeSenderConnectable) {
    rescue_domain::transformed = false;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        transform_only_sender{},
        int_receiver<rescue_domain_env>{&value, &completed, rescue_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(rescue_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 77);
}

TEST(DefaultDomainTest, TransformSenderReceivesReceiverEnv) {
    receiver_env_probe_domain::observed = 0;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        direct_value_sender{7},
        int_receiver<receiver_env_probe>{&value, &completed, receiver_env_probe{314}});
    std::execution::start(op);

    EXPECT_EQ(receiver_env_probe_domain::observed, 314);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 7);
}

TEST(DefaultDomainTest, DomainCanInjectEnvWithWriteEnv) {
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        direct_value_sender{},
        int_receiver<env_transform_domain_env>{&value, &completed, env_transform_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 123);
}

TEST(DefaultDomainTest, GetCompletionSignaturesUsesTransformedSender) {
    static_assert(std::is_same_v<
        std::execution::completion_signatures_of_t<signature_source_sender>,
        std::execution::completion_signatures<
            std::execution::set_value_t(double), std::execution::set_stopped_t()>>);
    using cs_t = decltype(std::execution::get_completion_signatures<
        signature_source_sender, signature_domain_env>());
    static_assert(std::is_same_v<
        cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(double)>>);
}

TEST(DefaultDomainTest, GetCompletionSignaturesAllowsRawlessSourceAfterTransform) {
    using cs_t = decltype(std::execution::get_completion_signatures<
        rawless_signature_source_sender, rawless_signature_domain_env>());
    static_assert(std::is_same_v<
        cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(double)>>);
}

TEST(DefaultDomainTest, ExplicitEmptyEnvUsesCompletionDomainTransform) {
    // [exec.getcomplsigs] permits the transform to drop a stopped completion
    // from the environment-independent set while preserving the value type.
    using raw_cs_t = std::execution::completion_signatures_of_t<
        explicit_empty_signature_source>;
    using transformed_cs_t = std::execution::completion_signatures_of_t<
        explicit_empty_signature_source,
        std::execution::env<>>;

    static_assert(std::is_same_v<
        raw_cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(double), std::execution::set_stopped_t()>>);
    static_assert(std::is_same_v<
        transformed_cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(double)>>);
}

TEST(DefaultDomainTest, InvalidTransformedSenderFailsSenderInConstraint) {
    static_assert(!std::execution::sender_in<
        rawless_signature_source_sender,
        receiver_domain_env>);
}

TEST(DefaultDomainTest, CompletionDomainRecursesBeforeStartDomain) {
    first_completion_domain::transformed = false;
    second_completion_domain::transformed = false;

    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        completion_domain_source{},
        int_receiver<>{&value, &completed, {}});
    std::execution::start(op);

    EXPECT_TRUE(first_completion_domain::transformed);
    EXPECT_TRUE(second_completion_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 88);
}

TEST(DefaultDomainTest, StartDomainRecursesUntilTypeStabilizes) {
    recursive_start_domain::first = false;
    recursive_start_domain::second = false;

    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        start_seed_sender{},
        int_receiver<recursive_start_domain_env>{&value, &completed, recursive_start_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(recursive_start_domain::first);
    EXPECT_TRUE(recursive_start_domain::second);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 99);
}

TEST(DefaultDomainTest, GetDomainCanUseReceiverSchedulerDomain) {
    scheduler_domain_env env{};
    auto domain = std::execution::get_domain(env);
    static_assert(std::is_same_v<decltype(domain), scheduler_domain>);
}

TEST(DefaultDomainTest, ConnectUsesReceiverSchedulerDomain) {
    scheduler_domain::transformed = false;
    int value = 0;
    bool completed = false;

    auto op = std::execution::connect(
        direct_value_sender{55},
        int_receiver<scheduler_domain_env>{&value, &completed, scheduler_domain_env{}});
    std::execution::start(op);

    EXPECT_TRUE(scheduler_domain::transformed);
    EXPECT_TRUE(completed);
    EXPECT_EQ(value, 55);
}
