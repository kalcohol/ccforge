#pragma once

#include <concepts>
#include <coroutine>
#include <cstdio>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace comparison {

#if defined(REFERENCE_FORGE)
namespace consumer = std::this_thread;
#else
namespace consumer = ex;
#endif

void record(const char* name, const char* field, const char* answer) {
    std::printf("%s.%s %s\n", name, field, answer);
}

const char* acceptance(bool accepted) {
    return accepted ? "accept" : "reject";
}

// No get_env member participates for Attrs = void. The scheduler uses the
// same implementation with zero values and itself as schedule()'s attributes.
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
            if (starts) {
                ++*starts;
            }
            ex::set_value(std::move(receiver), Values{42}...);
        }
    };
    template<class R>
    auto connect(R receiver) const { return operation<R>{starts, std::move(receiver)}; }
};

template<bool Answer>
struct inline_scheduler {
    using scheduler_concept = ex::scheduler_tag;
    bool operator==(const inline_scheduler&) const noexcept = default;
    auto schedule() const noexcept { return inline_sender<inline_scheduler>{}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
        requires Answer { return ex::default_domain{}; }
};

template<bool Answer>
struct with_scheduler {
    auto query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept {
        return inline_scheduler<Answer>{};
    }
};

template<class Tag>
struct with_domain {
    auto query(ex::get_completion_domain_t<Tag>) const noexcept {
        return ex::default_domain{};
    }
};

// The fixtures answer unary queries only. A single public environment
// exercises contextual lookup without naming an implementation's wait env.
template<class S, class Tag>
concept has_domain = requires { ex::get_completion_domain<Tag>(ex::get_env(S{}), ex::env<>{}); };

template<class S, class Tag>
const char* domain() {
    if constexpr (has_domain<S, Tag>) {
        using D = decltype(ex::get_completion_domain<Tag>(ex::get_env(S{}), ex::env<>{}));
        return std::same_as<D, ex::default_domain> ? "default" : "other";
    }
    return "absent";
}

// Model the effect of requiring a viable value-domain query for participation.
// This wrapper changes neither the query nor the real consumer.
template<class Wait>
struct guarded {
    Wait wait;

