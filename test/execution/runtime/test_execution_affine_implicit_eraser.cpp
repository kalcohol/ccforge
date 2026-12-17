#include "scheduler_erasure.hpp"

#include <gtest/gtest.h>
#include <tuple>

namespace {
namespace ex = std::execution;

ex::task<int, user::task_env<user::implicit_eraser>> await_just() {
    co_return co_await ex::just(42);
}

struct start_env {
    user::implicit_eraser query(ex::get_start_scheduler_t) const noexcept { return {}; }
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    int* result;
    void set_value(int value) && noexcept { *result = value; }
    template<class E> void set_error(E&&) && noexcept { ADD_FAILURE(); }
    void set_stopped() && noexcept { ADD_FAILURE(); }
    start_env get_env() const noexcept { return {}; }
};

TEST(AffineImplicitEraser, AwaitsPlainSenderAndJust) {
    auto plain = std::this_thread::sync_wait(user::await_plain<user::implicit_eraser>());
    ASSERT_TRUE(plain);
    EXPECT_EQ(std::get<0>(*plain), 42);
    auto just = std::this_thread::sync_wait(await_just());
    ASSERT_TRUE(just);
    EXPECT_EQ(std::get<0>(*just), 42);
}

TEST(AffineImplicitEraser, ConnectsAndStarts) {
    int result = 0;
    auto op = ex::connect(ex::affine(user::plain_sender{}), receiver{&result});
    ex::start(op);
    EXPECT_EQ(result, 42);
}
} // namespace
