#if !defined(FORGE_HAS_NATIVE_SENDERS) || FORGE_NATIVE_SENDERS_COMPLETE
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/execution/async_drain.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/execution/async_drain.hpp>
#endif

#include <forge/static_thread_pool.hpp>
#include <execution>
#include <tuple>

bool verify_async_drain() {
    forge::static_thread_pool pool{1};
    bool done = false;
    auto result = forge::recipes::run_with_async_drain([&](auto token) {
        return std::execution::schedule(pool.get_scheduler())
             | std::execution::then([&, token]() noexcept {
                   // The same worker can only run the child after this producer.
                   std::execution::spawn(std::execution::schedule(pool.get_scheduler())
                       | std::execution::then([&]() noexcept { done = true; }), token);
                   return 7;
               });
    });
    return result && std::get<0>(*result) == 7 && done;
}
#endif
