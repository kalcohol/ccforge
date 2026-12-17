#include <gtest/gtest.h>

#include "operation_destroy.hpp"
#include "../compile/stopped_optional_probe.hpp"

#include <concepts>
#include <execution>
#include <exception>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace {

namespace ex = std::execution;

enum class completion { value, error, stopped };

using namespace stopped_optional_probe::runtime;

template<bool Multi = false, bool Dependent = false>
struct typed_sender {
    using sender_concept = ex::sender_tag;
    completion outcome = completion::stopped;
    using signatures = std::conditional_t<Multi,
        ex::completion_signatures<ex::set_value_t(int, int), ex::set_error_t(int), ex::set_stopped_t()>,
        ex::completion_signatures<ex::set_value_t(int), ex::set_error_t(int), ex::set_stopped_t()>>;

    template<class Self>
        requires (!Dependent)
    static constexpr auto get_completion_signatures() noexcept -> signatures { return {}; }

    template<class Self, class Env>
        requires Dependent && requires(const Env& env) { env.query(optional_query{}); }
    static constexpr auto get_completion_signatures() noexcept -> signatures { return {}; }

    auto get_env() const noexcept -> ex::env<> { return {}; }

    template<ex::receiver R>
    struct operation : ex::__forge_detail::__immovable {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        completion outcome;

        operation(R r, completion c) : receiver(std::move(r)), outcome(c) {}

        void start() & noexcept {
            if constexpr (Dependent) {
                const auto env = ex::get_env(receiver);
                static_assert(requires { env.query(optional_query{}); });
                static_assert(!requires { env.query(local_optional_query{}); });
            }
            if (outcome == completion::stopped) {
                ex::set_stopped(std::move(receiver));
            } else if (outcome == completion::error) {
                ex::set_error(std::move(receiver), 7);
            } else if constexpr (Multi) {
                ex::set_value(std::move(receiver), 42, 43);
            } else {
                ex::set_value(std::move(receiver), 42);
            }
        }
    };

    template<ex::receiver R>
    auto connect(R r) const -> operation<R> {
        return operation<R>{std::move(r), outcome};
    }
};

struct guarded_optional_receiver : optional_receiver {
    auto operator&() & = delete;
    auto operator&() const& = delete;
};

struct self_destroying_optional_receiver {
    using receiver_concept = ex::receiver_tag;
    forge_test::destroy_context_base* context;
    observed_result* result;

    auto operator&() & = delete;
    auto operator&() const& = delete;

    void set_value(std::optional<int>&& value) && noexcept {
        auto* destroy_context = context;
        ++result->values;
        result->engaged = value.has_value();
        if (value) {
            result->value = *value;
        }
        destroy_context->destroy();
    }

    void set_error(int value) && noexcept {
        auto* destroy_context = context;
        ++result->errors;
        result->value = value;
        destroy_context->destroy();
    }

    auto get_env() const noexcept -> optional_env { return {}; }
};

using scalar_optional = decltype(ex::stopped_as_optional(typed_sender<>{}));
static_assert(std::is_same_v<ex::completion_signatures_of_t<scalar_optional>,
    ex::completion_signatures<ex::set_value_t(std::optional<int>), ex::set_error_t(int)>>);
static_assert(!ex::sends_stopped<scalar_optional>);
static_assert(ex::__forge_receiver_of<optional_receiver, ex::completion_signatures_of_t<scalar_optional>>);

struct copy_failure {};

struct throwing_copy {
    int value;
    bool throws;

    throwing_copy(int v, bool t) noexcept : value(v), throws(t) {}
    throwing_copy(const throwing_copy& other) : value(other.value), throws(other.throws) {
        if (throws) {
            throw copy_failure{};
        }
    }
};

struct reference_sender {
    using sender_concept = ex::sender_tag;
    const throwing_copy* value;

    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t(const throwing_copy&)> { return {}; }

    auto get_env() const noexcept -> ex::env<> { return {}; }

    template<ex::receiver R>
    struct operation : ex::__forge_detail::__immovable {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        const throwing_copy* value;

        operation(R r, const throwing_copy* v) : receiver(std::move(r)), value(v) {}
        void start() & noexcept { ex::set_value(std::move(receiver), *value); }
    };

    template<ex::receiver R>
    auto connect(R r) const -> operation<R> { return operation<R>{std::move(r), value}; }
};

} // namespace

