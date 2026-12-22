// Compile the positive unit and one rejected expression at a time. No start
// operation is evaluated, so only the connect Mandates can reject a pair.
#include <execution>
#include <concepts>
#include <coroutine>
#include <exception>
#include <utility>

namespace ex = std::execution;
using value = ex::completion_signatures<ex::set_value_t(int)>;
struct extra {};
using more = ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(extra)>;

struct operation {
    using operation_state_concept = ex::operation_state_tag;
    void start() const& noexcept {}
};

struct environment {};

template<class Env, bool Full = false>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    auto get_env() const noexcept -> Env {
        static environment e;
        return static_cast<Env>(e);
    }
    void set_value(int) && noexcept {}
    void set_error(extra) && noexcept requires Full {}
    void set_error(std::exception_ptr) && noexcept {}
    void set_stopped() && noexcept {}
};

template<class Result = operation>
struct source {
    using sender_concept = ex::sender_tag;
    template<class Self>
    static constexpr auto get_completion_signatures() { return more{}; }
    template<class R>
    auto connect(R) const noexcept -> Result {
        if constexpr (std::is_reference_v<Result>) {
            static operation op;
            return op;
        } else {
            return {};
        }
    }
};

struct dependent : source<> {
    template<class, class E> requires std::same_as<E, environment>
    static consteval auto get_completion_signatures() { return value{}; }
};

// The member body is only valid for receivers that handle the extra error.
// A result query must still work for a receiver without that completion.
struct delayed_body : source<> {
    template<class R>
    auto connect(R r) const noexcept -> operation {
        static_assert(requires { std::move(r).set_error(extra{}); });
        return {};
    }
};

struct delayed : source<> {
    template<class, class E>
    static consteval auto get_completion_signatures() {
        static_assert(!std::same_as<E, E>);
        return value{};
    }
};

template<class E>
struct exact : source<> {
    template<class, class Context>
    static consteval auto get_completion_signatures() {
        if constexpr (std::same_as<E, Context>) return more{};
        else return value{};
    }
};

struct volatile_destination {
    using receiver_concept = ex::receiver_tag;
    volatile_destination() = default;
    volatile_destination(volatile_destination&&) noexcept = default;
    volatile_destination(volatile volatile_destination&&) noexcept {}
    auto get_env() const volatile noexcept { return environment{}; }
    void set_value(int) && noexcept {}
};

