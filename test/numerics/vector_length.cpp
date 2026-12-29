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

// Reuse the same executable at different emulated vector lengths.
#include <array>
#include <cstdio>
#include <cstdlib>
#include <linalg>
#include <mdspan>
#include <simd>

#if !defined(FORGE_BACKPORT_SIMD_HPP_INCLUDED) || !defined(FORGE_BACKPORT_LINALG_HPP_INCLUDED)
#error "The vector length checks require both backports"
#endif

#if defined(__ARM_FEATURE_SVE)
#include <arm_sve.h>
static int vector_bytes() { return static_cast<int>(svcntb()); }
#elif defined(__riscv_vector)
#include <riscv_vector.h>
static int vector_bytes() { return static_cast<int>(__riscv_vsetvlmax_e8m1()); }
#else
#error "Compile this test for SVE or RVV"
#endif

using native = std::simd::vec<float>;
using eight = std::simd::vec<float, 8>;

template<class V>
[[gnu::always_inline]] inline void multiply(const float* a, const float* b, float* out, int n) {
    int i = 0;
    for (; i + V::size() <= n; i += V::size()) {
        auto v = std::simd::unchecked_load<V>(a + i) * std::simd::unchecked_load<V>(b + i);
        std::simd::unchecked_store(v, out + i);
    }
    if (i < n) {
        auto v = std::simd::partial_load<V>(a + i, n - i) * std::simd::partial_load<V>(b + i, n - i);
        std::simd::partial_store(v, out + i, n - i);
    }
}

// Stable names make the two builds easy to compare in assembly.
extern "C" [[gnu::noinline]] void product_default(const float* a, const float* b, float* out, int n) {
    multiply<native>(a, b, out, n);
}

extern "C" [[gnu::noinline]] void product_eight(const float* a, const float* b, float* out, int n) {
    multiply<eight>(a, b, out, n);
}

extern "C" [[gnu::noinline]] float inner_product(const float* a, const float* b, int n) {
    using view = std::mdspan<const float, std::dextents<int, 1>>;
    return std::linalg::dot(view(a, n), view(b, n), 0.0f);
}

int main(int argc, char** argv) {
    const int bits = 8 * vector_bytes();
    if (argc != 2 || std::atoi(argv[1]) != bits) {
        std::fprintf(stderr, "Expected %s bits, observed %d\n", argc == 2 ? argv[1] : "?", bits);
        return 1;
    }

    // The products and all partial sums are exactly representable in float.
    constexpr int count = 257;
    constexpr float guard = -9999;
    std::array<float, count> a, b;
    std::array<int, count> expected;
    for (int i = 0; i < count; ++i) {
        a[i] = float(i % 17 - 8);
        b[i] = float(i % 13 - 6);
        expected[i] = (i % 17 - 8) * (i % 13 - 6);
    }
    int sum = 0;
    for (int n = 0; n <= count; ++n) {
        if (n) sum += expected[n - 1];
        if (inner_product(a.data(), b.data(), n) != sum) return 2;
        for (auto product : {product_default, product_eight}) {
            std::array<float, count + 2> out;
            out.fill(guard);
            product(a.data(), b.data(), out.data() + 1, n);
            if (out.front() != guard || out.back() != guard) return 3;
            for (int i = 0; i < count; ++i) {
                if (out[i + 1] != (i < n ? float(expected[i]) : guard)) return 4;
            }
        }
    }
    std::printf("bits=%d default_f32=%d fixed_f32=%d prefixes=%d\n", bits,
                int(native::size()), int(eight::size()), count + 1);
}
