#include "simd_test_common.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <span>
#include <type_traits>
#include <vector>

namespace {

using namespace simd_test;

int4 make_int4(int v0, int v1, int v2, int v3) {
    const std::array<int, 4> data{{v0, v1, v2, v3}};
    return std::simd::partial_load<int4>(data.data(), 4);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStorePreserveExactValues) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<int, 4> output{{0, 0, 0, 0}};

    const auto value = std::simd::partial_load<int4>(input.data(), 4);
    std::simd::partial_store(value, output.data(), 4);

    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 2);
    EXPECT_EQ(output[2], 3);
    EXPECT_EQ(output[3], 4);
}

TEST(SimdMemoryLoadStoreTest, PartialMaskedLoadAndStoreAffectOnlySelectedLanes) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<int, 4> output{{9, 9, 9, 9}};
    mask4 selected(0b1010u);

    const auto value = std::simd::partial_load<int4>(input.data(), 4, selected);
    std::simd::partial_store(value, output.data(), 4, selected);

    EXPECT_EQ(lane(value, 0), 0);
    EXPECT_EQ(lane(value, 1), 2);
    EXPECT_EQ(lane(value, 2), 0);
    EXPECT_EQ(lane(value, 3), 4);

    EXPECT_EQ(output[0], 9);
    EXPECT_EQ(output[1], 2);
    EXPECT_EQ(output[2], 9);
    EXPECT_EQ(output[3], 4);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadZeroFillsTailLanes) {
    std::array<int, 2> input{{7, 9}};

    const auto value = std::simd::partial_load<int4>(input.data(), 2);

    EXPECT_EQ(lane(value, 0), 7);
    EXPECT_EQ(lane(value, 1), 9);
    EXPECT_EQ(lane(value, 2), 0);
    EXPECT_EQ(lane(value, 3), 0);
}

TEST(SimdMemoryLoadStoreTest, CountedRangeClipsMemoryButNotSubsequentReductions) {
    const int input[]{7, 11, 13, 17};
    const auto src = std::ranges::subrange(std::counted_iterator(input, 2), std::default_sentinel);
    const auto selected = make_int4(1, 0, 1, 1) != int4(0);
    const auto value = std::simd::partial_load<int4>(src, selected);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 3), 0);

    // Selected lanes past the input are zero and still participate in reduce_min.
    EXPECT_EQ(std::simd::reduce_min(value, selected), 0);
    EXPECT_EQ(std::simd::reduce_min(value, selected & (make_int4(0, 1, 2, 3) < int4(2))), 7);

    std::array<int, 4> output{9, 9, 9, 9};
    auto dst = std::ranges::subrange(std::counted_iterator(output.data(), 3), std::default_sentinel);
    std::simd::partial_store(value, dst, selected);
    EXPECT_EQ(output, (std::array<int, 4>{7, 9, 0, 9}));
}

