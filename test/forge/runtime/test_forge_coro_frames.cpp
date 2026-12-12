#include <execution>
#include <forge/io/coro.hpp>
#include <forge/task.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdio>
#include <new>
#include <optional>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L

// The sanitizer runtimes own the global replacements. Still exercise transfer,
// execution and destruction on these lanes.
#if defined(__SANITIZE_THREAD__) || defined(__SANITIZE_ADDRESS__)
#define FORGE_TEST_FRAME_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer) || __has_feature(address_sanitizer)
#define FORGE_TEST_FRAME_SANITIZED 1
#endif
#endif
#ifndef FORGE_TEST_FRAME_SANITIZED
#include "global_allocation_probe.hpp"
#endif

namespace {

struct observation {
    std::thread::id ran_on;
    std::thread::id destroyed_on;
    unsigned destructions = 0;
#ifndef FORGE_TEST_FRAME_SANITIZED
    std::array<void*, 16> blocks{};
    std::size_t calls = 0;
    std::size_t bytes = 0;
    std::size_t early = 0;
    std::size_t released = 0;
#endif
};

// Only the creator or the consumer can be observing a given sample. A thread
// start and join separate their accesses. Do not count thread setup or gtest.
#ifndef FORGE_TEST_FRAME_SANITIZED
thread_local observation* sample = nullptr;
void track(void* p, std::size_t size) noexcept {
    if (size) {
        if (sample->calls < sample->blocks.size()) sample->blocks[sample->calls] = p;
        ++sample->calls;
        sample->bytes += size;
    } else {
        for (auto& block : sample->blocks) {
            if (block == p) {
                block = nullptr;
                ++sample->released;
                break;
            }
        }
    }
}
#endif

struct observe_blocks {
    explicit observe_blocks([[maybe_unused]] observation& result, [[maybe_unused]] bool create) {
#ifndef FORGE_TEST_FRAME_SANITIZED
        sample = &result;
        allocation_probe::observe = create ? track : +[](void* p, std::size_t size) noexcept {
            if (!size) track(p, size);
        };
#endif
    }
    ~observe_blocks() {
#ifndef FORGE_TEST_FRAME_SANITIZED
        allocation_probe::observe = nullptr;
        sample = nullptr;
#endif
    }
};

struct marker {
    observation* out;
    explicit marker(observation& result) : out(&result) {}
    marker(marker&& other) noexcept : out(std::exchange(other.out, nullptr)) {}
    ~marker() {
        if (out) {
            out->destroyed_on = std::this_thread::get_id();
            ++out->destructions;
        }
    }
};

template<class Task>
Task make_task(marker parameter) {
    parameter.out->ran_on = std::this_thread::get_id();
    co_return 42;
}

template<class Task>
void check_transfer(const char* path, bool remote) {
    observation result;
    std::optional<Task> task;
    {
        observe_blocks scope(result, true);
        task.emplace(make_task<Task>(marker{result}));
    }
#ifndef FORGE_TEST_FRAME_SANITIZED
    result.early = std::exchange(result.released, 0);
#endif
    auto expected_thread = std::this_thread::get_id();
    bool completed = false;
    auto consume = [&] {
        observe_blocks scope(result, false);
        auto sender = [&] {
            if constexpr (std::is_same_v<Task, forge::io::io_task<int>>) {
                return forge::io::as_sender(std::move(*task));
            } else {
                return std::move(*task);
            }
        }();
        task.reset();
        const auto value = std::this_thread::sync_wait(std::move(sender));
        completed = value && std::get<0>(*value) == 42;
    };
    if (remote) {
        std::thread worker(consume);
        expected_thread = worker.get_id();
        EXPECT_NE(expected_thread, std::this_thread::get_id());
        worker.join();
    } else {
        consume();
    }
    EXPECT_TRUE(completed);
    EXPECT_EQ(result.ran_on, expected_thread);
    EXPECT_EQ(result.destroyed_on, expected_thread);
    EXPECT_EQ(result.destructions, 1u);
#ifndef FORGE_TEST_FRAME_SANITIZED
    ASSERT_LE(result.calls, result.blocks.size());
    EXPECT_EQ(result.released + result.early, result.calls);
    // Creation can allocate more than the frame itself, or use elision.
    std::printf("%s %s creation: %zu allocations, %zu bytes, %zu freed before transfer, %zu on consumer\n",
                path, remote ? "remote" : "local", result.calls, result.bytes, result.early, result.released);
#endif
}

#ifndef FORGE_TEST_FRAME_SANITIZED
TEST(ForgeCoroFrames, MatchesOnlyTheObservedBlocks) {
    observation result;
    void* p;
    {
        observe_blocks scope(result, true);
        p = ::operator new(123);
    }
    std::size_t unrelated_releases = 0;
    std::thread worker([&] {
        observe_blocks scope(result, false);
        ::operator delete(::operator new(7));
        unrelated_releases = result.released;
        ::operator delete(p);
    });
    worker.join();
    EXPECT_EQ(unrelated_releases, 0u);
    EXPECT_EQ(result.calls, 1u);
    EXPECT_EQ(result.bytes, 123u);
    EXPECT_EQ(result.released, 1u);
}
#endif

TEST(ForgeCoroFrames, LocalAndRemoteConsumption) {
    for (bool remote : {false, true}) {
#if defined(FORGE_HAS_STD_TASK) || FORGE_TEST_HAS_NATIVE_TASK
        check_transfer<std::execution::task<int>>("std::execution::task", remote);
#endif
        check_transfer<forge::task<int>>("forge::task", remote);
        check_transfer<forge::io::io_task<int>>("forge::io::io_task", remote);
    }
}
} // namespace

#else
TEST(ForgeCoroFrames, CoroutinesUnavailable) {
    GTEST_SKIP() << "C++20 coroutines unavailable on this toolchain";
}
#endif
