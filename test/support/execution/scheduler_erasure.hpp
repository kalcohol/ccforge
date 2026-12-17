#pragma once

#include <execution>
#include <concepts>
#include <type_traits>
#include <utility>

namespace {
namespace user {
namespace ex = std::execution;

template<class Scheduler, bool WithDomain = false>
struct schedule_sender {
    using sender_concept = ex::sender_tag;
    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t()> { return {}; }
    template<class R>
    auto connect(R r) const noexcept -> ex::connect_result_t<decltype(ex::just()), R> {
        return ex::connect(ex::just(), std::move(r));
    }
    struct attrs {
        Scheduler query(ex::get_completion_scheduler_t<ex::set_value_t>) const noexcept { return {}; }
        ex::default_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
            requires WithDomain { return {}; }
    };
    attrs get_env() const noexcept { return {}; }
};

template<bool WithDomain>
struct mixed {
    using scheduler_concept = ex::scheduler_tag;
    mixed() = default;
    template<class S>
        requires (!std::same_as<mixed, std::remove_cvref_t<S>>) && ex::scheduler<S>
    explicit mixed(S&&) noexcept {}
    friend bool operator==(const mixed&, const mixed&) noexcept { return true; }
    template<class S>
        requires (!std::same_as<mixed, S>) && ex::scheduler<S>
    friend bool operator==(const mixed&, const S&) noexcept { return false; }
    schedule_sender<mixed, WithDomain> schedule() noexcept { return {}; }
    ex::default_domain query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept
        requires WithDomain { return {}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

struct implicit_eraser {
    using scheduler_concept = ex::scheduler_tag;
    implicit_eraser() = default;
    template<class S>
        requires (!std::same_as<implicit_eraser, std::remove_cvref_t<S>>) && ex::scheduler<S>
    implicit_eraser(S&&) noexcept {}
    friend bool operator==(const implicit_eraser&, const implicit_eraser&) noexcept { return true; }
    schedule_sender<implicit_eraser> schedule() noexcept { return {}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

struct const_eraser {
    using scheduler_concept = ex::scheduler_tag;
    const_eraser() = default;
    template<class S>
        requires (!std::same_as<const_eraser, std::remove_cvref_t<S>>) && ex::scheduler<S>
    const_eraser(S&&) noexcept {}
    friend bool operator==(const const_eraser&, const const_eraser&) noexcept { return true; }
    schedule_sender<const_eraser> schedule() const noexcept { return {}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
};

// The template argument deliberately brings Inner's hidden friends into
// equality lookup. The two schedule forms isolate the progress query.
template<class Inner, bool WithProgress = true, bool ConstSchedule = false>
struct wrapper {
    using scheduler_concept = ex::scheduler_tag;
    Inner inner;
    auto schedule() noexcept requires (!ConstSchedule) { return inner.schedule(); }
    schedule_sender<Inner> schedule() const noexcept requires ConstSchedule { return {}; }
    auto query(ex::get_forward_progress_guarantee_t) const noexcept requires WithProgress {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    friend bool operator==(const wrapper&, const wrapper&) noexcept = default;
};

struct plain_sender {
    using sender_concept = ex::sender_tag;
    template<class Self, class...>
    static constexpr auto get_completion_signatures() noexcept
        -> ex::completion_signatures<ex::set_value_t(int)> { return {}; }
    template<class R>
    auto connect(R r) const noexcept -> ex::connect_result_t<decltype(ex::just(42)), R> {
        return ex::connect(ex::just(42), std::move(r));
    }
};

template<class Sch>
struct task_env {
    using start_scheduler_type = Sch;
};

template<class Sch>
ex::task<int, task_env<Sch>> await_plain() {
    co_return co_await plain_sender{};
}
} // namespace user
} // namespace
