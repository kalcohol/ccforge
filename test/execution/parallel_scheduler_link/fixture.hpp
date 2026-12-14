#pragma once

#include <execution>

#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <tuple>

#if FORGE_HAS_STD_PARALLEL_SCHEDULER != 1 || defined(__cpp_lib_parallel_scheduler)
#error "Expected only the backport capability signal"
#endif

namespace fixture {
namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;

// Only the program definition supplies a backend of this dynamic type.
struct program_backend : spi::parallel_scheduler_backend {
    unsigned calls = 0;
};

struct snapshot {
    ex::parallel_scheduler scheduler;
    std::shared_ptr<spi::parallel_scheduler_backend> direct;
    std::shared_ptr<spi::parallel_scheduler_backend> indirect;
};

snapshot from_library();
extern const snapshot before_main;

inline int check(const snapshot& first, const snapshot& second, const char* expected) {
    auto held = ex::get_parallel_scheduler();
    if (!first.direct || first.direct != first.indirect || first.direct != second.direct ||
        second.direct != second.indirect || first.scheduler != second.scheduler ||
        held != first.scheduler || first.direct != spi::query_parallel_scheduler_backend()) {
        return 1;
    }
    auto* replacement = dynamic_cast<program_backend*>(first.direct.get());
    const char* selected = replacement ? "replacement" : "default";
    std::puts(selected);
    if (expected && std::strcmp(expected, selected) != 0) return 2;

    // Tie scheduler routing to the observed query, even if LTO internalizes it.
    const auto caller = std::this_thread::get_id();
    const auto run = [caller, replacement](auto scheduler) {
        auto completed = std::this_thread::sync_wait(
            ex::then(ex::schedule(scheduler), [caller] { return std::this_thread::get_id() == caller; }));
        return completed && std::get<0>(*completed) == bool(replacement);
    };
    if (!run(first.scheduler) || !run(second.scheduler) ||
        !run(held)) return 3;
    return replacement && replacement->calls != 3 ? 4 : 0;
}
} // namespace fixture
