#include <linalg>
#include <mdspan>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <type_traits>
#include <vector>

#ifndef FORGE_BACKPORT_LINALG_HPP_INCLUDED
#error "This benchmark compares two linalg backport implementations"
#endif

namespace {
using extents = std::dextents<std::size_t, 2>;
using padded = std::layout_left_padded<std::dynamic_extent>;

struct shape {
    std::size_t rows, cols;
};

constexpr shape shapes[]{
    {4, 4}, {16, 19}, {31, 64}, {32, 1}, {32, 3}, {32, 7}, {32, 8}, {32, 9}, {33, 8},
    {33, 3}, {33, 33}, {47, 64}, {63, 1}, {63, 32}, {64, 8}, {64, 64}, {65, 8}, {65, 65},
    {80, 257}, {127, 31}, {128, 128}, {129, 256}, {193, 65}, {256, 19},
    {256, 256}, {257, 513}, {512, 512}, {1024, 23}, {1025, 1024},
    {4096, 1}, {4096, 3}, {4096, 5}, {4096, 8}, {4096, 127}
};

template<class A, class X, class Y>
[[gnu::noinline]] void product(A a, X x, Y y) {
    std::linalg::matrix_vector_product(a, x, y);
}

template<class T, class Layout>
void measure(shape s, int samples) {
    const auto [m, k] = s;
    using matrix = std::mdspan<const T, extents, Layout>;
    using mapping = typename matrix::mapping_type;
    const auto map = [=] {
        if constexpr (std::is_same_v<Layout, padded>) return mapping(extents(m, k), m + 7);
        else return mapping(extents(m, k));
    }();
    std::vector<T> data(map.required_span_size(), T(-77)), weights(k), result(m);
    std::vector<int> expected(m);
    for (std::size_t j = 0; j < k; ++j) {
        const int w = int((j * 7) % 11) - 5;
        weights[j] = T(w);
        for (std::size_t i = 0; i < m; ++i) {
            const int v = int((i * 13 + j * 17) % 23) - 11;
            data[map(i, j)] = T(v);
            expected[i] += v * w;
        }
    }
    matrix a(data.data(), map);
    std::mdspan x(weights.data(), k);
    std::mdspan y(result.data(), m);
    // The integer reference and all partial sums are exactly representable.
    auto check = [&] {
        if (!std::equal(expected.begin(), expected.end(), result.begin())) std::abort();
    };
    const auto calls = std::clamp<std::size_t>(500000 / (m * k), 1, 4096);
    product(a, x, y);
    check();
    for (int sample = 0; sample < samples; ++sample) {
        std::fill(result.begin(), result.end(), T(-999999));
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < calls; ++i) {
            product(a, x, y);
            std::atomic_signal_fence(std::memory_order_acq_rel);
        }
        const auto end = std::chrono::steady_clock::now();
        check();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
        std::printf("{\"type\":\"%s\",\"layout\":\"%s\",\"rows\":%zu,\"cols\":%zu,"
                    "\"sample\":%d,\"calls\":%zu,\"ns\":%lld}\n",
                    std::is_same_v<T, float> ? "float" : "double",
                    std::is_same_v<Layout, padded> ? "left_padded" : "left",
                    m, k, sample, calls, static_cast<long long>(ns));
    }
}

int number(std::string_view arg) {
    int n = 0;
    const auto end = arg.data() + arg.size();
    const auto parsed = std::from_chars(arg.data(), end, n);
    if (parsed.ec != std::errc{} || parsed.ptr != end) return -1;
    return n;
}
} // namespace

int main(int argc, char** argv) {
    const int size = argc > 1 ? number(argv[1]) : 0;
    const int samples = argc > 2 ? number(argv[2]) : 5;
    if (size < 0 || size > 4096 || samples < 1 || argc > 3) return 2;
    auto run = [samples](shape s) {
        measure<float, std::layout_left>(s, samples);
        measure<float, padded>(s, samples);
        measure<double, std::layout_left>(s, samples);
        measure<double, padded>(s, samples);
    };
    if (size) run({std::size_t(size), std::size_t(size)});
    else for (auto s : shapes) run(s);
}
