include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

# An object declaration or a macro in either header is enough to stand aside.
unset(FORGE_RANGES_INDICES_ABSENT CACHE)
_forge_check_native_declaration("
    #include <version>
    #include <ranges>
    #ifdef __cpp_lib_ranges_indices
    #error a feature macro alone requires native handoff
    #endif
    namespace markers { constexpr bool indices = true; }
    using namespace std::ranges::views;
    using namespace markers;
    static_assert(indices);
" FORGE_RANGES_INDICES_ABSENT)

set(FORGE_RANGES_INDICES_PARTIAL FALSE)
if(FORGE_RANGES_INDICES_ABSENT)
    set(FORGE_RANGES_INDICES_FULL FALSE)
else()
    _forge_check_native_program("
        #include <ranges>
        #include <concepts>
        #if !defined(__cpp_lib_ranges_indices) || __cpp_lib_ranges_indices < 202506L
        #error missing indices
        #endif
        static_assert(std::same_as<decltype(std::views::indices(4u)), decltype(std::views::iota(0u, 4u))>);
        static_assert(!std::invocable<decltype(std::views::indices), bool>);
        static_assert(std::views::indices(0).empty());
        static_assert(std::views::indices(4u).size() == 4 && std::views::indices(4u)[2] == 2u);
        int main() { return 0; }
    " FORGE_RANGES_INDICES_FULL)
    if(NOT FORGE_RANGES_INDICES_FULL)
        set(FORGE_RANGES_INDICES_PARTIAL TRUE)
    endif()
endif()

_forge_decide("std::views::indices" RANGES_INDICES
    FORGE_RANGES_INDICES_FULL FORGE_RANGES_INDICES_PARTIAL NO_FORCE)
