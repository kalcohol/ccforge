// Compile probe: API surface verification for std::submdspan
// Verifies all public types and functions are accessible via #include <mdspan>.
// This test must compile successfully; it does not need to run.

#include <mdspan>
#include <tuple>
#include <type_traits>
#include <utility>

struct aggregate_bounds {
    int first;
    int last;
};

using dynamic_row_major_mapping =
    std::layout_right::mapping<std::dextents<int, 1>>;

template<class Slice>
concept directly_sliceable_mapping = requires(
    dynamic_row_major_mapping mapping, Slice slice) {
    submdspan_mapping(mapping, slice);
};

using static_extent_4 = std::extents<std::size_t, 4>;
using static_row_major_mapping = std::layout_right::mapping<static_extent_4>;
using static_mdspan = std::mdspan<int, static_extent_4>;

template<class Slice>
concept statically_sliceable_mapping = requires(
    static_row_major_mapping mapping, Slice slice) {
    submdspan_mapping(mapping, slice);
};

template<class Slice>
concept statically_subspanable = requires(static_mdspan source, Slice slice) {
    std::submdspan(source, slice);
};

using last_valid_index = decltype(std::cw<3zu>);
using first_invalid_index = decltype(std::cw<4zu>);
using valid_static_extent_slice = decltype(
    std::extent_slice{std::cw<1zu>, std::cw<2zu>, std::cw<1zu>});
using invalid_static_extent_slice = decltype(
    std::extent_slice{std::cw<3zu>, std::cw<2zu>, std::cw<1zu>});

static_assert(statically_sliceable_mapping<last_valid_index>);
static_assert(!statically_sliceable_mapping<first_invalid_index>);
static_assert(statically_sliceable_mapping<valid_static_extent_slice>);
static_assert(!statically_sliceable_mapping<invalid_static_extent_slice>);
static_assert(statically_subspanable<last_valid_index>);
static_assert(!statically_subspanable<first_invalid_index>);
static_assert(statically_subspanable<valid_static_extent_slice>);
static_assert(!statically_subspanable<invalid_static_extent_slice>);

static_assert(!directly_sliceable_mapping<std::pair<int, int>>);

// full_extent_t and full_extent must exist
static_assert(std::is_same_v<decltype(std::full_extent), const std::full_extent_t>);

// current draft range slice types are accessible
using es_t = std::extent_slice<int, int, int>;
static_assert(std::is_same_v<es_t::offset_type, int>);
static_assert(std::is_same_v<es_t::extent_type, int>);
static_assert(std::is_same_v<es_t::stride_type, int>);

using rs_t = std::range_slice<int, int>;
static_assert(std::is_same_v<decltype(rs_t{}.stride), std::constant_wrapper<1zu>>);

// constant_wrapper is part of the current submdspan surface
using cw_t = std::constant_wrapper<2zu>;
static_assert(cw_t::value == 2zu);
static_assert(std::cw<3zu> == std::constant_wrapper<3zu>{});

// submdspan_mapping_result is a template with .mapping and .offset members
using smr_t = std::submdspan_mapping_result<
    std::layout_left::mapping<std::extents<int, 4> > >;
static_assert(std::is_same_v<
    decltype(smr_t{}.mapping),
    std::layout_left::mapping<std::extents<int, 4> > >);

// subextents is callable
static void check_subextents() {
    std::extents<int, 3, 4> e;
    // integer index: rank-reducing
    auto e1 = std::subextents(e, 0, std::full_extent);
    static_assert(decltype(e1)::rank() == 1);
    // full_extent + full_extent: both preserved
    auto e2 = std::subextents(e, std::full_extent, std::full_extent);
    static_assert(decltype(e2)::rank() == 2);
    // pair range: one dim
    auto e3 = std::subextents(e, std::pair{0,2}, std::full_extent);
    static_assert(decltype(e3)::rank() == 2);
    auto e4 = std::subextents(e, std::full_extent, std::range_slice{0, 4, 2});
    static_assert(decltype(e4)::rank() == 2);
    auto c = std::canonical_slices(e, std::full_extent, std::range_slice{0, 4, 2});
    static_assert(std::tuple_size_v<decltype(c)> == 2);
    (void)e1; (void)e2; (void)e3; (void)e4; (void)c;
}

// submdspan is callable
static void check_submdspan() {
    int data[12]{};
    std::mdspan<int, std::dextents<int,2>> m(data, 3, 4);
    // index + full_extent → rank-1
    auto s1 = std::submdspan(m, 1, std::full_extent);
    static_assert(s1.rank() == 1);
    // full_extent + full_extent → rank-2, layout_right preserved
    auto s2 = std::submdspan(m, std::full_extent, std::full_extent);
    static_assert(s2.rank() == 2);
    // current extent_slice: extent is the output count
    auto s3 = std::submdspan(m, 0, std::extent_slice{0, 2, 2});
    static_assert(s3.rank() == 1);
    // range_slice → rank-1
    auto s4 = std::submdspan(m, 0, std::range_slice{0, 4, 2});
    static_assert(s4.rank() == 1);
    // all index → rank-0
    auto s5 = std::submdspan(m, 1, 2);
    static_assert(s5.rank() == 0);
    // Any two-element structured-binding type is pair-like and canonicalized.
    auto s6 = std::submdspan(m, aggregate_bounds{1, 3}, std::full_extent);
    static_assert(s6.rank() == 2);
    (void)s1; (void)s2; (void)s3; (void)s4; (void)s5; (void)s6;
}

