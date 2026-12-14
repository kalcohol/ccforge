// Runtime tests for std::submdspan
// Tests correctness of submdspan with layout_left, layout_right, layout_stride,
// padded layouts, and current-draft range slice spellings.

#include <mdspan>
#include <array>
#include <complex>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <tuple>
#include <type_traits>
#include <gtest/gtest.h>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Fill a contiguous buffer with sequential integers starting at 0
template<std::size_t N>
auto make_data() {
    std::array<int, N> d{};
    for (int i = 0; i < (int)N; ++i) d[i] = i;
    return d;
}

template<class Left, class Right>
concept equality_comparable_mappings = requires(
    const Left& left, const Right& right) {
    { left == right } -> std::convertible_to<bool>;
};

struct aggregate_bounds {
    int first;
    int last;
};

template<bool AlsoIndex>
struct convertible_full_slice {
    constexpr operator std::full_extent_t() const noexcept { return std::full_extent; }
    constexpr operator int() const noexcept requires AlsoIndex { return 1; }
};

struct counted_full_slice {
    int* full_conversions;
    int* index_conversions;
    operator std::full_extent_t() && noexcept {
        ++*full_conversions;
        return std::full_extent;
    }
    operator int() && noexcept {
        ++*index_conversions;
        return 1;
    }
};

TEST(SubmdspanTest, FullExtentConversionIsEvaluatedExactlyOnce) {
    int full_conversions = 0;
    int index_conversions = 0;
    std::array<int, 3> data{1, 2, 3};
    std::mdspan source(data.data(), std::extents<int, 3>{});
    auto full = std::submdspan(source, counted_full_slice{&full_conversions, &index_conversions});
    EXPECT_EQ(full.extent(0), 3);
    EXPECT_EQ(full_conversions, 1);
    EXPECT_EQ(index_conversions, 0);
}

TEST(SubmdspanTest, ConvertibleFullExtentPrecedesIndexConversion) {
    using extents = std::extents<int, 3>;
    static_assert(std::is_same_v<decltype(std::canonical_slices(extents{},
        convertible_full_slice<true>{})), std::tuple<std::full_extent_t>>);
    static_assert(std::is_same_v<decltype(std::canonical_slices(extents{},
        convertible_full_slice<false>{})), std::tuple<std::full_extent_t>>);
    std::array<int, 3> data{1, 2, 3};
    std::mdspan source(data.data(), extents{});
    auto full = std::submdspan(source, convertible_full_slice<true>{});
    EXPECT_EQ(full.extent(0), 3);
    EXPECT_EQ(full.data_handle(), source.data_handle());
    auto scalar = std::submdspan(source, 1);
    EXPECT_EQ(scalar[], 2);
}

namespace {

struct member_value_index {
    int value;
    constexpr operator int() const noexcept { return value; }
};

struct mutable_static_value_index {
    inline static int value = 1;
    int index;
    constexpr operator int() const noexcept { return index; }
};

struct nonconstexpr_conversion_index {
    static constexpr int value = 0;
    int index;
    operator int() const noexcept { return index; }
    friend constexpr bool operator==(nonconstexpr_conversion_index i, int v) {
        return i.index == v;
    }
};

struct nonconstexpr_equality_index {
    static constexpr int value = 0;
    int index;
    constexpr operator int() const noexcept { return index; }
    friend bool operator==(nonconstexpr_equality_index i, int v) {
        return i.index == v;
    }
};

struct mismatched_constant_index {
    static constexpr int value = 1;
    int index = 2;
    constexpr operator int() const noexcept { return index; }
};

struct misleading_equality_index {
    static constexpr int value = 1;
    int index = 2;
    constexpr operator int() const noexcept { return index; }
    friend constexpr bool operator==(misleading_equality_index, int) {
        return true;
    }
};

struct boolean_value_index {
    static constexpr bool value = false;
    int index;
    constexpr operator int() const noexcept { return index; }
};

struct floating_value_index {
    static constexpr double value = 0.0;
    int index;
    constexpr operator int() const noexcept { return index; }
};

struct function_value_index {
    static constexpr int value() noexcept { return 0; }
    int index;
    constexpr operator int() const noexcept { return index; }
};

struct ordinary_index {
    int index;
    constexpr operator int() const noexcept { return index; }
};

struct rvalue_index {
    int index;
    constexpr operator int() && noexcept { return index; }
};

struct movable_bound {
    int index;
    explicit movable_bound(int i) : index(i) {}
    movable_bound(const movable_bound&) = delete;
    movable_bound(movable_bound&&) = default;
    operator int() const noexcept { return index; }
};

struct valid_constant_index {
    static constexpr int value = 2;
    constexpr operator int() const noexcept { return value; }
};

template<auto Value>
struct typed_constant_index {
    using value_type = decltype(Value);
    static constexpr value_type value = Value;
    constexpr operator value_type() const noexcept { return value; }
};

struct out_of_range_nonconstant_index {
    static constexpr unsigned value = 256;
    int index = 2;
    constexpr operator int() const noexcept { return index; }
};

template<class Index>
void check_runtime_index(Index index, int expected) {
    using extents_t = std::extents<int, 3, 4>;
    auto slices = std::canonical_slices(extents_t{}, index, std::full_extent);
    static_assert(std::is_same_v<std::tuple_element_t<0, decltype(slices)>, int>);
    EXPECT_EQ(std::get<0>(slices), expected);

    auto extents = std::subextents(extents_t{}, index, std::full_extent);
    static_assert(decltype(extents)::rank() == 1);
    static_assert(decltype(extents)::static_extent(0) == 4);
    EXPECT_EQ(extents.extent(0), 4);

    auto data = make_data<12>();
    std::mdspan<int, extents_t> source(data.data());
    auto row = std::submdspan(source, index, std::full_extent);
    static_assert(std::is_same_v<typename decltype(row)::layout_type,
                                 std::layout_right>);
    EXPECT_EQ(row.data_handle(), data.data() + expected * 4);
    EXPECT_EQ(row[3], expected * 4 + 3);
}

template<class Constant, int Expected>
void check_constant_index() {
    using extents_t = std::extents<int, 3, 4>;
    constexpr auto slices = std::canonical_slices(
        extents_t{}, Constant{}, std::full_extent);
    using slices_t = std::remove_cvref_t<decltype(slices)>;
    static_assert(std::is_same_v<std::tuple_element_t<0, slices_t>,
                                 std::constant_wrapper<Expected>>);
    static_assert(std::get<0>(slices) == Expected);

    auto data = make_data<12>();
    std::mdspan<int, extents_t> source(data.data());
    auto row = std::submdspan(source, Constant{}, std::full_extent);
    static_assert(decltype(row)::rank() == 1);
    static_assert(decltype(row)::static_extent(0) == 4);
    EXPECT_EQ(row.data_handle(), data.data() + Expected * 4);
    EXPECT_EQ(row[3], Expected * 4 + 3);
}

template<class Slice>
void check_static_empty_range(Slice slice) {
    using source_extents_t = std::extents<int, 8>;
    auto slices = std::canonical_slices(source_extents_t{}, slice);
    using canonical_t = std::tuple_element_t<0, decltype(slices)>;
    static_assert(std::is_same_v<canonical_t, std::extent_slice<
        std::constant_wrapper<2>, std::constant_wrapper<0>, std::constant_wrapper<1>>>);
    EXPECT_EQ(std::get<0>(slices).offset, 2);
    EXPECT_EQ(std::get<0>(slices).extent, 0);
    EXPECT_EQ(std::get<0>(slices).stride, 1);

    auto extents = std::subextents(source_extents_t{}, slice);
    static_assert(std::is_same_v<decltype(extents), std::extents<int, 0>>);
    EXPECT_EQ(extents.extent(0), 0);

    auto data = make_data<8>();
    std::mdspan<int, source_extents_t, std::layout_left> left(data.data());
    std::mdspan<int, source_extents_t, std::layout_right> right(data.data());
    auto left_sub = std::submdspan(left, slice);
    auto right_sub = std::submdspan(right, slice);
    static_assert(std::is_same_v<typename decltype(left_sub)::layout_type, std::layout_left>);
    static_assert(std::is_same_v<typename decltype(right_sub)::layout_type, std::layout_right>);
    static_assert(std::is_same_v<typename decltype(left_sub)::extents_type, std::extents<int, 0>>);
    static_assert(std::is_same_v<typename decltype(right_sub)::extents_type, std::extents<int, 0>>);
    EXPECT_EQ(left_sub.extent(0), 0);
    EXPECT_EQ(right_sub.extent(0), 0);
    EXPECT_EQ(left_sub.mapping().stride(0), 1);
    EXPECT_EQ(right_sub.mapping().stride(0), 1);
    EXPECT_EQ(left_sub.mapping().required_span_size(), 0);
    EXPECT_EQ(right_sub.mapping().required_span_size(), 0);
    EXPECT_EQ(left_sub.data_handle(), data.data() + 2);
    EXPECT_EQ(right_sub.data_handle(), data.data() + 2);
}

template<class ExpectedStride, class Slice>
void check_dynamic_empty_range(Slice slice, int expected_stride) {
    using source_extents_t = std::extents<int, 8>;
    auto slices = std::canonical_slices(source_extents_t{}, slice);
    using canonical_t = std::tuple_element_t<0, decltype(slices)>;
    static_assert(std::is_same_v<canonical_t, std::extent_slice<int, int, ExpectedStride>>);
    EXPECT_EQ(std::get<0>(slices).offset, 2);
    EXPECT_EQ(std::get<0>(slices).extent, 0);
    EXPECT_EQ(std::get<0>(slices).stride, expected_stride);

    auto extents = std::subextents(source_extents_t{}, slice);
    static_assert(std::is_same_v<decltype(extents), std::dextents<int, 1>>);
    EXPECT_EQ(extents.extent(0), 0);

    auto data = make_data<8>();
    std::mdspan<int, source_extents_t, std::layout_left> left(data.data());
    std::mdspan<int, source_extents_t, std::layout_right> right(data.data());
    auto left_sub = std::submdspan(left, slice);
    auto right_sub = std::submdspan(right, slice);
    constexpr bool unit_stride = std::is_same_v<ExpectedStride, std::constant_wrapper<1>>;
    static_assert(std::is_same_v<typename decltype(left_sub)::layout_type,
        std::conditional_t<unit_stride, std::layout_left, std::layout_stride>>);
    static_assert(std::is_same_v<typename decltype(right_sub)::layout_type,
        std::conditional_t<unit_stride, std::layout_right, std::layout_stride>>);
    static_assert(std::is_same_v<typename decltype(left_sub)::extents_type, std::dextents<int, 1>>);
    static_assert(std::is_same_v<typename decltype(right_sub)::extents_type, std::dextents<int, 1>>);
    EXPECT_EQ(left_sub.extent(0), 0);
    EXPECT_EQ(right_sub.extent(0), 0);
    EXPECT_EQ(left_sub.mapping().stride(0), 1);
    EXPECT_EQ(right_sub.mapping().stride(0), 1);
    EXPECT_EQ(left_sub.mapping().required_span_size(), 0);
    EXPECT_EQ(right_sub.mapping().required_span_size(), 0);
    EXPECT_EQ(left_sub.data_handle(), data.data() + 2);
    EXPECT_EQ(right_sub.data_handle(), data.data() + 2);
}

} // namespace