TEST(ExecutionStoppedOptional, TypedStoppedCompletesWithEmptyOptionalInCallAndPipe) {
    auto direct = std::this_thread::sync_wait(ex::stopped_as_optional(typed_sender<>{}));
    auto piped = std::this_thread::sync_wait(typed_sender<>{} | ex::stopped_as_optional);
    ASSERT_TRUE(direct.has_value());
    ASSERT_TRUE(piped.has_value());
    EXPECT_FALSE(std::get<0>(*direct).has_value());
    EXPECT_FALSE(std::get<0>(*piped).has_value());
}

TEST(ExecutionStoppedOptional, ValueCompletesWithAnRvalueOptional) {
    observed_result result;
    auto sender = ex::stopped_as_optional(typed_sender<>{completion::value});
    auto operation = ex::connect(std::move(sender), optional_receiver{&result});
    ex::start(operation);
    EXPECT_EQ(result.values, 1);
    EXPECT_EQ(result.errors, 0);
    EXPECT_TRUE(result.engaged);
    EXPECT_EQ(result.value, 42);
}

TEST(ExecutionStoppedOptional, UsesTheRealAddressOfTheOuterReceiver) {
    static_assert(ex::receiver<guarded_optional_receiver>);
    for (auto outcome : {completion::value, completion::error, completion::stopped}) {
        for (bool copy_sender : {false, true}) {
            observed_result result;
            auto source = ex::stopped_as_optional(typed_sender<>{outcome});
            const auto run = [&](auto&& sender) {
                auto operation = ex::connect(static_cast<decltype(sender)&&>(sender),
                    guarded_optional_receiver{{&result}});
                ex::start(operation);
            };
            if (copy_sender) {
                run(std::as_const(source));
            } else {
                run(std::move(source));
            }
            EXPECT_EQ(result.values, outcome == completion::error ? 0 : 1);
            EXPECT_EQ(result.errors, outcome == completion::error ? 1 : 0);
            EXPECT_EQ(result.engaged, outcome == completion::value);
            EXPECT_EQ(result.value, outcome == completion::value ? 42 :
                outcome == completion::error ? 7 : 0);
        }
    }
}

TEST(ExecutionStoppedOptional, GuardedReceiverMayDestroyItsOperationAtCompletion) {
    static_assert(ex::receiver<self_destroying_optional_receiver>);
    using source_t = decltype(ex::stopped_as_optional(typed_sender<>{}));
    using operation_t = ex::connect_result_t<source_t, self_destroying_optional_receiver>;
    for (auto outcome : {completion::value, completion::error, completion::stopped}) {
        observed_result result;
        bool destroyed = false;
        forge_test::operation_destroy_context<operation_t> context(&destroyed);
        auto& operation = context.emplace_from([&] {
            return ex::connect(ex::stopped_as_optional(typed_sender<>{outcome}),
                self_destroying_optional_receiver{&context, &result});
        });
        ex::start(operation);
        EXPECT_TRUE(destroyed);
        EXPECT_FALSE(context.has_value);
        EXPECT_EQ(result.values, outcome == completion::error ? 0 : 1);
        EXPECT_EQ(result.errors, outcome == completion::error ? 1 : 0);
        EXPECT_EQ(result.engaged, outcome == completion::value);
    }
}

TEST(ExecutionStoppedOptional, SingleMultiParameterSignatureUsesOptionalTuple) {
    using adapted = decltype(ex::stopped_as_optional(typed_sender<true>{}));
    static_assert(std::is_same_v<ex::completion_signatures_of_t<adapted>,
        ex::completion_signatures<ex::set_value_t(std::optional<std::tuple<int, int>>),
            ex::set_error_t(int)>>);
    auto value = std::this_thread::sync_wait(ex::stopped_as_optional(typed_sender<true>{completion::value}));
    auto stopped = std::this_thread::sync_wait(ex::stopped_as_optional(typed_sender<true>{}));
    ASSERT_TRUE(value.has_value());
    ASSERT_TRUE(std::get<0>(*value).has_value());
    EXPECT_EQ(*std::get<0>(*value), (std::tuple{42, 43}));
    ASSERT_TRUE(stopped.has_value());
    EXPECT_FALSE(std::get<0>(*stopped).has_value());
}

TEST(ExecutionStoppedOptional, OneEmptyTuplePayloadIsNotAVoidSignature) {
    auto result = std::this_thread::sync_wait(ex::stopped_as_optional(ex::just(std::tuple<>{})));
    ASSERT_TRUE(result.has_value());
    EXPECT_TRUE(std::get<0>(*result).has_value());
}

