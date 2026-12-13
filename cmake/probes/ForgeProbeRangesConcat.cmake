# Keep P2542 traversal and the later reservation hint separately observable.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <ranges>
    #include <concepts>
    #if !defined(__cpp_lib_ranges_concat) || __cpp_lib_ranges_concat < 202403L
    #error missing concat
    #endif
    using A = int[2];
    using R = std::ranges::ref_view<A>;
    static_assert([] {
        A a{1, 2}, b{3, 4};
        auto r = std::views::concat(a, b);
        static_assert(std::same_as<decltype(r), std::ranges::concat_view<R, R>>);
        static_assert(std::ranges::random_access_range<decltype(r)>);
        static_assert(std::same_as<decltype(std::views::concat(a)), R>);
        return r.size() == 4 && r[2] == 3 && *(r.end() - 3) == 2;
    }());
    int main() { return 0; }
" FORGE_RANGES_CONCAT_SURFACE)

set(FORGE_RANGES_CONCAT_PARTIAL FALSE)
if(FORGE_RANGES_CONCAT_SURFACE)
    _forge_check_native_declaration("
        #include <ranges>
        #include <iterator>
        #include <concepts>
        using Mixed = decltype(std::views::concat(std::views::single(1), std::views::single(2L)));
        static_assert(std::same_as<typename std::ranges::iterator_t<Mixed>::iterator_category,
                                   std::input_iterator_tag>);
        static_assert([] {
            int a[2]{}, b[3]{};
            const auto r = std::views::concat(a, b);
            return r.reserve_hint() == 5;
        }());
    " FORGE_RANGES_CONCAT_FULL)
    if(NOT FORGE_RANGES_CONCAT_FULL)
        set(FORGE_RANGES_CONCAT_PARTIAL TRUE)
    endif()
else()
    set(FORGE_RANGES_CONCAT_FULL FALSE)
    unset(FORGE_RANGES_CONCAT_ABSENT CACHE)
    _forge_check_native_declaration("
        #include <ranges>
        #include <version>
        #ifdef __cpp_lib_ranges_concat
        #error a macro alone requires native handoff
        #endif
        namespace markers { constexpr bool concat_view = true, concat = true; }
        using namespace std::ranges;
        using namespace std::ranges::views;
        using namespace markers;
        static_assert(concat_view && concat);
    " FORGE_RANGES_CONCAT_ABSENT)
    if(NOT FORGE_RANGES_CONCAT_ABSENT)
        set(FORGE_RANGES_CONCAT_PARTIAL TRUE)
    endif()
endif()

_forge_decide("std::views::concat" RANGES_CONCAT
    FORGE_RANGES_CONCAT_FULL FORGE_RANGES_CONCAT_PARTIAL NO_FORCE)