TEST(SubmdspanTest, CanonicalizesIndexAndBoundRvalues) {
    check_runtime_index(rvalue_index{2}, 2);
    using shape = std::extents<int, 5>;
    constexpr auto slices = std::canonical_slices(
        shape{}, std::pair{rvalue_index{1}, rvalue_index{4}});
    static_assert(std::get<0>(slices).offset == 1);
    static_assert(std::get<0>(slices).extent == 3);
    static_assert(std::subextents(shape{}, std::array{rvalue_index{1}, rvalue_index{4}})
                      .extent(0) == 3);
    static_assert(std::subextents(shape{}, std::complex<double>{1, 4}).extent(0) == 3);

    // A reference tuple is copyable even if its individual bounds are not.
    movable_bound first(1), last(4);
    auto data = make_data<5>();
    auto view = std::submdspan(std::mdspan(data.data(), shape{}), std::tie(first, last));
    EXPECT_EQ(view.extent(0), 3);
    EXPECT_EQ(view.data_handle(), data.data() + 1);
}

TEST(SubmdspanIntegralConstantLike, NonStaticValueUsesRuntimeIndex) {
    check_runtime_index(member_value_index{1}, 1);
    check_runtime_index(member_value_index{2}, 2);
}

TEST(SubmdspanIntegralConstantLike, MalformedConstantsUseRuntimeIndex) {
    check_runtime_index(mutable_static_value_index{2}, 2);
    check_runtime_index(nonconstexpr_conversion_index{2}, 2);
    check_runtime_index(nonconstexpr_equality_index{2}, 2);
    check_runtime_index(mismatched_constant_index{}, 2);
    check_runtime_index(misleading_equality_index{}, 2);
    check_runtime_index(boolean_value_index{2}, 2);
    check_runtime_index(floating_value_index{2}, 2);
    check_runtime_index(function_value_index{2}, 2);
}

TEST(SubmdspanIntegralConstantLike, ValidConstantsStayStatic) {
    check_constant_index<std::integral_constant<int, 1>, 1>();
    check_constant_index<std::integral_constant<unsigned, 2>, 2>();
    check_constant_index<std::constant_wrapper<2zu>, 2>();
    check_constant_index<valid_constant_index, 2>();
}

TEST(SubmdspanIntegralConstantLike, CharacterConstantsStayStatic) {
    check_constant_index<std::constant_wrapper<char{2}>, 2>();
    check_constant_index<std::constant_wrapper<wchar_t{2}>, 2>();
    check_constant_index<std::constant_wrapper<char8_t{2}>, 2>();
    check_constant_index<std::constant_wrapper<char16_t{2}>, 2>();
    check_constant_index<std::constant_wrapper<char32_t{2}>, 2>();
    check_constant_index<std::integral_constant<signed char, 2>, 2>();
    check_constant_index<std::integral_constant<unsigned char, 2>, 2>();
    check_constant_index<std::integral_constant<char16_t, 2>, 2>();
    check_constant_index<typed_constant_index<char32_t{2}>, 2>();
}

TEST(SubmdspanIntegralConstantLike, RepresentableBoundariesPreserveCanonicalTypes) {
    auto check = []<class Index, class Constant, Index Expected>() {
        constexpr std::dextents<Index, 1> source(Expected);
        constexpr auto range = std::range_slice{std::cw<0>, Constant{}, std::cw<1>};
        constexpr auto slices = std::canonical_slices(source, range);
        using canonical_t = std::tuple_element_t<0, std::remove_cvref_t<decltype(slices)>>;
        static_assert(std::is_same_v<canonical_t, std::extent_slice<
            std::constant_wrapper<Index(0)>, std::constant_wrapper<Expected>,
            std::constant_wrapper<Index(1)>>>);
        EXPECT_EQ(std::get<0>(slices).offset, 0);
        EXPECT_EQ(std::get<0>(slices).extent, Expected);
        EXPECT_EQ(std::get<0>(slices).stride, 1);

        constexpr auto extents = std::subextents(source, range);
        static_assert(std::is_same_v<std::remove_cvref_t<decltype(extents)>,
            std::extents<Index, static_cast<std::size_t>(Expected)>>);
        EXPECT_EQ(extents.extent(0), Expected);
    };
    check.template operator()<std::int8_t, std::constant_wrapper<0u>, 0>();
    check.template operator()<std::uint8_t, std::integral_constant<int, 0>, 0>();
    check.template operator()<std::int8_t, std::constant_wrapper<127u>, 127>();
    check.template operator()<std::uint8_t, std::integral_constant<int, 255>, 255>();
    check.template operator()<std::int16_t, typed_constant_index<32767u>, 32767>();
    check.template operator()<std::uint16_t,
        std::constant_wrapper<char16_t{65535}>, 65535>();
    check.template operator()<std::int32_t,
        typed_constant_index<std::numeric_limits<std::uint16_t>::max()>, 65535>();
    check.template operator()<std::uint32_t,
        std::constant_wrapper<std::numeric_limits<std::int16_t>::max()>, 32767>();
}

TEST(SubmdspanIntegralConstantLike, NonconstantIndicesKeepRuntimePreconditions) {
    auto check = [](auto index) {
        const std::dextents<std::uint8_t, 1> source(4);
        const auto slices = std::canonical_slices(source, index);
        static_assert(std::is_same_v<
            std::tuple_element_t<0, std::remove_cvref_t<decltype(slices)>>, std::uint8_t>);
        EXPECT_EQ(std::get<0>(slices), 2);
    };
    check(ordinary_index{2});
    check(member_value_index{2});
    check(out_of_range_nonconstant_index{});
}

