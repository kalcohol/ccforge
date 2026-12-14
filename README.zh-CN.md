# CC Forge

[English](README.md) | 简体中文 | [日本語](README.ja.md)

CC Forge 为 C++23 提供 C++26 标准库回移和结构化异步工具。
`forge::std` 和 `forge::forge` 都是纯头文件目标。要使用
`std::execution::get_parallel_scheduler()` 的[可选默认后端](docs/backports/execution.md#选择并行调度后端)，
请在最终可执行文件或共享库上直接链接 `forge::std_parallel_scheduler`，它会在你的项目中编译一个源文件。
程序自带后端时，继续链接 `forge::std` 即可。

项目分两层：

- `backport/`：标准设施 backport，按标准头文件名暴露，例如 `<execution>`、
  `<simd>`、`<mdspan>`、`<linalg>`、`<hive>` 和 `<utility>`。
- `include/forge/`：非标准扩展，全部在 `namespace forge`，包括线程池、
  scope、channel、strand、IO proof、coroutine task 和类型擦除工具。

`forge.cmake` 会在 consumer configure 阶段按当前 compiler、standard library 和
`CMAKE_CXX_STANDARD` 探测原生支持：完整原生则让位，部分原生则让位并警告，无原生则
注入 Forge backport。

## 功能概览

| 领域 | 入口 | 状态 |
| --- | --- | --- |
| `std::execution` senders/receivers | `<execution>` | 实用 P2300 子集 |
| `std::simd` | `<simd>` | C++26 [simd.syn] 表面 |
| `std::indirect`, `std::polymorphic` | `<memory>` | [值语义的间接存储](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [固定容量序列和可选引用](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [拼接多个范围的视图](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [单遍输入视图](docs/backports/as-input.md) |
| `std::hive` | `<hive>` | C++26 backport；[范围与限制](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [维度与对齐](docs/backports/mdspan.md) |
| `std::submdspan` 与 padded layouts | `<mdspan>` | 当前 C++26 draft surface |
| `std::linalg` | `<linalg>` | 实用 BLAS level 1/2/3 子集 |
| `std::saturating_*` | `<numeric>` | [整数饱和运算](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [非拥有函数引用](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | C++26 + P4206 DR backport |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [在作用域退出时回滚修改](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [按任务权重限制在途工作量](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [在独占锁保护下访问共享数据](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | 按作用域管理资源所有权，[用法和迁移](docs/forge-utilities.md#unique-resource) |
| `forge::` runtime utilities | `<forge/execution.hpp>` | 结构化异步支撑层：线程池、scope、channel、strand、timer |
| `forge::io` | `<forge/io.hpp>` | Linux epoll 与 io_uring、Windows IOCP；macOS/BSD 无 OS readiness/completion backend；仍构建可移植 byte-stream/coroutine targets |
| `forge::io` byte IO | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | 协程 byte IO；直接包含对应头文件 |
| `forge::io` io_uring proof | `<forge/io/io_uring_context.hpp>` | gated Linux io_uring completion backend，不参与 portable context 选择 |

更精确的语义、限制和状态说明见 [文档目录](docs/README.md)。

## 快速开始

```cpp
#include <execution>

auto result = std::this_thread::sync_wait(
    std::execution::just(42)
    | std::execution::then([](int value) { return value * 2; })
);
```

```cpp
#include <forge/execution.hpp>

forge::static_thread_pool pool{4};
auto work = std::execution::starts_on(
    pool.get_scheduler(),
    std::execution::just(1)
    | std::execution::then([](int value) { return value + 1; })
);

auto result = std::this_thread::sync_wait(std::move(work));
pool.shutdown();
pool.wait();
```

更多用法见 [`example/`](example/) 和 [cookbook](docs/forge-cookbook.md)。

## CMake 集成

安装后使用：

```cmake
set(CMAKE_CXX_STANDARD 26)
find_package(CCForge CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE forge::forge)
```

如果只需要标准头 backport 与 native stand-aside 行为，不需要 `forge::` 扩展设施，
可以链接 `forge::std`：

```cmake
target_link_libraries(myapp PRIVATE forge::std)
```

标准 backport 与 Forge 扩展是独立的两层。`forge::std` 只提供标准头层。
Forge 扩展的维护政策见[组件维护状态表](docs/forge-utilities.md#组件维护状态)。

源码树直接引用：

```cmake
set(CMAKE_CXX_STANDARD 26)
include(/path/to/ccforge/forge.cmake)
target_link_libraries(myapp PRIVATE forge::forge)
```

或：

```cmake
set(CMAKE_CXX_STANDARD 26)
add_subdirectory(ccforge)
target_link_libraries(myapp PRIVATE forge::forge)
```

GoogleTest 只用于 CC Forge 自身的顶层测试构建。直接包含 `forge.cmake`、把 CC Forge
作为子项目 `add_subdirectory`，以及消费安装后的 package，都不会配置或安装
GoogleTest，也不要求初始化 `3rdparty/googletest` submodule。

安装后的 package config 会在 consumer 项目里重新运行 native-vs-backport probes，
不会固化打包机器的探测结果；同一个 install prefix 可以适配不同 compiler、standard
library 和 `CMAKE_CXX_STANDARD`。

跨越 `unique_resource` 迁移升级时，请先清理现有安装前缀，或使用新的安装前缀。
覆盖安装会留下旧版 Forge 的 `memory` 和 `experimental/` 头文件。详见[安装与选项](docs/install-options.md)。

同一个已配置 build tree 内，消费标准形态 wrapper 的 target 必须使用该全局语言模式；
若要只为某个 target 改写 `CXX_STANDARD`，应使用独立 build tree。

标准形态入口刻意保持无后缀，例如 `<execution>` 与 `<simd>`；非标准 `forge::`
扩展继续使用 `.hpp` 入口，例如 `<forge/io.hpp>`。这样可以清楚区分项目扩展与标准
库头，也避免目录名与头文件名冲突。

## 要求与验证

- C++23 或更新
- CMake 3.20 或更新
- 可选：podman，用于容器验证
- 可选：Windows/MSVC 主机，用于 Windows IOCP smoke gate

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

完整容器入口：

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
scripts/verify-native.sh [gcc16|llvm|zig|local|gcc-exec|tsan|asan|all]
```

安装包 smoke：

```bash
scripts/verify-install-package.sh
```

测试分组、sanitizer、Windows smoke 和 install-package 验证见
[testing](docs/testing.md)。

## 文档

- [文档目录](docs/README.md)
- [forge cookbook](docs/forge-cookbook.md)
- [标准 backport 说明](docs/backports/)
- [`forge::` 扩展工具](docs/forge-utilities.md)
- [`forge::io`](docs/forge-io.md)
- [native handoff 与无感注入](docs/native-handoff.md)
- [测试与验证](docs/testing.md)
- [roadmap](ROADMAP.md)

## 参考

Forge 的 backport 参考了标准提案和已有实现，包括 NVIDIA/stdexec、
VcDevel/std-simd、Kokkos stdBLAS 和 ncnn。

## 许可证

MIT License。见 [LICENSE](LICENSE)。

[安装与选项](docs/install-options.md)

`FORGE_ENABLE_EXTENSIONS=OFF` 保留 `forge::std` 和可选的并行调度后端。
存在扩展头文件时，扩展默认开启。

FORGE_ENABLE_FORGE_RUNTIME 只控制 runtime 示例。探测前设置 CMAKE_CXX_STANDARD；稍后在 target 上指定 cxx_std_26 可能使编译语言模式与探测不一致。
