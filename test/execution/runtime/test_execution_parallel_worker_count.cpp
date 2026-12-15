#include "default_workers.cpp"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <string_view>
#include <utility>

#if defined(__linux__)
#include <pthread.h>
#endif

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
namespace {
namespace backend = std::execution::__forge_parallel_default;

void expect(unsigned actual, unsigned expected, const char* test) {
    if (actual != expected) {
        std::fprintf(stderr, "%s expected %u, got %u\n", test, expected, actual);
        std::exit(1);
    }
}

#if defined(__linux__)
using namespace std::literals;
using file = std::pair<std::string_view, std::string_view>;

unsigned workers(std::string_view groups, std::string_view mounts, std::initializer_list<file> files,
                 unsigned affinity = 12) {
    return backend::__linux_workers(affinity, [&](std::string_view path) -> std::optional<std::vector<char>> {
        if (path == "/proc/self/cgroup") return std::vector<char>(groups.begin(), groups.end());
        if (path == "/proc/self/mountinfo") return std::vector<char>(mounts.begin(), mounts.end());
        for (auto [name, content] : files) {
            if (name == path) return std::vector<char>(content.begin(), content.end());
        }
        return std::nullopt;
    });
}

void check_affinity() {
    const auto allowed = backend::__affinity_count([](int pid, std::size_t bytes, cpu_set_t* mask) {
        expect(pid, 0, "sample calling thread");
        if (bytes < CPU_ALLOC_SIZE(4 * CPU_SETSIZE)) {
            errno = EINVAL;
            return -1;
        }
        CPU_ZERO_S(bytes, mask);
        constexpr std::size_t cpus[] = {1, CPU_SETSIZE, 2 * CPU_SETSIZE, 4 * CPU_SETSIZE - 1};
        for (auto cpu : cpus) {
            CPU_SET_S(cpu, bytes, mask);
        }
        return 0;
    });
    expect(allowed, 4, "sparse large affinity");
    expect(workers("0::/\n", "11 1 0:1 / /cg ro - cgroup2 none rw\n",
                   {{"/cg/cpu.max", "250000 100000\n"}}, allowed), 3, "quota with large affinity");

    unsigned calls = 0;
    expect(backend::__affinity_count([&](int, std::size_t, cpu_set_t*) {
        errno = ++calls == 1 ? EINVAL : EPERM;
        return -1;
    }), 0, "affinity read failure");
    expect(calls, 2, "retry only on EINVAL");
}

#if defined(PTHREAD_CANCELED)
void check_deferred_cancellation() {
    bool sampled = false;
    pthread_t thread;
    auto sample = [](void* arg) -> void* {
        if (pthread_cancel(pthread_self()) != 0) return nullptr;
        *static_cast<bool*>(arg) = backend::__worker_count() >= 2;
        pthread_testcancel(); // The request must still be pending here.
        return nullptr;
    };
    expect(pthread_create(&thread, nullptr, sample, &sampled), 0, "create sampling thread");
    void* result = nullptr;
    expect(pthread_join(thread, &result), 0, "join sampling thread");
    expect(sampled, true, "sampling completed before cancellation");
    expect(result == PTHREAD_CANCELED, true, "explicit cancellation point");
}
#endif

void check_linux() {
    check_affinity();
#if defined(PTHREAD_CANCELED)
    check_deferred_cancellation();
#endif
    constexpr auto v2 = "11 1 0:1 / /cg ro shared:4 - cgroup2 none rw\n"sv;
    constexpr auto root = "0::/\n"sv;
    expect(workers(root, v2, {{"/cg/cpu.max", "max 100000\n"}}), 12, "unlimited");
    expect(workers(root, v2, {{"/cg/cgroup.controllers", "cpu memory\n"}}, 4), 4, "real root");
    expect(workers(root, v2, {{"/cg/cpu.max", "500000 100000\n"}}, 3), 3, "affinity");
    expect(workers(root, v2, {{"/cg/cpu.max", "500000 100000\n"}}, 1), 2, "affinity floor");
    expect(workers(root, v2, {{"/cg/cpu.max", "50000 100000\n"}}), 2, "quota floor");
    expect(workers("0::/tenant/job\n", v2, {{"/cg/tenant/job/cpu.max", "700000 100000\n"},
                                            {"/cg/tenant/cpu.max", "200001 100000\n"},
                                            {"/cg/cpu.max", "max 100000\n"}}), 3, "v2 parent");
    expect(workers("0::/tenant\n", v2, {{"/cg/tenant/cgroup.controllers", "memory\n"},
                                        {"/cg/cpu.max", "400000 100000\n"}}), 4, "inactive leaf");
    expect(workers("0::/a b/job:1\n",
                   "21 1 0:1 /a\\040b/job:1 /leaf rw - cgroup2 none rw\n"
                   "22 1 0:1 /a\\040b /cpu\\040group rw - cgroup2 none rw\n",
                   {{"/cpu group/job:1/cpu.max", "max 100000\n"},
                    {"/cpu group/cpu.max", "300000 100000\n"}}), 3, "widest visible mount");
    constexpr auto v1 = "5 1 0:4 / /other rw - cgroup none rw,cpuacct\n"
                        "6 1 0:5 /team /cpu rw - cgroup none rw,cpuacct,cpu\n"sv;
    constexpr auto hybrid = "0::/unified\n2:cpu,cpuacct:/team/a\n"sv;
    expect(workers(hybrid, v1, {{"/cpu/a/cpu.cfs_quota_us", "-1\n"}, {"/cpu/a/cpu.cfs_period_us", "100000\n"},
                                {"/cpu/cpu.cfs_quota_us", "200001\n"}, {"/cpu/cpu.cfs_period_us", "50000\n"}}),
           5, "v1 parent");
    expect(workers("2:cpu:/team\n", v1, {{"/cpu/cpu.cfs_quota_us", "-1\n"},
                                         {"/cpu/cpu.cfs_period_us", "100000\n"}}), 12, "v1 unlimited");
    expect(workers("2:cpuacct:/team\n", v1, {}), 12, "no CPU controller");
    expect(workers(root, v2, {{"/cg/cpu.max", "18446744073709551615 2\n"}}), 12, "overflow-free ceiling");

    // Only failed affinity detection signals a hardware fallback. Even a
    // partially successful quota walk must preserve the original affinity.
    expect(workers(root, v2, {}, 0), 0, "affinity failure");
    expect(workers(root, v2, {}), 12, "missing group");
    expect(workers("0::/a\n", v2, {{"/cg/a/cpu.max", "10000 100000\n"}}), 12, "unreadable parent");
    expect(workers("2:cpu:/team\n", v1, {{"/cpu/cpu.cfs_quota_us", "400000\n"}}), 12, "missing period");
    expect(workers("2:cpu:/teams\n", v1, {}), 12, "root prefix mismatch");
    expect(workers("0::/../out\n", v2, {}), 12, "outside namespace");
    expect(workers("malformed", v2, {}), 12, "bad membership");
    expect(workers(root, "malformed", {}), 12, "bad mount");
    expect(workers(root, "", {}, 1), 2, "affinity floor without a visible hierarchy");
    for (auto invalid : {"0 10", "max 0", "-1 100", "10", "10 100x", "18446744073709551616 1"}) {
        expect(workers(root, v2, {{"/cg/cpu.max", invalid}}), 12, invalid);
    }
    expect(backend::__linux_workers(4, [](const char*) -> std::optional<std::vector<char>> {
        throw std::bad_alloc{};
    }), 4, "read exception");
}
#endif
} // namespace

int main(int argc, char** argv) {
    static_assert(noexcept(backend::__worker_count()));
    const auto count = backend::__worker_count();
    if (argc == 2 && std::string_view(argv[1]) == "--print") {
        std::printf("%u\n", count);
#if defined(__linux__)
        if (!backend::__detected_workers()) return 77;
#endif
        return 0;
    }
    if (argc != 1 || count < 2) return 1;
#if defined(__linux__)
    check_linux();
#else
    expect(count, (std::max)(2u, std::thread::hardware_concurrency()), "hardware concurrency");
#endif
}
#else
int main() { return 77; }
#endif
