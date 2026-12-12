#ifndef FORGE_TEST_RESERVE_HINT_HPP
#define FORGE_TEST_RESERVE_HINT_HPP

#include <ranges>

namespace ranges_test {

// A union is a class type for [range.prim.size.hint]. The unsized sentinel
// makes the ADL customization, rather than the exact size, observable.
union hinted_union {
    struct sentinel {
        int* last{};
        constexpr bool operator==(int* it) const { return it == last; }
    };
    int* data;
    constexpr int* begin() const { return data; }
    constexpr sentinel end() const { return {data + 1}; }
    friend constexpr unsigned reserve_hint(const hinted_union&) { return 5; }
};

} // namespace ranges_test

template<>
inline constexpr bool std::ranges::enable_view<ranges_test::hinted_union> = true;

static_assert(std::ranges::view<ranges_test::hinted_union>);
static_assert(!std::ranges::sized_range<ranges_test::hinted_union>);

#endif