TEST(SubmdspanIntegralConstantLike, SignedMinimumStrideIsRepresentableForStaticEmptyRanges) {
    constexpr std::dextents<std::int8_t, 1> source(4);
    constexpr auto range = std::range_slice{std::cw<2>, std::cw<2>, std::cw<-128>};
    constexpr auto slices = std::canonical_slices(source, range);
    using canonical_t = std::tuple_element_t<0, std::remove_cvref_t<decltype(slices)>>;
    static_assert(std::is_same_v<canonical_t, std::extent_slice<
        std::constant_wrapper<std::int8_t(2)>, std::constant_wrapper<std::int8_t(0)>,
        std::constant_wrapper<std::int8_t(1)>>>);
    EXPECT_EQ(std::get<0>(slices).offset, 2);
    EXPECT_EQ(std::get<0>(slices).extent, 0);
    EXPECT_EQ(std::get<0>(slices).stride, 1);
    constexpr auto extents = std::subextents(source, range);
    static_assert(std::is_same_v<std::remove_cvref_t<decltype(extents)>,
        std::extents<std::int8_t, 0>>);
    EXPECT_EQ(extents.extent(0), 0);
}

TEST(SubmdspanIntegralConstantLike, OrdinaryIndicesRemainCompatible) {
    check_runtime_index(1, 1);
    check_runtime_index(2u, 2);
    check_runtime_index(ordinary_index{2}, 2);
}

TEST(SubmdspanRangeCanonicalization, StaticExtentWrappersKeepIndexType) {
    auto check = []<class Index>() {
        using source_extents_t = std::extents<Index, 8>;
        constexpr Index direct_extent = Index(3);
        using direct_wrapper = std::constant_wrapper<direct_extent, Index>;
        static_assert(std::is_same_v<typename direct_wrapper::value_type, Index>);
        static_assert(direct_wrapper::value == Index(3));

        constexpr auto empty_slice = std::range_slice{std::cw<2>, std::cw<2>, std::cw<3>};
        constexpr auto empty = std::canonical_slices(source_extents_t{}, empty_slice);
        using empty_t = std::tuple_element_t<0, std::remove_cvref_t<decltype(empty)>>;
        static_assert(std::is_same_v<empty_t, std::extent_slice<
            std::constant_wrapper<Index(2)>, std::constant_wrapper<Index(0)>,
            std::constant_wrapper<Index(1)>>>);
        static_assert(std::get<0>(empty).extent == Index(0));
        EXPECT_EQ(std::get<0>(empty).offset, Index(2));
        EXPECT_EQ(std::get<0>(empty).extent, Index(0));
        EXPECT_EQ(std::get<0>(empty).stride, Index(1));
        constexpr auto empty_extents = std::subextents(source_extents_t{}, empty_slice);
        static_assert(std::is_same_v<std::remove_cvref_t<decltype(empty_extents)>,
                                     std::extents<Index, 0>>);
        EXPECT_EQ(empty_extents.extent(0), Index(0));

        constexpr auto nonempty_slice = std::range_slice{std::cw<1>, std::cw<8>, std::cw<3>};
        constexpr auto nonempty = std::canonical_slices(source_extents_t{}, nonempty_slice);
        using nonempty_t = std::tuple_element_t<0, std::remove_cvref_t<decltype(nonempty)>>;
        static_assert(std::is_same_v<nonempty_t, std::extent_slice<
            std::constant_wrapper<Index(1)>, std::constant_wrapper<Index(3)>,
            std::constant_wrapper<Index(3)>>>);
        static_assert(std::get<0>(nonempty).extent == Index(3));
        EXPECT_EQ(std::get<0>(nonempty).offset, Index(1));
        EXPECT_EQ(std::get<0>(nonempty).extent, Index(3));
        EXPECT_EQ(std::get<0>(nonempty).stride, Index(3));
        constexpr auto nonempty_extents = std::subextents(source_extents_t{}, nonempty_slice);
        static_assert(std::is_same_v<std::remove_cvref_t<decltype(nonempty_extents)>,
                                     std::extents<Index, 3>>);
        EXPECT_EQ(nonempty_extents.extent(0), Index(3));
    };
    check.template operator()<int>();
    check.template operator()<std::size_t>();
    check.template operator()<std::int8_t>();
    check.template operator()<std::uint8_t>();
}

TEST(SubmdspanRangeCanonicalization, DynamicExtentControlsKeepIndexType) {
    auto check = []<class Index>() {
        using source_extents_t = std::extents<Index, 8>;
        auto check_bounds = [](Index first, Index last, Index expected_extent,
                               Index expected_stride) {
            const auto slice = std::range_slice{first, last, Index(3)};
            const auto slices = std::canonical_slices(source_extents_t{}, slice);
            using canonical_t = std::tuple_element_t<0,
                std::remove_cvref_t<decltype(slices)>>;
            static_assert(std::is_same_v<canonical_t, std::extent_slice<Index, Index, Index>>);
            EXPECT_EQ(std::get<0>(slices).offset, first);
            EXPECT_EQ(std::get<0>(slices).extent, expected_extent);
            EXPECT_EQ(std::get<0>(slices).stride, expected_stride);
            const auto extents = std::subextents(source_extents_t{}, slice);
            static_assert(std::is_same_v<std::remove_cvref_t<decltype(extents)>,
                                         std::dextents<Index, 1>>);
            EXPECT_EQ(extents.extent(0), expected_extent);
        };
        check_bounds(Index(2), Index(2), Index(0), Index(1));
        check_bounds(Index(1), Index(8), Index(3), Index(3));
    };
    check.template operator()<int>();
    check.template operator()<std::size_t>();
    check.template operator()<std::int8_t>();
    check.template operator()<std::uint8_t>();
}

TEST(SubmdspanRangeCanonicalization, StaticEmptyRangesUseConstantUnitStride) {
    check_static_empty_range(std::range_slice{std::cw<2>, std::cw<2>, std::cw<3>});
    check_static_empty_range(std::range_slice{std::cw<2>, std::cw<2>, std::cw<0>});
    check_static_empty_range(std::range_slice{std::cw<2>, std::cw<2>, 3});
    check_static_empty_range(std::range_slice{std::cw<2>, std::cw<2>, 0});
    check_static_empty_range(std::range_slice{std::cw<2>, std::cw<2>, -1});
    check_static_empty_range(std::range_slice{
        std::integral_constant<int, 2>{}, std::integral_constant<unsigned, 2>{},
        std::integral_constant<int, 0>{}});
}

TEST(SubmdspanRangeCanonicalization, StaticEmptyPairRangesKeepStaticExtents) {
    check_static_empty_range(std::pair{std::cw<2>, std::cw<2>});
    check_static_empty_range(std::pair{
        std::integral_constant<int, 2>{}, std::integral_constant<unsigned, 2>{}});
}

TEST(SubmdspanRangeCanonicalization, DynamicEmptyRangesNormalizeDynamicStride) {
    check_dynamic_empty_range<int>(std::range_slice{2, 2, 5}, 1);
    check_dynamic_empty_range<int>(std::range_slice{2, 2, 0}, 1);
    check_dynamic_empty_range<int>(std::range_slice{2, 2, -1}, 1);
}

TEST(SubmdspanRangeCanonicalization, DynamicEmptyRangesRetainConstantStride) {
    check_dynamic_empty_range<std::constant_wrapper<3>>(
        std::range_slice{2, 2, std::cw<3>}, 3);
    check_dynamic_empty_range<std::constant_wrapper<3>>(
        std::range_slice{2, 2, std::integral_constant<int, 3>{}}, 3);
    check_dynamic_empty_range<std::constant_wrapper<1>>(
        std::range_slice{2, 2}, 1);
}