TEST(ExecutionStoppedOptional, PreservesMoveOnlyAndReferenceWrapperPayloads) {
    auto moved = std::this_thread::sync_wait(ex::stopped_as_optional(ex::just(std::make_unique<int>(42))));
    ASSERT_TRUE(moved.has_value());
    ASSERT_TRUE(std::get<0>(*moved).has_value());
    ASSERT_TRUE(*std::get<0>(*moved));
    EXPECT_EQ(**std::get<0>(*moved), 42);

    int value = 41;
    auto sender = ex::stopped_as_optional(ex::just(std::ref(value)));
    value = 42;
    auto borrowed = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(borrowed.has_value());
    ASSERT_TRUE(std::get<0>(*borrowed).has_value());
    EXPECT_EQ(std::get<0>(*borrowed)->get(), 42);
    EXPECT_EQ(std::addressof(std::get<0>(*borrowed)->get()), std::addressof(value));
}

TEST(ExecutionStoppedOptional, ForwardsTheOriginalErrorWithoutWrappingIt) {
    observed_result result;
    auto operation = ex::connect(
        ex::stopped_as_optional(typed_sender<>{completion::error}), optional_receiver{&result});
    ex::start(operation);
    EXPECT_EQ(result.values, 0);
    EXPECT_EQ(result.errors, 1);
    EXPECT_EQ(result.value, 7);
}

TEST(ExecutionStoppedOptional, DependentEnvironmentIsCheckedAtConnect) {
    using source = typed_sender<false, true>;
    static_assert(!ex::sender_in<source>);
    for (auto outcome : {completion::value, completion::error, completion::stopped}) {
        for (bool copy_sender : {false, true}) {
            observed_result result;
            const auto sender = ex::stopped_as_optional(source{outcome});
            static_assert(!ex::sender_in<decltype(sender)>);
            static_assert(ex::sender_in<decltype(sender), optional_env>);
            if (copy_sender) {
                auto operation = ex::connect(sender, optional_receiver{&result});
                ex::start(operation);
            } else {
                auto operation = ex::connect(ex::stopped_as_optional(source{outcome}),
                    optional_receiver{&result});
                ex::start(operation);
            }
            EXPECT_EQ(result.values, outcome == completion::error ? 0 : 1);
            EXPECT_EQ(result.errors, outcome == completion::error ? 1 : 0);
            EXPECT_EQ(result.engaged, outcome == completion::value);
            EXPECT_EQ(result.value, outcome == completion::value ? 42 :
                outcome == completion::error ? 7 : 0);
        }
    }
}

TEST(ExecutionStoppedOptional, OptionalConstructionExceptionsBecomeExceptionPtrErrors) {
    const throwing_copy value(42, true);
    auto sender = ex::stopped_as_optional(reference_sender{&value});
    static_assert(std::is_same_v<ex::completion_signatures_of_t<decltype(sender)>,
        ex::completion_signatures<ex::set_value_t(std::optional<throwing_copy>),
            ex::set_error_t(std::exception_ptr)>>);
    EXPECT_THROW((void)std::this_thread::sync_wait(std::move(sender)), copy_failure);
}

TEST(ExecutionStoppedOptional, ReadSchedulerUsesTheActualSyncWaitEnvironment) {
    auto verify = [](auto sender) {
        auto result = std::this_thread::sync_wait(std::move(sender) | ex::then(
            [](std::optional<ex::run_loop::scheduler> scheduler) noexcept {
                return scheduler.has_value();
            }));
        ASSERT_TRUE(result.has_value());
        EXPECT_TRUE(std::get<0>(*result));
    };

    verify(ex::stopped_as_optional(ex::read_env(ex::get_scheduler)));
    verify(ex::read_env(ex::get_scheduler) | ex::stopped_as_optional);
}

TEST(ExecutionStoppedOptional, EmptyEnvironmentVoidDoesNotRejectActualIntValue) {
    static_assert(std::is_void_v<std::invoke_result_t<empty_void_query&, ex::env<>>>);
    static_assert(std::is_same_v<std::invoke_result_t<empty_void_query&, optional_env>, int>);

    auto verify = [](auto sender) {
        static_assert(std::is_same_v<ex::completion_signatures_of_t<decltype(sender), optional_env>,
            ex::completion_signatures<ex::set_value_t(std::optional<int>)>>);
        for (bool copy_sender : {false, true}) {
            observed_result result;
            if (copy_sender) {
                const auto& source = sender;
                auto operation = ex::connect(source, optional_receiver{&result});
                ex::start(operation);
            } else {
                auto source = sender;
                auto operation = ex::connect(std::move(source), optional_receiver{&result});
                ex::start(operation);
            }
            EXPECT_EQ(result.values, 1);
            EXPECT_EQ(result.errors, 0);
            EXPECT_TRUE(result.engaged);
            EXPECT_EQ(result.value, 42);
        }
    };

    verify(ex::stopped_as_optional(ex::read_env(empty_void_query{})));
    verify(ex::read_env(empty_void_query{}) | ex::stopped_as_optional);
}

