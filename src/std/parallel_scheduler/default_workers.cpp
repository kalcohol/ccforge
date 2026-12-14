#include <execution>

#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)

#include <algorithm>
#include <thread>

#if defined(__linux__)
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <memory>
#include <optional>
#include <sched.h>
#include <string_view>
#include <vector>
#endif

namespace std::execution::__forge_parallel_default {

#if defined(__linux__)
namespace {

struct __unavailable {};

// Distinguish an absent controller file from a failed read.
std::optional<std::vector<char>> __read_cpu_file(const char* __path) {
    auto __close_file = [](std::FILE* __f) { std::fclose(__f); };
    std::unique_ptr<std::FILE, decltype(__close_file)> __file(std::fopen(__path, "re"));
    if (!__file) {
        if (errno == ENOENT) return std::nullopt;
        throw __unavailable{};
    }
    std::vector<char> __data;
    char __buf[4096];
    while (auto __n = std::fread(__buf, 1, sizeof(__buf), __file.get())) {
        __data.insert(__data.end(), __buf, __buf + __n);
    }
    if (std::ferror(__file.get())) throw __unavailable{};
    return __data;
}

std::string_view __take_field(std::string_view& __s, char __delimiter) {
    auto __i = __s.find(__delimiter);
    auto __field = __s.substr(0, __i);
    __s = __i == std::string_view::npos ? std::string_view{} : __s.substr(__i + 1);
    return __field;
}

bool __cpu_listed(std::string_view __list) {
    while (!__list.empty()) {
        if (__take_field(__list, ',') == "cpu") return true;
    }
    return false;
}

std::vector<char> __mount_path(std::string_view __path) {
    std::vector<char> __decoded;
    while (!__path.empty()) {
        auto __part = __take_field(__path, '\\');
        __decoded.insert(__decoded.end(), __part.begin(), __part.end());
        if (__path.empty()) break;
        if (__path.size() < 3) throw __unavailable{};
        unsigned int __octal{};
        auto __end = __path.data() + 3;
        auto __result = std::from_chars(__path.data(), __end, __octal, 8);
        if (__result.ptr != __end || !__octal || __octal > 255) throw __unavailable{};
        __decoded.push_back(static_cast<char>(__octal));
        __path.remove_prefix(3);
    }
    return __decoded;
}

struct __cpu_tree {
    bool __v2;
    std::vector<char> __mount;
    std::string_view __relative;