namespace padded_indices {

struct throwing {
    operator int() && noexcept(false);
};

struct rvalue {
    int i;
    constexpr operator int() & noexcept { return 0; }
    constexpr operator int() && noexcept { return i; }
};

template<class Layout>
constexpr bool check() {
    using shape = std::extents<int, 3, 4>;
    using mapping = typename Layout::template mapping<shape>;
    static_assert(!std::is_constructible_v<mapping, shape, throwing>);
    static_assert(!std::is_invocable_v<mapping, throwing, int>);
    static_assert(!std::is_invocable_v<mapping, int, throwing>);
    const mapping m(shape{}, rvalue{8});
    return m(rvalue{1}, rvalue{1}) == 9;
}

static_assert(check<std::layout_left_padded<>>());
static_assert(check<std::layout_right_padded<>>());

template<class Layout>
struct lookalike {
    using extents_type = std::extents<int, 4>;
    using layout_type = Layout;
    static constexpr std::size_t padding_value = 4;
    const extents_type& extents() const noexcept;
    int stride(std::size_t) const noexcept;
};

template<class M, class T>
concept compares = requires(M m, T t) { m == t; };

using left = std::layout_left_padded<4>;
using right = std::layout_right_padded<4>;
using shape = std::extents<int, 4>;
using left_map = left::mapping<shape>;
using right_map = right::mapping<shape>;
static_assert(std::is_constructible_v<left_map, right_map>);
static_assert(std::is_constructible_v<right_map, left_map>);
static_assert(!std::is_constructible_v<left_map, lookalike<left>>);
static_assert(!std::is_constructible_v<left_map, lookalike<right>>);
static_assert(!std::is_constructible_v<right_map, lookalike<right>>);
static_assert(!std::is_constructible_v<right_map, lookalike<left>>);
static_assert(compares<left_map, left_map> && compares<right_map, right_map>);
static_assert(!compares<left_map, lookalike<left>>);
static_assert(!compares<right_map, lookalike<right>>);

} // namespace padded_indices

static void check_padded_layouts() {
    using ext_t = std::extents<int, 3, 4>;
    ext_t e;
    std::layout_left_padded<8>::mapping<ext_t> left(e, 8);
    std::layout_right_padded<8>::mapping<ext_t> right(e, 8);
    static_assert(decltype(left)::padding_value == 8);
    static_assert(decltype(right)::padding_value == 8);
    (void)left(2, 3);
    (void)right(2, 3);
}

namespace mapping_adl {

struct available {};
struct absent {};
struct lookalike {};

template<class Kind>
struct layout {
    template<class E>
    struct mapping {
        using layout_type = layout;
        using extents_type = E;
        using index_type = typename E::index_type;
        using size_type = typename E::size_type;
        using rank_type = typename E::rank_type;

        std::layout_right::mapping<E> base{};
        constexpr const E& extents() const noexcept { return base.extents(); }
        constexpr index_type required_span_size() const noexcept { return base.required_span_size(); }
        static constexpr bool is_always_unique() noexcept { return true; }
        static constexpr bool is_always_exhaustive() noexcept { return true; }
        static constexpr bool is_always_strided() noexcept { return true; }
        constexpr bool is_unique() const noexcept { return true; }
        constexpr bool is_exhaustive() const noexcept { return true; }
        constexpr bool is_strided() const noexcept { return true; }
        constexpr index_type stride(rank_type i) const noexcept requires (E::rank() > 0) {
            return base.stride(i);
        }
        template<class... I>
        constexpr index_type operator()(I... i) const noexcept { return base(i...); }
        friend constexpr bool operator==(const mapping&, const mapping&) noexcept = default;

        template<class... Slices>
            requires (!std::is_same_v<Kind, absent> && sizeof...(Slices) == E::rank())
        friend constexpr auto submdspan_mapping(const mapping& m, Slices... slices) {
            auto result = submdspan_mapping(m.base, slices...);
            if constexpr (std::is_same_v<Kind, available>) {
                return result;
            } else {
                struct other_result {
                    decltype(result.mapping) mapping;
                    std::size_t offset;
                };
                return other_result{result.mapping, result.offset};
            }
        }
    };
};

using shape = std::extents<int, 2, 3>;

template<class Kind>
concept sliceable = requires(std::mdspan<int, shape, layout<Kind>> view) {
    std::submdspan(view, std::full_extent, std::full_extent);
    std::submdspan(view, 0, std::full_extent);
};

static_assert(sliceable<available>);
static_assert(!sliceable<absent>);
static_assert(!sliceable<lookalike>);

template<class Kind>
concept scalar_sliceable = requires(std::mdspan<int, std::extents<int>, layout<Kind>> scalar) {
    std::submdspan(scalar);
};

static_assert(scalar_sliceable<available>);
static_assert(!scalar_sliceable<absent>);
static_assert(!scalar_sliceable<lookalike>);

} // namespace mapping_adl

int main() { return 0; }
