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

// Slide a 3x3 box filter over a changing map. Reuse only clean, overlapping runs.
#include <algorithm>
#include <array>
#include <cstdio>
#include <linalg>
#include <mdspan>
#include <simd>
#include <utility>

namespace {
constexpr int height = 7, width = 17, stride = 21;
constexpr int rows = 23, cols = 43, pitch = 48;
using map_view = std::mdspan<int, std::extents<int, rows, cols>, std::layout_right_padded<pitch>>;
using window = std::mdspan<int, std::extents<int, height, width>, std::layout_right_padded<stride>>;

struct point {
    int row, col;
};
struct step {
    point origin, edit;
};

template<class V>
int slide(map_view map, window previous, window next, point old, step s) {
    const auto [top, left] = s.origin;
    const auto [r, c] = s.edit;
    int computed = 0;
    for (int y = top; y < top + height; ++y) {
        auto clean = [&](int x) {
            const bool overlap = y >= old.row && y < old.row + height &&
                                 x >= old.col && x < old.col + width;
            // A 2x3 edit also affects filter centers one cell outside its edges.
            const bool affected = y >= r - 1 && y < r + 3 && x >= c - 1 && x < c + 4;
            return overlap && !affected;
        };
        for (int x = left; x < left + width;) {
            const int first = x;
            const bool reuse = clean(x);
            while (x < left + width && clean(x) == reuse) ++x;
            const auto out = std::submdspan(next, y - top, std::pair{first - left, x - left});
            if (reuse) {
                const auto in = std::submdspan(previous, y - old.row,
                                              std::pair{first - old.col, x - old.col});
                std::linalg::copy(in, out);
                continue;
            }

            // Include one input cell on every side of the output run.
            const auto src = std::submdspan(map, std::pair{y - 1, y + 2}, std::pair{first - 1, x + 1});
            const int n = x - first;
            for (int i = 0; i < n; i += V::size()) {
                V sum(0);
                for (int dy = 0; dy < 3; ++dy)
                    for (int dx = 0; dx < 3; ++dx)
                        sum += std::simd::partial_load<V>(&src[dy, dx + i], n - i);
                std::simd::partial_store(sum, out.data_handle() + i, n - i);
            }
            computed += n;
        }
    }
    return computed;
}

constexpr step path[] = {
    {{1, 1}, {0, 0}}, {{1, 1}, {20, 38}}, {{1, 1}, {4, 6}},
    {{2, 4}, {4, 1}}, {{2, 21}, {9, 24}}, {{3, 22}, {2, 21}},
    {{10, 22}, {12, 38}}, {{15, 25}, {21, 40}}, {{14, 9}, {15, 16}},
    {{13, 1}, {4, 3}}, {{1, 1}, {20, 0}}
};

template<class V>
bool check() {
    std::array<int, rows * pitch> cells;
    for (int i = 0; i < rows * pitch; ++i) cells[i] = (i * (53 + 11 * i)) % 1009;
    auto reference = cells;
    map_view map(cells.data());
    std::array<int, height * stride> a{}, b{};
    window previous(a.data()), next(b.data());
    point old{-height, -width};
    int total = 0;
    for (step s : path) {
        const auto [r, c] = s.edit;
        const auto patch = std::submdspan(map, std::pair{r, r + 2}, std::pair{c, c + 3});
        for (int i = 0; i < 2; ++i)
            for (int j = 0; j < 3; ++j) {
                ++patch[i, j];
                ++reference[(r + i) * pitch + c + j];
            }
        std::fill_n(next.data_handle(), height * stride, -1);
        const int computed = slide<V>(map, previous, next, old, s);
        if (cells != reference) return false;

        // Rebuild every visible sum from raw storage. Positive edits change
        // every affected sum, so equal old values must have been reusable.
        int needed = 0;
        for (int i = 0; i < height; ++i) {
            for (int j = 0; j < width; ++j) {
                const int y = s.origin.row + i, x = s.origin.col + j;
                int expected = 0;
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx)
                        expected += reference[(y + dy) * pitch + x + dx];
                if (next.data_handle()[i * stride + j] != expected) return false;
                const int u = y - old.row, v = x - old.col;
                if (u < 0 || u >= height || v < 0 || v >= width ||
                    previous.data_handle()[u * stride + v] != expected)
                    ++needed;
            }
            for (int j = width; j < stride; ++j)
                if (next.data_handle()[i * stride + j] != -1) return false;
        }
        if (computed != needed) return false;
        total += computed;
        old = s.origin;
        std::swap(previous, next);
    }
    std::printf("sliding_window lanes=%d computed=%d\n", int(V::size()), total);
    return true;
}
} // namespace

int main() {
    if (!check<std::simd::vec<int>>()) return 1;
    if (!check<std::simd::vec<int, 7>>()) return 2;
}