struct awaitable {
    using sender_concept = ex::sender_tag;
    template<class>
    static consteval auto get_completion_signatures() {
        return ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(std::exception_ptr),
                                         ex::set_stopped_t(), ex::set_error_t(extra)>{};
    }
    bool await_ready() const noexcept { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    int await_resume() const noexcept { return 1; }
};

// Querying this replacement as a fresh sender would erase the extra error.
struct next_domain {
    template<class E>
    auto transform_sender(ex::set_value_t, awaitable, const E&) const noexcept { return ex::just(1); }
};
struct replacement : awaitable {
    struct attrs {
        auto query(ex::get_completion_domain_t<>, const auto&) const noexcept { return next_domain{}; }
    };
    auto get_env() const noexcept { return attrs{}; }
};
struct poisoned_domain {
    auto transform_sender(ex::set_value_t, awaitable, const auto&) const noexcept { return delayed{}; }
};
struct no_second_query : awaitable {
    struct attrs {
        auto query(ex::get_completion_domain_t<>, const auto&) const noexcept { return poisoned_domain{}; }
    };
    auto get_env() const noexcept { return attrs{}; }
};
struct original : source<> {};
struct second_original : source<> {};
struct start_domain {
    auto transform_sender(ex::start_t, second_original, const auto&) const noexcept { return no_second_query{}; }
    auto transform_sender(ex::start_t, original, const auto&) const noexcept { return replacement{}; }
};
struct starting {
    auto query(ex::get_domain_t) const noexcept { return start_domain{}; }
};
template<bool Full>
struct starts_here : receiver<environment, Full> {
    starting get_env() const noexcept { return {}; }
};

template<class S, class R, class Result>
concept queryable = requires {
    { ex::connect(std::declval<S>(), std::declval<R>()) } noexcept -> std::same_as<Result>;
    requires std::same_as<ex::connect_result_t<S, R>, Result>;
};

using dest = receiver<environment>;
static_assert(std::same_as<ex::env_of_t<volatile volatile_destination&&>, ex::env<>>);
static_assert(std::same_as<ex::env_of_t<volatile volatile_destination&>, environment>);
static_assert(queryable<exact<ex::env<>>, volatile volatile_destination, operation>);
using full = receiver<environment, true>;
static_assert(queryable<source<>, dest, operation>);
static_assert(queryable<delayed, dest, operation>);
static_assert(queryable<delayed_body, dest, operation>);
static_assert(queryable<source<operation&>, full, operation&>);
static_assert(queryable<source<int>, full, int>);
static_assert(queryable<dependent, receiver<environment&>, operation>);
static_assert(ex::dependent_sender<dependent>);
static_assert(!ex::sender_in<dependent> && ex::sender_in<dependent, environment>);
static_assert(std::same_as<ex::completion_signatures_of_t<original, starting>,
                           ex::completion_signatures_of_t<awaitable>>);
static_assert(std::same_as<ex::completion_signatures_of_t<replacement, starting>, value>);
static_assert(!noexcept(ex::connect(original{}, starts_here<false>{})));
static_assert(requires { typename ex::connect_result_t<original, starts_here<false>>; });

using full_start = starts_here<true>;
using transformed_op = ex::connect_result_t<second_original, full_start>;
static_assert(requires {
    { ex::connect(second_original{}, full_start{}) } -> std::same_as<transformed_op>;
});
static_assert(!noexcept(ex::connect(second_original{}, full_start{})));

int main() {
#if defined(FORGE_TEST_OLD_SIGNATURE_NAME)
    using query = ex::get_completion_signatures_t;
    (void)sizeof(query);
#elif defined(FORGE_TEST_OLD_SIGNATURE_CALL)
    (void)ex::get_completion_signatures(source<>{}, environment{});
#elif defined(FORGE_TEST_OLD_SIGNATURE_SINGLE)
    (void)ex::get_completion_signatures(source<>{});
#elif defined(FORGE_TEST_INVALID_OPERATION)
    (void)ex::connect(source<int>{}, full{});
#elif defined(FORGE_TEST_REFERENCE_OPERATION)
    (void)ex::connect(source<operation&>{}, full{});
#elif defined(FORGE_TEST_MISSING_VALUE_ENV)
    (void)ex::connect(dependent{}, receiver<environment&>{});
#elif defined(FORGE_TEST_MISSING_ERROR)
    (void)ex::connect(source<>{}, dest{});
#elif defined(FORGE_TEST_OBJECT_ENV)
    (void)ex::connect(exact<environment>{}, dest{});
#elif defined(FORGE_TEST_LVALUE_ENV)
    (void)ex::connect(exact<environment&>{}, receiver<environment&>{});
#elif defined(FORGE_TEST_CONST_ENV)
    (void)ex::connect(exact<const environment&>{}, receiver<const environment&>{});
#elif defined(FORGE_TEST_VOLATILE_DESTINATION)
    volatile volatile_destination r;
    (void)ex::connect(exact<ex::env<>>{}, std::move(r));
#elif defined(FORGE_TEST_ASSOCIATED_OBJECT_ENV)
    ex::simple_counting_scope scope;
    (void)ex::connect(ex::associate(exact<environment>{}, scope.get_token()), dest{});
#elif defined(FORGE_TEST_TRANSFORMED_RECEIVER)
    (void)ex::connect(original{}, starts_here<false>{});
#else
    static_assert(std::same_as<decltype(ex::get_completion_signatures<source<>>()), more>);
    static_assert(std::same_as<decltype(ex::get_completion_signatures<source<>, environment>()), more>);
    (void)ex::connect(source<>{}, full{});
    (void)ex::connect(delayed_body{}, full{});
    (void)ex::connect(dependent{}, dest{});
    (void)ex::connect(exact<environment>{}, full{});
    (void)ex::connect(exact<environment&>{}, receiver<environment&, true>{});
    (void)ex::connect(exact<const environment&>{}, receiver<const environment&, true>{});
    (void)ex::connect(exact<environment>{}, receiver<const environment&>{});
    (void)ex::connect(exact<environment>{}, receiver<environment&&>{});
    (void)ex::connect(original{}, starts_here<true>{});
    (void)ex::connect(second_original{}, full_start{});
    ex::simple_counting_scope scope;
    (void)ex::connect(ex::associate(exact<environment>{}, scope.get_token()), full{});
    (void)ex::connect(ex::associate(exact<environment>{}, scope.get_token()), receiver<environment&>{});
    (void)ex::connect(ex::associate(exact<environment>{}, scope.get_token()), receiver<environment&&>{});
    (void)std::this_thread::sync_wait(scope.join());
    volatile volatile_destination r;
    (void)ex::connect(exact<environment>{}, std::move(r));
#endif
}
