#include <execution>
#include <forge/io/coro.hpp>
#include <forge/task.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L

namespace {

constexpr std::size_t await_count = 64;
using stack_samples = std::array<std::uintptr_t, await_count>;

#if defined(_MSC_VER)
#define FORGE_TEST_NOINLINE __declspec(noinline)
#else
#define FORGE_TEST_NOINLINE __attribute__((noinline))
#endif

// Follow the stack probe in test_execution_task_integration.cpp. Sampling
// from an ordinary function keeps the local outside the coroutine frame.
FORGE_TEST_NOINLINE std::uintptr_t stack_position() {
    volatile char here = 0;
    volatile char* volatile address = &here;
    return reinterpret_cast<std::uintptr_t>(address);
}

struct stack_measurement {
    std::size_t nesting;
    std::uintptr_t growth_bytes;
};

// Count new depth records and the largest byte displacement in the calibrated
// direction, with the first resumption as the baseline.
stack_measurement measure(std::span<const std::uintptr_t> positions, bool grows_down) {
    std::size_t nesting = 1;
    const auto first = positions.front();
    auto deepest = first;
    for (const auto position : positions) {
        if (grows_down ? position < deepest : position > deepest) {
            deepest = position;
            ++nesting;
        }
    }
    return {nesting, grows_down ? first - deepest : deepest - first};
}

FORGE_TEST_NOINLINE void sample_nested(std::span<std::uintptr_t> positions) {
    [[maybe_unused]] volatile char frame[64] = {};
    positions.front() = stack_position();
    if (positions.size() > 1) sample_nested(positions.subspan(1));
    frame[0] = static_cast<char>(positions.size());
}

FORGE_TEST_NOINLINE void sample_sequential(std::span<std::uintptr_t> positions) {
    for (auto& position : positions) {
        sample_nested(std::span{&position, 1});
    }
}

#undef FORGE_TEST_NOINLINE

std::optional<bool> calibrated_stack_direction() {
    std::array<std::uintptr_t, 8> nested{}, sequential{};
    sample_nested(nested);
    sample_sequential(sequential);
    if (std::ranges::find(nested, std::uintptr_t{}) != nested.end() ||
        std::ranges::find(sequential, std::uintptr_t{}) != sequential.end()) {
        return std::nullopt;
    }
    for (const bool grows_down : std::array{true, false}) {
        if (measure(nested, grows_down).nesting == nested.size() &&
            measure(sequential, grows_down).nesting == 1 &&
            measure(sequential, !grows_down).nesting == 1) {
            return grows_down;
        }
    }
    return std::nullopt;
}

#if defined(FORGE_HAS_STD_TASK) || (defined(FORGE_TEST_HAS_NATIVE_TASK) && FORGE_TEST_HAS_NATIVE_TASK)
std::execution::task<std::size_t> sample_standard_task(stack_samples& positions) {
    std::size_t i = 0;
    for (; i != positions.size(); ++i) {
        co_await std::execution::just();
        positions[i] = stack_position();
    }
    co_return i;
}
#endif

forge::task<std::size_t> sample_forge_task(stack_samples& positions) {
    std::size_t i = 0;
    for (; i != positions.size(); ++i) {
        co_await std::execution::just();
        positions[i] = stack_position();
    }
    co_return i;
}

forge::io::io_task<std::size_t> sample_io_task(stack_samples& positions) {
    std::size_t i = 0;
    for (; i != positions.size(); ++i) {
        co_await forge::io::await_sender(std::execution::just());
        positions[i] = stack_position();
    }
    co_return i;
}

template<class Sender>
void check_stack(Sender sender, const stack_samples& positions, const char* task_name) {
    const auto result = std::this_thread::sync_wait(std::move(sender));
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(std::get<0>(*result), await_count);
    ASSERT_EQ(std::ranges::find(positions, std::uintptr_t{}), positions.end());

    const auto grows_down = calibrated_stack_direction();
    if (!grows_down) {
        testing::Test::RecordProperty("maximum_observed_nesting", "unavailable");
        testing::Test::RecordProperty("observed_stack_growth_bytes", "unavailable");
        std::printf("%s stack after %zu awaits: unavailable (calibration failed)\n", task_name, await_count);
        return;
    }

    const auto observation = measure(positions, *grows_down);
    testing::Test::RecordProperty("maximum_observed_nesting", observation.nesting);
    testing::Test::RecordProperty("observed_stack_growth_bytes", observation.growth_bytes);
    std::printf("%s stack after %zu awaits: %zu observed nesting, %" PRIuPTR " bytes of growth\n",
                task_name, await_count, observation.nesting, observation.growth_bytes);
}

TEST(ForgeCoroStack, StandardTask) {
#if defined(FORGE_HAS_STD_TASK) || (defined(FORGE_TEST_HAS_NATIVE_TASK) && FORGE_TEST_HAS_NATIVE_TASK)
    stack_samples positions{};
    check_stack(sample_standard_task(positions), positions, "std::execution::task");
#else
    GTEST_SKIP() << "std::execution::task is unavailable";
#endif
}

TEST(ForgeCoroStack, ForgeTask) {
    stack_samples positions{};
    check_stack(sample_forge_task(positions), positions, "forge::task");
}

TEST(ForgeCoroStack, IoTask) {
    stack_samples positions{};
    check_stack(forge::io::as_sender(sample_io_task(positions)), positions, "forge::io::io_task");
}

} // namespace

#else

TEST(ForgeCoroStack, CoroutinesUnavailable) {
    GTEST_SKIP() << "C++20 coroutines unavailable on this toolchain";
}

#endif
