// Independent synthetic controls. Never link the engine or test provider.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>
#include <thread>

#if defined(FORGE_I1A_CONTROL_TSAN)
#include <pthread.h>
#endif

namespace {

#ifdef _MSC_VER
#define I1A_NOINLINE __declspec(noinline)
#else
#define I1A_NOINLINE [[gnu::noinline]]
#endif

I1A_NOINLINE int read_volatile(const volatile int* value) { return *value; }

I1A_NOINLINE void orphan_allocation() {
    auto* memory = std::malloc(19);
    std::fprintf(stderr, "I1a LSan control allocated %p\n", memory);
}

#if defined(FORGE_I1A_CONTROL_TSAN)
std::atomic<bool> is_returning{false};
volatile int raced = 0;

void* return_without_join(void*) {
    is_returning.store(true, std::memory_order_release);
    return nullptr;
}

void read_at_exit() {
    while (!is_returning.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    std::fprintf(stderr, "I1a TSan exit control read %d\n", raced);
}
#endif

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    const std::string_view which = argv[1];
    if (which == "asan") {
        auto* released = new int(19);
        delete released;
        std::fprintf(stderr, "I1a ASan control read %d\n", read_volatile(released));
    } else if (which == "lsan") {
        orphan_allocation();
    } else if (which == "ubsan") {
        const volatile int largest = std::numeric_limits<int>::max();
        std::fprintf(stderr, "I1a UBSan control value %d\n", largest + 1);
#if defined(FORGE_I1A_CONTROL_TSAN)
    } else if (which == "tsan-thread-leak") {
        pthread_t thread{};
        if (pthread_create(&thread, nullptr, return_without_join, nullptr) != 0) {
            return 2;
        }
        while (!is_returning.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    } else if (which == "tsan-exit-race") {
        if (std::atexit(read_at_exit) != 0) {
            return 2;
        }
        std::thread([] {
            is_returning.store(true, std::memory_order_release);
            raced = 1;
        }).detach();
#endif
    } else {
        return 2;
    }
}