namespace {

enum class copied_from { none, mutable_source, const_source };

template<bool AllowConst>
struct copy_probe {
    copied_from* source;
    explicit copy_probe(copied_from& origin) : source(&origin) {}
    copy_probe(copy_probe&&) = default;
    copy_probe(copy_probe& other) : source(other.source) { *source = copied_from::mutable_source; }
    copy_probe(const copy_probe& other)
        : source(other.source) { *source = copied_from::const_source; }
};

template<>
struct copy_probe<false> : copy_probe<true> {
    using copy_probe<true>::copy_probe;
    copy_probe(copy_probe&) = default;
    copy_probe(copy_probe&&) = default;
};

// Both stopped adaptors connect a fresh copy as an rvalue.
template<bool AllowConst, bool Stopped>
struct copy_sender : copy_probe<AllowConst> {
    using sender_concept = ex::sender_tag;
    using copy_probe<AllowConst>::copy_probe;
    copy_sender(copy_sender&) = default;
    copy_sender(const copy_sender&) = default;
    copy_sender(copy_sender&&) = default;

    template<class Self, class... Env>
    static consteval auto get_completion_signatures() {
        if constexpr (Stopped) return ex::completion_signatures<ex::set_stopped_t()>{};
        else return ex::completion_signatures<ex::set_value_t(int)>{};
    }

