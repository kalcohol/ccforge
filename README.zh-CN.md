# CC Forge

[English](README.md) | 简体中文 | [日本語](README.ja.md)

CC Forge 为 C++23 提供部分 C++26 标准库功能和异步工具。
使用 **CMake 3.20 或更新版本**，按需选择一个纯头文件目标。

- 链接 `forge::std`，直接使用 `<execution>`、`<simd>`、`<hive>` 等标准头文件。
- 链接 `forge::forge`，还可使用[线程池](example/forge/forge_thread_pool_example.cpp)、通道和字节流等实验性扩展。
  扩展头文件采用 `<forge/*.hpp>` 形式。
- 链接 `forge::recipes`，可直接复用[有界流水线等配方](recipes/README.md)，也可以只复制所需的头文件。
  发布含配方的安装包时，配置 CC Forge 要加上 `-DFORGE_INSTALL_RECIPES=ON`。

## 运行示例

在仓库根目录构建[给 10 加一的 sender](example/execution/execution_example.cpp)。
使用单配置生成器时，最后一条命令会打印 `11`。

```bash
cmake -S . -B build/examples -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_EXAMPLES=ON -DFORGE_BUILD_TESTS=OFF
cmake --build build/examples --target execution_example
./build/examples/example/execution_example
```

[示例索引](docs/examples.md)列出目标名、构建条件、多配置生成器的运行路径和 CTest 名称。
如果标准库仅提供部分原生 sender，开启扩展后可先试 [`forge_scope_exit`](example/forge/forge_scope_exit_example.cpp)。

## 接入自己的工程

使用[安装包](docs/install-options.md)时，将 `CMAKE_PREFIX_PATH` 指向安装前缀。
把下面两段代码分别保存为 `CMakeLists.txt` 和 `main.cpp`，即可在自己的工程里运行相同的计算。

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyApp LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(CCForge CONFIG REQUIRED)

add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE forge::std)
```

```cpp
#include <execution>
#include <iostream>
#include <tuple>

int main() {
    namespace ex = std::execution;
    auto result = std::this_thread::sync_wait(
        ex::just(10) | ex::then([](int n) { return n + 1; }));
    if (!result) return 1;
    std::cout << std::get<0>(*result) << '\n';
}
```

直接使用源码时，把 `find_package` 那一行替换为 `add_subdirectory(ccforge)`
或 `include(/path/to/ccforge/forge.cmake)`。要使用扩展，将链接行改为
`target_link_libraries(myapp PRIVATE forge::forge)`。只有 CC Forge 自身的测试需要 GoogleTest。
在某些 libstdc++ 配置下，包含 `<execution>` 还需链接 `tbb`。

### CMake 如何选择实现

在引入 Forge 前设置 `CMAKE_CXX_STANDARD`。源码方式和安装包都会在这个语言模式下
[探测当前编译器和标准库](docs/native-handoff.md)。原生支持完整时直接使用，部分支持时保留原生声明并警告，
缺失时在依赖满足的前提下启用回移。不同语言模式请用独立的构建目录。
稍后为目标添加 `cxx_std_26` 可能导致实际编译与探测使用不同的语言模式。

存在扩展头文件时，扩展默认开启。`FORGE_ENABLE_EXTENSIONS=OFF` 保留 `forge::std` 和可选并行调度后端。
`FORGE_ENABLE_FORGE_RUNTIME` 只控制运行时示例。跨越 `unique_resource` 迁移升级时，
请使用新的或已清理的安装前缀，避免残留旧版的 `memory` 和 `experimental/` 头文件。

使用回移的 `std::execution::get_parallel_scheduler()` 时，每个最终目标要[选择一个后端](docs/backports/execution.md#选择并行调度后端)。
默认后端要求最终可执行文件或共享库直接以 `PRIVATE` 链接 `forge::std_parallel_scheduler`，
这会编译一个源文件。该共享库必须保持加载到进程结束。自带后端时，链接 `forge::std` 并定义查询函数。

## 功能概览

| 功能 | 头文件 | 用途和参考 |
| --- | --- | --- |
| `std::execution` | `<execution>` | [P2300 发送者与接收者子集](docs/backports/execution.md) |
| `std::simd` | `<simd>` | [向量、掩码和归约](docs/backports/simd.md) |
| `std::indirect`, `std::polymorphic` | `<memory>` | [值语义的间接存储](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [固定容量序列和可选引用](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [拼接多个范围的视图](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [单遍输入视图](docs/backports/as-input.md) |
| `std::views::indices` | `<ranges>` | [从零开始的索引范围](docs/backports/indices.md) |
| `std::views::cache_latest` | `<ranges>` | [单遍遍历时缓存当前元素](docs/backports/cache-latest.md) |
| `std::hive` | `<hive>` | [元素稳定性和失效规则](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [维度与对齐](docs/backports/mdspan.md) |
| `std::submdspan` 与填充布局 | `<mdspan>` | [切片与步长](docs/backports/mdspan.md) |
| `std::linalg` | `<linalg>` | [BLAS 1 至 3 级运算子集](docs/backports/linalg.md) |
| `std::saturating_*` | `<numeric>` | [整数饱和运算](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [非拥有函数引用](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | [编译期常量](docs/backports/mdspan.md)（C++26 和 P4206 缺陷修正） |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [在作用域退出时回滚修改](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [按任务权重限制在途工作量](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [在独占锁保护下访问共享数据](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | [资源所有权与迁移](docs/forge-utilities.md#unique-resource) |
| `forge::` 运行时 | `<forge/execution.hpp>` | [线程池、作用域、通道、串行调度和定时器](docs/forge-utilities.md) |
| `forge::io` | `<forge/io.hpp>` | [Linux epoll、macOS kqueue 与 Windows IOCP](docs/forge-io.md) |
| `forge::io` 字节流 | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | [可移植字节流与协程](docs/forge-io.md#纯-byte-vocabulary) |
| `forge::io` io_uring | `<forge/io/io_uring_context.hpp>` | [单独选择的 Linux 完成通知后端](docs/forge-io.md) |

macOS 的 kqueue 后端要求原生 arm64 目标和 12.0 或更高部署版本，支持已连接的非阻塞本地流套接字。
没有系统后端时，直接包含对应头文件仍可使用可移植的字节流与协程。
Forge 的任务、运行时上下文、执行工具和整个 IO 层均作为实验性组件维护。具体范围见[组件维护状态](docs/forge-utilities.md#组件维护状态)。

## 验证

在仓库根目录运行项目测试。

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

有 Podman 时可用 `scripts/verify-native.sh llvm` 运行 LLVM 容器验证。
用 `scripts/verify-install-package.sh` 检查安装包。在 arm64 Mac 上验证 kqueue 时，
设置 `FORGE_VERIFY_MACOS_KQUEUE=1` 并运行 `scripts/verify-macos-ssh.sh`。IOCP 验证需要 Windows 和 MSVC。
其他配置见[测试与验证](docs/testing.md)。

## 文档

[文档目录](docs/README.md) · [标准库回移](docs/backports/) · [Forge 实践手册](docs/forge-cookbook.md) ·
[示例源码](example/) · [路线图](ROADMAP.md)

## 参考

CC Forge 参考了标准提案和已有实现，包括 NVIDIA/stdexec、VcDevel/std-simd、Kokkos stdBLAS 和 ncnn。

## 许可证

[MIT License](LICENSE)
