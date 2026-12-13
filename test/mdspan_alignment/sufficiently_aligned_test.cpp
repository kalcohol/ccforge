#include <memory>

#include <concepts>

#include <gtest/gtest.h>

namespace {

TEST(SufficientlyAligned, ChecksEachAddressWithinStorage) {
  alignas(64) unsigned char bytes[65]{};
  static_assert(std::same_as<decltype(std::is_sufficiently_aligned<64>(bytes)), bool>);
  for (unsigned i = 0; i <= 64; ++i) {
    EXPECT_EQ(std::is_sufficiently_aligned<16>(bytes + i), i % 16 == 0);
    EXPECT_EQ(std::is_sufficiently_aligned<64>(bytes + i), i % 64 == 0);
  }
}

TEST(SufficientlyAligned, AcceptsQualifiedPointersAndWeakerAlignment) {
  alignas(64) int data[2]{};
  const volatile int* p = data;
  EXPECT_TRUE(std::is_sufficiently_aligned<64>(p));
  EXPECT_TRUE(std::is_sufficiently_aligned<alignof(int)>(p + 1));
  EXPECT_TRUE(std::is_sufficiently_aligned<1>(p + 1));
}

} // namespace