    template<class R>
    auto connect(R r) && {
        if constexpr (Stopped) return ex::connect(ex::just_stopped(), std::move(r));
        else return ex::connect(ex::just(42), std::move(r));
    }
};

// Omit the const copy declaration entirely. An explicitly deleted one
// would still affect the implicit copy signature of the outer product.
template<bool Stopped>
struct copy_sender<false, Stopped> : copy_sender<true, Stopped> {
    using copy_sender<true, Stopped>::copy_sender;
    copy_sender(copy_sender&) = default;
    copy_sender(copy_sender&&) = default;
};

struct probe_error_receiver {
    using receiver_concept = ex::receiver_tag;
    copied_from** result;
    template<class Error>
    void set_error(Error&& e) && noexcept { *result = e.source; }
};

template<class S, class R>
concept connects_to = requires(S&& s, R r) { ex::connect(std::forward<S>(s), std::move(r)); };

template<bool ChildConst, bool ErrorConst>
void check_error_copies() {
    copied_from child{}, error{};
    auto sender = ex::stopped_as_error(copy_sender<ChildConst, true>{child}, copy_probe<ErrorConst>{error});
    using outer = decltype(sender);
    static_assert(connects_to<outer&, probe_error_receiver>);
    static_assert(connects_to<const outer&, probe_error_receiver> == (ChildConst && ErrorConst));
    auto check = [&](auto&& source, copied_from expected) {
        child = error = copied_from::none;
        copied_from* delivered = nullptr;
        auto op = ex::connect(std::forward<decltype(source)>(source), probe_error_receiver{&delivered});
        ex::start(op);
        EXPECT_EQ(&error, delivered);
        EXPECT_EQ(expected, child);
        EXPECT_EQ(expected, error);
    };
    check(sender, copied_from::mutable_source);
    if constexpr (ChildConst && ErrorConst) check(std::as_const(sender), copied_from::const_source);
    check(std::move(sender), copied_from::none);
}

TEST(ExecutionStoppedAsError, CopiesBothOperandsFromTheOuterCategory) {
    check_error_copies<true, true>();
    check_error_copies<true, false>();
    check_error_copies<false, true>();
    check_error_copies<false, false>();
}

template<bool AllowConst>
void check_optional_copies() {
    copied_from origin{};
    auto sender = ex::stopped_as_optional(copy_sender<AllowConst, false>{origin});
    using outer = decltype(sender);
    static_assert(connects_to<outer&, optional_receiver>);
    static_assert(connects_to<const outer&, optional_receiver> == AllowConst);
    auto check = [&](auto&& source, copied_from expected) {
        origin = copied_from::none;
        auto result = std::this_thread::sync_wait(std::forward<decltype(source)>(source));
        ASSERT_TRUE(result);
        EXPECT_EQ(std::get<0>(*result), 42);
        EXPECT_EQ(origin, expected);
    };
    check(sender, copied_from::mutable_source);
    if constexpr (AllowConst) check(std::as_const(sender), copied_from::const_source);
    check(std::move(sender), copied_from::none);
}

TEST(ExecutionStoppedOptional, CopiesFromTheOuterCategory) {
    check_optional_copies<true>();
    check_optional_copies<false>();
}

template<class T>
struct const_only : T {
    using T::T;
    const_only(const_only&) = delete;
    const_only(const const_only&) = default;
    const_only(const_only&&) = default;
};

template<class T>
struct explicit_copy : T {
    using T::T;
    explicit explicit_copy(const explicit_copy&) = default;
    explicit_copy(explicit_copy&&) = default;
};

template<class T>
struct deleted_const : T {
    using T::T;
    deleted_const(deleted_const&) = default;
    deleted_const(const deleted_const&) = delete;
    deleted_const(deleted_const&&) = default;
};

TEST(ExecutionStoppedOptional, ConstOnlyOperandsCannotRescueAMutableConnection) {
    copied_from child{}, error{};
    using value_sender = copy_sender<true, false>;
    using stop_sender = copy_sender<true, true>;
    using err = copy_probe<true>;
    auto a = ex::stopped_as_optional(const_only<value_sender>{child});
    using optional = decltype(a);
    static_assert(ex::sender<optional&> && !connects_to<optional&, optional_receiver>);
    static_assert(connects_to<const optional&, optional_receiver>);
    auto value = std::this_thread::sync_wait(std::as_const(a));
    ASSERT_TRUE(value);
    EXPECT_EQ(std::get<0>(*value), 42);
    EXPECT_EQ(child, copied_from::const_source);

    auto check = [&]<class T>(T sender) {
        static_assert(ex::sender<T&> && !connects_to<T&, probe_error_receiver>);
        static_assert(connects_to<const T&, probe_error_receiver>);
        child = error = copied_from::none;
        copied_from* delivered = nullptr;
        auto op = ex::connect(std::as_const(sender), probe_error_receiver{&delivered});
        ex::start(op);
        EXPECT_EQ(delivered, &error);
        EXPECT_EQ(child, copied_from::const_source);
        EXPECT_EQ(error, copied_from::const_source);
    };
    check(ex::stopped_as_error(const_only<stop_sender>{child}, err{error}));
    check(ex::stopped_as_error(stop_sender{child}, const_only<err>{error}));
    check(ex::stopped_as_error(const_only<stop_sender>{child}, const_only<err>{error}));

    auto b = ex::stopped_as_optional(explicit_copy<value_sender>{child});
    static_assert(!connects_to<decltype(b)&, optional_receiver>);
    static_assert(!connects_to<const decltype(b)&, optional_receiver>);
    static_assert(connects_to<decltype(b), optional_receiver>);
    auto c = ex::stopped_as_error(stop_sender{child}, explicit_copy<err>{error});
    static_assert(!connects_to<decltype(c)&, probe_error_receiver>);
    static_assert(!connects_to<const decltype(c)&, probe_error_receiver>);
    static_assert(connects_to<decltype(c), probe_error_receiver>);

    auto d = ex::stopped_as_optional(deleted_const<value_sender>{child});
    auto e = ex::stopped_as_error(stop_sender{child}, deleted_const<err>{error});
    static_assert(!ex::sender<decltype(d)&> && ex::sender<decltype(d)>);
    static_assert(!ex::sender<decltype(e)&> && ex::sender<decltype(e)>);
}

struct mixed_copy : copy_sender<true, false> {
    using copy_sender<true, false>::copy_sender;
    explicit mixed_copy(mixed_copy&) = default;
    mixed_copy(const mixed_copy&) = default;
    mixed_copy(mixed_copy&&) = default;
};

TEST(ExecutionStoppedOptional, ImplicitCopySkipsAnExplicitOverload) {
    copied_from source{};
    auto sender = ex::stopped_as_optional(mixed_copy{source});
    auto result = std::this_thread::sync_wait(sender);
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 42);
    EXPECT_EQ(source, copied_from::const_source);
}

template<class Mutable, class Const, class Actual = int>
struct category_sender {
    using sender_concept = ex::sender_tag;

