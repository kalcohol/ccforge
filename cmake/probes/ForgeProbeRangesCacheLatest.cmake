# Check for vendor names before compiling a consumer of this C++26 facility.
# Verify absence afresh even when the compiler cannot scan dependencies.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")
unset(FORGE_RANGES_CACHE_LATEST_ABSENT CACHE)
_forge_check_native_declaration("
    #include <version>
    #include <ranges>
    #ifdef __cpp_lib_ranges_cache_latest
    #error a feature macro alone requires native handoff
    #endif
    namespace markers { constexpr bool cache_latest_view = true, cache_latest = true; }
    using namespace std::ranges;
    using namespace std::ranges::views;
    using namespace markers;
    static_assert(cache_latest_view && cache_latest);
" FORGE_RANGES_CACHE_LATEST_ABSENT)

set(FORGE_RANGES_CACHE_LATEST_PARTIAL FALSE)
set(FORGE_HAS_RANGES_CACHE_LATEST_BACKPORT FALSE)
if(FORGE_RANGES_CACHE_LATEST_ABSENT)
    set(FORGE_RANGES_CACHE_LATEST_SURFACE FALSE)
    set(FORGE_RANGES_CACHE_LATEST_FULL FALSE)
    _forge_check_ranges_closure()
    if(NOT FORGE_RANGES_CLOSURE)
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
            FORGE_NO_RANGES_CACHE_LATEST_BACKPORT=1)
        message(STATUS "CC Forge probe: RANGES_CACHE_LATEST=UNAVAILABLE")
        message(WARNING "CC Forge: std::views::cache_latest requires C++23 range_adaptor_closure")
        return()
    endif()
    set(FORGE_HAS_RANGES_CACHE_LATEST_BACKPORT TRUE)
else()
    _forge_check_native_program("
        #include <ranges>
        #include <concepts>
        #if !defined(__cpp_lib_ranges_cache_latest) || __cpp_lib_ranges_cache_latest < 202411L
        #error missing cache_latest
        #endif
        using A = int[3];
        using V = std::ranges::cache_latest_view<std::ranges::ref_view<A>>;
        static_assert(std::ranges::input_range<V> && !std::ranges::forward_range<V>
                      && !std::ranges::common_range<V> && !std::ranges::borrowed_range<V>);
        static_assert([] {
            A a = {1, 2, 3};
            auto r = a | std::views::cache_latest;
            static_assert(std::same_as<decltype(r), V>);
            auto i = r.begin();
            i++;
            return r.size() == 3 && *i == 2 && r.end() - i == 2 && i - r.end() == -2;
        }());
        static_assert([] {
            A a = {1, 2, 3};
            auto r = a | std::views::transform([](int x) { return x + 1; }) | std::views::cache_latest;
            auto i = r.begin();
            *i = 7;
            return *i == 7 && a[0] == 1 && *++i == 3;
        }());
        int main() { return 0; }
    " FORGE_RANGES_CACHE_LATEST_SURFACE)
    if(FORGE_RANGES_CACHE_LATEST_SURFACE)
        # Early implementations predate LWG 4235.
        _forge_check_native_declaration("
            #include <ranges>
            static_assert([] {
                int a[3]{};
                auto r = std::views::cache_latest(a);
                const auto& c = r;
                return r.reserve_hint() == 3 && c.reserve_hint() == 3;
            }());
        " FORGE_RANGES_CACHE_LATEST_FULL)
    else()
        set(FORGE_RANGES_CACHE_LATEST_FULL FALSE)
    endif()
    if(NOT FORGE_RANGES_CACHE_LATEST_FULL)
        set(FORGE_RANGES_CACHE_LATEST_PARTIAL TRUE)
    endif()
endif()

_forge_decide("std::views::cache_latest" RANGES_CACHE_LATEST
    FORGE_RANGES_CACHE_LATEST_FULL FORGE_RANGES_CACHE_LATEST_PARTIAL NO_FORCE)
