#include <execution>
#include <gtest/gtest.h>

#include <concepts>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace {

namespace ex = std::execution;
namespace consumer = std::this_thread;

template<class Attrs, class... Values>
struct inline_sender {
    using sender_concept = ex::sender_tag;
    int* starts = nullptr;

    template<class, class...>
    static consteval auto get_completion_signatures() noexcept {
        return ex::completion_signatures<ex::set_value_t(Values...)>{};
    }

    Attrs get_env() const noexcept requires (!std::is_void_v<Attrs>) { return {}; }

    template<class R>
    struct operation {
        using operation_state_concept = ex::operation_state_tag;
        int* starts;
        R receiver;

        void start() & noexcept {
            if (starts) ++*starts;
            ex::set_value(std::move(receiver), Values{42}...);
        }
    };

    template<class R>
    auto connect(R receiver) const { return operation<R>{starts, std::move(receiver)}; }
};

// The schedule sender has the scheduler itself as attributes, so querying
// either object in the same environment gives the same answer [exec.sched]/6.
struct inline_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    bool operator==(const inline_scheduler&) const noexcept = default;
    auto schedule() const noexcept { return inline_sender<inline_scheduler>{}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

struct scheduler_only {
    auto query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept {
        return inline_scheduler{};
    }
};

// Record both the wait dispatch and the subsequent connection. The sender
// used for the inner ordinary wait is the result of into_variant.
std::string calls;

template<class Attrs, char Id>
struct counting_domain {
    template<class S>
    static void record(char tag) {
        using original = inline_sender<Attrs, int>;
        using adapted = decltype(ex::into_variant(original{}));
        if (!calls.empty()) calls += ',';
        calls += Id;
        calls += ':';
        calls += tag;
        if constexpr (std::same_as<std::remove_cvref_t<S>, original>) calls += ":orig";
        else if constexpr (std::same_as<std::remove_cvref_t<S>, adapted>) calls += ":iv";
        else calls += ":other";
    }

    template<class S, class Env>
    static decltype(auto) transform_sender(ex::set_value_t tag, S&& sender, const Env& env) {
        record<S>('T');
        return ex::default_domain{}.transform_sender(tag, std::forward<S>(sender), env);
    }

    template<class Tag, class S>
    static auto apply_sender(Tag tag, S&& sender)
        -> decltype(tag.apply_sender(std::forward<S>(sender))) {
        if constexpr (std::same_as<Tag, consumer::sync_wait_t>) record<S>('W');
        else if constexpr (std::same_as<Tag, consumer::sync_wait_with_variant_t>) record<S>('V');
        else record<S>('?');
        return tag.apply_sender(std::forward<S>(sender));
    }
};

template<bool Untagged, bool Value>
struct attributes {
    using D = counting_domain<attributes, 'D'>;
    using E = counting_domain<attributes, 'E'>;
    D query(ex::get_completion_domain_t<>) const noexcept requires Untagged { return {}; }
    auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept requires Value {
        return std::conditional_t<Untagged, E, D>{};
    }
};

template<class S>
concept has_value_domain = requires(S s) {
    ex::get_completion_domain<ex::set_value_t>(ex::get_env(s), ex::env<>{});
};

template<class Attrs>
void check_waits(std::string_view ordinary, std::string_view variant) {
    using sender = inline_sender<Attrs, int>;
    int starts = 0;
    calls.clear();
    decltype(auto) value = consumer::sync_wait(sender{&starts});
    static_assert(std::same_as<decltype(value), std::optional<std::tuple<int>>>);
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, std::tuple{42});
    EXPECT_EQ(starts, 1);
    EXPECT_EQ(calls, ordinary);

    starts = 0;
    calls.clear();
    decltype(auto) result = consumer::sync_wait_with_variant(sender{&starts});
    static_assert(std::same_as<decltype(result), std::optional<std::variant<std::tuple<int>>>>);
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), std::tuple{42});
    EXPECT_EQ(starts, 1);
    EXPECT_EQ(calls, variant);
}

TEST(ExecutionSyncWaitDomain, NoEnvironmentMember) {
    static_assert(!has_value_domain<inline_sender<void, int>>);
    check_waits<void>("", "");
}

TEST(ExecutionSyncWaitDomain, SchedulerWithoutDomainMember) {
    using sender = inline_sender<scheduler_only, int>;
    static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(
        ex::get_env(sender{}), ex::env<>{})), inline_scheduler>);
    static_assert(!has_value_domain<sender>);
    check_waits<scheduler_only>("", "");
}

TEST(ExecutionSyncWaitDomain, UntaggedDomainOnlyTransforms) {
    using attrs = attributes<true, false>;
    static_assert(!has_value_domain<inline_sender<attrs, int>>);
    check_waits<attrs>("D:T:orig", "D:T:iv,D:T:orig");
}

TEST(ExecutionSyncWaitDomain, ValueDomainCustomizesBothWaits) {
    check_waits<attributes<false, true>>("D:W:orig,D:T:orig",
                                         "D:V:orig,D:W:iv,D:T:iv,D:T:orig");
}

TEST(ExecutionSyncWaitDomain, DistinctUntaggedAndValueDomains) {
    check_waits<attributes<true, true>>("E:W:orig,D:T:orig",
                                        "E:V:orig,E:W:iv,D:T:iv,D:T:orig");
}

} // namespace