    template<class Self, class... Env>
        requires (!std::is_const_v<std::remove_reference_t<Self>> || !std::is_void_v<Const>)
    static consteval auto get_completion_signatures() {
        if constexpr (std::is_const_v<std::remove_reference_t<Self>>) {
            return ex::completion_signatures<ex::set_value_t(Const)>{};
        } else if constexpr (std::is_lvalue_reference_v<Self>) {
            if constexpr (std::is_void_v<Mutable>) return ex::completion_signatures<ex::set_value_t()>{};
            else return ex::completion_signatures<ex::set_value_t(Mutable)>{};
        } else if constexpr (std::is_void_v<Actual>) {
            return ex::completion_signatures<ex::set_stopped_t()>{};
        } else {
            return ex::completion_signatures<ex::set_value_t(Actual)>{};
        }
    }

    auto get_env() const noexcept {
        if constexpr (std::is_void_v<Actual>) return ex::get_env(ex::just_stopped());
        else return ex::get_env(ex::just());
    }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        R receiver;
        void start() & noexcept {
            if constexpr (std::is_void_v<Actual>) ex::set_stopped(std::move(receiver));
            else ex::set_value(std::move(receiver), Actual{42});
        }
    };

    template<class R>
    auto connect(R r) && { return operation<R>{std::move(r)}; }
};

template<class T>
using optional_value = ex::completion_signatures<ex::set_value_t(std::optional<T>)>;

template<class T>
struct exact_receiver {
    using receiver_concept = ex::receiver_tag;
    int* result;
    template<class U>
    void set_value(std::optional<U>&& v) && noexcept {
        static_assert(std::same_as<T, U>);
        *result = v.value_or(-1);
    }
};

struct two_values : category_sender<long, short> {
    template<class Self, class... Env>
        requires (sizeof...(Env) != 0 || std::is_lvalue_reference_v<Self>)
    static consteval auto get_completion_signatures() {
        if constexpr (std::is_lvalue_reference_v<Self>) {
            return category_sender<long, short>::get_completion_signatures<Self, Env...>();
        } else {
            return ex::completion_signatures<ex::set_value_t(int), ex::set_value_t(double)>{};
        }
    }
};

TEST(ExecutionStoppedOptional, OnlyTheQualifiedChildMustSelectOneType) {
    auto sender = ex::stopped_as_optional(two_values{});
    using outer = decltype(sender);
    // The rvalue child is environment-dependent. Once the environment
    // is known, only the lvalues select a single result type.
    static_assert(!ex::sender_in<outer>);
    static_assert(!ex::sender_in<outer, ex::env<>> && !connects_to<outer, optional_receiver>);
    static_assert(std::same_as<ex::completion_signatures_of_t<outer&, ex::env<>>, optional_value<long>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<const outer&, ex::env<>>, optional_value<short>>);
    auto a = std::this_thread::sync_wait(sender);
    auto b = std::this_thread::sync_wait(std::as_const(sender));
    ASSERT_TRUE(a && b);
    EXPECT_EQ(std::get<0>(*a), 42);
    EXPECT_EQ(std::get<0>(*b), 42);
}

TEST(ExecutionStoppedOptional, SelectsTheQualifiedTypeBeforeConnectingTheRvalueCopy) {
    auto sender = ex::stopped_as_optional(category_sender<long, short>{});
    using outer = decltype(sender);
    static_assert(std::same_as<ex::completion_signatures_of_t<outer&>, optional_value<long>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<const outer&>, optional_value<short>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<outer>, optional_value<int>>);

    auto check = []<class T>(auto&& source) {
        int result = 0;
        auto op = ex::connect(std::forward<decltype(source)>(source), exact_receiver<T>{&result});
        ex::start(op);
        EXPECT_EQ(result, 42);
    };
    check.operator()<long>(sender);
    check.operator()<short>(std::as_const(sender));
    check.operator()<int>(std::move(sender));
}

