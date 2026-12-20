#include <forge/execution.hpp>
#if defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
#include <forge/io/context.hpp>
#endif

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
#if defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
    forge::io::context io;
    io.shutdown();
    io.wait();
#endif
    auto result = std::this_thread::sync_wait(
        std::execution::just(20)
        | std::execution::then([](int value) { return value + 22; }));
    return result && std::get<0>(*result) == 42 ? 0 : 1;
}