    auto __file(auto& __read, std::string_view __name) const {
        auto __path = __mount;
        __path.insert(__path.end(), __relative.begin(), __relative.end());
        __path.insert(__path.end(), __name.begin(), __name.end());
        __path.push_back('\0');
        return __read(__path.data());
    }
};

__cpu_tree __find_cpu_tree(std::string_view __groups, std::string_view __mounts) {
    std::string_view __group;
    bool __v2 = true;
    while (!__groups.empty()) {
        auto __line = __take_field(__groups, '\n');
        auto __id = __take_field(__line, ':');
        auto __controllers = __take_field(__line, ':');
        if (__id.empty() || !__line.starts_with('/')) throw __unavailable{};
        if (__cpu_listed(__controllers)) {
            __group = __line;
            __v2 = false;
            break; // In a hybrid hierarchy the v1 cpu controller owns the quota.
        }
        if (__id == "0" && __controllers.empty()) __group = __line;
    }
    if (__group.empty()) return {true, {}, {}}; // No CPU hierarchy.
    auto __components = __group;
    while (!__components.empty()) {
        if (__take_field(__components, '/') == "..") throw __unavailable{};
    }

    // Prefer the mount exposing the most ancestors, including a delegated root.
    __cpu_tree __tree{__v2, {}, {}};
    size_t __best = std::string_view::npos;
    while (!__mounts.empty()) {
        auto __line = __take_field(__mounts, '\n');
        auto __sep = __line.find(" - ");
        if (__sep == std::string_view::npos) throw __unavailable{};
        auto __fs = __line.substr(__sep + 3);
        if (__take_field(__fs, ' ') != (__v2 ? "cgroup2" : "cgroup")) continue;
        __take_field(__fs, ' '); // mount source
        if (!__v2 && !__cpu_listed(__fs)) continue;
        for (int __i = 0; __i < 3; ++__i) __take_field(__line, ' ');
        auto __root = __mount_path(__take_field(__line, ' '));
        if (std::string_view(__root) == "/") __root.clear();
        if (__root.size() >= __best || !__group.starts_with(std::string_view(__root))) continue;
        auto __suffix = __group.substr(__root.size());
        if (!__suffix.empty() && !__suffix.starts_with('/')) continue;
        __best = __root.size();
        __tree.__mount = __mount_path(__take_field(__line, ' '));
        __tree.__relative = __suffix == "/" ? "" : __suffix;
    }
    if (!std::string_view(__tree.__mount).starts_with('/')) throw __unavailable{};
    return __tree;
}

unsigned long long __cpu_number(std::string_view __s) {
    unsigned long long __value{};
    if (__s.empty()) throw __unavailable{};
    auto [__ptr, __ec] = std::from_chars(__s.data(), __s.data() + __s.size(), __value);
    if (__ec != std::errc{} || __ptr != __s.data() + __s.size() || !__value) throw __unavailable{};
    return __value;
}

unsigned int __apply_quota(unsigned int __cpus, bool __v2, std::string_view __quota, std::string_view __period) {
    if (__period.ends_with('\n')) __period.remove_suffix(1);
    if (__quota.ends_with('\n')) __quota.remove_suffix(1);
    auto __denominator = __cpu_number(__period);
    if (__quota == (__v2 ? "max" : "-1")) return __cpus;
    auto __limit = 1 + (__cpu_number(__quota) - 1) / __denominator;
    return __limit < __cpus ? static_cast<unsigned int>(__limit) : __cpus;
}

// Zero selects the hardware fallback. Never keep a partial result on error.
unsigned int __linux_workers(unsigned int __cpus, auto __read) noexcept {
    if (!__cpus) return 0;
    try {
        auto __groups = __read("/proc/self/cgroup").value();
        auto __mounts = __read("/proc/self/mountinfo").value();
        auto __tree = __find_cpu_tree(std::string_view(__groups), std::string_view(__mounts));
        while (!__tree.__mount.empty()) {
            if (__tree.__v2) {
                if (auto __max = __tree.__file(__read, "/cpu.max")) {
                    std::string_view __period(*__max);
                    auto __quota = __take_field(__period, ' ');
                    __cpus = __apply_quota(__cpus, true, __quota, __period);
                } else if (!__tree.__file(__read, "/cgroup.controllers")) {
                    // A real v2 root or a group without CPU control has no cpu.max.
                    return 0;
                }
            } else {
                auto __quota = __tree.__file(__read, "/cpu.cfs_quota_us").value();
                auto __period = __tree.__file(__read, "/cpu.cfs_period_us").value();
                __cpus = __apply_quota(__cpus, false, std::string_view(__quota), std::string_view(__period));
            }
            if (__tree.__relative.empty()) break;
            __tree.__relative = __tree.__relative.substr(0, __tree.__relative.rfind('/'));
        }
        return (std::max)(2u, __cpus);
    } catch (...) {
        return 0;
    }
}

unsigned int __detected_workers() noexcept {
    cpu_set_t __mask{};
    if (sched_getaffinity(0, sizeof(__mask), &__mask) != 0) return 0;
    return __linux_workers(CPU_COUNT(&__mask), __read_cpu_file);
}

} // namespace
#endif

unsigned int __worker_count() noexcept {
#if defined(__linux__)
    if (auto __cpus = __detected_workers()) return __cpus;
#endif
    return (std::max)(2u, std::thread::hardware_concurrency());
}

} // namespace std::execution::__forge_parallel_default

#endif
