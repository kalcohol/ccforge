#include <gtest/gtest.h>
#include <execution>
#include <concepts>
#include <exception>
#include <functional>
#include <stdexcept>
#include <tuple>
#include <type_traits>

namespace {

constexpr auto empty_composed_environment() -> std::execution::env<> {
    return {};
}

static_assert(std::same_as<decltype(empty_composed_environment()),
                           std::execution::env<>>);

struct scheduler_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::execution::inline_scheduler expected;
    bool* got_expected;
    bool* completed;

    void set_value(std::execution::inline_scheduler sch) && noexcept {
        *got_expected = (sch == expected);
        *completed = true;
    }

    void set_error(std::exception_ptr) && noexcept {
        *completed = false;
    }

    void set_stopped() && noexcept {
        *completed = false;
    }

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(std::execution::get_scheduler_t{}, expected)};
    }
};

struct start_scheduler_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::execution::inline_scheduler expected;
    bool* got_expected;
    bool* completed;

    void set_value(std::execution::inline_scheduler sch) && noexcept {
        *got_expected = (sch == expected);
        *completed = true;
    }

    void set_error(std::exception_ptr) && noexcept {
        *completed = false;
    }

    void set_stopped() && noexcept {
        *completed = false;
    }

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(std::execution::get_start_scheduler_t{}, expected)};
    }
};

struct delegation_scheduler_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::execution::inline_scheduler expected;
    bool* got_expected;
    bool* completed;

    void set_value(std::execution::inline_scheduler sch) && noexcept {
        *got_expected = (sch == expected);
        *completed = true;
    }

    void set_error(std::exception_ptr) && noexcept {
        *completed = false;
    }

    void set_stopped() && noexcept {
        *completed = false;
    }

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(std::execution::get_delegation_scheduler_t{}, expected)};
    }
};

struct stop_token_receiver {
    using receiver_concept = std::execution::receiver_tag;

    std::inplace_stop_source* source;
    bool* stop_possible;
    bool* completed;

    void set_value(std::inplace_stop_token token) && noexcept {
        *stop_possible = token.stop_possible();
        *completed = true;
    }

    void set_error(std::exception_ptr) && noexcept {
        *completed = false;
    }

    void set_stopped() && noexcept {
        *completed = false;
    }

    auto get_env() const noexcept {
        return std::execution::env{
            std::execution::prop(
                std::get_stop_token_t{}, source->get_token())};
    }
};

struct member_forwarding_query {
    constexpr int operator()(const std::execution::env<>&) const noexcept { return 42; }
    constexpr bool query(std::forwarding_query_t) const noexcept { return true; }
};

struct ref_qualified_forwarding_query : member_forwarding_query {
    constexpr bool query(std::forwarding_query_t) & noexcept { return false; }
    constexpr bool query(std::forwarding_query_t) && noexcept { return false; }
    constexpr bool query(std::forwarding_query_t) const& noexcept { return true; }
};

struct tag_forwarding_query {
    constexpr int operator()(const std::execution::env<>&) const noexcept { return 42; }
    friend constexpr bool tag_invoke(std::forwarding_query_t, tag_forwarding_query) noexcept {
        return true;
    }
};

struct await_completion_adaptor_env {
    int value = 0;

    int query(std::execution::get_await_completion_adaptor_t) const noexcept {
        return this->value;
    }
};

struct member_stop_query_env {
    std::inplace_stop_token token;

    auto query(std::get_stop_token_t) const noexcept
        -> std::inplace_stop_token {
        return token;
    }
};

struct overlay_value_query_t : std::forwarding_query_t {
    template<class Env>
        requires std::execution::__forge_env_detail::__queryable<
            overlay_value_query_t,
            Env>
    decltype(auto) operator()(Env&& env) const noexcept(
        std::execution::__forge_env_detail::__nothrow_query<
            overlay_value_query_t,
            Env>) {
        return std::execution::__forge_env_detail::__query(
            *this,
            static_cast<Env&&>(env));
    }
};

