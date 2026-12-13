# P0543 with the P4052 spellings. A library may already provide the
# 202311L functions under their old names without declaring any new name.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <numeric>
    #include <limits>
    #include <concepts>
    #if !defined(__cpp_lib_saturation_arithmetic) || __cpp_lib_saturation_arithmetic < 202603L
    #error incomplete saturation arithmetic
    #endif

    using S = signed char;
    using U = unsigned char;
    constexpr S lo = (std::numeric_limits<S>::min)();
    constexpr S hi = (std::numeric_limits<S>::max)();
    static_assert(std::saturating_add(hi, S{1}) == hi);
    static_assert(std::saturating_sub(U{0}, U{1}) == 0);
    static_assert(std::saturating_mul(lo, S{2}) == lo);
    static_assert(std::saturating_div(lo, S{-1}) == hi);
    static_assert(std::saturating_cast<U>(-1) == 0);
    static_assert(requires(S x, S y) {
        { std::saturating_add(x, y) } noexcept -> std::same_as<S>;
        { std::saturating_sub(x, y) } noexcept -> std::same_as<S>;
        { std::saturating_mul(x, y) } noexcept -> std::same_as<S>;
        { std::saturating_div(x, y) } noexcept -> std::same_as<S>;
        { std::saturating_cast<U>(x) } noexcept -> std::same_as<U>;
    });
    template<class T> concept accepts_input =
        requires(T v) { std::saturating_add(v, v); } ||
        requires(T v) { std::saturating_cast<int>(v); } ||
        requires(T v) { std::saturating_cast<T>(0); };
    static_assert(!accepts_input<char> && !accepts_input<bool>);
    int main() { return 0; }
" FORGE_SATURATION_ARITHMETIC_FULL)

set(FORGE_SATURATION_ARITHMETIC_PARTIAL FALSE)
if(NOT FORGE_SATURATION_ARITHMETIC_FULL)
    # One compile checks all five names. Importing both namespaces makes
    # unqualified lookup ambiguous for *any* existing declaration, including
    # an overload that cannot be called with the types in the full probe.
    # A success here permits injection. Recheck it when transitive vendor
    # declarations may have changed outside the direct-header fingerprint.
    unset(FORGE_SATURATION_ARITHMETIC_ABSENT CACHE)
    _forge_check_native_declaration("
        #include <version>
        #include <numeric>
        #if defined(__cpp_lib_saturation_arithmetic) && __cpp_lib_saturation_arithmetic != 202311L
        #error a current or unknown macro is enough to stand aside
        #endif
        namespace markers {
            constexpr bool saturating_add = true, saturating_sub = true;
            constexpr bool saturating_mul = true, saturating_div = true;
            constexpr bool saturating_cast = true;
        }
        using namespace std;
        using namespace markers;
        static_assert(saturating_add && saturating_sub && saturating_mul &&
                      saturating_div && saturating_cast);
        int main() { return 0; }
    " FORGE_SATURATION_ARITHMETIC_ABSENT)
    if(NOT FORGE_SATURATION_ARITHMETIC_ABSENT)
        set(FORGE_SATURATION_ARITHMETIC_PARTIAL TRUE)
    endif()
endif()

_forge_decide("std::saturating_*" SATURATION_ARITHMETIC
    FORGE_SATURATION_ARITHMETIC_FULL FORGE_SATURATION_ARITHMETIC_PARTIAL NO_FORCE)
