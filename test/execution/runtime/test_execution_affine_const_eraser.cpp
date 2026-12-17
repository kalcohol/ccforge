#include "scheduler_erasure.hpp"

#include <gtest/gtest.h>
#include <tuple>

TEST(AffineErasure, AwaitsWithConstSchedule) {
    auto result = std::this_thread::sync_wait(user::await_plain<user::const_eraser>());
    ASSERT_TRUE(result);
    EXPECT_EQ(std::get<0>(*result), 42);
}
