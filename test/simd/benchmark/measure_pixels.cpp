#include <simd>

#ifndef FORGE_BACKPORT_SIMD_HPP_INCLUDED
#error This benchmark requires the SIMD backport.
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace {
namespace sx = std::simd;
using byte = std::uint8_t;
using word = std::uint32_t;
constexpr std::size_t width = 1001, height = 129, pitch = 1030;
constexpr std::size_t storage = height * pitch;
enum class operation { widen, narrow, gray, select, image };

struct input {
    std::vector<byte> r, g, b, gray;
    std::vector<word> wide;

    input() : r(storage), g(storage), b(storage), gray(storage), wide(storage) {
        word state = 12917;
        for (auto* plane : {&r, &g, &b}) {
            for (auto& v : *plane) {
                state = state * 1664525u + 1013904223u;
                v = static_cast<byte>(state >> 24);
            }
        }
        for (std::size_t i = 0; i < storage; ++i) {
            gray[i] = static_cast<byte>((77 * r[i] + 150 * g[i] + 29 * b[i] + 128) / 256);
            wide[i] = r[i] + 256u * static_cast<word>(i);
        }
    }
};

struct output {
    std::vector<byte> bytes;
    std::vector<word> words;
    std::size_t count = 0;

    output() : bytes(storage, 165), words(storage, word(-1)) {}
    bool operator==(const output&) const = default;
};

template<operation Op>
void plain(const input& src, output& dst, word threshold) {
    std::size_t count = 0;
    for (std::size_t row = 0; row < height; ++row) {
        for (std::size_t x = 0; x < width; ++x) {
            const auto i = row * pitch + x;
            if constexpr (Op == operation::widen) dst.words[i] = src.r[i];
            if constexpr (Op == operation::narrow) dst.bytes[i] = static_cast<byte>(src.wide[i]);
            if constexpr (Op == operation::gray || Op == operation::image) {
                dst.bytes[i] = static_cast<byte>((src.r[i] * 77u + src.g[i] * 150u +
                                                 src.b[i] * 29u + 128u) >> 8);
            }
            if constexpr (Op == operation::select || Op == operation::image) {
                const auto v = Op == operation::image ? dst.bytes[i] : src.gray[i];
                if (v >= threshold) dst.words[count++] = static_cast<word>(row * width + x);
            }
        }
    }
    dst.count = count;
}

enum class extent { partial, split, remaining };

template<operation Op, class V, extent Mode>
void scan(const input& src, output& dst, word threshold) {
    constexpr std::size_t lanes = V::size();
    std::size_t count = 0;
    for (std::size_t row = 0; row < height; ++row) {
        auto block = [&]<bool Full>(std::size_t x, std::size_t n) {
            const auto i = row * pitch + x;
            auto read = [&](const auto& plane) {
                auto part = std::span(plane).subspan(i, n);
                if constexpr (Full) return sx::unchecked_load<V>(part);
                else return sx::partial_load<V>(part);
            };
            V value;
            if constexpr (Op == operation::widen) value = read(src.r);
            if constexpr (Op == operation::narrow) value = read(src.wide);
            if constexpr (Op == operation::select) value = read(src.gray);
            if constexpr (Op == operation::gray || Op == operation::image) {
                value = (read(src.r) * V(77u) + read(src.g) * V(150u) +
                         read(src.b) * V(29u) + V(128u)) >> 8;
            }

            if constexpr (Op == operation::widen) {
                auto out = std::span(dst.words).subspan(i, n);
                if constexpr (Full) sx::unchecked_store(value, out);
                else sx::partial_store(value, out);
            } else if constexpr (Op != operation::select) {
                auto out = std::span(dst.bytes).subspan(i, n);
                if constexpr (Full) sx::unchecked_store(value, out, sx::flag_convert);
                else sx::partial_store(value, out, sx::flag_convert);
            }
            if constexpr (Op == operation::select || Op == operation::image) {
                const V lane([](auto j) { return static_cast<word>(j); });
                auto keep = value >= V(threshold);
                // Zero-filled tail lanes would otherwise match a zero threshold.
                if constexpr (!Full) keep &= lane < V(static_cast<word>(n));
                const auto hits = static_cast<std::size_t>(sx::reduce_count(keep));
                if (hits) {
                    const auto index = V(static_cast<word>(row * width + x)) + lane;
                    sx::partial_store(sx::compress(index, keep), std::span(dst.words).subspan(count, hits));
                    count += hits;
                }
            }
        };

        std::size_t x = 0;
        if constexpr (Mode != extent::partial) {
            for (; width - x >= lanes; x += lanes)
                block.template operator()<true>(x, Mode == extent::split ? lanes : width - x);
        }
        for (; x < width; x += lanes)
            block.template operator()<false>(x, std::min(width - x, lanes));
    }
    dst.count = count;
}

using kernel = void (*)(const input&, output&, word);
void measure(const input& src, const output& reference, word threshold, std::size_t iterations,
             const char* name, const char* mode, int lanes, kernel run) {
    output dst;
    run(src, dst, threshold);
    if (dst != reference) std::abort();
    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    for (std::size_t i = 0; i < iterations; ++i) {
        run(src, dst, threshold);
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - start).count();
    if (dst != reference) std::abort();
    std::printf("simd_pixels,op=%s,mode=%s,lanes=%d,pixels=%zu,threshold=%u,hits=%zu,iterations=%zu,ns=%lld\n",
                name, mode, lanes, width * height, static_cast<unsigned>(threshold), dst.count,
                iterations, static_cast<long long>(ns));
}

template<operation Op>
void compare(const input& src, std::size_t iterations, const char* name, word threshold = 0) {
    output expected;
    plain<Op>(src, expected, threshold);
    auto bench = [&](const char* mode, int lanes, kernel run) {
        measure(src, expected, threshold, iterations, name, mode, lanes, run);
    };
    bench("plain", 1, plain<Op>);
    auto vectors = [&]<class V>(V) {
        bench("partial", V::size(), scan<Op, V, extent::partial>);
        bench("split", V::size(), scan<Op, V, extent::split>);
        bench("remaining", V::size(), scan<Op, V, extent::remaining>);
    };
    vectors(sx::vec<word, 4>{});
    vectors(sx::vec<word, 8>{});
    vectors(sx::vec<word, 16>{});
}

// Reorder the same row twice, preserving its histogram and its number of hits.
void compare_order(input& src, std::size_t iterations) {
    constexpr word cut = 128;
    for (std::size_t row = 0; row < height; ++row) {
        auto bytes = std::span(src.gray).subspan(row * pitch, width);
        std::partition(bytes.begin(), bytes.end(), [](byte v) { return v >= cut; });
    }
    compare<operation::select>(src, iterations, "select_grouped", cut);
    for (std::size_t row = 0; row < height; ++row) {
        auto bytes = std::span(src.gray).subspan(row * pitch, width);
        const std::size_t hits = std::count_if(bytes.begin(), bytes.end(), [](byte v) { return v >= cut; });
        std::array<byte, width> spread;
        std::size_t yes = 0, no = hits;
        for (std::size_t x = 0; x < width; ++x) {
            const bool take = (x + 1) * hits / width != x * hits / width;
            spread[x] = bytes[take ? yes++ : no++];
        }
        std::copy(spread.begin(), spread.end(), bytes.begin());
    }
    compare<operation::select>(src, iterations, "select_spread", cut);
}
} // namespace

int main(int argc, char** argv) {
    std::size_t iterations = 5;
    if (argc > 2) return 2;
    if (argc == 2) {
        std::string_view arg(argv[1]);
        const auto end = arg.data() + arg.size();
        const auto result = std::from_chars(arg.data(), end, iterations);
        if (result.ec != std::errc{} || result.ptr != end || !iterations) return 2;
    }
    input src;
    compare<operation::widen>(src, iterations, "widen");
    compare<operation::narrow>(src, iterations, "narrow");
    compare<operation::gray>(src, iterations, "gray");
    for (word threshold : {0u, 128u, 216u}) {
        compare<operation::select>(src, iterations, "select", threshold);
        compare<operation::image>(src, iterations, "image", threshold);
    }
    compare_order(src, iterations);
}