inline constexpr overlay_value_query_t overlay_value_query{};

struct throwing_copy_env {
    int value = 0;

    throwing_copy_env() = default;
    explicit throwing_copy_env(int initial) noexcept : value(initial) {}
    throwing_copy_env(throwing_copy_env&&) noexcept = default;
    throwing_copy_env& operator=(throwing_copy_env&&) noexcept = default;

    throwing_copy_env(const throwing_copy_env&) {
        throw std::runtime_error("overlay copied");
    }

    throwing_copy_env& operator=(const throwing_copy_env&) = delete;

    int query(overlay_value_query_t) const noexcept {
        return this->value;
    }
};

struct move_only_property_value {
    int value;

    explicit move_only_property_value(int initial) noexcept : value(initial) {}
    move_only_property_value(move_only_property_value&&) noexcept = default;
    move_only_property_value(const move_only_property_value&) = delete;
};

struct member_reference_env_holder {
    throwing_copy_env env{42};

    auto get_env() const noexcept -> const throwing_copy_env& {
        return env;
    }
};

struct tag_reference_env_holder {
    struct env_type : throwing_copy_env {
        std::inplace_stop_token token;

        explicit env_type(std::inplace_stop_token stop_token) noexcept
            : throwing_copy_env(53), token(stop_token) {}

        using throwing_copy_env::query;
        std::inplace_stop_token query(std::get_stop_token_t) const noexcept { return token; }
    };

    env_type env;

    friend auto tag_invoke(
        std::execution::get_env_t,
        const tag_reference_env_holder& self) noexcept
        -> const env_type& {
        return self.env;
    }
};

struct borrow_query : std::forwarding_query_t {};
struct private_query {};
struct borrowed_sender_attrs {
    const borrowed_sender_attrs& query(borrow_query) const noexcept { return *this; }
    int query(private_query) const noexcept { return 1; }
    std::execution::inline_scheduler scheduler;

    borrowed_sender_attrs() = default;
    borrowed_sender_attrs(const borrowed_sender_attrs&) = delete;
    auto operator=(const borrowed_sender_attrs&) -> borrowed_sender_attrs& = delete;

    auto query(std::execution::get_completion_scheduler_t<
                   std::execution::set_value_t>) const noexcept {
        return scheduler;
    }
};

struct borrowed_attrs_sender {
    using sender_concept = std::execution::sender_tag;
    const borrowed_sender_attrs* attributes;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> std::execution::completion_signatures<std::execution::set_value_t(int)> {
        return {};
    }

    auto get_env() const noexcept -> const borrowed_sender_attrs& {
        return *attributes;
    }

    template<std::execution::receiver R>
    auto connect(R receiver) const {
        return std::execution::connect(std::execution::just(42), std::move(receiver));
    }
};

} // namespace

template<class Env>
concept exposes_private_query = requires(const Env& env) { env.query(private_query{}); };

