#include <mdspan>

#include <concepts>
#include <cstddef>

#include <gtest/gtest.h>

namespace {

static_assert(std::same_as<std::dims<0>, std::extents<std::size_t>>);
static_assert(std::same_as<std::dims<2>, std::dextents<std::size_t, 2>>);
static_assert(std::same_as<std::dims<3, int>, std::dextents<int, 3>>);
static_assert(std::dims<3, int>::rank_dynamic() == 3);
static_assert(std::dims<3, int>{2, 4, 6}.extent(1) == 4);

TEST(MdspanDims, CustomIndexTypePreservedInView) {
  int data[6]{};
  std::mdspan<int, std::dims<2, unsigned>> view(data, 2u, 3u);
  static_assert(std::same_as<decltype(view.extent(0)), unsigned>);
  EXPECT_EQ(view.size(), 6u);
  view[1, 2] = 42;
  EXPECT_EQ(data[5], 42);
}

} // namespace
