#include <execution>

#include <concepts>
#include <coroutine>
#include <exception>
#include <type_traits>
#include <utility>

#include <gtest/gtest.h>

namespace {
namespace ex = std::execution;

struct environment {};
struct unrelated {};
template<class T>
using values = ex::completion_signatures<ex::set_value_t(T)>;

template<class E = ex::env<>>
struct receiver {
    using receiver_concept = ex::receiver_tag;
    std::remove_cvref_t<E>* env;
    int* result;

    auto get_env() const noexcept -> E {
        if constexpr (std::same_as<E, ex::env<>>) return {};
        else return static_cast<E>(*env);
    }
    void set_value(int n) && noexcept { *result = n; }
    void set_error(std::exception_ptr) && noexcept { *result = -1; }
    void set_stopped() && noexcept { *result = -2; }
};

template<class S, class R>
concept can_connect = requires(S&& s, R&& r) {
    ex::connect(static_cast<S&&>(s), static_cast<R&&>(r));
};

template<int N>
struct operation {
    using operation_state_concept = ex::operation_state_tag;
    int* result;
    void start() & noexcept { if (result) *result = N; }
};

template<int N, bool Nothrow = true>
struct member_sender {
    using sender_concept = ex::sender_tag;
    template<class R>
    auto connect(R&& r) const noexcept(Nothrow) -> operation<N> { return {r.result}; }
};

template<int N, class Value, bool Nothrow = true>
struct replacement : member_sender<N, Nothrow> {
    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept -> values<Value> { return {}; }
};

template<class>
inline constexpr bool never = false;

struct poisoned_source : member_sender<0> {
    template<class Self, class...>
    static constexpr auto get_completion_signatures() {
        static_assert(never<Self>, "raw sender signature must not be instantiated");
        return values<void*>{};
    }
};

template<class Source, class Target, bool Nothrow = true>
struct start_domain {
    template<class S, class E>
        requires std::same_as<std::remove_cvref_t<S>, Source>
    auto transform_sender(ex::start_t, S&&, const E&) const noexcept(Nothrow) -> Target { return {}; }
};
template<class D>
struct start_environment {
    auto query(ex::get_domain_t) const noexcept -> D { return {}; }
};

using poison_env = start_environment<start_domain<poisoned_source, replacement<6, int>>>;
TEST(ConnectCC1, CustomTransformNeverQueriesTheOriginal) {
    static_assert(ex::sender_in<poisoned_source, poison_env>);
    static_assert(std::same_as<ex::completion_signatures_of_t<poisoned_source, poison_env>, values<int>>);
    static_assert(!noexcept(ex::get_completion_signatures<poisoned_source, poison_env>()));
    int result = 0;
    poison_env env;
    auto op = ex::connect(poisoned_source{}, receiver<poison_env>{&env, &result});
    ex::start(op);
    EXPECT_EQ(result, 6);
}

struct const_only_receiver {
    auto get_env() const noexcept -> environment { return {}; }
};

TEST(ConnectCC1, BindableReceiverEnvironmentCategories) {
    static_assert(std::same_as<ex::env_of_t<receiver<environment>>, environment>);
    static_assert(std::same_as<ex::env_of_t<receiver<environment&>>, environment&>);
    static_assert(std::same_as<ex::env_of_t<receiver<const environment&>>, const environment&>);
    static_assert(std::same_as<ex::env_of_t<receiver<environment&&>>, environment&&>);
    static_assert(std::same_as<ex::env_of_t<volatile const_only_receiver&>, ex::env<>>);
    static_assert(std::same_as<ex::env_of_t<volatile unrelated&>, ex::env<>>);
    static_assert(std::same_as<decltype(ex::get_env(std::declval<volatile const_only_receiver&>())), ex::env<>>);
    static_assert(std::same_as<decltype(ex::get_env(std::declval<volatile unrelated&>())), ex::env<>>);
}

template<class T = int>
struct ready_awaitable {
    using sender_concept = ex::sender_tag;
    bool await_ready() const noexcept { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    T await_resume() const noexcept { return 42; }
};

struct no_stopped {
    using receiver_concept = ex::receiver_tag;
    void set_value(int) && noexcept {}
    void set_error(std::exception_ptr) && noexcept {}
};

TEST(ConnectCC1, ActualCoroutineCompletionsAreStillRequired) {
    static_assert(std::same_as<ex::completion_signatures_of_t<ready_awaitable<>>,
        ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(std::exception_ptr),
                                  ex::set_stopped_t()>>);
    static_assert(can_connect<ready_awaitable<>, receiver<>>);
    static_assert(!can_connect<ready_awaitable<>, no_stopped>);
}

} // namespace
