#if !defined(FORGE_HAS_NATIVE_SENDERS) || FORGE_NATIVE_SENDERS_COMPLETE
#ifdef CCFORGE_COPIED_RECIPE
#if __has_include(<forge/recipes/execution/bounded_unordered.hpp>)
#error A forge::forge consumer must not inherit the recipes include root
#endif
#include "local_recipe.hpp"
#else
#include <forge/recipes/execution/bounded_unordered.hpp>
#endif

#include <array>
#include <cstddef>
#include <optional>

static forge::task<std::size_t> identify(std::size_t id) {
    co_return id;
}

bool verify_bounded_unordered() {
    constexpr std::size_t limit = 2;
    std::array<bool, 5> seen{};
    std::size_t submitted = 0, consumed = 0;
    bool within_limit = true;
    auto remaining = forge::recipes::run_bounded_unordered<std::size_t>(
        limit, [&]() -> std::optional<forge::task<std::size_t>> {
            if (submitted == seen.size()) return std::nullopt;
            if (submitted - consumed >= limit) within_limit = false;
            return identify(submitted++);
        },
        [&](auto item) {
            if (item.index >= seen.size() || seen[item.index] || item.value != item.index) return false;
            seen[item.index] = true;
            ++consumed;
            return true;
        });
    return within_limit && consumed == seen.size() && remaining.empty();
}
#endif