TEST(SubmdspanRangeCanonicalization, NonemptyRangesPreserveCountAndStrideCategories) {
    using source_extents_t = std::extents<int, 8>;
    constexpr auto static_slice = std::range_slice{std::cw<1>, std::cw<8>, std::cw<3>};
    constexpr auto static_slices = std::canonical_slices(source_extents_t{}, static_slice);
    using static_canonical_t = std::tuple_element_t<0, std::remove_cvref_t<decltype(static_slices)>>;
    static_assert(std::is_same_v<static_canonical_t, std::extent_slice<
        std::constant_wrapper<1>, std::constant_wrapper<3>, std::constant_wrapper<3>>>);
    static_assert(std::get<0>(static_slices).extent == 3);
    constexpr auto static_extents = std::subextents(source_extents_t{}, static_slice);
    static_assert(std::remove_cvref_t<decltype(static_extents)>::static_extent(0) == 3);

    auto dynamic_slices = std::canonical_slices(
        source_extents_t{}, std::range_slice{1, 8, std::cw<3>});
    using dynamic_canonical_t = std::tuple_element_t<0, decltype(dynamic_slices)>;
    static_assert(std::is_same_v<dynamic_canonical_t,
        std::extent_slice<int, int, std::constant_wrapper<3>>>);
    EXPECT_EQ(std::get<0>(dynamic_slices).extent, 3);
    EXPECT_EQ(std::get<0>(dynamic_slices).stride, 3);

    auto dynamic_stride_slices = std::canonical_slices(
        source_extents_t{}, std::range_slice{std::cw<1>, std::cw<8>, 3});
    using dynamic_stride_canonical_t = std::tuple_element_t<0, decltype(dynamic_stride_slices)>;
    static_assert(std::is_same_v<dynamic_stride_canonical_t,
        std::extent_slice<std::constant_wrapper<1>, int, int>>);
    EXPECT_EQ(std::get<0>(dynamic_stride_slices).extent, 3);
    EXPECT_EQ(std::get<0>(dynamic_stride_slices).stride, 3);

    auto data = make_data<8>();
    std::mdspan<int, source_extents_t, std::layout_left> left(data.data());
    std::mdspan<int, source_extents_t, std::layout_right> right(data.data());
    auto left_sub = std::submdspan(left, static_slice);
    auto right_sub = std::submdspan(right, static_slice);
    static_assert(std::is_same_v<typename decltype(left_sub)::layout_type, std::layout_stride>);
    static_assert(std::is_same_v<typename decltype(right_sub)::layout_type, std::layout_stride>);
    static_assert(std::is_same_v<typename decltype(left_sub)::extents_type, std::extents<int, 3>>);
    static_assert(std::is_same_v<typename decltype(right_sub)::extents_type, std::extents<int, 3>>);
    EXPECT_EQ(left_sub.mapping().stride(0), 3);
    EXPECT_EQ(right_sub.mapping().stride(0), 3);
    EXPECT_EQ(left_sub[0], 1);
    EXPECT_EQ(left_sub[2], 7);
    EXPECT_EQ(right_sub[0], 1);
    EXPECT_EQ(right_sub[2], 7);
}

// ---------------------------------------------------------------------------
// layout_right (default, row-major) tests
// ---------------------------------------------------------------------------

TEST(SubmdspanLayoutRight, IndexPlusFullExtent) {
    auto data = make_data<12>();
    // 3x4 row-major: m[i,j] = i*4 + j
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    auto row1 = std::submdspan(m, 1, std::full_extent);
    EXPECT_EQ(row1.rank(), 1u);
    EXPECT_EQ(row1.extent(0), 4u);
    EXPECT_EQ(row1[0], 4);
    EXPECT_EQ(row1[1], 5);
    EXPECT_EQ(row1[3], 7);
}

TEST(SubmdspanLayoutRight, FullExtentPreservesLayout) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    auto full = std::submdspan(m, std::full_extent, std::full_extent);
    EXPECT_EQ(full.rank(), 2u);
    EXPECT_EQ(full.extent(0), 3u);
    EXPECT_EQ(full.extent(1), 4u);
    // layout_right should be preserved
    EXPECT_TRUE((std::is_same_v<decltype(full)::layout_type, std::layout_right>));
    EXPECT_EQ((full[2, 3]), 11);
}

TEST(SubmdspanLayoutRight, PairRange) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // rows [0,2) = first 2 rows
    auto sub = std::submdspan(m, std::pair{0,2}, std::full_extent);
    EXPECT_EQ(sub.rank(), 2u);
    EXPECT_EQ(sub.extent(0), 2u);
    EXPECT_EQ(sub.extent(1), 4u);
    EXPECT_EQ((sub[0, 0]), 0);
    EXPECT_EQ((sub[1, 0]), 4);
    EXPECT_EQ((sub[1, 3]), 7);
}

TEST(SubmdspanLayoutRight, TupleRange) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // Use std::tuple as pair-like slice
    auto sub = std::submdspan(m, std::tuple{1, 3}, std::full_extent);
    EXPECT_EQ(sub.rank(), 2u);
    EXPECT_EQ(sub.extent(0), 2u);  // rows 1 and 2
    EXPECT_EQ((sub[0, 0]), 4);  // m[1,0]
    EXPECT_EQ((sub[1, 0]), 8);  // m[2,0]
}

TEST(SubmdspanLayoutRight, AggregatePairLikeRange) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    auto sub = std::submdspan(
        m, aggregate_bounds{1, 3}, std::full_extent);

    EXPECT_EQ(sub.extent(0), 2u);
    EXPECT_EQ(sub.extent(1), 4u);
    EXPECT_EQ((sub[0, 0]), 4);
    EXPECT_EQ((sub[1, 3]), 11);
}

TEST(SubmdspanLayoutRight, StridedSlice) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // current extent_slice: extent is the output count, selecting 0 and 2
    auto sub = std::submdspan(m, 0, std::extent_slice{0, 2, 2});
    EXPECT_EQ(sub.rank(), 1u);
    EXPECT_EQ(sub.extent(0), 2u);
    EXPECT_EQ(sub[0], 0);  // m[0,0]
    EXPECT_EQ(sub[1], 2);  // m[0,2]
}

TEST(SubmdspanLayoutRight, RangeSlice) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // range_slice{first=0, last=4, stride=2}: selects 0 and 2
    auto sub = std::submdspan(m, 0, std::range_slice{0, 4, 2});
    EXPECT_EQ(sub.rank(), 1u);
    EXPECT_EQ(sub.extent(0), 2u);
    EXPECT_EQ(sub[0], 0);
    EXPECT_EQ(sub[1], 2);
}

TEST(SubmdspanLayoutRight, ExtentSliceEmptyExtent) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // extent_slice with extent=0 → 0 elements
    auto sub = std::submdspan(m, 0, std::extent_slice{0, 0, 2});
    EXPECT_EQ(sub.rank(), 1u);
    EXPECT_EQ(sub.extent(0), 0u);
}

TEST(SubmdspanLayoutRight, AllIndexScalar) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // Both dimensions collapsed → rank-0 result
    auto s = std::submdspan(m, 1, 2);
    EXPECT_EQ(s.rank(), 0u);
    EXPECT_EQ(s[], 6);  // m[1,2] = 1*4+2 = 6
}

TEST(SubmdspanLayoutRight, GeneralStridedMapping) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>> m(data.data(), 3, 4);

    // Strided range on first dim + range on second → layout_stride result
    // range_slice{0, 3, 2} on rows: rows 0, 2
    auto sub = std::submdspan(m,
        std::range_slice{0, 3, 2},
        std::full_extent);
    EXPECT_EQ(sub.rank(), 2u);
    EXPECT_EQ(sub.extent(0), 2u);  // rows 0, 2
    EXPECT_EQ(sub.extent(1), 4u);
    EXPECT_EQ((sub[0, 0]), 0);   // m[0,0]
    EXPECT_EQ((sub[1, 0]), 8);   // m[2,0]
    EXPECT_EQ((sub[0, 3]), 3);   // m[0,3]
    EXPECT_EQ((sub[1, 3]), 11);  // m[2,3]
}

// ---------------------------------------------------------------------------
// layout_left (column-major) tests
// ---------------------------------------------------------------------------

TEST(SubmdspanLayoutLeft, FullExtentPreservesLayout) {
    auto data = make_data<12>();
    // 3x4 column-major: ml[i,j] = i + j*3
    std::mdspan<int, std::dextents<int,2>, std::layout_left> ml(data.data(), 3, 4);

    auto full = std::submdspan(ml, std::full_extent, std::full_extent);
    EXPECT_TRUE((std::is_same_v<decltype(full)::layout_type, std::layout_left>));
    EXPECT_EQ(full.rank(), 2u);
    EXPECT_EQ((full[1, 2]), 7);  // 1 + 2*3 = 7
}

TEST(SubmdspanLayoutLeft, FullExtentPlusIndex) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>, std::layout_left> ml(data.data(), 3, 4);

    // Column 0: indices 0, 1, 2
    auto col0 = std::submdspan(ml, std::full_extent, 0);
    EXPECT_EQ(col0.rank(), 1u);
    EXPECT_EQ(col0.extent(0), 3u);
    EXPECT_EQ(col0[0], 0);
    EXPECT_EQ(col0[1], 1);
    EXPECT_EQ(col0[2], 2);
}

TEST(SubmdspanLayoutLeft, IndexPlusFullExtent) {
    auto data = make_data<12>();
    std::mdspan<int, std::dextents<int,2>, std::layout_left> ml(data.data(), 3, 4);

    // Row 0 (col-major): ml[0,j] = j*3
    auto row0 = std::submdspan(ml, 0, std::full_extent);
    EXPECT_EQ(row0.rank(), 1u);
    EXPECT_EQ(row0.extent(0), 4u);
    EXPECT_EQ(row0[0], 0);   // ml[0,0] = 0
    EXPECT_EQ(row0[1], 3);   // ml[0,1] = 3
    EXPECT_EQ(row0[3], 9);   // ml[0,3] = 9
}

// ---------------------------------------------------------------------------
// layout_stride tests
// ---------------------------------------------------------------------------

