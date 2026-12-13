# P3137 with P3828 naming. Keep the core probe separate so an early
# implementation can still run the tests for the operations it supplies.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <ranges>
    #include <concepts>
    #if !defined(__cpp_lib_ranges_as_input) || __cpp_lib_ranges_as_input < 202502L
    #error missing as_input
    #endif
    using A = int[3];
    using V = std::ranges::as_input_view<std::ranges::ref_view<A>>;
    static_assert(std::ranges::input_range<V> && !std::ranges::forward_range<V>
                  && !std::ranges::common_range<V>);
    static_assert(!std::copy_constructible<std::ranges::iterator_t<V>>);
    static_assert([] {
        A a = {1, 2, 3};
        auto r = a | std::views::as_input;
        static_assert(std::same_as<decltype(r), V>);
        auto i = r.begin();
        i++;
        return r.size() == 3 && *i == 2 && r.end() - i == 2 && i - r.end() == -2;
    }());
    int main() { return 0; }
" FORGE_RANGES_AS_INPUT_SURFACE)

set(FORGE_RANGES_AS_INPUT_PARTIAL FALSE)
set(FORGE_HAS_RANGES_AS_INPUT_BACKPORT FALSE)
if(FORGE_RANGES_AS_INPUT_SURFACE)
    _forge_check_native_declaration("
        #include <ranges>
        using A = int[3];
        using V = std::ranges::as_input_view<std::ranges::ref_view<A>>;
        static_assert(std::ranges::borrowed_range<V>);
        static_assert([] {
            A a{};
            const auto r = std::views::as_input(a);
            return r.reserve_hint() == 3;
        }());
    " FORGE_RANGES_AS_INPUT_FULL)
    if(NOT FORGE_RANGES_AS_INPUT_FULL)
        set(FORGE_RANGES_AS_INPUT_PARTIAL TRUE)
    endif()
else()
    set(FORGE_RANGES_AS_INPUT_FULL FALSE)
    # A positive result permits injection. Recheck even when the directly
    # included headers are unchanged, in case a vendor detail header changed.
    unset(FORGE_RANGES_AS_INPUT_ABSENT CACHE)
    _forge_check_native_declaration("
        #include <version>
        #include <ranges>
        #ifdef __cpp_lib_ranges_as_input
        #error a feature macro alone is sufficient to stand aside
        #endif
        namespace markers {
            constexpr bool as_input_view = true, as_input = true;
        }
        using namespace std::ranges;
        using namespace std::ranges::views;
        using namespace markers;
        static_assert(as_input_view && as_input);
    " FORGE_RANGES_AS_INPUT_ABSENT)
    if(NOT FORGE_RANGES_AS_INPUT_ABSENT)
        set(FORGE_RANGES_AS_INPUT_PARTIAL TRUE)
    endif()
endif()

if(FORGE_RANGES_AS_INPUT_FULL OR FORGE_RANGES_AS_INPUT_PARTIAL)
    _forge_decide("std::views::as_input" RANGES_AS_INPUT
        FORGE_RANGES_AS_INPUT_FULL FORGE_RANGES_AS_INPUT_PARTIAL NO_FORCE)
else()
    _forge_check_native_declaration("
        #include <ranges>
        struct closure : std::ranges::range_adaptor_closure<closure> {
            constexpr auto operator()(int (&a)[2]) const { return std::views::all(a); }
        };
        static_assert([] { int a[2]{}; return (a | closure{}).size() == 2; }());
    " FORGE_RANGES_AS_INPUT_CLOSURE)
    if(FORGE_RANGES_AS_INPUT_CLOSURE)
        set(FORGE_HAS_RANGES_AS_INPUT_BACKPORT TRUE)
        _forge_decide("std::views::as_input" RANGES_AS_INPUT
            FORGE_RANGES_AS_INPUT_FULL FORGE_RANGES_AS_INPUT_PARTIAL NO_FORCE)
    else()
        target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE
            FORGE_NO_RANGES_AS_INPUT_BACKPORT=1)
        message(STATUS "CC Forge probe: RANGES_AS_INPUT=UNAVAILABLE")
        message(WARNING "CC Forge: std::views::as_input requires C++23 range_adaptor_closure")
    endif()
endif()
