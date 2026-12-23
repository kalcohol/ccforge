#include <simd>

#include <gtest/gtest.h>

#include <array>
#include <functional>
#include <span>

namespace {

using int4 = std::simd::vec<int, 4>;
using float4 = std::simd::vec<float, 4>;
using longlong4 = std::simd::vec<long long, 4>;
using mask4 = std::simd::mask<int, 4>;
using longlong_mask4 = std::simd::mask<long long, 4>;

template<class V, class T, size_t N>
V load_vec(const std::array<T, N>& values) {
    return std::simd::partial_load<V>(values.data(), static_cast<std::simd::__simd_size_type>(N));
}

int4 make_int4(int v0, int v1, int v2, int v3) {
    const std::array<int, 4> data{{v0, v1, v2, v3}};
    return load_vec<int4>(data);
}

template<class Op>
float sum_two_blocks(const float* x, const float* y) {
    float sum = 0;
    for (int i = 0; i < 8; i += 4) {
        const float4 a{std::span<const float, 4>{x + i, 4}};
        const float4 b{std::span<const float, 4>{y + i, 4}};
        sum += std::simd::reduce(Op{}(a, b));
    }
    return sum;
}

TEST(SimdOperatorsTest, ArithmeticUsesBothConsecutiveBlocks) {
    const float x[] = {-3, -2, -1, 0, 1, 2, 3, 4};
    const float y[] = {-4, -3, -2, -1, 0, 1, 2, -4};
    const float divisors[] = {-4, -2, -1, -1, 1, 2, 2, -4};

    // Exercise the loads at runtime, even in optimized builds.
    auto* volatile add = sum_two_blocks<std::plus<>>;
    auto* volatile sub = sum_two_blocks<std::minus<>>;
    auto* volatile mul = sum_two_blocks<std::multiplies<>>;
    auto* volatile div = sum_two_blocks<std::divides<>>;
    EXPECT_EQ(add(x, y), -7.0f);
    EXPECT_EQ(sub(x, y), 15.0f);
    EXPECT_EQ(mul(x, y), 12.0f);
    EXPECT_EQ(div(x, divisors), 5.25f);
}

TEST(SimdOperatorsTest, UnaryOperatorsApplyPerLane) {
    int4 values = make_int4(1, -2, 3, -4);

    const auto positive = +values;
    const auto negative = -values;

    EXPECT_EQ(positive[0], 1);
    EXPECT_EQ(positive[1], -2);
    EXPECT_EQ(negative[0], -1);
    EXPECT_EQ(negative[1], 2);
    EXPECT_EQ(negative[2], -3);
    EXPECT_EQ(negative[3], 4);
}

TEST(SimdOperatorsTest, CompoundAssignmentsUpdateAllLanes) {
    int4 values = make_int4(10, 20, 30, 40);

    values += make_int4(1, 2, 3, 4);
    values -= make_int4(1, 1, 1, 1);
    values *= make_int4(2, 2, 2, 2);
    values /= make_int4(2, 3, 4, 5);

    EXPECT_EQ(values[0], 10);
    EXPECT_EQ(values[1], 14);
    EXPECT_EQ(values[2], 16);
    EXPECT_EQ(values[3], 17);
}

TEST(SimdOperatorsTest, ConversionConstructorCastsEachLane) {
    int4 source = make_int4(1, 2, 3, 4);
    float4 converted(source, std::simd::flag_convert);

    EXPECT_FLOAT_EQ(converted[0], 1.0f);
    EXPECT_FLOAT_EQ(converted[1], 2.0f);
    EXPECT_FLOAT_EQ(converted[2], 3.0f);
    EXPECT_FLOAT_EQ(converted[3], 4.0f);
}

TEST(SimdOperatorsTest, ConvertingConstructorsConvertEachLane) {
    const int4 source = make_int4(1, 2, 3, 4);

    const longlong4 widened(source);
    EXPECT_EQ(widened[0], 1);
    EXPECT_EQ(widened[3], 4);

    const int4 narrowed(widened, std::simd::flag_convert);
    EXPECT_EQ(narrowed[0], 1);
    EXPECT_EQ(narrowed[3], 4);
}

TEST(SimdOperatorsTest, MaskConvertingConstructorsPreserveSelectedLanes) {
    const mask4 source(0b0101u);

    const longlong_mask4 widened(source);
    EXPECT_TRUE(widened[0]);
    EXPECT_FALSE(widened[1]);
    EXPECT_TRUE(widened[2]);
    EXPECT_FALSE(widened[3]);

    const mask4 roundtrip(widened);
    EXPECT_TRUE(roundtrip[0]);
    EXPECT_FALSE(roundtrip[1]);
    EXPECT_TRUE(roundtrip[2]);
    EXPECT_FALSE(roundtrip[3]);
}

TEST(SimdOperatorsTest, ComparisonOperatorsRemainLaneWise) {
    int4 left = make_int4(1, 2, 3, 4);
    int4 right = make_int4(1, 3, 2, 4);

    const auto equal_mask = left == right;
    const auto not_equal_mask = left != right;
    const auto less_mask = left < right;
    const auto less_equal_mask = left <= right;
    const auto greater_mask = left > right;
    const auto greater_equal_mask = left >= right;

    EXPECT_TRUE(equal_mask[0]);
    EXPECT_FALSE(equal_mask[1]);
    EXPECT_TRUE(not_equal_mask[1]);
    EXPECT_TRUE(less_mask[1]);
    EXPECT_TRUE(less_equal_mask[0]);
    EXPECT_FALSE(greater_mask[1]);
    EXPECT_TRUE(greater_mask[2]);
    EXPECT_TRUE(greater_equal_mask[3]);
}

TEST(SimdOperatorsTest, ScalarShiftOperatorsApplyUniformShift) {
    int4 values = make_int4(1, 2, 4, 8);

    const auto left_shifted = values << 2;
    const auto right_shifted = values >> 1;

    EXPECT_EQ(left_shifted[0], 4);
    EXPECT_EQ(left_shifted[1], 8);
    EXPECT_EQ(left_shifted[2], 16);
    EXPECT_EQ(left_shifted[3], 32);

    EXPECT_EQ(right_shifted[0], 0);
    EXPECT_EQ(right_shifted[1], 1);
    EXPECT_EQ(right_shifted[2], 2);
    EXPECT_EQ(right_shifted[3], 4);
}

TEST(SimdOperatorsTest, VectorShiftOperatorsApplyPerLane) {
    int4 values = make_int4(1, 2, 4, 8);
    int4 shifts = make_int4(0, 1, 2, 3);

    const auto left_shifted = values << shifts;
    const auto right_shifted = values >> shifts;

    EXPECT_EQ(left_shifted[0], 1);
    EXPECT_EQ(left_shifted[1], 4);
    EXPECT_EQ(left_shifted[2], 16);
    EXPECT_EQ(left_shifted[3], 64);

    EXPECT_EQ(right_shifted[0], 1);
    EXPECT_EQ(right_shifted[1], 1);
    EXPECT_EQ(right_shifted[2], 1);
    EXPECT_EQ(right_shifted[3], 1);
}

TEST(SimdOperatorsTest, VectorShiftCompoundAssignmentsApplyPerLane) {
    int4 values = make_int4(1, 2, 4, 8);
    int4 shifts = make_int4(1, 2, 3, 0);

    values <<= shifts;
    EXPECT_EQ(values[0], 2);
    EXPECT_EQ(values[1], 8);
    EXPECT_EQ(values[2], 32);
    EXPECT_EQ(values[3], 8);

    values >>= shifts;
    EXPECT_EQ(values[0], 1);
    EXPECT_EQ(values[1], 2);
    EXPECT_EQ(values[2], 4);
    EXPECT_EQ(values[3], 8);
}

} // namespace