TEST(SubmdspanLayoutStride, FromStridedMapping) {
    auto data = make_data<20>();
    // Create a strided layout manually: stride[0]=1, stride[1]=5 in 4x4 view
    std::array<int,2> strides{1, 5};
    std::mdspan<int, std::dextents<int,2>, std::layout_stride> ms(
        data.data(), std::layout_stride::mapping{std::dextents<int,2>{4,4}, strides});

    // ms[i,j] = i + j*5 (first 4 rows, first 4 cols)
    EXPECT_EQ((ms[0,0]), 0);
    EXPECT_EQ((ms[1,0]), 1);
    EXPECT_EQ((ms[0,1]), 5);

    auto sub = std::submdspan(ms, std::full_extent, std::full_extent);
    EXPECT_EQ(sub.rank(), 2u);
    EXPECT_EQ((sub[2,3]), 17);  // 2 + 3*5 = 17
}

TEST(SubmdspanLayoutStride, SupportsNarrowIndexTypes) {
    std::array<int, 20> data{};
    for (int i = 0; i < 20; ++i) {
        data[static_cast<std::size_t>(i)] = i;
    }
    using extents_t = std::dextents<short, 2>;
    std::mdspan<int, extents_t> source(data.data(), extents_t{4, 5});
    auto sub = std::submdspan(
        source, std::extent_slice{short{0}, short{2}, short{2}}, std::full_extent);

    static_assert(std::is_same_v<typename decltype(sub)::index_type, short>);
    static_assert(std::is_same_v<typename decltype(sub)::layout_type,
                                 std::layout_stride>);
    EXPECT_EQ(sub.extent(0), 2);
    EXPECT_EQ(sub.stride(0), 10);
    EXPECT_EQ(sub.stride(1), 1);
    EXPECT_EQ((sub[1, 4]), 14);
}

TEST(SubmdspanLayoutStride, SingletonExtentSliceKeepsSourceStride) {
    auto data = make_data<20>();
    using extents_t = std::extents<int, 8>;
    const std::array<int, 1> strides{2};
    std::mdspan<int, extents_t, std::layout_stride> source(
        data.data(),
        std::layout_stride::mapping<extents_t>(extents_t{}, strides));

    auto sub = std::submdspan(source, std::extent_slice{1, 1, 7});
    static_assert(std::is_same_v<
        typename decltype(sub)::layout_type, std::layout_stride>);
    EXPECT_EQ(sub.extent(0), 1);
    EXPECT_EQ(sub.mapping().stride(0), 2);
    EXPECT_EQ(sub[0], 2);
}

// ---------------------------------------------------------------------------
// Rank-3 test
// ---------------------------------------------------------------------------

TEST(SubmdspanRank3, SliceMiddleDimension) {
    auto data = make_data<24>();
    // 2x3x4 tensor, layout_right: t[i,j,k] = i*12 + j*4 + k
    std::mdspan<int, std::dextents<int,3>> t(data.data(), 2, 3, 4);

    // Fix j=1: submdspan(t, full_extent, 1, full_extent) → 2x4 slice
    auto s = std::submdspan(t, std::full_extent, 1, std::full_extent);
    EXPECT_EQ(s.rank(), 2u);
    EXPECT_EQ(s.extent(0), 2u);
    EXPECT_EQ(s.extent(1), 4u);
    EXPECT_EQ((s[0,0]), 4);   // t[0,1,0] = 0*12+1*4+0 = 4
    EXPECT_EQ((s[1,3]), 19);  // t[1,1,3] = 1*12+1*4+3 = 19
}

// ---------------------------------------------------------------------------
// padded layout tests
// ---------------------------------------------------------------------------

TEST(SubmdspanPaddedLayouts, LayoutLeftPaddedMapping) {
    using ext_t = std::extents<int, 3, 4>;
    std::layout_left_padded<8>::mapping<ext_t> map(ext_t{}, 8);

    EXPECT_EQ(map.stride(0), 1);
    EXPECT_EQ(map.stride(1), 8);
    EXPECT_EQ((map(2, 3)), 26);
    EXPECT_EQ(map.required_span_size(), 27);
    EXPECT_FALSE(map.is_exhaustive());
}

TEST(SubmdspanPaddedLayouts, LayoutRightPaddedMapping) {
    using ext_t = std::extents<int, 3, 4>;
    std::layout_right_padded<8>::mapping<ext_t> map(ext_t{}, 8);

    EXPECT_EQ(map.stride(0), 8);
    EXPECT_EQ(map.stride(1), 1);
    EXPECT_EQ((map(2, 3)), 19);
    EXPECT_EQ(map.required_span_size(), 20);
    EXPECT_FALSE(map.is_exhaustive());
}

TEST(SubmdspanPaddedLayouts, StaticZeroPaddingUsesUnpaddedStride) {
    using ext_t = std::extents<int, 3, 4>;
    using left_map_t = std::layout_left_padded<0>::mapping<ext_t>;
    using right_map_t = std::layout_right_padded<0>::mapping<ext_t>;

    left_map_t left{ext_t{}};
    right_map_t right{ext_t{}};

    EXPECT_EQ(left.stride(1), 3);
    EXPECT_EQ(left.required_span_size(), 12);
    EXPECT_TRUE(left.is_exhaustive());
    EXPECT_EQ(right.stride(0), 4);
    EXPECT_EQ(right.required_span_size(), 12);
    EXPECT_TRUE(right.is_exhaustive());
}

TEST(SubmdspanPaddedLayouts, StaticPaddedStrideControlsAlwaysExhaustive) {
    using left_ext_t = std::extents<int, 8, 2>;
    using right_ext_t = std::extents<int, 2, 8>;
    using left_map_t = std::layout_left_padded<4>::mapping<left_ext_t>;
    using right_map_t = std::layout_right_padded<4>::mapping<right_ext_t>;
    using dynamic_left_map_t = std::layout_left_padded<>::mapping<left_ext_t>;

    static_assert(left_map_t::is_always_exhaustive());
    static_assert(right_map_t::is_always_exhaustive());
    static_assert(!dynamic_left_map_t::is_always_exhaustive());

    left_map_t left{left_ext_t{}};
    right_map_t right{right_ext_t{}};
    EXPECT_EQ(left.stride(1), 8);
    EXPECT_TRUE(left.is_exhaustive());
    EXPECT_EQ(right.stride(0), 8);
    EXPECT_TRUE(right.is_exhaustive());
}

TEST(SubmdspanPaddedLayouts, OppositeRankTwoPaddedMappingIsNotConvertible) {
    using ext_t = std::extents<int, 3, 5>;
    using left_map_t = std::layout_left_padded<>::mapping<ext_t>;
    using right_map_t = std::layout_right_padded<4>::mapping<ext_t>;
    using rank1_t = std::extents<int, 5>;
    using left_rank1_t = std::layout_left_padded<>::mapping<rank1_t>;
    using right_rank1_t = std::layout_right_padded<4>::mapping<rank1_t>;

    static_assert(!std::is_constructible_v<left_map_t, right_map_t>);
    static_assert(std::is_constructible_v<left_rank1_t, right_rank1_t>);
}

