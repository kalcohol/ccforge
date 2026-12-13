#include <execution>

#include <tuple>

#if FORGE_HAS_STD_PARALLEL_SCHEDULER != 1 || defined(__cpp_lib_parallel_scheduler)
#error "The header signal is independent of linking a provider"
#endif

std::execution::task<int> value() { co_return 42; }

int main() {
    auto result = std::this_thread::sync_wait(value());
    return !result || std::get<0>(*result) != 42;
}
