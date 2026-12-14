#include <simd>

constexpr bool include_surface_produces_expected_values() {
    const std::simd::vec<int, 4> value(1);
    const auto mask = value == value;
    // LWG 4385 makes [iterator.range] available from <simd> alone.
    return std::simd::all_of(mask) &&
           std::end(value) - std::begin(value) == 4 &&
           std::cend(mask) - std::cbegin(mask) == 4;
}

static_assert(include_surface_produces_expected_values(),
    "including <simd> alone should expose constexpr vector comparisons and reductions");

int main() {}