TEST(WriteEnvTest, PreservesBorrowedNoncopyableSenderAttributes) {
    borrowed_sender_attrs attributes;
    auto sender = std::execution::write_env(
        borrowed_attrs_sender{&attributes}, std::execution::env<>{});
    using attrs = std::execution::env_of_t<decltype(sender)>;
    static_assert(std::copy_constructible<attrs>);
    static_assert(exposes_private_query<borrowed_sender_attrs> && !exposes_private_query<attrs>);
    static_assert(noexcept(std::execution::get_env(sender)));
    const auto& observed = std::execution::get_env(sender);
    EXPECT_EQ(&observed.query(borrow_query{}), &attributes);
    EXPECT_EQ(std::execution::get_completion_scheduler<std::execution::set_value_t>(
                  observed), attributes.scheduler);
    auto result = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(ExecutionWriteEnvTest, EmptyEnvSupportsCopyListInitialization) {
    std::execution::env<> environment = {};
    auto returned = empty_composed_environment();
    static_assert(std::same_as<decltype(environment), decltype(returned)>);
    EXPECT_FALSE(std::get_stop_token(environment).stop_possible());
    EXPECT_FALSE(std::get_stop_token(returned).stop_possible());
}

template<class Query>
concept has_forwarding_friend = requires(const Query& q) { tag_invoke(std::forwarding_query, q); };

template<class Query>
constexpr bool has_only_forwarding_member(const Query& q) {
    static_assert(!has_forwarding_friend<Query>);
    return q.query(std::forwarding_query) && std::forwarding_query(q);
}

static_assert(has_only_forwarding_member(std::execution::get_scheduler));
static_assert(has_only_forwarding_member(std::execution::get_start_scheduler));
static_assert(has_only_forwarding_member(std::execution::get_delegation_scheduler));
static_assert(has_only_forwarding_member(std::execution::get_forward_progress_guarantee));
static_assert(has_only_forwarding_member(std::get_stop_token));
static_assert(has_only_forwarding_member(std::get_allocator));
static_assert(has_only_forwarding_member(std::execution::get_completion_scheduler<std::execution::set_value_t>));
static_assert(has_only_forwarding_member(std::execution::get_domain));
static_assert(has_only_forwarding_member(std::execution::get_completion_domain<std::execution::set_value_t>));
static_assert(has_only_forwarding_member(std::execution::get_await_completion_adaptor));
static_assert(std::forwarding_query(member_forwarding_query{}));
static_assert(!std::forwarding_query(tag_forwarding_query{}));
static_assert(!std::forwarding_query(std::execution::set_value));

TEST(WriteEnvTest, ForwardingQueryUsesOriginalConstLvalue) {
    const ref_qualified_forwarding_query query;
    EXPECT_TRUE(std::forwarding_query(query));
}

TEST(WriteEnvTest, PropQueriesBorrowMoveOnlyValuesWithoutCopying) {
    auto property = std::execution::prop{
        overlay_value_query_t{},
        move_only_property_value{42}};

    static_assert(std::same_as<
        decltype(overlay_value_query(property)),
        const move_only_property_value&>);
    static_assert(noexcept(overlay_value_query(property)));
    EXPECT_EQ(overlay_value_query(property).value, 42);
}

TEST(EnvTest, ReferenceWrapperBorrowsMemberQueryEnvironment) {
    std::inplace_stop_source source;
    member_stop_query_env parent{source.get_token()};
    auto env = std::execution::env{std::ref(parent)};
    static_assert(std::same_as<decltype(env),
                              std::execution::env<member_stop_query_env&>>);
    EXPECT_EQ(std::get_stop_token(env), source.get_token());

    parent.token = {};
    EXPECT_FALSE(std::get_stop_token(env).stop_possible());

    const member_stop_query_env const_parent{source.get_token()};
    auto const_env = std::execution::env{std::cref(const_parent)};
    static_assert(std::same_as<decltype(const_env),
        std::execution::env<const member_stop_query_env&>>);
    EXPECT_EQ(std::get_stop_token(const_env), source.get_token());
}

TEST(WriteEnvTest, GetEnvPreservesMemberReferenceWithoutCopying) {
    member_reference_env_holder holder;
    static_assert(std::same_as<
        std::execution::env_of_t<member_reference_env_holder>,
        const throwing_copy_env&>);
    static_assert(noexcept(std::execution::get_env(holder)));
    const auto& env = std::execution::get_env(holder);
    EXPECT_EQ(&env, &holder.env);
    EXPECT_EQ(overlay_value_query(env), 42);
}

TEST(WriteEnvTest, GetEnvUsesEmptyEnvironmentForTagOnlyObject) {
    std::inplace_stop_source source;
    ASSERT_TRUE(source.request_stop());
    tag_reference_env_holder holder{tag_reference_env_holder::env_type(source.get_token())};
    EXPECT_EQ(overlay_value_query(holder.env), 53);
    EXPECT_TRUE(std::get_stop_token(holder.env).stop_requested());
    // [exec.get.env]/1.2 ignores the ADL overload, even when it returns a reference.
    static_assert(std::same_as<std::execution::env_of_t<tag_reference_env_holder>,
                               std::execution::env<>>);
    static_assert(noexcept(std::execution::get_env(holder)));
    EXPECT_FALSE(std::get_stop_token(std::execution::get_env(holder)).stop_possible());
}

TEST(WriteEnvTest, PropUnwrapsReferenceWrappers) {
    int value = 42;
    auto property = std::execution::prop{
        overlay_value_query_t{},
        std::ref(value)};

    static_assert(std::same_as<
        decltype(overlay_value_query(property)),
        int&>);
    EXPECT_EQ(&overlay_value_query(property), &value);
}

TEST(WriteEnvTest, InjectedEnvOverridesReceiverEnv) {
    std::execution::inline_scheduler injected;
    auto env = std::execution::env{
        std::execution::prop(std::execution::get_scheduler_t{}, injected)};

    auto sndr = std::execution::write_env(
        std::execution::read_env(std::execution::get_scheduler), env);
    using cs_t = decltype(std::execution::get_completion_signatures<
        decltype((sndr)), std::execution::env<>>());
    static_assert(std::is_same_v<cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(std::execution::inline_scheduler)>>);

    auto result = std::this_thread::sync_wait(std::move(sndr));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result) == injected);
}

