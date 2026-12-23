#if !defined(FORGE_HAS_NATIVE_SENDERS) || FORGE_NATIVE_SENDERS_COMPLETE
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/execution/bounded_pipeline.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/execution/bounded_pipeline.hpp>
#endif

#include <forge/static_thread_pool.hpp>
#include <execution>
#include <optional>
#include <tuple>

bool verify_bounded_pipeline() {
    forge::static_thread_pool pool{1};
    forge::strand serial{pool.get_scheduler()};
    int digits = 0;
    auto result = std::this_thread::sync_wait(forge::recipes::bounded_pipeline(
        serial, 1,
        [n = 0]() mutable -> std::optional<int> {
            if (n == 4) return std::nullopt;
            return ++n;
        },
        [&](int value) { digits = digits * 10 + value; }));
    return result && std::get<0>(*result) == 4 && digits == 1234;
}
#endif