TEST(SimdMemoryLoadStoreTest, PartialStorePreservesElementsBeyondCount) {
    std::array<int, 4> output{{9, 9, 9, 9}};
    int4 value = make_int4(1, 2, 3, 4);

    std::simd::partial_store(value, output.data(), 2);

    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 2);
    EXPECT_EQ(output[2], 9);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, ZeroCountLoadAndStoreProduceNoObservableWrites) {
    std::array<int, 4> input{{7, 8, 9, 10}};
    std::array<int, 4> output{{5, 5, 5, 5}};

    const auto value = std::simd::partial_load<int4>(input.data(), 0);
    std::simd::partial_store(value, output.data(), 0);

    EXPECT_EQ(lane(value, 0), 0);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 0);
    EXPECT_EQ(lane(value, 3), 0);
    EXPECT_EQ(output[0], 5);
    EXPECT_EQ(output[1], 5);
    EXPECT_EQ(output[2], 5);
    EXPECT_EQ(output[3], 5);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportIteratorSentinelOverloads) {
    std::vector<int> input{3, 5, 7, 11};
    std::vector<int> output{9, 9, 9, 9};

    const auto value = std::simd::partial_load<int4>(input.cbegin(), input.cbegin() + 3);
    std::simd::partial_store(value, output.begin(), output.begin() + 3);

    EXPECT_EQ(lane(value, 0), 3);
    EXPECT_EQ(lane(value, 1), 5);
    EXPECT_EQ(lane(value, 2), 7);
    EXPECT_EQ(lane(value, 3), 0);

    EXPECT_EQ(output[0], 3);
    EXPECT_EQ(output[1], 5);
    EXPECT_EQ(output[2], 7);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportIteratorCountOverloads) {
    std::vector<int> input{3, 5, 7, 11};
    std::vector<int> output{9, 9, 9, 9};

    const auto value = std::simd::partial_load<int4>(input.cbegin(), 3);
    std::simd::partial_store(value, output.begin(), 3);

    EXPECT_EQ(lane(value, 0), 3);
    EXPECT_EQ(lane(value, 1), 5);
    EXPECT_EQ(lane(value, 2), 7);
    EXPECT_EQ(lane(value, 3), 0);

    EXPECT_EQ(output[0], 3);
    EXPECT_EQ(output[1], 5);
    EXPECT_EQ(output[2], 7);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportContiguousRangeOverloads) {
    std::array<int, 4> input{{3, 5, 7, 11}};
    std::array<int, 4> output{{9, 9, 9, 9}};
    const std::span<const int, 4> input_view(input);
    std::span<int, 4> output_view(output);

    const auto value = std::simd::partial_load<int4>(input_view);
    std::simd::partial_store(value, output_view);

    EXPECT_EQ(lane(value, 0), 3);
    EXPECT_EQ(lane(value, 1), 5);
    EXPECT_EQ(lane(value, 2), 7);
    EXPECT_EQ(lane(value, 3), 11);
    EXPECT_EQ(output[0], 3);
    EXPECT_EQ(output[3], 11);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportMaskedContiguousRangeOverloads) {
    std::array<int, 4> input{{3, 5, 7, 11}};
    std::array<int, 4> output{{9, 9, 9, 9}};
    const std::span<const int, 4> input_view(input);
    std::span<int, 4> output_view(output);
    const mask4 selected(0b0101u);

    const auto value = std::simd::partial_load<int4>(input_view, selected);
    std::simd::partial_store(value, output_view, selected);

    EXPECT_EQ(lane(value, 0), 3);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 7);
    EXPECT_EQ(lane(value, 3), 0);
    EXPECT_EQ(output[0], 3);
    EXPECT_EQ(output[1], 9);
    EXPECT_EQ(output[2], 7);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, MaskedRangeDeducesDefaultWidthIndependentlyOfExtent) {
    const std::array<int, 5> input{{3, 5, 7, 11, 13}};
    std::array<int, 5> output{{9, 9, 9, 9, 9}};
    const auto input_view = std::span{input}.first<4>();
    auto output_view = std::span{output}.first<4>();
    const default_int::mask_type selected(0x5555u);

    const auto value = std::simd::partial_load(input_view, selected);
    static_assert(std::is_same_v<decltype(value), const default_int>);
    std::simd::partial_store(value, output_view, selected);

    constexpr auto width = static_cast<std::size_t>(default_int::size);
    for (std::size_t i = 0; i < width; ++i) {
        const bool active = i < input_view.size() && i % 2 == 0;
        EXPECT_EQ(lane(value, static_cast<std::simd::__simd_size_type>(i)), active ? input[i] : 0);
    }
    for (std::size_t i = 0; i < output.size(); ++i) {
        const bool active = i < width && i < output_view.size() && i % 2 == 0;
        EXPECT_EQ(output[i], active ? input[i] : 9);
    }
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportMaskedIteratorSentinelOverloads) {
    std::vector<int> input{2, 4, 6, 8};
    std::vector<int> output{9, 9, 9, 9};
    mask4 selected(0b1101u);

    const auto value = std::simd::partial_load<int4>(input.cbegin(), input.cbegin() + 3, selected);
    std::simd::partial_store(value, output.begin(), output.begin() + 3, selected);

    EXPECT_EQ(lane(value, 0), 2);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 6);
    EXPECT_EQ(lane(value, 3), 0);

    EXPECT_EQ(output[0], 2);
    EXPECT_EQ(output[1], 9);
    EXPECT_EQ(output[2], 6);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, PartialLoadAndStoreSupportMaskedIteratorCountOverloads) {
    std::vector<int> input{2, 4, 6, 8};
    std::vector<int> output{9, 9, 9, 9};
    mask4 selected(0b1101u);

    const auto value = std::simd::partial_load<int4>(input.cbegin(), 3, selected);
    std::simd::partial_store(value, output.begin(), 3, selected);

    EXPECT_EQ(lane(value, 0), 2);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 6);
    EXPECT_EQ(lane(value, 3), 0);

    EXPECT_EQ(output[0], 2);
    EXPECT_EQ(output[1], 9);
    EXPECT_EQ(output[2], 6);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreTest, ConvertFlagEnablesTypeChangingPartialStore) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<float, 4> output{{0.0f, 0.0f, 0.0f, 0.0f}};

    const auto value = std::simd::partial_load<int4>(input.data(), 4);
    std::simd::partial_store(value, output.data(), 4, std::simd::flag_convert);

    EXPECT_FLOAT_EQ(output[0], 1.0f);
    EXPECT_FLOAT_EQ(output[1], 2.0f);
    EXPECT_FLOAT_EQ(output[2], 3.0f);
    EXPECT_FLOAT_EQ(output[3], 4.0f);
}