TEST(WriteEnvTest, DoesNotCopyOverlayWhileQueryingNestedAdaptorEnv) {
    auto sender = std::execution::write_env(
        std::execution::read_env(overlay_value_query)
            | std::execution::then([](int value) noexcept { return value; }),
        throwing_copy_env{42});

    auto result = std::this_thread::sync_wait(std::move(sender));

    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

TEST(WriteEnvTest, InjectsSchedulerProperty) {
    std::execution::inline_scheduler injected;
    auto env = std::execution::env{
        std::execution::prop(std::execution::get_scheduler_t{}, injected)};

    auto result = std::this_thread::sync_wait(std::execution::write_env(
        std::execution::read_env(std::execution::get_scheduler), env));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result) == injected);
}

TEST(WriteEnvTest, ReadsInjectedStartScheduler) {
    std::execution::inline_scheduler injected;
    auto env = std::execution::env{
        std::execution::prop(std::execution::get_start_scheduler_t{}, injected)};

    auto result = std::this_thread::sync_wait(
        std::execution::write_env(
            std::execution::read_env(std::execution::get_start_scheduler),
            env));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result) == injected);
}

TEST(WriteEnvTest, ReadsInjectedDelegationScheduler) {
    std::execution::inline_scheduler injected;
    auto env = std::execution::env{
        std::execution::prop(std::execution::get_delegation_scheduler_t{}, injected)};

    auto result = std::this_thread::sync_wait(
        std::execution::write_env(
            std::execution::read_env(std::execution::get_delegation_scheduler),
            env));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result) == injected);
}

TEST(SyncWaitEnvTest, ExposesTheSameRunLoopSchedulerForAllRoles) {
    auto result = std::this_thread::sync_wait(
        std::execution::when_all(
            std::execution::read_env(std::execution::get_scheduler),
            std::execution::read_env(std::execution::get_start_scheduler),
            std::execution::read_env(std::execution::get_delegation_scheduler))
        | std::execution::then([](auto scheduler, auto start, auto delegation) {
              return scheduler == start && scheduler == delegation;
          }));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result));
}

TEST(WriteEnvTest, FallsBackToReceiverEnvForMissingQuery) {
    std::execution::inline_scheduler downstream;
    bool got_expected = false;
    bool completed = false;

    auto op = std::execution::connect(
        std::execution::write_env(
            std::execution::read_env(std::execution::get_scheduler),
            std::execution::env<>{}),
        scheduler_receiver{downstream, &got_expected, &completed});

    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_TRUE(got_expected);
}

TEST(WriteEnvTest, FallsBackToReceiverStartSchedulerForMissingQuery) {
    std::execution::inline_scheduler downstream;
    bool got_expected = false;
    bool completed = false;

    auto op = std::execution::connect(
        std::execution::write_env(
            std::execution::read_env(std::execution::get_start_scheduler),
            std::execution::env<>{}),
        start_scheduler_receiver{downstream, &got_expected, &completed});

    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_TRUE(got_expected);
}

