#ifndef TEST_EXECUTION_PARALLEL_BACKEND_INSTRUMENTATION_HPP
#define TEST_EXECUTION_PARALLEL_BACKEND_INSTRUMENTATION_HPP

#include <array>
#include <cstdio>
#include <cstdlib>

#if defined(__has_feature)
#define FORGE_I1A_HAS_FEATURE(x) __has_feature(x)
#else
#define FORGE_I1A_HAS_FEATURE(x) 0
#endif

#if defined(__SANITIZE_THREAD__) || FORGE_I1A_HAS_FEATURE(thread_sanitizer)
#define FORGE_I1A_TEST_TSAN 1
#else
#define FORGE_I1A_TEST_TSAN 0
#endif

// Like the task allocation fixture, never interpose the sanitizer's own
// operators. The designated Clang TSan runtime links its strong replacements
// into this image. GCC shared runtimes and Clang ASan allow our replacements.
#if defined(__clang__) && FORGE_I1A_TEST_TSAN
#define FORGE_I1A_TEST_REPLACE_NEW 0
#else
#define FORGE_I1A_TEST_REPLACE_NEW 1
#endif

namespace parallel_backend_test {

// Defined by the build from references in this executable's own objects.
// An ASan runtime can export UBSan handlers even in an ASan-only build.
#if defined(__ELF__) || defined(__APPLE__)
extern const bool has_ubsan;
extern const bool has_asan;
extern const bool has_tsan;
#endif

inline void require_sanitizer_controls() {
    const char* const tsan[] = {
#if FORGE_I1A_TEST_TSAN
        "tsan-thread-leak", "tsan-exit-race",
#elif defined(__ELF__) || defined(__APPLE__)
        has_tsan ? "tsan-thread-leak" : nullptr, has_tsan ? "tsan-exit-race" : nullptr,
#endif
        nullptr
    };
    const char* const asan[] = {
#if defined(__SANITIZE_ADDRESS__) || FORGE_I1A_HAS_FEATURE(address_sanitizer)
        "asan",
#if defined(__linux__)
        "lsan",
#endif
#elif defined(__ELF__) || defined(__APPLE__)
        has_asan ? "asan" : nullptr,
#if defined(__linux__)
        has_asan ? "lsan" : nullptr,
#endif
#endif
        nullptr
    };
    // GCC and Clang expose this feature even when UBSan traps inline and
    // the linked objects have no handler references. Both modes prove ubsan.
    const char* const ubsan[] = {
#if FORGE_I1A_HAS_FEATURE(undefined_behavior_sanitizer)
        "ubsan",
#elif defined(__ELF__) || defined(__APPLE__)
        has_ubsan ? "ubsan" : nullptr,
#endif
        nullptr
    };
    for (const auto* controls : {tsan, asan, ubsan}) {
        for (; *controls; ++controls) {
            std::array<char, sizeof(FORGE_I1A_CONTROL_DIR) + 32> path{};
            const int len = std::snprintf(path.data(), path.size(), "%s/%s", FORGE_I1A_CONTROL_DIR, *controls);
            if (len > 0 && static_cast<std::size_t>(len) < path.size()) {
                if (auto* proof = std::fopen(path.data(), "r")) {
                    std::fclose(proof);
                    continue;
                }
            }
            std::fprintf(stderr, "I1a instrumented fixture has no firing %s control in this build/configuration\n",
                         *controls);
            std::exit(1);
        }
    }
}

} // namespace parallel_backend_test

#undef FORGE_I1A_TEST_TSAN
#undef FORGE_I1A_HAS_FEATURE

#endif