TEST(SimdMemoryLoadStoreTest, NarrowedStoreUsesOnlyTheSelectedPrefix) {
    const std::array<std::uint8_t, 4> input{0, 255, 127, 128};
    const uint4 indices([](auto i) { return static_cast<unsigned>(i); });
    for (unsigned n = 0; n <= input.size(); ++n) {
        SCOPED_TRACE(n);
        const auto values = std::simd::partial_load<uint4>(std::span(input).first(n));
        // Zero is selected, so exclude the zero-filled lanes past the input.
        const auto selected = (indices < uint4(n)) & (values != uint4(127u));
        const auto packed = std::simd::compress(values + uint4(1u), selected);

        std::array<std::uint8_t, 6> output{};
        output.fill(37);
        auto expected = output;
        unsigned count = 0;
        for (unsigned i = 0; i < n; ++i) {
            EXPECT_EQ(values[i], input[i]);
            if (input[i] != 127) expected[1 + count++] = static_cast<std::uint8_t>(input[i] + 1);
        }
        ASSERT_EQ(std::simd::reduce_count(selected), count);
        std::simd::partial_store(packed, std::span(output).subspan(1, count), std::simd::flag_convert);
        EXPECT_EQ(output, expected);
    }
}

TEST(SimdMemoryLoadStoreTest, ValuePreservingConversionsDoNotRequireConvertFlag) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<long long, 4> output{{0, 0, 0, 0}};

    const auto widened = std::simd::partial_load<longlong4>(input.data(), 4);
    std::simd::partial_store(make_int4(1, 2, 3, 4), output.data(), 4);

    EXPECT_EQ(widened[0], 1);
    EXPECT_EQ(widened[1], 2);
    EXPECT_EQ(widened[2], 3);
    EXPECT_EQ(widened[3], 4);

    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 2);
    EXPECT_EQ(output[2], 3);
    EXPECT_EQ(output[3], 4);
}

TEST(SimdMemoryLoadStoreTest, AlignmentFlagsAreAcceptedByPartialLoad) {
    alignas(std::simd::alignment_v<int4>) int input[4]{5, 6, 7, 8};
    const auto input_address = reinterpret_cast<std::uintptr_t>(input);
    ASSERT_EQ(input_address % std::simd::alignment_v<int4>, 0u)
        << "alignment flag tests should use genuinely aligned storage";

    const auto aligned = std::simd::partial_load<int4>(input, 4, std::simd::flag_aligned);
    const auto overaligned = std::simd::partial_load<int4>(input, 4, std::simd::flag_overaligned<16>);

    EXPECT_EQ(lane(aligned, 0), 5);
    EXPECT_EQ(lane(aligned, 3), 8);
    EXPECT_EQ(lane(overaligned, 0), 5);
    EXPECT_EQ(lane(overaligned, 3), 8);
}

