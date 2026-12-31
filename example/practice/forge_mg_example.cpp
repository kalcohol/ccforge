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

// Demonstrates: a multigrid V-cycle on a periodic cube with two disjoint output slabs
// Key APIs: std::mdspan, std::submdspan, std::linalg::copy, forge::static_thread_pool, std::execution::when_all
// Requires: Forge runtime, senders, mdspan, submdspan and linalg
// See also: docs/backports/linalg.md

#include <forge/static_thread_pool.hpp>
#include "../example_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <execution>
#include <functional>
#include <iomanip>
#include <iostream>
#include <linalg>
#include <mdspan>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace ex = std::execution;
using forge_example::require;
using grid = std::mdspan<double, std::dextents<int, 3>>;

// Interior points run from 1 to n in each dimension. Each face of the
// cube has one extra layer of cells for values from the opposite face.
struct cube {
    int side;
    std::vector<double> cells;

    explicit cube(int n) : side(n + 2), cells(side * side * side) {}
    grid view() & { return grid(cells.data(), side, side, side); }
};

void wrap(grid a) {
    using std::full_extent;
    using std::submdspan;
    const int n = a.extent(0) - 2;
    const std::array faces{std::pair{n, 0}, std::pair{1, n + 1}};
    // Do one axis at a time. Each later copy includes the edges and
    // corners filled by earlier copies, even for strided planes.
    for (auto [src, dst] : faces)
        std::linalg::copy(submdspan(a, full_extent, full_extent, src),
                          submdspan(a, full_extent, full_extent, dst));
    for (auto [src, dst] : faces)
        std::linalg::copy(submdspan(a, full_extent, src, full_extent),
                          submdspan(a, full_extent, dst, full_extent));
    for (auto [src, dst] : faces)
        std::linalg::copy(submdspan(a, src, full_extent, full_extent),
                          submdspan(a, dst, full_extent, full_extent));
}

// A point may read its own old output, but all its neighbors come
// from a separate, immutable input grid.
struct sweep {
    forge::static_thread_pool* pool;

    void operator()(grid out, auto point) const {
        const int n = out.extent(0) - 2;
        auto slab = [=](int first, int last) {
            for (int z = first; z <= last; ++z)
                for (int y = 1; y <= n; ++y)
                    for (int x = 1; x <= n; ++x)
                        out[z, y, x] = point(z, y, x);
        };

        // Run coarse grids inline to avoid scheduling very short loops.
        if (!pool || n < 16) {
            slab(1, n);
        } else {
            auto submit = [&](int first, int last) {
                return ex::schedule(pool->get_scheduler())
                     | ex::then([=] { slab(first, last); });
            };
            auto done = ex::when_all(submit(1, n / 2), submit(n / 2 + 1, n));
            require(std::this_thread::sync_wait(std::move(done)));
        }
        // Only after the join can we safely copy the new boundary.
        wrap(out);
    }
};

// NAS Parallel Benchmarks, RNR-94-007, section 2.2.2, tables 2.3 and 2.4.
// The 26 neighbors touch the center cell on 6 faces, 12 edges and 8 corners.
struct stencil {
    double center, face, edge, corner;

    double operator()(grid a, int z, int y, int x) const {
        auto cross = [&](int k) {
            return a[k, y - 1, x] + a[k, y + 1, x] + a[k, y, x - 1] + a[k, y, x + 1];
        };
        auto diagonal = [&](int k) {
            return a[k, y - 1, x - 1] + a[k, y - 1, x + 1] + a[k, y + 1, x - 1] + a[k, y + 1, x + 1];
        };
        return center * a[z, y, x]
             + face * (cross(z) + a[z - 1, y, x] + a[z + 1, y, x])
             + edge * (diagonal(z) + cross(z - 1) + cross(z + 1))
             + corner * (diagonal(z - 1) + diagonal(z + 1));
    }
};

constexpr stencil laplacian{-8.0 / 3, 0, 1.0 / 6, 1.0 / 12};
constexpr stencil project{0.5, 0.25, 0.125, 0.0625};
constexpr stencil smooth{-3.0 / 8, 1.0 / 32, -1.0 / 64, 0};

// Coarse points coincide with even fine coordinates. For each odd
// coordinate average the two nearest samples along that axis.
double interpolate(grid coarse, int z, int y, int x) {
    double sum = 0;
    int count = 0;
    for (int k = z / 2; k <= (z + 1) / 2; ++k)
        for (int j = y / 2; j <= (y + 1) / 2; ++j)
            for (int i = x / 2; i <= (x + 1) / 2; ++i) {
                sum += coarse[k, j, i];
                ++count;
            }
    return sum / count;
}

