#include <mdspan>

#include <concepts>
#include <cstddef>
#include <type_traits>

#include <gtest/gtest.h>

namespace {

using Aligned = std::aligned_accessor<int, 64>;
using ReadOnly = std::aligned_accessor<const int, 32>;
using Default = std::default_accessor<int>;

static_assert(std::semiregular<Aligned> && std::is_trivially_copyable_v<Aligned>);
static_assert(std::is_nothrow_default_constructible_v<Aligned>);
static_assert(Aligned::byte_alignment == 64);
static_assert(std::same_as<Aligned::element_type, int>);
static_assert(std::same_as<Aligned::data_handle_type, int*>);
static_assert(std::same_as<Aligned::reference, int&>);
static_assert(std::same_as<Aligned::offset_policy, Default>);
static_assert(std::same_as<ReadOnly::offset_policy, std::default_accessor<const int>>);

static_assert(std::is_nothrow_convertible_v<Aligned, ReadOnly>);
static_assert(!std::is_constructible_v<Aligned, std::aligned_accessor<int, 32>>);
static_assert(!std::is_constructible_v<Aligned, std::aligned_accessor<const int, 64>>);
static_assert(std::is_nothrow_constructible_v<ReadOnly, Default>);
static_assert(!std::is_convertible_v<Default, ReadOnly>);
static_assert(std::is_nothrow_convertible_v<Aligned, std::default_accessor<const int>>);
static_assert(!std::is_convertible_v<ReadOnly, Default>);

struct Base {};
struct Derived : Base {};
static_assert(!std::is_constructible_v<std::aligned_accessor<Base, 64>,
                                       std::aligned_accessor<Derived, 64>>);

static_assert([] {
  alignas(64) int data[3]{};
  constexpr Aligned accessor{};
  static_assert(noexcept(accessor.access(data, 1)));
  static_assert(noexcept(accessor.offset(data, 1)));
  accessor.access(data, 1) = 7;
  return data[1] == 7 && accessor.offset(data, 1) == data + 1;
}());

using Matrix = std::mdspan<int, std::extents<std::size_t, 2, 3>,
                           std::layout_right, Aligned>;

TEST(MdspanAlignedAccessor, AccessesElementsThroughAlignedBase) {
  alignas(64) int data[6]{};
  Matrix matrix(data, Matrix::mapping_type{}, Aligned{});
  matrix[1, 1] = 42;
  const ReadOnly read = matrix.accessor();
  EXPECT_EQ(&read.access(data, 4), data + 4);
  EXPECT_EQ(read.access(data, 4), 42);
  EXPECT_EQ(read.offset(data, 4), data + 4);
}

#if defined(FORGE_TEST_ALIGNMENT_SUBMDSPAN) && FORGE_TEST_ALIGNMENT_SUBMDSPAN
TEST(MdspanAlignedAccessor, RowSliceUsesDefaultAccessorAtOffset) {
  alignas(64) int data[6]{1, 2, 3, 4, 5, 6};
  Matrix matrix(data, Matrix::mapping_type{}, Aligned{});
  auto row = std::submdspan(matrix, 1, std::full_extent);
  static_assert(std::same_as<typename decltype(row)::accessor_type, Default>);
  EXPECT_EQ(row.data_handle(), data + 3);
  EXPECT_EQ(row[0], 4);
  row[2] = 17;
  EXPECT_EQ((matrix[1, 2]), 17);
}
#endif

} // namespace