TEST(SubmdspanPaddedLayouts, PaddedConversionsRequireCompatibleExtents) {
    using target_extents_t = std::extents<int, 3, 5>;
    using conflicting_extents_t = std::extents<int, 4, 5>;
    using rank1_extents_t = std::extents<int, 5>;
    using conflicting_rank1_extents_t = std::extents<int, 4>;

    using left_target_t =
        std::layout_left_padded<8>::mapping<target_extents_t>;
    using left_compatible_t =
        std::layout_left_padded<>::mapping<target_extents_t>;
    using left_conflicting_t =
        std::layout_left_padded<>::mapping<conflicting_extents_t>;
    using left_rank1_t =
        std::layout_left_padded<>::mapping<rank1_extents_t>;

    using right_target_t =
        std::layout_right_padded<8>::mapping<target_extents_t>;
    using right_compatible_t =
        std::layout_right_padded<>::mapping<target_extents_t>;
    using right_conflicting_t =
        std::layout_right_padded<>::mapping<conflicting_extents_t>;
    using right_rank1_t =
        std::layout_right_padded<>::mapping<rank1_extents_t>;

    using left_rank1_target_t =
        std::layout_left_padded<8>::mapping<rank1_extents_t>;
    using right_bad_rank1_t =
        std::layout_right_padded<>::mapping<conflicting_rank1_extents_t>;
    using right_rank1_target_t =
        std::layout_right_padded<8>::mapping<rank1_extents_t>;
    using left_bad_rank1_t =
        std::layout_left_padded<>::mapping<conflicting_rank1_extents_t>;
    using left_dynamic_target_t =
        std::layout_left_padded<>::mapping<target_extents_t>;
    using right_dynamic_target_t =
        std::layout_right_padded<>::mapping<target_extents_t>;
    using left_unpadded_rank1_t =
        std::layout_left::mapping<rank1_extents_t>;
    using right_unpadded_rank1_t =
        std::layout_right::mapping<rank1_extents_t>;
    using left_unpadded_rank2_t =
        std::layout_left::mapping<target_extents_t>;
    using right_unpadded_rank2_t =
        std::layout_right::mapping<target_extents_t>;
    using rank0_extents_t = std::extents<int>;
    using left_rank0_target_t =
        std::layout_left_padded<8>::mapping<rank0_extents_t>;
    using right_rank0_target_t =
        std::layout_right_padded<8>::mapping<rank0_extents_t>;
    using left_unpadded_rank0_t =
        std::layout_left::mapping<rank0_extents_t>;
    using right_unpadded_rank0_t =
        std::layout_right::mapping<rank0_extents_t>;

    static_assert(std::is_constructible_v<left_target_t, left_compatible_t>);
    static_assert(std::is_constructible_v<right_target_t, right_compatible_t>);
    static_assert(!std::is_constructible_v<left_target_t, left_conflicting_t>);
    static_assert(!std::is_constructible_v<right_target_t, right_conflicting_t>);
    static_assert(!std::is_constructible_v<left_target_t, left_rank1_t>);
    static_assert(!std::is_constructible_v<right_target_t, right_rank1_t>);
    static_assert(
        !std::is_constructible_v<left_rank1_target_t, right_bad_rank1_t>);
    static_assert(
        !std::is_constructible_v<right_rank1_target_t, left_bad_rank1_t>);
    static_assert(!std::is_convertible_v<left_compatible_t, left_target_t>);
    static_assert(!std::is_convertible_v<right_compatible_t, right_target_t>);
    static_assert(std::is_convertible_v<left_target_t, left_dynamic_target_t>);
    static_assert(std::is_convertible_v<right_target_t, right_dynamic_target_t>);
    static_assert(
        std::is_convertible_v<right_unpadded_rank1_t, left_rank1_target_t>);
    static_assert(
        std::is_convertible_v<left_unpadded_rank1_t, right_rank1_target_t>);
    static_assert(std::is_convertible_v<right_rank1_target_t, left_rank1_target_t>);
    static_assert(std::is_convertible_v<left_rank1_target_t, right_rank1_target_t>);
    static_assert(
        !std::is_constructible_v<left_target_t, right_unpadded_rank2_t>);
    static_assert(
        !std::is_constructible_v<right_target_t, left_unpadded_rank2_t>);
    static_assert(
        std::is_convertible_v<right_unpadded_rank0_t, left_rank0_target_t>);
    static_assert(
        std::is_convertible_v<left_unpadded_rank0_t, right_rank0_target_t>);

    left_rank1_target_t left_from_right =
        right_unpadded_rank1_t(rank1_extents_t{});
    right_rank1_target_t right_from_left =
        left_unpadded_rank1_t(rank1_extents_t{});
    EXPECT_EQ(left_from_right.extents().extent(0), 5);
    EXPECT_EQ(right_from_left.extents().extent(0), 5);
}

TEST(SubmdspanPaddedLayouts, ComparisonIsLimitedToTheSamePaddedLayoutFamily) {
    using rank3_t = std::extents<int, 2, 2, 2>;
    using rank2_t = std::extents<int, 2, 2>;
    using left_t = std::layout_left_padded<1>::mapping<rank3_t>;
    using left_dynamic_t =
        std::layout_left_padded<>::mapping<rank3_t>;
    using left_rank2_t = std::layout_left_padded<1>::mapping<rank2_t>;
    using right_t = std::layout_right_padded<1>::mapping<rank3_t>;

    static_assert(equality_comparable_mappings<left_t, left_dynamic_t>);
    static_assert(!equality_comparable_mappings<left_t, left_rank2_t>);
    static_assert(!equality_comparable_mappings<left_t, right_t>);

    left_t left(rank3_t{});
    left_dynamic_t equivalent(rank3_t{}, 1);
    EXPECT_EQ(left, equivalent);
}

TEST(SubmdspanPaddedLayouts, ConvertsToCompatibleUnpaddedMappings) {
    using extents_t = std::extents<int, 4, 4>;
    using left_padded_t =
        std::layout_left_padded<4>::mapping<extents_t>;
    using right_padded_t =
        std::layout_right_padded<4>::mapping<extents_t>;
    using left_t = std::layout_left::mapping<extents_t>;
    using right_t = std::layout_right::mapping<extents_t>;
    using stride_t = std::layout_stride::mapping<extents_t>;

    static_assert(std::is_convertible_v<left_padded_t, left_t>);
    static_assert(!std::is_convertible_v<left_padded_t, right_t>);
    static_assert(std::is_convertible_v<left_padded_t, stride_t>);
    static_assert(std::is_convertible_v<right_padded_t, right_t>);
    static_assert(!std::is_convertible_v<right_padded_t, left_t>);
    static_assert(std::is_convertible_v<right_padded_t, stride_t>);

    const left_padded_t left_padded(extents_t{});
    const left_t left = left_padded;
    const stride_t left_stride = left_padded;
    EXPECT_EQ(left.stride(0), 1);
    EXPECT_EQ(left.stride(1), 4);
    EXPECT_EQ(left_stride.stride(0), 1);
    EXPECT_EQ(left_stride.stride(1), 4);

    const right_padded_t right_padded(extents_t{});
    const right_t right = right_padded;
    const stride_t right_stride = right_padded;
    EXPECT_EQ(right.stride(0), 4);
    EXPECT_EQ(right.stride(1), 1);
    EXPECT_EQ(right_stride.stride(0), 4);
    EXPECT_EQ(right_stride.stride(1), 1);
}

TEST(SubmdspanPaddedLayouts, StaticConversionChecksUseTheRoundedStride) {
    using left_extents_t = std::extents<int, 8, 3>;
    using right_extents_t = std::extents<int, 3, 8>;
    using left_t = std::layout_left::mapping<left_extents_t>;
    using right_t = std::layout_right::mapping<right_extents_t>;
    using left_padded_t = std::layout_left_padded<4>::mapping<left_extents_t>;
    using right_padded_t = std::layout_right_padded<4>::mapping<right_extents_t>;

    constexpr left_t left(left_extents_t{});
    constexpr right_t right(right_extents_t{});
    constexpr left_padded_t left_padded(left);
    constexpr right_padded_t right_padded(right);
    constexpr left_t left_roundtrip = left_padded;
    constexpr right_t right_roundtrip = right_padded;
    constexpr std::layout_left_padded<4>::mapping<std::extents<long, 8, 3>>
        left_widened(left_padded);
    constexpr std::layout_right_padded<4>::mapping<std::extents<long, 3, 8>>
        right_widened(right_padded);

    static_assert(left_padded.stride(1) == 8);
    static_assert(right_padded.stride(0) == 8);
    static_assert(left_roundtrip(7, 2) == 23);
    static_assert(right_roundtrip(2, 7) == 23);
    EXPECT_EQ(left_widened(7, 2), left(7, 2));
    EXPECT_EQ(right_widened(2, 7), right(2, 7));
    EXPECT_EQ(left_widened.required_span_size(), left.required_span_size());
    EXPECT_EQ(right_widened.required_span_size(), right.required_span_size());
}