TEST(ExecutionStoppedOptional, DoesNotRetryAnUnavailableCategoryThroughConst) {
    auto unavailable = ex::stopped_as_optional(category_sender<void, long>{});
    static_assert(!ex::sender_in<decltype(unavailable)&, ex::env<>>);
    static_assert(!connects_to<decltype(unavailable)&, optional_receiver>);
    auto value = std::this_thread::sync_wait(std::as_const(unavailable));
    ASSERT_TRUE(value);
    EXPECT_EQ(std::get<0>(*value), 42);

    // The rvalue copy can only stop. The lvalue still supplies a valid V.
    auto stops = ex::stopped_as_optional(category_sender<int, long, void>{});
    static_assert(!ex::sender_in<decltype(stops), ex::env<>>);
    static_assert(!connects_to<decltype(stops), optional_receiver>);
    static_assert(connects_to<decltype(stops)&, optional_receiver>);
    static_assert(connects_to<const decltype(stops)&, optional_receiver>);
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(stops)&>, optional_value<int>>);
    auto empty = std::this_thread::sync_wait(stops);
    ASSERT_TRUE(empty);
    EXPECT_FALSE(std::get<0>(*empty));
    auto other = std::this_thread::sync_wait(std::as_const(stops));
    ASSERT_TRUE(other);
    EXPECT_FALSE(std::get<0>(*other));
}

TEST(ExecutionStoppedOptional, RequiresAUsableValueTypeOnlyForTheChosenCategory) {
    auto check = [](auto sender) {
        using outer = decltype(sender);
        static_assert(!ex::sender_in<const outer&, ex::env<>>);
        static_assert(!connects_to<const outer&, optional_receiver>);
        auto result = std::this_thread::sync_wait(sender);
        ASSERT_TRUE(result);
        EXPECT_EQ(std::get<0>(*result), 42);
    };
    check(ex::stopped_as_optional(category_sender<int, void>{}));
    check(ex::stopped_as_optional(category_sender<int, std::string>{}));
}

TEST(ExecutionStoppedOptional, DisengagedResultStillNeedsAnOptionalElementType) {
    auto check = []<class T> {
        auto sender = ex::stopped_as_optional(category_sender<T, int, void>{});
        using outer = decltype(sender);
        static_assert(!ex::sender_in<outer&, ex::env<>>);
        static_assert(!connects_to<outer&, optional_receiver>);
        static_assert(connects_to<const outer&, optional_receiver>);
        auto empty = std::this_thread::sync_wait(std::as_const(sender));
        ASSERT_TRUE(empty);
        EXPECT_FALSE(std::get<0>(*empty));
    };
    check.operator()<std::nullopt_t>();
    check.operator()<std::in_place_t>();
}

struct contextual_sender : category_sender<int, int> {
    template<class Self, class... Env>
    static consteval auto get_completion_signatures() {
        if constexpr (sizeof...(Env) != 0 && std::is_const_v<std::remove_reference_t<Self>>) {
            throw std::exception{};
        }
        return ex::completion_signatures<ex::set_value_t(int)>{};
    }
};

using contextual_optional = decltype(ex::stopped_as_optional(contextual_sender{}));
static_assert(ex::sender_in<const contextual_optional&>);
static_assert(ex::sender_in<contextual_optional&, ex::env<>>);
static_assert(!ex::sender_in<const contextual_optional&, ex::env<>>);
static_assert(!connects_to<const contextual_optional&, optional_receiver>);

TEST(ExecutionStoppedOptional, MutableHopRemainsWaitable) {
    ex::task_scheduler scheduler{ex::inline_scheduler{}};
    auto hop = ex::starts_on(scheduler, ex::just(1));
    auto sender = ex::stopped_as_optional(hop);
    using outer = decltype(sender);
    using any_receiver = stopped_optional_probe::receiver<ex::env<>>;
    static_assert(connects_to<outer&, any_receiver>);
    static_assert(connects_to<const outer&, any_receiver> == ex::sender_in<const decltype(hop)&, ex::env<>>);
    auto result = std::this_thread::sync_wait(sender);
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 1);
}

struct list_value {
    int n;
    explicit list_value(std::initializer_list<int>& values) : n(*values.begin()) {}
};

TEST(ExecutionStoppedOptional, ChecksTheActualInPlaceConstruction) {
    using list = std::initializer_list<int>;
    static_assert(!std::is_constructible_v<list_value, list>);
    static_assert(std::is_constructible_v<std::optional<list_value>, std::in_place_t, list>);
    auto sender = ex::stopped_as_optional(category_sender<list_value, void, list>{});
    using cs = ex::completion_signatures<ex::set_value_t(std::optional<list_value>),
                                        ex::set_error_t(std::exception_ptr)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<decltype(sender)&>, cs>);
    auto result = std::this_thread::sync_wait(sender);
    ASSERT_TRUE(result);
    ASSERT_TRUE(std::get<0>(*result));
    EXPECT_EQ(std::get<0>(*result)->n, 42);
}

