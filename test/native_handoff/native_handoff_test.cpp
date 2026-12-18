// Native handoff test.
//
// This translation unit pulls in every Forge backport wrapper that injects into
// namespace std through forge::std
// when available, and exercises each public API. Its purpose is to catch ODR /
// redefinition regressions in the "seamless injection" handshake:
//
//   * On a toolchain WITHOUT native support, forge.cmake injects the backports
//     and this TU compiles against them.
//   * On a toolchain WITH (even partial) native support, forge.cmake defines the
//     FORGE_HAS_NATIVE_* macros so the wrappers stand aside; this TU must then
//     compile against the NATIVE declarations with no redefinition errors.
//
// A regression that injects a backport on top of partial native declarations
// fails here at compile time.

#include <simd>
#include <execution>
#include <concepts>
#include <numeric>
#include <functional>
#include <optional>
#include <memory_resource>
#include <memory>
#if __has_include(<inplace_vector>)
#  include <inplace_vector>
#endif
#include <ranges>
#include <tuple>
#include <type_traits>

#if __has_include(<hive>)
#  include <hive>
#endif

#if !defined(FORGE_NO_BASE_MDSPAN) && __has_include(<mdspan>)
#  include <mdspan>
#endif

#include <gtest/gtest.h>

template<class Left, class Right>
concept native_handoff_mapping_equality = requires(
    const Left& left, const Right& right) {
    { left == right } -> std::convertible_to<bool>;
};

#if (defined(FORGE_HAS_NATIVE_FUNCTION_REF) || defined(FORGE_NO_FUNCTION_REF_BACKPORT)) && defined(FORGE_BACKPORT_FUNCTION_REF_HPP_INCLUDED)
#error "Forge must not inject function_ref on a native or unavailable surface"
#endif
#if defined(FORGE_HAS_NATIVE_DIMS) && defined(FORGE_BACKPORT_DIMS_HPP_INCLUDED)
#error "Forge must stand aside for native dims"
#endif
#if defined(FORGE_HAS_NATIVE_ALIGNED_ACCESSOR) && defined(FORGE_BACKPORT_ALIGNED_ACCESSOR_HPP_INCLUDED)
#error "Forge must stand aside for a native aligned_accessor"
#endif
#if defined(FORGE_HAS_NATIVE_IS_SUFFICIENTLY_ALIGNED) && defined(FORGE_BACKPORT_IS_SUFFICIENTLY_ALIGNED_HPP_INCLUDED)
#error "Forge must stand aside for a native alignment query"
#endif
#if defined(FORGE_HAS_NATIVE_INDIRECT) && defined(FORGE_BACKPORT_INDIRECT_HPP_INCLUDED)
#error "Forge must stand aside for native indirect"
#endif
#if defined(FORGE_HAS_NATIVE_POLYMORPHIC) && defined(FORGE_BACKPORT_POLYMORPHIC_HPP_INCLUDED)
#error "Forge must stand aside for native polymorphic"
#endif
#if defined(FORGE_HAS_NATIVE_SATURATION_ARITHMETIC) && defined(FORGE_BACKPORT_SATURATION_ARITHMETIC_HPP_INCLUDED)
#error "Forge must stand aside for native saturation arithmetic"
#endif
#if defined(FORGE_BACKPORT_SATURATION_ARITHMETIC_HPP_INCLUDED)
static_assert(std::saturating_cast<unsigned>(-1) == 0u);
#endif
#if defined(FORGE_HAS_NATIVE_OPTIONAL_REF) && defined(FORGE_BACKPORT_OPTIONAL_REF_HPP_INCLUDED)
#error "Forge must stand aside for a native reference optional"
#endif
#if defined(FORGE_HAS_NATIVE_INPLACE_VECTOR) && defined(FORGE_BACKPORT_INPLACE_VECTOR_HPP_INCLUDED)
#error "Forge must stand aside for a native inplace_vector"
#endif

#if defined(FORGE_HAS_NATIVE_RANGES_CONCAT) && defined(FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED)
#error Forge must stand aside for native concat.
#endif
#if defined(FORGE_BACKPORT_RANGES_CONCAT_HPP_INCLUDED)
static_assert([] {
    int a[2]{};
    return std::views::concat(a, a).reserve_hint() == 4;
}());
#endif

#if defined(FORGE_HAS_NATIVE_RANGES_CACHE_LATEST) && defined(FORGE_BACKPORT_RANGES_CACHE_LATEST_HPP_INCLUDED)
#error Forge must stand aside for native cache_latest.
#endif
#if defined(FORGE_BACKPORT_RANGES_CACHE_LATEST_HPP_INCLUDED)
static_assert([] {
    int a[]{2, 3};
    return (a | std::views::cache_latest).reserve_hint() == 2;
}());
#endif

