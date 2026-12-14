#include "default_workers.cpp"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <new>
#include <string_view>
#include <utility>

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
namespace {
namespace backend = std::execution::__forge_parallel_default;

void expect(unsigned actual, unsigned expected, const char* test) {
    if (actual != expected) {
        std::fprintf(stderr, "%s expected %u workers, got %u\n", test, expected, actual);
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

void check_linux() {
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

    // Zero is the private fallback signal.
    expect(workers(root, v2, {}, 0), 0, "affinity failure");
    expect(workers(root, v2, {}), 0, "missing group");
    expect(workers("0::/a\n", v2, {{"/cg/a/cpu.max", "10000 100000\n"}}), 0, "unreadable parent");
    expect(workers("2:cpu:/team\n", v1, {{"/cpu/cpu.cfs_quota_us", "400000\n"}}), 0, "missing period");
    expect(workers("2:cpu:/teams\n", v1, {}), 0, "root prefix mismatch");
    expect(workers("0::/../out\n", v2, {}), 0, "outside namespace");
    expect(workers("malformed", v2, {}), 0, "bad membership");
    expect(workers(root, "malformed", {}), 0, "bad mount");
    for (auto invalid : {"0 10", "max 0", "-1 100", "10", "10 100x", "18446744073709551616 1"}) {
        expect(workers(root, v2, {{"/cg/cpu.max", invalid}}), 0, invalid);
    }
    expect(backend::__linux_workers(4, [](const char*) -> std::optional<std::vector<char>> {
        throw std::bad_alloc{};
    }), 0, "read exception");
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