TEST(SubmdspanPaddedLayouts, DynamicConversionGuardsRetainCompatibleMappings) {
    using left_extents_t = std::extents<int, 8, 3>;
    using right_extents_t = std::extents<int, 3, 8>;
    using left_dynamic_extents_t = std::extents<int, std::dynamic_extent, 3>;
    using right_dynamic_extents_t = std::extents<int, 3, std::dynamic_extent>;
    using left_t = std::layout_left::mapping<left_extents_t>;
    using right_t = std::layout_right::mapping<right_extents_t>;
    using left_dynamic_t = std::layout_left::mapping<left_dynamic_extents_t>;
    using right_dynamic_t = std::layout_right::mapping<right_dynamic_extents_t>;
    using left_padded_t = std::layout_left_padded<4>::mapping<left_extents_t>;
    using right_padded_t = std::layout_right_padded<4>::mapping<right_extents_t>;
    using left_dynamic_extents_padded_t =
        std::layout_left_padded<4>::mapping<left_dynamic_extents_t>;
    using right_dynamic_extents_padded_t =
        std::layout_right_padded<4>::mapping<right_dynamic_extents_t>;
    using left_dynamic_padding_t = std::layout_left_padded<>::mapping<left_extents_t>;
    using right_dynamic_padding_t = std::layout_right_padded<>::mapping<right_extents_t>;

    const left_t left(left_extents_t{});
    const right_t right(right_extents_t{});
    const left_dynamic_t left_dynamic(left_dynamic_extents_t(8));
    const right_dynamic_t right_dynamic(right_dynamic_extents_t(8));
    const left_dynamic_extents_padded_t left_dynamic_extents_padded(left);
    const right_dynamic_extents_padded_t right_dynamic_extents_padded(right);
    const left_padded_t left_static_from_dynamic(left_dynamic);
    const right_padded_t right_static_from_dynamic(right_dynamic);
    const left_t left_static_roundtrip = static_cast<left_t>(left_dynamic_extents_padded);
    const right_t right_static_roundtrip = static_cast<right_t>(right_dynamic_extents_padded);
    const left_dynamic_t left_dynamic_roundtrip = left_static_from_dynamic;
    const right_dynamic_t right_dynamic_roundtrip = right_static_from_dynamic;

    EXPECT_EQ(left_dynamic_extents_padded.stride(1), 8);
    EXPECT_EQ(right_dynamic_extents_padded.stride(0), 8);
    EXPECT_EQ(left_static_roundtrip(7, 2), 23);
    EXPECT_EQ(right_static_roundtrip(2, 7), 23);
    EXPECT_EQ(left_dynamic_roundtrip(7, 2), 23);
    EXPECT_EQ(right_dynamic_roundtrip(2, 7), 23);
    EXPECT_EQ(left_static_roundtrip.required_span_size(), 24);
    EXPECT_EQ(right_static_roundtrip.required_span_size(), 24);
    EXPECT_EQ(left_dynamic_roundtrip.required_span_size(), 24);
    EXPECT_EQ(right_dynamic_roundtrip.required_span_size(), 24);

    // Runtime padding 8 and static padding 4 both produce stride 8 here.
    const left_dynamic_padding_t left_dynamic_padding(left_extents_t{}, 8);
    const right_dynamic_padding_t right_dynamic_padding(right_extents_t{}, 8);
    const left_padded_t left_static_padding(left_dynamic_padding);
    const right_padded_t right_static_padding(right_dynamic_padding);
    const left_dynamic_padding_t left_padding_roundtrip = left_static_padding;
    const right_dynamic_padding_t right_padding_roundtrip = right_static_padding;
    const left_t left_from_dynamic_padding = left_dynamic_padding;
    const right_t right_from_dynamic_padding = right_dynamic_padding;
    const left_dynamic_padding_t left_padding_from_plain(left);
    const right_dynamic_padding_t right_padding_from_plain(right);

    EXPECT_EQ(left_static_padding.stride(1), 8);
    EXPECT_EQ(right_static_padding.stride(0), 8);
    EXPECT_EQ(left_padding_roundtrip(7, 2), 23);
    EXPECT_EQ(right_padding_roundtrip(2, 7), 23);
    EXPECT_EQ(left_from_dynamic_padding(7, 2), 23);
    EXPECT_EQ(right_from_dynamic_padding(2, 7), 23);
    EXPECT_EQ(left_padding_from_plain(7, 2), 23);
    EXPECT_EQ(right_padding_from_plain(2, 7), 23);
}

TEST(SubmdspanPaddedLayouts, RankZeroAndOneConversionsIgnoreStaticPadding) {
    using scalar_extents_t = std::extents<int>;
    using vector_extents_t = std::extents<int, 3>;
    constexpr std::layout_left::mapping<scalar_extents_t> left_scalar(scalar_extents_t{});
    constexpr std::layout_right::mapping<scalar_extents_t> right_scalar(scalar_extents_t{});
    constexpr std::layout_left::mapping<vector_extents_t> left_vector(vector_extents_t{});
    constexpr std::layout_right::mapping<vector_extents_t> right_vector(vector_extents_t{});
    constexpr std::layout_left_padded<4>::mapping<scalar_extents_t> left_scalar4(left_scalar);
    constexpr std::layout_right_padded<4>::mapping<scalar_extents_t> right_scalar4(right_scalar);
    constexpr std::layout_left_padded<4>::mapping<vector_extents_t> left_vector4(left_vector);
    constexpr std::layout_right_padded<4>::mapping<vector_extents_t> right_vector4(right_vector);
    constexpr std::layout_left_padded<8>::mapping<scalar_extents_t> left_scalar8 = left_scalar4;
    constexpr std::layout_right_padded<8>::mapping<scalar_extents_t> right_scalar8 = right_scalar4;
    constexpr std::layout_left_padded<8>::mapping<vector_extents_t> left_vector8 = left_vector4;
    constexpr std::layout_right_padded<8>::mapping<vector_extents_t> right_vector8 = right_vector4;
    constexpr std::layout_left::mapping<scalar_extents_t> left_scalar_roundtrip = left_scalar8;
    constexpr std::layout_right::mapping<scalar_extents_t> right_scalar_roundtrip = right_scalar8;
    constexpr std::layout_left::mapping<vector_extents_t> left_vector_roundtrip = left_vector8;
    constexpr std::layout_right::mapping<vector_extents_t> right_vector_roundtrip = right_vector8;

    static_assert(left_scalar_roundtrip() == 0);
    static_assert(right_scalar_roundtrip() == 0);
    static_assert(left_vector_roundtrip(2) == 2);
    static_assert(right_vector_roundtrip(2) == 2);
    EXPECT_EQ(left_scalar8.required_span_size(), 1);
    EXPECT_EQ(right_scalar8.required_span_size(), 1);
    EXPECT_EQ(left_vector8.required_span_size(), 3);
    EXPECT_EQ(right_vector8.required_span_size(), 3);
}

TEST(SubmdspanPaddedLayouts, ZeroBoundaryExtentsAllowUnpaddedConversions) {
    using left_extents_t = std::extents<int, 0, 3>;
    using right_extents_t = std::extents<int, 3, 0>;
    using left_t = std::layout_left::mapping<left_extents_t>;
    using right_t = std::layout_right::mapping<right_extents_t>;
    constexpr left_t left(left_extents_t{});
    constexpr right_t right(right_extents_t{});
    constexpr std::layout_left_padded<8>::mapping<left_extents_t> left_padded(left);
    constexpr std::layout_right_padded<8>::mapping<right_extents_t> right_padded(right);
    constexpr left_t left_roundtrip = left_padded;
    constexpr right_t right_roundtrip = right_padded;

    static_assert(left_padded.stride(1) == 0);
    static_assert(right_padded.stride(0) == 0);
    static_assert(left_roundtrip.required_span_size() == 0);
    static_assert(right_roundtrip.required_span_size() == 0);
    EXPECT_EQ(left_padded.required_span_size(), 0);
    EXPECT_EQ(right_padded.required_span_size(), 0);
}

TEST(SubmdspanPaddedLayouts, RankOneStridedSliceUsesLayoutStride) {
    auto data = make_data<8>();
    using extents_t = std::extents<int, 8>;
    using left_layout = std::layout_left_padded<4>;
    using right_layout = std::layout_right_padded<4>;

    std::mdspan<int, extents_t, left_layout> left(
        data.data(), left_layout::mapping<extents_t>(extents_t{}));
    auto left_sub =
        std::submdspan(left, std::extent_slice{1, 3, 2});
    static_assert(std::is_same_v<
        typename decltype(left_sub)::layout_type, std::layout_stride>);
    EXPECT_EQ(left_sub.mapping().stride(0), 2);
    EXPECT_EQ(left_sub[0], 1);
    EXPECT_EQ(left_sub[1], 3);
    EXPECT_EQ(left_sub[2], 5);

    std::mdspan<int, extents_t, right_layout> right(
        data.data(), right_layout::mapping<extents_t>(extents_t{}));
    auto right_sub =
        std::submdspan(right, std::extent_slice{0, 4, 2});
    static_assert(std::is_same_v<
        typename decltype(right_sub)::layout_type, std::layout_stride>);
    EXPECT_EQ(right_sub.mapping().stride(0), 2);
    EXPECT_EQ(right_sub[0], 0);
    EXPECT_EQ(right_sub[3], 6);
}

