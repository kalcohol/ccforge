#include <execution>

#include <atomic>
#include <cstdlib>
#include <string_view>
#include <thread>

#if !defined(FORGE_HAS_STD_PARALLEL_SCHEDULER) || FORGE_HAS_STD_PARALLEL_SCHEDULER != 1
#error "The injected frontend must advertise its own capability"
#endif

namespace {
namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;

bool run() {
    const auto scheduler = ex::get_parallel_scheduler();
    if (scheduler != ex::get_parallel_scheduler()) return false;
    const auto first = spi::query_parallel_scheduler_backend();
    if (!first || first != spi::query_parallel_scheduler_backend()) return false;

    const auto caller = std::this_thread::get_id();
    bool on_caller = false;
    auto work = ex::then(ex::schedule(scheduler), [&] {
        on_caller = std::this_thread::get_id() == caller;
    });
    if (!std::this_thread::sync_wait(std::move(work))) return false;
#if defined(FORGE_TEST_INLINE_PROVIDER)
    return on_caller;
#else
    return !on_caller && first.use_count() == 0;
#endif
}

void check_at_exit() {
    if (!run()) std::abort();
}

struct final_check {
    ~final_check() { check_at_exit(); }
};
} // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        if (!run()) return 1;
#if FORGE_NATIVE_EXECUTION_POLICY_OBJECTS && !defined(FORGE_TEST_INLINE_PROVIDER)
        std::atomic<int> count{};
        auto start = [] { return ex::schedule(ex::get_parallel_scheduler()); };
        if (!std::this_thread::sync_wait(ex::bulk_chunked(
                start(), ex::par, 13, [&](int first, int last) { count += last - first; }))) return 2;
        if (count != 13) return 3;
        if (!std::this_thread::sync_wait(ex::bulk_unchunked(
                start(), ex::par, 13, [&](int) { ++count; }))) return 4;
        if (count != 26) return 5;
#endif
        return 0;
    }
    if (argc != 3) return 6;
    const std::string_view handler(argv[1]);
    if (handler == "atexit") {
        if (std::atexit(check_at_exit) != 0) return 7;
    } else if (handler == "destructor") {
        static final_check check;
    } else {
        return 8;
    }
    if (std::string_view(argv[2]) == "warm" && !run()) return 9;
}
