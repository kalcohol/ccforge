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

// Demonstrates: converting padded RGB rows and delivering selected positions in small batches
// Key APIs: std::simd::partial_load, std::simd::compress, std::simd::partial_store
// Requires: SIMD; C++23
// See also: docs/backports/simd.md

#include <simd>

#include "../example_support.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace {
namespace sx = std::simd;
using byte = std::uint8_t;
using word = std::uint32_t;
constexpr word width = 11, pitch = 16;

struct row {
    std::array<byte, pitch> red, green, blue, gray;
};

// Borrow the row until all positions have been delivered.
class scanline {
    using block = sx::vec<word, 8>;
    static constexpr std::size_t lanes = block::size();

    row& line;
    word origin, threshold;
    std::size_t x = 0;
    std::array<word, lanes> pending{};
    std::size_t first = 0, last = 0;

    void refill() {
        const auto n = std::min(lanes, width - x);
        auto load = [&](const auto& plane) {
            const auto pixels = std::span(plane).subspan(x, n);
            return n == lanes ? sx::unchecked_load<block>(pixels) : sx::partial_load<block>(pixels);
        };
        // The weights sum to 256, so shifting the rounded sum gives a byte.
        const auto gray = (load(line.red) * block(77u) + load(line.green) * block(150u)
                           + load(line.blue) * block(29u) + block(128u)) >> 8;
        auto output = std::span(line.gray).subspan(x, n);
        if (n == lanes) sx::unchecked_store(gray, output, sx::flag_convert);
        else sx::partial_store(gray, output, sx::flag_convert);

        // Zero-filled tail lanes would pass a threshold of zero.
        const block lane([](auto i) { return static_cast<word>(i); });
        const auto selected = (lane < block(static_cast<word>(n))) & (gray >= block(threshold));
        const auto positions = block(origin + static_cast<word>(x)) + lane;
        first = 0;
        last = static_cast<std::size_t>(sx::reduce_count(selected));
        // Save only the selected prefix. The next pull may need several of its positions.
        sx::partial_store(sx::compress(positions, selected), std::span(pending).first(last));
        x += n;
    }

public:
    scanline(row& data, word y, word cutoff) : line(data), origin(y * width), threshold(cutoff) {}

    // Reaching the end of the row can still leave positions to deliver.
    bool done() const { return x == width && first == last; }

    // Fill the requested span or stop at the end of this row.
    std::size_t pull(std::span<word> out) {
        const auto capacity = out.size();
        while (!out.empty() && !done()) {
            if (first == last) refill();
            const auto n = std::min(last - first, out.size());
            std::copy_n(pending.data() + first, n, out.data());
            first += n;
            out = out.subspan(n);
        }
        return capacity - out.size();
    }
};
} // namespace

int main() {
    for (word cutoff : {0u, 128u, 256u}) {
        for (word y = 0; y < 2; ++y) {
            row line{};
            line.gray.fill(165);
            auto expected = line.gray;
            std::array<word, width> positions{};
            std::size_t hits = 0;
            for (word x = 0; x < width; ++x) {
                line.red[x] = static_cast<byte>(128 + 51 * x + 11 * y);
                line.green[x] = static_cast<byte>(128 + 119 * x + 53 * y);
                line.blue[x] = static_cast<byte>(128 + 23 * x + 71 * y);
                expected[x] = static_cast<byte>((77 * line.red[x] + 150 * line.green[x]
                                                + 29 * line.blue[x] + 128) / 256);
                if (expected[x] >= cutoff) positions[hits++] = y * width + x;
            }

            scanline scan(line, y, cutoff);
            std::size_t delivered = 0;
            while (!scan.done()) {
                // No capacity pauses the scan, even halfway through a packed block.
                const auto before = line.gray;
                forge_example::require(scan.pull({}) == 0 && line.gray == before);
                std::array<word, 2> batch{99, 99};
                const auto count = scan.pull(batch);
                forge_example::require(count == std::min(batch.size(), hits - delivered));
                forge_example::require(count != 0 || scan.done());
                for (auto value : std::span(batch).first(count)) {
                    forge_example::require(value == positions[delivered]);
                    ++delivered;
                }
                for (auto value : std::span(batch).subspan(count))
                    forge_example::require(value == 99);
            }
            forge_example::require(delivered == hits);
            forge_example::require(line.gray == expected); // Includes the untouched row padding.
        }
    }
}
