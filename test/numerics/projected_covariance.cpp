// MIT License
//
// Copyright (c) 2026 Forge Project
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

// Project 3D Gaussian axes onto a plane and select large footprints in batches.
#include <array>
#include <cstdio>
#include <linalg>
#include <mdspan>
#include <simd>

#if !defined(FORGE_BACKPORT_SIMD_HPP_INCLUDED) || !defined(FORGE_BACKPORT_LINALG_HPP_INCLUDED)
#error "The numeric checks require both backports"
#endif

namespace {
constexpr int count = 33;
constexpr int pitch = count + 2;
constexpr int threshold = 32;
constexpr float guard = -1024.0f;
using planes = std::array<float, 4 * pitch>;
using areas = std::array<int, count>;

// B holds three axes, one per padded column. The projection J is the
// Jacobian of (2x/z, 2y/z) at depth z = 2. The covariance is (JB)(JB)^T.
bool project(planes& output, areas& expected) {
    output.fill(guard);
    for (int i = 0; i < count; ++i) {
        const int a = 1 + i % 3, b = 1 + i % 5, c = 1 + i % 2;
        const int x = i % 7 - 3, y = 3 * (i % 3) - 4;
        const float axes[] = {float(a), 1, 0, guard, 0, float(b), 1, guard, 0, 0, float(c), guard};
        const float jacobian[] = {1, 0, -0.5f * x, 0, 1, -0.5f * y};
        std::array<float, 8> scratch;
        scratch.fill(guard);

        using shape = std::extents<int, 2, 3>;
        using columns = std::layout_stride::mapping<std::extents<int, 3, 3>>;
        using rows = std::layout_stride::mapping<shape>;
        using fields = std::layout_stride::mapping<std::extents<int, 2, 2>>;
        const std::mdspan B(axes, columns({}, std::array{1, 4}));
        const std::mdspan J(jacobian, shape{});
        const std::mdspan U(scratch.data(), rows({}, std::array{4, 1}));
        // Store xx, xy, yx and yy in contiguous planes across the batch.
        const std::mdspan C(output.data() + 1 + i, fields({}, std::array{2 * pitch, pitch}));
        std::linalg::matrix_product(J, B, U);
        std::linalg::matrix_product(U, std::linalg::transposed(U), C);
        if (scratch[3] != guard || scratch[7] != guard) return false;

        // Expand 4C independently in integers. All fractions are exact in float.
        const int d = 1 + c * c;
        const int xx = 4 * a * a + x * x * d;
        const int xy = 4 * a - 2 * b * x + x * y * d;
        const int yy = 4 + 4 * b * b - 4 * b * y + y * y * d;
        const int values[] = {xx, xy, xy, yy};
        for (int k = 0; k < 4; ++k) {
            if (4 * output[k * pitch + 1 + i] != values[k]) return false;
        }
        expected[i] = xx * yy - xy * xy;
    }
    for (int k = 0; k < 4; ++k) {
        if (output[k * pitch] != guard || output[(k + 1) * pitch - 1] != guard) return false;
    }
    return true;
}

template<class V>
bool screen(const planes& data, const areas& expected, int n) {
    std::array<float, pitch> result;
    result.fill(guard);
    float sum = 0;
    int selected = 0;
    for (int i = 0; i < n; i += V::size()) {
        const auto load = [&](int k) {
            return std::simd::partial_load<V>(data.data() + k * pitch + 1 + i, n - i);
        };
        // The squared footprint area is proportional to det(C).
        const V det = load(0) * load(3) - load(1) * load(2);
        const auto keep = det >= V(float(threshold));
        std::simd::partial_store(det, result.data() + 1 + i, n - i, keep);
        selected += std::simd::reduce_count(keep);
        sum += std::simd::reduce(det);
    }

    int total = 0, hits = 0;
    for (int i = 0; i < count; ++i) {
        const bool keep = i < n && expected[i] >= 16 * threshold;
        if (i < n) total += expected[i];
        if (keep) ++hits;
        if (result[i + 1] != (keep ? expected[i] / 16.0f : guard)) return false;
    }
    return result.front() == guard && result.back() == guard && selected == hits && sum * 16 == total;
}
} // namespace

int main() {
    planes data;
    areas expected;
    if (!project(data, expected)) return 1;
    using native = std::simd::vec<float>;
    for (int n = 0; n <= count; ++n) {
        if (!screen<native>(data, expected, n)) return 2;
        if (!screen<std::simd::vec<float, 7>>(data, expected, n)) return 3;
    }
    std::printf("projected_covariance points=%d batches=%d widths=%d,7\n",
                count, count + 1, static_cast<int>(native::size()));
}
