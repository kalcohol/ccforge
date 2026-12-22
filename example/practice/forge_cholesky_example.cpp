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

// Demonstrates: blocked Cholesky factorization with two disjoint sets of block rows
// Key APIs: std::submdspan, std::linalg, forge::static_thread_pool, std::execution::when_all
// Requires: Forge runtime, senders, mdspan, submdspan and linalg
// See also: docs/backports/linalg.md

#include <forge/static_thread_pool.hpp>
#include "../example_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <execution>
#include <iostream>
#include <linalg>
#include <mdspan>
#include <utility>

namespace {

namespace ex = std::execution;
namespace la = std::linalg;
using forge_example::require;

constexpr int n = 8;
constexpr int width = 3;
constexpr int blocks = (n + width - 1) / width;
using matrix = std::mdspan<double, std::extents<int, n, n>>;

auto tile(matrix a, int i, int j) {
    auto bounds = [](int b) { return std::pair{b * width, std::min((b + 1) * width, n)}; };
    return std::submdspan(a, bounds(i), bounds(j));
}

// Scalar Cholesky on one diagonal tile or the full matrix. Leave the upper half intact.
bool diagonal(auto a) {
    for (int j = 0; j < a.extent(0); ++j) {
        double pivot = a[j, j];
        for (int p = 0; p < j; ++p)
            pivot -= a[j, p] * a[j, p];
        if (!(pivot > 0) || !std::isfinite(pivot))
            return false;
        a[j, j] = std::sqrt(pivot);
        for (int i = j + 1; i < a.extent(0); ++i) {
            double x = a[i, j];
            for (int p = 0; p < j; ++p)
                x -= a[i, p] * a[j, p];
            a[i, j] = x / a[j, j];
        }
    }
    return true;
}

// A_ij -= L_ik * transpose(L_jk). Each call has its own product storage.
void update(matrix a, int i, int j, int k) {
    auto out = tile(a, i, j);
    auto left = tile(a, i, k);
    std::array<double, width * width> scratch;
    std::mdspan<double, std::dextents<int, 2>> product(scratch.data(), out.extent(0), out.extent(1));
    if (i == j)
        la::symmetric_matrix_rank_k_update(1.0, left, product, la::lower_triangle);
    else
        la::matrix_product(left, la::transposed(tile(a, j, k)), product);

    for (int row = 0; row < out.extent(0); ++row) {
        const int cols = i == j ? row + 1 : out.extent(1);
        for (int col = 0; col < cols; ++col)
            out[row, col] -= product[row, col];
    }
}

// Each branch owns alternate block rows. Only the caller outside the pool waits.
bool run_rows(forge::static_thread_pool& pool, int first, auto work) {
    auto submit = [&](int start) {
        return ex::schedule(pool.get_scheduler()) | ex::then([=] {
            for (int i = start; i < blocks; i += 2)
                work(i);
        });
    };
    return std::this_thread::sync_wait(ex::when_all(submit(first), submit(first + 1))).has_value();
}

enum class result { ok, bad_pivot, stopped };

result factor(matrix a, forge::static_thread_pool& pool) {
    for (int k = 0; k < blocks; ++k) {
        if (!diagonal(tile(a, k, k)))
            return result::bad_pivot;
        if (k + 1 == blocks)
            break;

        // Solve L_ik * transpose(L_kk) = A_ik in place below the diagonal.
        if (!run_rows(pool, k + 1, [=](int i) {
                la::triangular_matrix_matrix_right_solve(la::transposed(tile(a, k, k)),
                    la::upper_triangle, la::explicit_diagonal, tile(a, i, k));
            }))
            return result::stopped;

        // The whole column k is now read-only. Finish all updates before advancing k.
        if (!run_rows(pool, k + 1, [=](int i) {
                for (int j = k + 1; j <= i; ++j)
                    update(a, i, j, k);
            }))
            return result::stopped;
    }
    return result::ok;
}

} // namespace

int main() {
    // Form A = L * transpose(L) from small integers with positive diagonal.
    // All intermediate results in this example are exact in double.
    auto lower = [](int i, int j) {
        if (i < j) return 0;
        if (i == j) return 2;
        return (3 * i + j) % 5 - 2;
    };
    std::array<double, n * n> input{};
    matrix a(input.data());
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            for (int p = 0; p < n; ++p)
                a[i, j] += lower(i, p) * lower(j, p);

    auto serial = input;
    auto parallel = input;
    forge::static_thread_pool pool{2};
    require(diagonal(matrix(serial.data())));
    require(factor(matrix(parallel.data()), pool) == result::ok);
    require(parallel == serial);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            require(parallel[i * n + j] == (i >= j ? lower(i, j) : a[i, j]));

    // Failed in-place factorizations can leave earlier tiles modified.
    auto singular = input;
    singular.back() -= 4;
    require(factor(matrix(singular.data()), pool) == result::bad_pivot);
    pool.shutdown();
    require(factor(a, pool) == result::stopped);
    std::cout << "Cholesky verified for block sizes 3, 3, 2\n";
}