#if defined(FORGE_HAS_NATIVE_RANGES_INDICES) && defined(FORGE_BACKPORT_RANGES_INDICES_HPP_INCLUDED)
#error Forge must stand aside for native indices.
#endif
#if defined(FORGE_BACKPORT_RANGES_INDICES_HPP_INCLUDED)
static_assert(std::views::indices(3u)[2] == 2u);
#endif

#if defined(FORGE_HAS_NATIVE_RANGES_AS_INPUT) && defined(FORGE_BACKPORT_RANGES_AS_INPUT_HPP_INCLUDED)
#error "Forge must stand aside for native as_input"
#endif
#if defined(FORGE_BACKPORT_RANGES_AS_INPUT_HPP_INCLUDED)
static_assert([] {
    int a[]{2, 3};
    return (a | std::views::as_input).reserve_hint() == 2;
}());
#endif

#if defined(FORGE_BACKPORT_INPLACE_VECTOR_HPP_INCLUDED)
TEST(NativeHandoff, InplaceVectorBackport) {
    std::inplace_vector<int, 1> values;
    std::optional<int&> item = values.try_push_back(9);
    ASSERT_TRUE(item);
    EXPECT_EQ(&*item, &values.front());
}
#endif

TEST(NativeHandoff, Simd) {
    std::simd::vec<float> v(2.0f);
    const auto sum = std::simd::reduce(v);
    EXPECT_GT(sum, 0.0f);
}

TEST(NativeHandoff, Senders) {
    auto result = std::this_thread::sync_wait(
        std::execution::just(21)
        | std::execution::then([](int x) { return x * 2; }));
    ASSERT_TRUE(result.has_value());
    EXPECT_EQ(std::get<0>(*result), 42);
}

#if defined(FORGE_BACKPORT_HIVE_HPP_INCLUDED)
TEST(NativeHandoff, HiveBackport) {
    std::hive<int> values;
    auto it = values.insert(42);
    EXPECT_EQ(values.get_iterator(std::addressof(*it)), it);
    EXPECT_EQ(*it, 42);
}
#endif

#if !defined(FORGE_NO_BASE_MDSPAN) && defined(__cpp_lib_mdspan)
TEST(NativeHandoff, Submdspan) {
    int data[12]{};
    std::mdspan<int, std::extents<int, 3, 4>> m(data);
    auto row = std::submdspan(m, 1, std::full_extent);
    auto sub_ext = std::subextents(m.extents(), std::full_extent, std::range_slice{0, 4, 2});
    auto canonical = std::canonical_slices(m.extents(), std::full_extent, std::range_slice{0, 4, 2});
    using extent_slice_t = std::extent_slice<int, int, int>;
    using range_slice_t = std::range_slice<int, int>;
    using left_padded_t = std::layout_left_padded<8>::mapping<std::extents<int, 3, 4>>;
    using right_padded_t = std::layout_right_padded<8>::mapping<std::extents<int, 3, 4>>;
    using left_compact_t = std::layout_left::mapping<std::extents<int, 3, 4>>;
    using right_compact_t = std::layout_right::mapping<std::extents<int, 3, 4>>;
    using strided_t = std::layout_stride::mapping<std::extents<int, 3, 4>>;
    static_assert(std::is_convertible_v<left_padded_t, left_compact_t>);
    static_assert(std::is_convertible_v<right_padded_t, right_compact_t>);
    static_assert(std::is_convertible_v<left_padded_t, strided_t>);
    static_assert(std::is_convertible_v<right_padded_t, strided_t>);
    static_assert(!native_handoff_mapping_equality<
                  left_padded_t, right_padded_t>);
    EXPECT_EQ(row.extent(0), 4);
    EXPECT_EQ(sub_ext.extent(1), 2);
    EXPECT_EQ(std::tuple_size_v<decltype(canonical)>, 2u);
    EXPECT_EQ((left_padded_t{std::extents<int, 3, 4>{}, 8}.stride(1)), 8);
    EXPECT_EQ((right_padded_t{std::extents<int, 3, 4>{}, 8}.stride(0)), 8);
    (void)sizeof(extent_slice_t);
    (void)sizeof(range_slice_t);
}
#endif

#if !defined(FORGE_NO_BASE_MDSPAN) && defined(__cpp_lib_mdspan) && __has_include(<linalg>)
#  include <linalg>
TEST(NativeHandoff, Linalg) {
    double data[3] = {3.0, 4.0, 0.0};
    std::mdspan<double, std::extents<int, 3>> v(data);
    EXPECT_DOUBLE_EQ(std::linalg::vector_two_norm(v), 5.0);
}
#endif
