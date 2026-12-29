#include <linalg>
#include <mdspan>
#include <simd>

#if !defined(FORGE_BACKPORT_SIMD_HPP_INCLUDED) || !defined(FORGE_BACKPORT_LINALG_HPP_INCLUDED)
#error This benchmark requires both backports.
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <string_view>

using std::size_t;
using vec = std::simd::vec<float, 8>;
static_assert(std::simd::vec<float>::size() == vec::size());

// Stable symbol names allow inspection of the actual timed functions.
#define ENTRY extern "C" __attribute__((noinline))

ENTRY void loop_mul(const float* x, const float* y, float* out, size_t n) {
    for (size_t i = 0; i < n; ++i) out[i] = x[i] * y[i];
}

ENTRY void simd_mul(const float* x, const float* y, float* out, size_t n) {
    size_t i = 0;
    for (; n - i >= 8; i += 8) {
        const auto z = std::simd::unchecked_load<vec>(x + i) * std::simd::unchecked_load<vec>(y + i);
        std::simd::unchecked_store(z, out + i);
    }
    for (; i < n; ++i) out[i] = x[i] * y[i];
}

ENTRY void loop_dot(const float* x, const float* y, float* out, size_t n) {
    float sum = 0;
    for (size_t i = 0; i < n; ++i) sum += x[i] * y[i];
    *out = sum;
}

// Control for shortening the accumulation dependency chain without explicit SIMD.
ENTRY void grouped_dot(const float* x, const float* y, float* out, size_t n) {
    float sum = 0;
    size_t i = 0;
    for (; n - i >= 8; i += 8) {
        float part = x[i] * y[i];
        for (size_t j = 1; j < 8; ++j) part += x[i + j] * y[i + j];
        sum += part;
    }
    for (; i < n; ++i) sum += x[i] * y[i];
    *out = sum;
}

ENTRY void simd_dot(const float* x, const float* y, float* out, size_t n) {
    float sum = 0;
    size_t i = 0;
    for (; n - i >= 8; i += 8) {
        const auto z = std::simd::unchecked_load<vec>(x + i) * std::simd::unchecked_load<vec>(y + i);
        sum += std::simd::reduce(z);
    }
    for (; i < n; ++i) sum += x[i] * y[i];
    *out = sum;
}

ENTRY void linalg_dot(const float* x, const float* y, float* out, size_t n) {
    using view = std::mdspan<const float, std::dextents<size_t, 1>>;
    *out = std::linalg::dot(view(x, n), view(y, n), 0.0f);
}

struct kernel {
    const char* name;
    decltype(&loop_dot) call;
    bool elementwise;
};

int main(int argc, char** argv) {
    const std::string_view mode = argc == 2 ? argv[1] : "";
    if (mode != "verify" && mode != "forward" && mode != "reverse") return 2;
    kernel tests[] = {{"loop_mul", loop_mul, true}, {"simd_mul", simd_mul, true},
                      {"loop_dot", loop_dot, false}, {"grouped_dot", grouped_dot, false},
                      {"simd_dot", simd_dot, false}, {"linalg_dot", linalg_dot, false}};
    if (mode == "reverse") std::ranges::reverse(tests);

    constexpr std::array<size_t, 6> sizes{7, 8, 11, 1024, 1027, 65539};
    alignas(64) float x[sizes.back()], y[sizes.back()], out[sizes.back() + 8];
    for (size_t n : sizes) {
        // Integer products and all possible partial sums fit exactly in float.
        int expected = 0;
        for (size_t i = 0; i < n; ++i) {
            const int a = int((i * 5 + 1) % 17) - 8;
            const int b = int((i * 7 + 3) % 19) - 9;
            x[i] = float(a);
            y[i] = float(b);
            expected += a * b;
        }
        for (auto k : tests) {
            const auto count = k.elementwise ? n : 1;
            auto correct = [&] {
                for (size_t i = 0; i < count; ++i) {
                    const int ref = k.elementwise ? int(x[i]) * int(y[i]) : expected;
                    if (out[i] != float(ref)) return false;
                }
                for (size_t i = count; i < n + 8; ++i)
                    if (out[i] != -9999999.0f) return false;
                return true;
            };
            auto run = [&](size_t iterations) {
                for (size_t j = 0; j < iterations; ++j) {
                    k.call(x, y, out, n);
                    asm volatile("" : : "r"(x), "r"(y), "r"(out) : "memory");
                }
            };
            std::fill_n(out, n + 8, -9999999.0f);
            run(1);
            if (!correct()) {
                std::fprintf(stderr, "%s n=%zu output mismatch\n", k.name, n);
                return 1;
            }
            if (mode == "verify") continue;
            run(1 + 16384 / n);
            const size_t iterations = (1u << 22) / n;
            const auto start = std::chrono::steady_clock::now();
            run(iterations);
            const auto end = std::chrono::steady_clock::now();
            if (!correct()) {
                std::fprintf(stderr, "%s n=%zu output mismatch\n", k.name, n);
                return 1;
            }
            const auto ns = std::chrono::duration<double, std::nano>(end - start).count();
            std::printf("%s,%zu,%zu,%.0f\n", k.name, n, iterations, ns);
        }
    }
}
