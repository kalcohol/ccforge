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

// Demonstrates: turn a padded grayscale negative into a rotated positive, one band at a time
// Key APIs: std::submdspan, std::simd::partial_load, std::linalg::copy, std::execution::when_all
// Requires: Forge runtime, senders, mdspan, submdspan, simd and linalg
// See also: docs/examples.md

#include <forge/static_thread_pool.hpp>

#include "../example_support.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <execution>
#include <linalg>
#include <mdspan>
#include <simd>
#include <span>
#include <utility>

namespace {
namespace ex = std::execution;
using forge_example::require;
using pixel = std::uint8_t;

constexpr std::size_t width = 29, height = 13;
constexpr std::size_t src_pitch = 32, dst_pitch = 16;
constexpr std::size_t tile_width = 12, tile_height = 5;
using negative = std::array<pixel, height * src_pitch>;
using positive = std::array<pixel, width * dst_pitch>;

void convert(const negative& film, positive& print, std::size_t x, std::size_t y) {
    // A column of the destination view is a row of the rotated image.
    using dims = std::dextents<std::size_t, 2>;
    std::mdspan<const pixel, dims> src(film.data(), height, src_pitch);
    std::mdspan<pixel, dims, std::layout_left> dst(print.data(), dst_pitch, width);
    const auto h = std::min(tile_height, height - y);
    const auto w = std::min(tile_width, width - x);
    auto input = std::submdspan(src, std::pair{y, y + h}, std::pair{x, x + w});
    auto output = std::submdspan(dst, std::pair{height - y - h, height - y}, std::pair{x, x + w});

    // Flip vertically in a small contiguous tile. The layout change in
    // copy supplies the transpose, completing a clockwise quarter turn.
    std::array<pixel, tile_width * tile_height> scratch;
    std::mdspan<pixel, dims> tile(scratch.data(), h, w);
    using lanes = std::simd::vec<std::uint32_t, 8>;
    for (std::size_t row = 0; row < h; ++row) {
        for (std::size_t col = 0; col < w; col += lanes::size()) {
            const auto n = std::min<std::size_t>(lanes::size(), w - col);
            auto values = std::simd::partial_load<lanes>(std::span(&input[row, col], n));
            auto target = std::span(&tile[h - row - 1, col], n);
            std::simd::partial_store(lanes(255u) - values, target, std::simd::flag_convert);
        }
    }
    std::linalg::copy(tile, output);
}

// A band produces complete destination rows. Both jobs must finish before
// the caller can publish those rows, pause the scan or recycle the input.
auto next_band(forge::static_thread_pool& pool, const negative& film,
               positive& print, std::size_t x) -> std::size_t {
    auto stripe = [&](std::size_t first) {
        return ex::schedule(pool.get_scheduler()) | ex::then([&, first] {
            for (auto y = first; y < height; y += 2 * tile_height)
                convert(film, print, x, y);
        });
    };
    require(std::this_thread::sync_wait(ex::when_all(stripe(0), stripe(tile_height))));
    return std::min(width, x + tile_width);
}
} // namespace

int main() {
    negative film;
    film.fill(0xa7);
    for (std::size_t y = 0; y < height; ++y)
        for (std::size_t x = 0; x < width; ++x)
            film[y * src_pitch + x] = static_cast<pixel>(31 * y + 13 * x);

    forge::static_thread_pool pool{2};
    positive print;
    print.fill(0xd3);
    std::size_t ready = 0;
    while (ready < width) {
        ready = next_band(pool, film, print, ready);
        // The scalar reference uses only physical offsets. Check the right
        // edge padding and untouched future rows at every publication point.
        for (std::size_t row = 0; row < width; ++row) {
            for (std::size_t col = 0; col < dst_pitch; ++col) {
                const int expected = row < ready && col < height
                    ? 255 - film[(height - 1 - col) * src_pitch + row] : 0xd3;
                require(print[row * dst_pitch + col] == expected);
            }
        }
    }
}
