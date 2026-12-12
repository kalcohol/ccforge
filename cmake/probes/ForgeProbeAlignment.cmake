# <memory> is independent of <mdspan>. In particular, a platform without
# mdspan can still provide (or need) the address query.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")

_forge_check_native_program("
    #include <memory>
    #include <type_traits>
    #if !defined(__cpp_lib_is_sufficiently_aligned) || __cpp_lib_is_sufficiently_aligned < 202411L
    #error incomplete alignment query
    #endif
    int main() {
        alignas(64) int x{};
        const volatile int* p = &x;
        static_assert(std::is_same_v<decltype(std::is_sufficiently_aligned<1>(p)), bool>);
        return !std::is_sufficiently_aligned<64>(p) || !std::is_sufficiently_aligned<1>(&x);
    }
" FORGE_IS_SUFFICIENTLY_ALIGNED_FULL)
_forge_check_native_declaration("
    #include <memory>
    #ifndef __cpp_lib_is_sufficiently_aligned
    using result = decltype(std::is_sufficiently_aligned<16>(static_cast<int*>(nullptr)));
    #endif
    int main() {}
" FORGE_IS_SUFFICIENTLY_ALIGNED_PARTIAL)
_forge_decide("std::is_sufficiently_aligned" IS_SUFFICIENTLY_ALIGNED
    FORGE_IS_SUFFICIENTLY_ALIGNED_FULL FORGE_IS_SUFFICIENTLY_ALIGNED_PARTIAL NO_FORCE)

if(NOT FORGE_BASE_MDSPAN_AVAILABLE)
    message(STATUS "CC Forge probe: DIMS=UNAVAILABLE")
    message(STATUS "CC Forge probe: ALIGNED_ACCESSOR=UNAVAILABLE")
    return()
endif()

_forge_check_native_declaration("
    #include <mdspan>
    #include <type_traits>
    static_assert(std::is_same_v<std::dims<0>, std::dextents<std::size_t, 0>>);
    static_assert(std::is_same_v<std::dims<2, unsigned>, std::dextents<unsigned, 2>>);
    int main() {}
" FORGE_DIMS_FULL)
_forge_check_native_declaration("
    #include <mdspan>
    #if !defined(__cpp_lib_mdspan) || __cpp_lib_mdspan < 202406L
    template<template<std::size_t, class> class> struct accepts_dims {};
    using probe = accepts_dims<std::dims>;
    #endif
    int main() {}
" FORGE_DIMS_PARTIAL)
_forge_decide("std::dims" DIMS FORGE_DIMS_FULL FORGE_DIMS_PARTIAL NO_FORCE)

_forge_check_native_declaration("
    #include <mdspan>
    #include <type_traits>
    #if !defined(__cpp_lib_aligned_accessor) || __cpp_lib_aligned_accessor < 202411L
    #error incomplete aligned accessor
    #endif
    using A = std::aligned_accessor<int, 64>;
    using C = std::aligned_accessor<const int, 32>;
    using D = std::default_accessor<int>;
    static_assert(A::byte_alignment == 64);
    static_assert(std::is_same_v<A::offset_policy, D>);
    static_assert(std::is_convertible_v<A, C> && !std::is_constructible_v<A, C>);
    static_assert(std::is_constructible_v<A, D> && !std::is_convertible_v<D, A>);
    static_assert(std::is_convertible_v<A, std::default_accessor<const int>>);
    constexpr bool check_access() {
        alignas(64) int data[2]{};
        A a{};
        a.access(data, 1) = 7;
        return data[1] == 7 && a.offset(data, 1) == data + 1;
    }
    static_assert(check_access());
    int main() {}
" FORGE_ALIGNED_ACCESSOR_FULL)
_forge_check_native_declaration("
    #include <mdspan>
    #ifndef __cpp_lib_aligned_accessor
    template<template<class, std::size_t> class> struct accepts_accessor {};
    using probe = accepts_accessor<std::aligned_accessor>;
    #endif
    int main() {}
" FORGE_ALIGNED_ACCESSOR_PARTIAL)
_forge_decide("std::aligned_accessor" ALIGNED_ACCESSOR
    FORGE_ALIGNED_ACCESSOR_FULL FORGE_ALIGNED_ACCESSOR_PARTIAL NO_FORCE)
