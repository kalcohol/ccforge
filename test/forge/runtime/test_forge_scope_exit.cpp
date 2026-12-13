#include <forge/scope_exit.hpp>

#include <gtest/gtest.h>

#include <memory>
#include <type_traits>
#include <utility>

namespace {

struct count {
    int* hits;
    constexpr void operator()() & noexcept { ++*hits; }
};
using guard = forge::scope_exit<count>;
static_assert(std::is_nothrow_move_constructible_v<guard>);
static_assert(!std::is_copy_constructible_v<guard>);
static_assert(!std::is_copy_assignable_v<guard>);
static_assert(!std::is_move_assignable_v<guard>);
static_assert(std::is_nothrow_destructible_v<guard>);

template<class F>
concept can_arm = requires(F&& f) { forge::scope_exit{std::forward<F>(f)}; };

struct throwing_copy {
    throwing_copy(const throwing_copy&) noexcept(false);
    throwing_copy(throwing_copy&&) noexcept = default;
    void operator()() const noexcept {}
};
static_assert(!can_arm<decltype([] {})>);
static_assert(!can_arm<throwing_copy&>);
static_assert(can_arm<throwing_copy>);
static_assert(can_arm<void(&)() noexcept>);

static_assert([] {
    int hits = 0;
    count add{&hits};
    {
        forge::scope_exit original{add};
        forge::scope_exit transferred{std::move(original)};
        forge::scope_exit released{add};
        released.release();
        released.release();
        forge::scope_exit still_released{std::move(released)};
    }
    return hits == 1;
}());

TEST(ScopeExit, MovesExclusiveCleanupWithTheOwnedAction) {
    int result = 0;
    {
        forge::scope_exit original{[value = std::make_unique<int>(42), &result]() noexcept {
            result += *value;
        }};
        {
            auto owner = std::move(original);
            EXPECT_EQ(result, 0);
        }
        EXPECT_EQ(result, 42);
    }
    EXPECT_EQ(result, 42);
}

TEST(ScopeExit, UnwindsInReverseOrderAndPreservesTheException) {
    struct failure {};
    int order = 0;
    const auto run = [&] {
        forge::scope_exit first{[&]() noexcept { order = order * 10 + 1; }};
        forge::scope_exit second{[&]() noexcept { order = order * 10 + 2; }};
        throw failure{};
    };
    EXPECT_THROW(run(), failure);
    EXPECT_EQ(order, 21);
}

TEST(ScopeExit, ReleaseLeavesCapturedObjectsOwnedUntilDestruction) {
    std::weak_ptr<int> observer;
    int hits = 0;
    {
        auto value = std::make_shared<int>(1);
        observer = value;
        forge::scope_exit g{[p = std::move(value), &hits]() noexcept { hits += *p; }};
        g.release();
        EXPECT_FALSE(observer.expired());
    }
    EXPECT_TRUE(observer.expired());
    EXPECT_EQ(hits, 0);
}

} // namespace
