#include <forge/execution.hpp>

#include <execution>
#include <ranges>
#include <tuple>

#if !defined(FORGE_HAS_NATIVE_RANGES_CACHE_LATEST) && !defined(FORGE_NO_RANGES_CACHE_LATEST_BACKPORT)
static_assert([] {
    int data[]{3, 5};
    return (data | std::views::cache_latest).reserve_hint() == 2;
}());
#endif

#if !defined(FORGE_HAS_NATIVE_RANGES_INDICES)
static_assert(std::views::indices(3u)[2] == 2u);
#endif

int main() {
    auto result = std::this_thread::sync_wait(
        std::execution::just(20)
        | std::execution::then([](int value) { return value + 22; }));
    return result && std::get<0>(*result) == 42 ? 0 : 1;
}