TEST(SubmdspanPaddedLayouts, PublicUnitStrideSlicesSelectCompactLayout) {
    auto data = make_data<8>();
    using extents_t = std::extents<int, 8>;
    using layout_t = std::layout_left_padded<4>;
    using mapping_t = layout_t::mapping<extents_t>;
    std::mdspan<int, extents_t, layout_t> source(
        data.data(), mapping_t(extents_t{}));

    auto integral_constant_slice = std::submdspan(
        source,
        std::extent_slice{
            0, 2, std::integral_constant<int, 1>{}});
    static_assert(std::is_same_v<
        typename decltype(integral_constant_slice)::layout_type,
        std::layout_left>);

    auto range = std::submdspan(source, std::range_slice{0, 2});
    static_assert(std::is_same_v<
        typename decltype(range)::layout_type,
        std::layout_left>);

    auto constant_wrapper_slice = std::submdspan(
        source,
        std::extent_slice{
            0, 2, std::constant_wrapper<1zu>{}});
    static_assert(std::is_same_v<
        typename decltype(constant_wrapper_slice)::layout_type,
        std::layout_left>);

    EXPECT_EQ(integral_constant_slice.mapping().stride(0), 1);
    EXPECT_EQ(range.mapping().stride(0), 1);
    EXPECT_EQ(constant_wrapper_slice.mapping().stride(0), 1);
    EXPECT_EQ(integral_constant_slice[1], 1);
    EXPECT_EQ(range[1], 1);
    EXPECT_EQ(constant_wrapper_slice[1], 1);
}

TEST(SubmdspanPaddedLayouts, FullSlicePreservesPaddedLayout) {
    auto data = make_data<32>();
    using ext_t = std::extents<int, 3, 4>;
    using map_t = std::layout_left_padded<8>::mapping<ext_t>;
    std::mdspan<int, ext_t, std::layout_left_padded<8>> m(data.data(), map_t{ext_t{}, 8});

    auto sub = std::submdspan(m, std::full_extent, std::full_extent);
    EXPECT_TRUE((std::is_same_v<decltype(sub)::layout_type, std::layout_left_padded<8>>));
    EXPECT_EQ(sub.mapping().stride(1), 8);
    EXPECT_EQ((sub[2, 3]), 26);
}

TEST(SubmdspanPaddedLayouts, UnpaddedStaticSlicesSelectPaddedLayouts) {
    auto data = make_data<20>();
    using ext_t = std::extents<int, 4, 5>;

    std::mdspan<int, ext_t, std::layout_left> left(data.data());
    auto left_sub = std::submdspan(left, std::pair{0, 2}, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<4>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 4);
    EXPECT_EQ((left_sub[1, 4]), 17);

    std::mdspan<int, ext_t, std::layout_right> right(data.data());
    auto right_sub = std::submdspan(right, std::full_extent, std::pair{0, 3});
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<5>>);
    EXPECT_EQ(right_sub.mapping().stride(0), 5);
    EXPECT_EQ((right_sub[3, 2]), 17);
}

TEST(SubmdspanPaddedLayouts, UnpaddedDynamicSlicesSelectDynamicPadding) {
    auto data = make_data<20>();
    using ext_t = std::dextents<int, 2>;

    std::mdspan<int, ext_t, std::layout_left> left(data.data(), 4, 5);
    auto left_sub = std::submdspan(left, std::pair{0, 2}, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<std::dynamic_extent>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 4);

    std::mdspan<int, ext_t, std::layout_right> right(data.data(), 4, 5);
    auto right_sub = std::submdspan(right, std::full_extent, std::pair{0, 3});
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<std::dynamic_extent>>);
    EXPECT_EQ(right_sub.mapping().stride(0), 5);
}

TEST(SubmdspanPaddedLayouts, PaddedSlicesPreserveStaticPaddingStride) {
    auto left_data = make_data<24>();
    using left_ext_t = std::extents<int, 8, 3>;
    using left_map_t = std::layout_left_padded<4>::mapping<left_ext_t>;
    std::mdspan<int, left_ext_t, std::layout_left_padded<4>> left(
        left_data.data(), left_map_t{left_ext_t{}});

    auto left_sub = std::submdspan(
        left, std::full_extent, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<8>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 8);
    EXPECT_EQ((left_sub[7, 2]), 23);

    auto right_data = make_data<24>();
    using right_ext_t = std::extents<int, 3, 8>;
    using right_map_t = std::layout_right_padded<4>::mapping<right_ext_t>;
    std::mdspan<int, right_ext_t, std::layout_right_padded<4>> right(
        right_data.data(), right_map_t{right_ext_t{}});

    auto right_sub = std::submdspan(
        right, std::full_extent, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<8>>);
    EXPECT_EQ(right_sub.mapping().stride(0), 8);
    EXPECT_EQ((right_sub[2, 7]), 23);
}

TEST(SubmdspanPaddedLayouts, PaddedRankThreeSlicesAccumulateStaticStride) {
    auto left_data = make_data<40>();
    using left_ext_t = std::extents<int, 3, 2, 5>;
    using left_map_t = std::layout_left_padded<4>::mapping<left_ext_t>;
    std::mdspan<int, left_ext_t, std::layout_left_padded<4>> left(
        left_data.data(), left_map_t{left_ext_t{}});

    auto left_sub = std::submdspan(
        left, std::pair{0, 2}, 1, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<8>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 8);
    EXPECT_EQ((left_sub[1, 4]), 37);

    auto right_data = make_data<40>();
    using right_ext_t = std::extents<int, 5, 2, 3>;
    using right_map_t = std::layout_right_padded<4>::mapping<right_ext_t>;
    std::mdspan<int, right_ext_t, std::layout_right_padded<4>> right(
        right_data.data(), right_map_t{right_ext_t{}});

    auto right_sub = std::submdspan(
        right, std::full_extent, 1, std::pair{0, 2});
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<8>>);
    EXPECT_EQ(right_sub.mapping().stride(0), 8);
    EXPECT_EQ((right_sub[4, 1]), 37);
}

TEST(SubmdspanPaddedLayouts, DynamicPaddedSourcesKeepDynamicPadding) {
    auto left_data = make_data<32>();
    using ext_t = std::dextents<int, 2>;
    using left_map_t = std::layout_left_padded<>::mapping<ext_t>;
    std::mdspan<int, ext_t, std::layout_left_padded<>> left(
        left_data.data(), left_map_t{ext_t{3, 4}, 8});

    auto left_sub = std::submdspan(
        left, std::full_extent, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<std::dynamic_extent>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 8);
    EXPECT_EQ((left_sub[2, 3]), 26);

    auto right_data = make_data<32>();
    using right_map_t = std::layout_right_padded<>::mapping<ext_t>;
    std::mdspan<int, ext_t, std::layout_right_padded<>> right(
        right_data.data(), right_map_t{ext_t{3, 4}, 8});

    auto right_sub = std::submdspan(
        right, std::full_extent, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<std::dynamic_extent>>);
    EXPECT_EQ(right_sub.mapping().stride(0), 8);
    EXPECT_EQ((right_sub[2, 3]), 19);
}

TEST(SubmdspanPaddedLayouts, UnpaddedRankFourSlicesAccumulateStaticExtents) {
    auto left_data = make_data<120>();
    using left_ext_t = std::extents<int, 2, 3, 4, 5>;
    std::mdspan<int, left_ext_t, std::layout_left> left(left_data.data());

    auto left_sub = std::submdspan(
        left, std::pair{0, 2}, 1, std::full_extent, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_left_padded<6>>);
    EXPECT_EQ(left_sub.mapping().stride(1), 6);
    EXPECT_EQ((left_sub[1, 3, 4]), 117);

    auto right_data = make_data<120>();
    using right_ext_t = std::extents<int, 5, 4, 3, 2>;
    std::mdspan<int, right_ext_t, std::layout_right> right(right_data.data());

    auto right_sub = std::submdspan(
        right, std::full_extent, std::full_extent, 1, std::pair{0, 2});
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_right_padded<6>>);
    EXPECT_EQ(right_sub.mapping().stride(1), 6);
    EXPECT_EQ((right_sub[4, 3, 1]), 117);
}

TEST(SubmdspanPaddedLayouts, NonUnitBoundarySliceUsesLayoutStride) {
    auto data = make_data<20>();
    using ext_t = std::extents<int, 4, 5>;

    std::mdspan<int, ext_t, std::layout_left> left(data.data());
    auto left_sub = std::submdspan(
        left, std::extent_slice{0, 2, 2}, std::full_extent);
    static_assert(std::is_same_v<
                  decltype(left_sub)::layout_type,
                  std::layout_stride>);

    std::mdspan<int, ext_t, std::layout_right> right(data.data());
    auto right_sub = std::submdspan(
        right, std::full_extent, std::extent_slice{0, 2, 2});
    static_assert(std::is_same_v<
                  decltype(right_sub)::layout_type,
                  std::layout_stride>);
}

// ---------------------------------------------------------------------------
// Feature-test macro
// ---------------------------------------------------------------------------

TEST(SubmdspanFeatureMacro, MacroDefined) {
    static_assert(__cpp_lib_constant_wrapper >= 202606L,
                  "__cpp_lib_constant_wrapper must expose the P4206 DR baseline");
    // If the native version ships, it will also define this macro.
    static_assert(__cpp_lib_submdspan >= 202603L,
                  "__cpp_lib_submdspan must be defined and >= 202603L");
}
