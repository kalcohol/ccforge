#include <execution>
#include <linalg>
#include <mdspan>
#include <numeric>
#include <ranges>
#include <simd>

#if !defined(FORGE_HAS_NATIVE_SATURATION_ARITHMETIC) || defined(FORGE_BACKPORT_SATURATION_ARITHMETIC_HPP_INCLUDED)
#error Forge must stand aside for partial saturation arithmetic.
#endif

#if defined(EXPECT_LEGACY_WRAPPER)
#include <functional>
#if !defined(FORGE_NO_FUNCTION_REF_BACKPORT) || defined(FORGE_BACKPORT_FUNCTION_REF_HPP_INCLUDED)
#error The shared shadow root must not inject function_ref over a legacy constant_wrapper.
#endif
#endif

#if defined(EXPECT_NO_FROM_RANGE)
#include <inplace_vector>
#if !defined(FORGE_NO_INPLACE_VECTOR_BACKPORT) || defined(FORGE_BACKPORT_INPLACE_VECTOR_HPP_INCLUDED)
#error The shared shadow root must not inject inplace_vector without from_range.
#endif
#endif

#if !defined(FORGE_HAS_NATIVE_RANGES_CONCAT) || defined(FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED)
#error A class, adaptor or macro must each suppress the concat backport.
#endif

#if defined(FORGE_BACKPORT_RANGES_CACHE_LATEST_HPP_INCLUDED)
#error Partial declarations or a missing closure must suppress the cache_latest backport.
#elif defined(EXPECT_NO_FROM_RANGE)
#  if !defined(FORGE_NO_RANGES_CACHE_LATEST_BACKPORT)
#    error A missing C++23 closure must disable cache_latest.
#  endif
#elif !defined(FORGE_HAS_NATIVE_RANGES_CACHE_LATEST)
#error A partial cache_latest surface must make Forge stand aside.
#endif

#if !defined(FORGE_HAS_NATIVE_RANGES_INDICES) || defined(FORGE_BACKPORT_RANGES_INDICES_HPP_INCLUDED)
#error A partial indices surface must make Forge stand aside.
#endif

#if defined(FORGE_BACKPORT_RANGES_AS_INPUT_HPP_INCLUDED)
#error A partial declaration or unavailable closure must suppress the as_input backport.
#elif defined(EXPECT_NO_FROM_RANGE)
#  if !defined(FORGE_NO_RANGES_AS_INPUT_BACKPORT)
#    error A missing C++23 closure must disable as_input.
#  endif
#elif !defined(FORGE_HAS_NATIVE_RANGES_AS_INPUT)
#error A partial as_input surface must make Forge stand aside.
#endif

#if !defined(FORGE_HAS_NATIVE_SIMD)
#error A partial std::simd root must make Forge stand aside.
#endif
#if !defined(FORGE_HAS_NATIVE_MDSPAN_PADDED_LAYOUTS)
#error A partial padded-layout root must make Forge stand aside.
#endif
#if !defined(FORGE_HAS_NATIVE_SUBMDSPAN)
#error A partial std::submdspan root must make Forge stand aside.
#endif
#if !defined(FORGE_HAS_NATIVE_LINALG)
#error A partial std::linalg root must make Forge stand aside.
#endif
#if !defined(FORGE_HAS_NATIVE_SENDERS)
#error A partial std::execution root must make Forge stand aside.
#endif

#if defined(FORGE_BACKPORT_SIMD_HPP_INCLUDED)
#error Forge must not inject std::simd over a partial native surface.
#endif
#if defined(FORGE_BACKPORT_LINALG_HPP_INCLUDED)
#error Forge must not inject std::linalg over a partial native surface.
#endif

int main() {
    return 0;
}