TEST(WriteEnvTest, FallsBackToReceiverDelegationSchedulerForMissingQuery) {
    std::execution::inline_scheduler downstream;
    bool got_expected = false;
    bool completed = false;

    auto op = std::execution::connect(
        std::execution::write_env(
            std::execution::read_env(std::execution::get_delegation_scheduler),
            std::execution::env<>{}),
        delegation_scheduler_receiver{downstream, &got_expected, &completed});

    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_TRUE(got_expected);
}

TEST(WriteEnvTest, PreservesReceiverStopTokenWhenNotOverridden) {
    std::inplace_stop_source source;
    bool stop_possible = false;
    bool completed = false;

    auto op = std::execution::connect(
        std::execution::write_env(
            std::execution::read_env(std::get_stop_token),
            std::execution::env<>{}),
        stop_token_receiver{&source, &stop_possible, &completed});

    std::execution::start(op);

    EXPECT_TRUE(completed);
    EXPECT_TRUE(stop_possible);
}

TEST(WriteEnvTest, ReadsMemberQueriedStopTokenFromInjectedEnv) {
    std::inplace_stop_source source;
    EXPECT_TRUE(source.request_stop());

    auto result = std::this_thread::sync_wait(std::execution::write_env(
        std::execution::read_env(std::get_stop_token),
        member_stop_query_env{source.get_token()}));

    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result).stop_requested());
}

TEST(EnvTest, DuplicateQueriesUseTheLeftmostEnvironment) {
    std::inplace_stop_source first;
    std::inplace_stop_source second;
    auto env = std::execution::env{
        std::execution::prop(
            std::get_stop_token_t{}, first.get_token()),
        std::execution::prop(
            std::get_stop_token_t{}, second.get_token())};

    auto token = std::get_stop_token(env);
    EXPECT_TRUE(token.stop_possible());
    EXPECT_FALSE(token.stop_requested());

    second.request_stop();
    EXPECT_FALSE(token.stop_requested());

    first.request_stop();
    EXPECT_TRUE(token.stop_requested());
}

TEST(QueryCpoTest, ReadsAwaitCompletionAdaptorThroughBackportQueryModel) {
    await_completion_adaptor_env env{42};

    EXPECT_EQ(std::execution::get_await_completion_adaptor(env), 42);
}

TEST(UnstoppableTest, OverridesReceiverStopTokenWithNeverStopToken) {
    std::inplace_stop_source source;
    source.request_stop();
    auto env = std::execution::env{
        std::execution::prop(
            std::get_stop_token_t{}, source.get_token())};

    auto sndr = std::execution::write_env(
        std::execution::unstoppable(
            std::execution::read_env(std::get_stop_token)),
        env);

    using cs_t = decltype(std::execution::get_completion_signatures<
        decltype((sndr)), std::execution::env<>>());
    static_assert(std::is_same_v<cs_t,
        std::execution::completion_signatures<
            std::execution::set_value_t(const std::never_stop_token&)>>);

    auto result = std::this_thread::sync_wait(std::move(sndr));

    ASSERT_TRUE(result.has_value());
    auto token = std::get<0>(*result);
    static_assert(std::unstoppable_token<decltype(token)>);
    EXPECT_FALSE(token.stop_possible());
    EXPECT_FALSE(token.stop_requested());
}

TEST(UnstoppableTest, OverridesStopTokenInsideWriteEnv) {
    std::inplace_stop_source source;
    auto env = std::execution::env{
        std::execution::prop(
            std::get_stop_token_t{}, source.get_token())};

    auto result = std::this_thread::sync_wait(
        std::execution::write_env(
            std::execution::unstoppable(
                std::execution::read_env(std::get_stop_token)),
            env));

    ASSERT_TRUE(result.has_value());
    EXPECT_FALSE(std::get<0>(*result).stop_possible());
}