// Keep the two work grids at each resolution across all four V-cycles.
struct level {
    cube residual, change;
    explicit level(int n) : residual(n), change(n) {}
};

void correct(sweep apply, std::span<level> levels) {
    grid r = levels.front().residual.view(), d = levels.front().change.view();
    // The previous correction can still be here. Overwrite every cell
    // before using this level to compute a new correction.
    if (levels.size() == 1) {
        apply(d, [=](int z, int y, int x) { return smooth(r, z, y, x); });
        return;
    }
    // Restrict the residual, solve at half resolution, then interpolate.
    auto coarse = levels.subspan(1);
    apply(coarse.front().residual.view(), [=](int z, int y, int x) {
        return project(r, 2 * z, 2 * y, 2 * x);
    });
    correct(apply, coarse);
    grid c = coarse.front().change.view();
    apply(d, [=](int z, int y, int x) { return interpolate(c, z, y, x); });
    apply(r, [=](int z, int y, int x) {
        return r[z, y, x] - laplacian(d, z, y, x);
    });
    apply(d, [=](int z, int y, int x) { return d[z, y, x] + smooth(r, z, y, x); });
}

// NPB assigns -1 and +1 to the ten smallest and ten largest draws.
// The NPB generator multiplies by 5^13 modulo 2^46. Unsigned wrap
// preserves those low 46 bits. Only the ordering of the draws matters.
void seed(grid rhs) {
    using draw = std::pair<std::uint64_t, int>;
    constexpr std::uint64_t modulus = 1ULL << 46;
    std::uint64_t state = 314159265;
    std::array<draw, 10> low{}, high{};
    low.fill({modulus, 0});
    auto keep = [](auto& ranked, draw value, auto before) {
        if (before(value, ranked.back())) {
            ranked.back() = value;
            std::sort(ranked.begin(), ranked.end(), before);
        }
    };
    const int n = rhs.extent(0) - 2;
    for (int z = 1; z <= n; ++z)
        for (int y = 1; y <= n; ++y)
            for (int x = 1; x <= n; ++x) {
                state = (state * 1220703125) % modulus;
                draw sample{state, rhs.mapping()(z, y, x)};
                keep(low, sample, std::less<>{});
                keep(high, sample, std::greater<>{});
            }
    for (auto p : low) rhs.data_handle()[p.second] = -1;
    for (auto p : high) rhs.data_handle()[p.second] = 1;
    wrap(rhs);
}

double solve(int n, sweep apply) {
    cube forcing(n), solution(n);
    std::vector<level> levels;
    for (int side = n; side >= 2; side /= 2) levels.emplace_back(side);
    grid b = forcing.view(), u = solution.view(), r = levels.front().residual.view();
    seed(b);
    // Solve A u = b. Refresh the residual b - A u after every correction.
    auto error = [=](int z, int y, int x) {
        return b[z, y, x] - laplacian(u, z, y, x);
    };
    apply(r, error);
    for (int iteration = 0; iteration < 4; ++iteration) {
        correct(apply, levels);
        grid d = levels.front().change.view();
        apply(u, [=](int z, int y, int x) { return u[z, y, x] + d[z, y, x]; });
        apply(r, error);
    }
    double squared = 0;
    for (int z = 1; z <= n; ++z)
        for (int y = 1; y <= n; ++y)
            for (int x = 1; x <= n; ++x)
                squared += r[z, y, x] * r[z, y, x];
    return std::sqrt(squared / (n * n * n));
}

} // namespace

int main(int argc, char** argv) {
    std::string_view size = argc > 1 ? argv[1] : "S";
    if (argc > 2 || (size != "S" && size != "W")) {
        std::cerr << "Run forge_mg [S|W]\n";
        return 1;
    }

    // NPB 3.4.4 MG reference RMS residuals and relative error tolerance.
    const int n = size == "S" ? 32 : 128;
    const double reference = size == "S" ? 5.307707005734e-5 : 6.467329375339e-6;
    const double serial = solve(n, {nullptr});
    forge::static_thread_pool workers{2};
    const double parallel = solve(n, {&workers});
    std::cout << std::setprecision(14) << "MG " << size << " RMS residual, serial "
              << serial << ", two slabs " << parallel << '\n';
    for (double value : {serial, parallel})
        require(std::abs(value - reference) <= 1e-8 * reference);
}
