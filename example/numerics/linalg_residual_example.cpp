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

// Demonstrates: sum of squared residuals for a linear model
// Key APIs: std::linalg::matrix_vector_product, std::simd::vec, std::simd::reduce
// Requires: mdspan, linalg and SIMD; C++23
// See also: docs/backports/linalg.md, docs/backports/simd.md

#include <linalg>
#include <mdspan>
#include <simd>

#include "../example_support.hpp"

namespace {
void check_fit(int rows) {
    // Predict y = 1.5 - 0.5 x for the first 'rows' observations.
    constexpr int x[] = {-3, -2, -1, 0, 1, 2, 3};
    constexpr int twice_observed[] = {5, 7, 3, 1, 3, 1, -2};
    float data[7 * 2], coefficients[] = {1.5f, -0.5f}, prediction[7]{};
    std::mdspan design(data, std::dextents<int, 2>{rows, 2});
    for (int i = 0; i < rows; ++i) {
        design[i, 0] = 1.0f;
        design[i, 1] = static_cast<float>(x[i]);
    }
    std::linalg::matrix_vector_product(
        design, std::mdspan(coefficients, std::extents<int, 2>{}),
        std::mdspan(prediction, std::dextents<int, 1>{rows}));

    using block = std::simd::vec<float, 4>;
    float sum = 0.0f;
    for (int first = 0; first < rows; first += block::size()) {
        // Inactive lanes contribute zero without reading past the observations.
        const block residual([&](auto lane) {
            const int i = first + static_cast<int>(lane);
            return i < rows ? prediction[i] - 0.5f * twice_observed[i] : 0.0f;
        });
        sum += std::simd::reduce(residual * residual);
    }

    // These small multiples of 1/2 and their squared sums are exact in float.
    int four_times_sum = 0;
    for (int i = 0; i < rows; ++i) {
        const int twice_predicted = 3 - x[i];
        forge_example::require(2.0f * prediction[i] == twice_predicted);
        const int difference = twice_predicted - twice_observed[i];
        four_times_sum += difference * difference;
    }
    forge_example::require(4.0f * sum == four_times_sum);
}
} // namespace

int main() {
    check_fit(2); // less than one block
    check_fit(4); // one full block
    check_fit(7); // one full block and a tail
}
