#if defined(REFERENCE_STDEXEC)
#include <stdexec/execution.hpp>
namespace ex = stdexec;
#elif defined(REFERENCE_BEMAN)
#include <beman/execution.hpp>
namespace ex = beman::execution;
#elif defined(REFERENCE_FORGE)
#include <execution>
#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
namespace ex = std::execution;
#endif
#else
#error "Select one implementation"
#endif

#if !defined(REFERENCE_FORGE) && defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
#error "A reference must not see the Forge backport"
#endif

#if defined(REFERENCE_FORGE) && !defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
int main() { return 77; }
#else
#include "observations.hpp"

#if defined(OBSERVE_BULK)
#include <mutex>
#include <set>
#include <thread>

#if defined(EXPLICIT_SCHEDULER)
struct start_env {
    using start_scheduler_type = ex::parallel_scheduler;
};
using work = ex::task<int, start_env>;
#else
using work = ex::task<int>;
#endif

work source() { co_return 42; }

int main() {
    std::mutex mutex;
    std::set<std::thread::id> threads;
    int visits = 0;
    auto g = [&](int) {
        std::lock_guard lock(mutex);
        threads.insert(std::this_thread::get_id());
        ++visits;
    };
    auto body = ex::then(source(), [](int) noexcept {});
#if defined(DIRECT_BULK)
    auto sndr = ex::starts_on(ex::get_parallel_scheduler(),
                              ex::bulk(std::move(body), ex::par, 8192, g));
#else
    auto sndr = ex::starts_on(ex::get_parallel_scheduler(),
                              std::move(body) | ex::bulk(ex::par, 8192, g));
#endif
    auto result = comparison::consumer::sync_wait(std::move(sndr));
    std::printf("bulk.completed=%d visits=%d threads=%zu\n", int(bool(result)), visits, threads.size());
}
#else
struct attrs {
    auto query(ex::get_completion_domain_t<ex::set_value_t>) const noexcept {
        return comparison::counting_domain<attrs, 'D'>{};
    }
};
int main() {
    using namespace comparison;
    using d = inline_sender<attrs, int>;
    auto control = consumer::sync_wait(d{});
    if (!control) return 1;
    std::printf("control.calls=%s value=%d\n", calls.c_str(), std::get<0>(*control));
    calls.clear();
    auto result = consumer::sync_wait(ex::when_all(inline_sender<void, int>{}, d{}));
    if (!result) return 1;
    std::printf("when-all.calls=%s values=%d,%d\n", calls.empty() ? "none" : calls.c_str(),
                std::get<0>(*result), std::get<1>(*result));
}
#endif
#endif