TEST(ExecutionStoppedOptional, TheEliminatedChannelDoesNotInstantiateTheValueCallback) {
    auto child = ex::then(ex::just(), []<class... Args>(Args...) {
        static_assert(sizeof...(Args) != 0);
        return 1;
    });
    auto sender = ex::stopped_as_optional(std::move(child));
    using attrs = ex::env_of_t<decltype(sender)>;
    using stop = ex::set_stopped_t;
    static_assert(!std::invocable<ex::get_completion_scheduler_t<stop>, attrs, ex::env<>>);
    static_assert(!std::invocable<ex::get_completion_domain_t<stop>, attrs, ex::env<>>);
}

struct conversion_failure {};

struct checked_value {
    explicit checked_value(int) { throw conversion_failure{}; }
};

TEST(ExecutionStoppedOptional, LvalueConversionDoesNotAddAnErrorToTheOwnedSender) {
    auto sender = ex::stopped_as_optional(category_sender<checked_value, int>{});
    using outer = decltype(sender);
    using error = ex::set_error_t;
    using errors = ex::completion_signatures<ex::set_value_t(std::optional<checked_value>),
                                             error(std::exception_ptr)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<outer&>, errors>);
    static_assert(std::same_as<ex::completion_signatures_of_t<outer>, optional_value<int>>);
    using attrs = ex::env_of_t<outer>;
    static_assert(!std::invocable<ex::get_completion_domain_t<error>, attrs, ex::env<>>);
    static_assert(!std::invocable<ex::get_completion_scheduler_t<error>, attrs, ex::env<>>);
    EXPECT_THROW((void)std::this_thread::sync_wait(sender), conversion_failure);
    auto result = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 42);
}

struct payload {
    int n;
    explicit payload(int value) noexcept : n(value) {}
    payload(payload&&) { throw conversion_failure{}; }
    operator int() const noexcept { return n; }
};

struct deleted_const_copy : category_sender<int, void, payload> {
    deleted_const_copy() = default;
    deleted_const_copy(deleted_const_copy&) = default;
    deleted_const_copy(const deleted_const_copy&) = delete;
    deleted_const_copy(deleted_const_copy&&) = default;
};

TEST(ExecutionStoppedOptional, UnavailableOuterCopiesDoNotParticipateInAgreement) {
    auto sender = ex::stopped_as_optional(deleted_const_copy{});
    using outer = decltype(sender);
    static_assert(ex::sender<deleted_const_copy&>);
    static_assert(!ex::sender<outer&> && !ex::sender<const outer&>);
    using error = ex::set_error_t;
    using errors = ex::completion_signatures<ex::set_value_t(std::optional<payload>),
                                             error(std::exception_ptr)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<outer>, errors>);
    ex::run_loop loop;
    auto env = ex::prop{ex::get_scheduler, loop.get_scheduler()};
    static_assert(std::invocable<ex::get_completion_domain_t<error>, ex::env_of_t<outer>, decltype(env)>);
    EXPECT_EQ(ex::get_completion_scheduler<error>(ex::get_env(sender), env), loop.get_scheduler());
    EXPECT_THROW((void)std::this_thread::sync_wait(std::move(sender)), conversion_failure);
}

TEST(ExecutionStoppedOptional, ConversionErrorsRequireAgreementAcrossViableCategories) {
    auto sender = ex::stopped_as_optional(category_sender<int, void, payload>{});
    using outer = decltype(sender);
    using error = ex::set_error_t;
    using value = ex::set_value_t;
    using attrs = ex::env_of_t<outer>;
    using errors = ex::completion_signatures<value(std::optional<payload>), error(std::exception_ptr)>;
    static_assert(std::same_as<ex::completion_signatures_of_t<outer&>, optional_value<int>>);
    static_assert(std::same_as<ex::completion_signatures_of_t<outer>, errors>);
    ex::run_loop loop;
    auto env = ex::prop{ex::get_scheduler, loop.get_scheduler()};
    static_assert(!std::invocable<ex::get_completion_domain_t<error>, attrs, decltype(env)>);
    static_assert(!std::invocable<ex::get_completion_scheduler_t<error>, attrs, decltype(env)>);
    EXPECT_EQ(ex::get_completion_scheduler<value>(ex::get_env(sender), env), loop.get_scheduler());
    auto result = std::this_thread::sync_wait(sender);
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 42);
    EXPECT_THROW((void)std::this_thread::sync_wait(std::move(sender)), conversion_failure);
}

} // namespace
