# std::constant_wrapper (P2781 + P3978 + P4206). submdspan's current C++26
# surface uses it directly, so it needs its own stand-aside guard. P4206 is a
# C++26 DR and bumps the feature-test macro to 202606L; older 202603L native
# implementations are partial and must still make Forge stand aside.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")
set(_forge_constant_wrapper_source "
    #include <utility>
    #include <type_traits>

    #if !defined(__cpp_lib_constant_wrapper) || __cpp_lib_constant_wrapper < 202606L
    #error incomplete constant_wrapper
    #endif

    constexpr int plus_one(int value) { return value + 1; }
    struct lookup {
        int values[2];
        constexpr int operator[](std::size_t index) const { return values[index]; }
    };
    struct counter {
        constexpr int operator++() const & { return 2; }
    };
    template<class T> concept increments = requires(T t) { ++t; };
    union member_owner {
        int n;
        constexpr int read() const noexcept { return n; }
    };

    int main() {
        using one = std::constant_wrapper<1zu>;
        static_assert(one::value == 1zu);
        static_assert(std::is_same_v<
            std::remove_cv_t<decltype(std::cw<2zu>)>,
            std::constant_wrapper<2zu>>);
        static_assert(std::is_same_v<
            decltype(std::cw<1> + std::integral_constant<int, 2>{}),
            std::constant_wrapper<3>>);
        static_assert(std::is_same_v<
            decltype(std::cw<&plus_one>(std::cw<2>)),
            std::constant_wrapper<3>>);
        static_assert(std::is_same_v<
            decltype(std::cw<lookup{{4, 5}}>[std::cw<1zu>]),
            std::constant_wrapper<5>>);
        static_assert(!increments<std::constant_wrapper<1>>);
        static_assert(std::is_same_v<
            decltype(++std::cw<counter{}>),
            std::constant_wrapper<2>>);
        // INVOKE uses .* for a union of the same type as the member owner.
        static_assert(std::is_same_v<
            decltype(std::cw<&member_owner::read>(std::cw<member_owner{9}>)),
            std::constant_wrapper<9>>);
        return static_cast<int>(one{});
    }
")
_forge_check_native_program("${_forge_constant_wrapper_source}" FORGE_CONSTANT_WRAPPER_FULL)

# A legacy or declaration-only wrapper must also block the dependent
# function_ref backport, even if its template parameters have changed.
_forge_check_native_declaration("
    #include <version>
    #include <utility>
    #ifndef __cpp_lib_constant_wrapper
    using std::constant_wrapper;
    #endif
    int main() { return 0; }
" FORGE_CONSTANT_WRAPPER_PARTIAL)
if(NOT FORGE_CONSTANT_WRAPPER_PARTIAL)
    # A standalone declaration of the variable template also owns its name.
    set(_forge_cw_name_source "
        #include <utility>
        using std::cw;
        int main() { return 0; }
    ")
    unset(FORGE_CW_DECLARED CACHE)
    _forge_check_native_declaration("${_forge_cw_name_source}" FORGE_CW_DECLARED)
    set(FORGE_CONSTANT_WRAPPER_PARTIAL "${FORGE_CW_DECLARED}")
endif()
_forge_decide("std::constant_wrapper" CONSTANT_WRAPPER FORGE_CONSTANT_WRAPPER_FULL FORGE_CONSTANT_WRAPPER_PARTIAL)