    template<class S> requires has_domain<S, ex::set_value_t>
    decltype(auto) operator()(S s) const { return wait(std::move(s)); }
};

template<class Wait, class S>
decltype(auto) wait_or_defer(Wait wait, S s) {
    if constexpr (std::invocable<Wait&, S>) {
        return wait(std::move(s));
    } else {
        return s;
    }
}

template<class S, class Wait>
const char* outcome(Wait wait) {
    int starts = 0;
    decltype(auto) result = wait_or_defer(wait, S{&starts});
    using R = decltype(result);
    using tuple = std::tuple<int>;
    if constexpr (std::same_as<R, S>) {
        return starts == 0 ? "deferred" : "unexpected";
    } else if constexpr (std::same_as<R, std::optional<tuple>>) {
        if (starts == 1 && result && *result == tuple{42}) return "tuple(42)";
    } else if constexpr (std::same_as<R, std::optional<std::variant<tuple>>>) {
        if (starts == 1 && result && std::get<0>(*result) == tuple{42}) return "variant(42)";
    }
    return "unexpected";
}

template<class Attrs>
void examine(const char* name) {
    using S = inline_sender<Attrs, int>;
    using Tag = ex::set_value_t;
    record(name, "scheduler", acceptance(requires {
        ex::get_completion_scheduler<Tag>(ex::get_env(S{}), ex::env<>{});
    }));
    record(name, "domain", domain<S, Tag>());
    record(name, "tagless", domain<S, void>());
    record(name, "wait", outcome<S>(consumer::sync_wait));
    record(name, "variant", outcome<S>(consumer::sync_wait_with_variant));
    record(name, "guarded-wait", outcome<S>(guarded{consumer::sync_wait}));
    record(name, "guarded-variant", outcome<S>(guarded{consumer::sync_wait_with_variant}));
}

// Record the outer call before delegating. A variant wait can dispatch a
// second time, with the ordinary wait tag and the adapted sender.
std::string calls;

template<class Attrs, char Id>
struct counting_domain {
    template<class Tag, class S>
    static auto apply_sender(Tag tag, S&& sender)
        -> decltype(tag.apply_sender(std::forward<S>(sender))) {
        using original = inline_sender<Attrs, int>;
        using wrapped = decltype(ex::into_variant(original{}));
        if (!calls.empty()) calls += ',';
        calls += Id;
        if constexpr (std::same_as<Tag, consumer::sync_wait_t>) calls += ":W:";
        else if constexpr (std::same_as<Tag, consumer::sync_wait_with_variant_t>) calls += ":V:";
        else calls += ":?:";
        if constexpr (std::same_as<std::remove_cvref_t<S>, original>) calls += "orig";
        else if constexpr (std::same_as<std::remove_cvref_t<S>, wrapped>) calls += "iv";
        else calls += "other";
        return tag.apply_sender(std::forward<S>(sender));
    }
};

template<bool Untagged, bool Value>
struct custom {
    using D = counting_domain<custom, 'D'>;
    using E = counting_domain<custom, 'E'>;
    D query(ex::get_completion_domain_t<>) const noexcept requires Untagged { return {}; }
    E query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept requires Value { return {}; }
};

template<class... Ds>
const char* domain_name(ex::indeterminate_domain<Ds...>) { return "indeterminate"; }

template<class Attrs, char Id>
const char* domain_name(counting_domain<Attrs, Id>) { return Id == 'D' ? "D" : "E"; }

template<class Attrs>
void dispatch(const char* name) {
    using S = inline_sender<Attrs, int>;
    auto run = [&](const char* field, auto wait, std::string_view expected) {
        calls.clear();
        if (outcome<S>(wait) != expected) calls = "unexpected";
        record(name, field, calls.empty() ? "none" : calls.c_str());
    };
    run("wait-calls", consumer::sync_wait, "tuple(42)");
    run("variant-calls", consumer::sync_wait_with_variant, "variant(42)");
    if constexpr (std::same_as<Attrs, custom<true, false>>) {
        record(name, "iv-domain", domain_name(ex::get_completion_domain<ex::set_value_t>(
            ex::get_env(ex::into_variant(S{})), ex::env<>{})));
    } else if constexpr (std::same_as<Attrs, custom<true, true>>) {
        record(name, "iv-tagless", domain_name(ex::get_completion_domain<>(
            ex::get_env(ex::into_variant(S{})), ex::env<>{})));
    }
}

struct task {
    struct promise_type : ex::with_awaitable_senders<promise_type> {
        task get_return_object() noexcept { return {}; }
        std::suspend_never initial_suspend() noexcept { return {}; }
        std::suspend_never final_suspend() noexcept { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() noexcept { std::terminate(); }
    };
};

task await_types() {
    decltype(auto) one = co_await ex::just(42);
    decltype(auto) pair = co_await ex::just(42, 1L);
    record("co_await", "one", std::same_as<decltype(one), int> ? "int" : "other");
    record("co_await", "pair", std::same_as<decltype(pair), std::tuple<int, long>>
        ? "tuple<int,long>" : "other");
}

template<class Signature, class Sender>
constexpr bool has_signature(const Sender&) {
    return std::same_as<ex::completion_signatures_of_t<Sender, ex::env<>>,
                        ex::completion_signatures<Signature>>;
}

void observe() {
    using move_only = decltype(ex::just(std::make_unique<int>()));
    record("into_variant", "rvalue", acceptance(std::invocable<decltype(ex::into_variant), move_only>));
    record("into_variant", "lvalue", acceptance(std::invocable<decltype(ex::into_variant), move_only&>));
    record("schedule", "scheduler", acceptance(std::invocable<decltype(ex::schedule), inline_scheduler<false>>));
    record("schedule", "sender", acceptance(std::invocable<decltype(ex::schedule), move_only>));
    using await = decltype(ex::as_awaitable);
    using sender = decltype(ex::just(42));
    record("as_awaitable", "lvalue", acceptance(std::invocable<await, sender, task::promise_type&>));
    record("as_awaitable", "rvalue", acceptance(std::invocable<await, sender, task::promise_type>));

    record("signatures", "value", has_signature<ex::set_value_t(int, long)>(ex::just(1, 2L))
        ? "value(int,long)" : "other");
    record("signatures", "error", has_signature<ex::set_error_t(int)>(ex::just_error(7))
        ? "error(int)" : "other");
    await_types();

    examine<void>("none");
    examine<with_scheduler<false>>("scheduler");
    examine<with_scheduler<true>>("scheduler-domain");
    examine<with_domain<ex::set_value_t>>("direct");
    examine<with_domain<void>>("tagless-only");
    dispatch<custom<true, false>>("tagless-custom");
    dispatch<custom<true, true>>("both-custom");
    dispatch<custom<false, true>>("value-custom");
}

} // namespace comparison