#if defined(FORGE_SIMD_ENABLE_UNCHECKED_MEMORY_TESTS)

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedLoadAndStorePreserveExactValues) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<int, 4> output{{0, 0, 0, 0}};

    const auto value = std::simd::unchecked_load<int4>(input.data());
    std::simd::unchecked_store(value, output.data());

    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 2);
    EXPECT_EQ(output[2], 3);
    EXPECT_EQ(output[3], 4);
}

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedLoadAndStoreSupportIteratorSentinelOverloads) {
    std::vector<int> input{2, 4, 6, 8};
    std::vector<int> output{0, 0, 0, 0};

    const auto value = std::simd::unchecked_load<int4>(input.cbegin(), input.cend(), std::simd::flag_default);
    std::simd::unchecked_store(value, output.begin(), output.end(), std::simd::flag_default);

    EXPECT_EQ(output[0], 2);
    EXPECT_EQ(output[1], 4);
    EXPECT_EQ(output[2], 6);
    EXPECT_EQ(output[3], 8);
}

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedLoadAndStoreSupportIteratorCountOverloads) {
    std::vector<int> input{2, 4, 6, 8};
    std::vector<int> output{0, 0, 0, 0};

    const auto value = std::simd::unchecked_load<int4>(input.cbegin(), 4);
    std::simd::unchecked_store(value, output.begin(), 4);

    EXPECT_EQ(output[0], 2);
    EXPECT_EQ(output[1], 4);
    EXPECT_EQ(output[2], 6);
    EXPECT_EQ(output[3], 8);
}

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedLoadAndStoreSupportMaskedContiguousRangeOverloads) {
    constexpr auto lane_count = static_cast<size_t>(default_int::size);
    std::array<int, lane_count> input{};
    std::array<int, lane_count> output{};
    const std::span<const int, lane_count> input_view(input);
    std::span<int, lane_count> output_view(output);
    const default_int::mask_type selected(0b0101u);

    for (size_t i = 0; i < lane_count; ++i) {
        input[i] = static_cast<int>(i * 2 + 3);
        output[i] = 9;
    }

    const auto value = std::simd::unchecked_load(input_view, selected, std::simd::flag_default);
    std::simd::unchecked_store(value, output_view, selected, std::simd::flag_default);

    for (size_t i = 0; i < lane_count; ++i) {
        const bool is_selected = (i % 2) == 0 && i < 4;
        EXPECT_EQ(value[static_cast<std::simd::__simd_size_type>(i)], is_selected ? input[i] : 0);
        EXPECT_EQ(output[i], is_selected ? input[i] : 9);
    }
}

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedMaskedIteratorCountOverloadsHonorMask) {
    std::vector<int> input{1, 2, 3, 4};
    std::vector<int> output{9, 9, 9, 9};
    mask4 selected(0b0101u);

    const auto value = std::simd::unchecked_load<int4>(input.cbegin(), 4, selected);
    std::simd::unchecked_store(value, output.begin(), 4, selected);

    EXPECT_EQ(lane(value, 0), 1);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 3);
    EXPECT_EQ(lane(value, 3), 0);
    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 9);
    EXPECT_EQ(output[2], 3);
    EXPECT_EQ(output[3], 9);
}

TEST(SimdMemoryLoadStoreExtensionTest, UncheckedMaskedPointerOverloadsHonorMask) {
    std::array<int, 4> input{{1, 2, 3, 4}};
    std::array<int, 4> output{{9, 9, 9, 9}};
    mask4 selected(0b0101u);

    const auto value = std::simd::unchecked_load<int4>(input.data(), selected);
    std::simd::unchecked_store(value, output.data(), selected);

    EXPECT_EQ(lane(value, 0), 1);
    EXPECT_EQ(lane(value, 1), 0);
    EXPECT_EQ(lane(value, 2), 3);
    EXPECT_EQ(lane(value, 3), 0);
    EXPECT_EQ(output[0], 1);
    EXPECT_EQ(output[1], 9);
    EXPECT_EQ(output[2], 3);
    EXPECT_EQ(output[3], 9);
}

#else

TEST(SimdMemoryLoadStoreDraftTest, UncheckedMemoryCoveragePending) {
    GTEST_SKIP() << "Enable FORGE_SIMD_ENABLE_UNCHECKED_MEMORY_TESTS after unchecked_* stabilizes.";
}

#endif

} // namespace
