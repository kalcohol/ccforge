# CC Forge

English | [简体中文](README.zh-CN.md) | [日本語](README.ja.md)

CC Forge brings selected C++26 library features and asynchronous utilities to C++23.
Use **CMake 3.20 or newer** and choose a header-only target for your application.

- Link `forge::std` to use standard headers such as `<execution>`, `<simd>` and `<hive>`.
- Link `forge::forge` to add experimental utilities such as [thread pools](example/forge/forge_thread_pool_example.cpp),
  channels and byte streams. Their headers use the `<forge/*.hpp>` spelling.
- Link `forge::recipes` for [reusable examples](recipes/README.md) such as a bounded pipeline.
  You can also copy just one header. To ship recipes in a package, configure CC Forge with
  `-DFORGE_INSTALL_RECIPES=ON`.

## Run an example

From the repository root, build [a sender that adds one to 10](example/execution/execution_example.cpp).
With a single-configuration generator, the last command prints `11`.

```bash
cmake -S . -B build/examples -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_EXAMPLES=ON -DFORGE_BUILD_TESTS=OFF
cmake --build build/examples --target execution_example
./build/examples/example/execution_example
```

The [example index](docs/examples.md) lists targets, prerequisites, multi-configuration paths
and CTest names. If your library has partial sender support, try
[`forge_scope_exit`](example/forge/forge_scope_exit_example.cpp) with extensions enabled.

## Use CC Forge in your project

For an [installed package](docs/install-options.md), point `CMAKE_PREFIX_PATH` at the install prefix.
Save these two files as `CMakeLists.txt` and `main.cpp` to run the same calculation in your project.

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

For a source checkout, replace the `find_package` line with `add_subdirectory(ccforge)`
or `include(/path/to/ccforge/forge.cmake)`. To use extensions, change the link line to
`target_link_libraries(myapp PRIVATE forge::forge)`. Only CC Forge's own tests require GoogleTest.
Some libstdc++ configurations also require linking `tbb` when you include `<execution>`.

### How CMake selects an implementation

Set `CMAKE_CXX_STANDARD` before loading Forge. Both source and installed builds
[probe your compiler and standard library](docs/native-handoff.md) in that mode.
Forge keeps a complete native implementation, warns and keeps a partial one,
and supplies a missing feature when its prerequisites are available.
Use a separate build tree for a different language mode. A later `cxx_std_26` requirement
can change the mode a target uses.

Extensions default to ON when their headers are present. `FORGE_ENABLE_EXTENSIONS=OFF`
keeps `forge::std` and the optional scheduler provider. `FORGE_ENABLE_FORGE_RUNTIME`
controls runtime examples only. When upgrading across the `unique_resource` migration,
use a fresh or cleaned prefix to avoid stale `memory` and `experimental/` headers.

The backported `std::execution::get_parallel_scheduler()` needs
[one backend per final image](docs/backports/execution.md#选择并行调度后端).
For the default provider, link `forge::std_parallel_scheduler` directly and privately
to the executable or shared library. It compiles one source file. Keep that shared library
loaded through process exit. For a custom provider, link `forge::std` and define the query function.

## Features

| Area | Header | Guide |
| --- | --- | --- |
| `std::execution` senders/receivers | `<execution>` | [P2300 senders and receivers](docs/backports/execution.md) (subset) |
| `std::simd` | `<simd>` | [Vectors, masks and reductions](docs/backports/simd.md) |
| `std::indirect`, `std::polymorphic` | `<memory>` | [Indirect storage with value semantics](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [Fixed capacity and optional references](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [Concatenate ranges without copying elements](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [Single-pass input view](docs/backports/as-input.md) |
| `std::views::indices` | `<ranges>` | [Generate zero-based indices](docs/backports/indices.md) |
| `std::views::cache_latest` | `<ranges>` | [Cache the current result of a single-pass transformation](docs/backports/cache-latest.md) |
| `std::hive` | `<hive>` | [Element stability and invalidation](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [Dimensions and alignment](docs/backports/mdspan.md) |
| `std::submdspan` and padded layouts | `<mdspan>` | [Slices and strides](docs/backports/mdspan.md) |
| `std::linalg` | `<linalg>` | [BLAS levels 1–3](docs/backports/linalg.md) (subset) |
| `std::saturating_*` | `<numeric>` | [Integer saturation arithmetic](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [Non-owning function references](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | [Compile-time constants](docs/backports/mdspan.md) (C++26 + P4206 DR) |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [Roll back a change on scope exit](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [Limit in-flight work by weight](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [Access shared state under an exclusive lock](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | [Scoped resource ownership and migration](docs/forge-utilities.md#unique-resource) |
| `forge::` runtime utilities | `<forge/execution.hpp>` | [Pools, scopes, channels, strands and timers](docs/forge-utilities.md) |
| `forge::io` | `<forge/io.hpp>` | [Linux epoll, macOS kqueue and Windows IOCP](docs/forge-io.md) |
| `forge::io` byte IO | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | [Portable streams and coroutines](docs/forge-io.md#纯-byte-vocabulary) |
| `forge::io` io_uring | `<forge/io/io_uring_context.hpp>` | [Optional Linux completion backend](docs/forge-io.md), selected separately |

On native arm64 macOS with a deployment target of 12.0 or later, kqueue supports connected
nonblocking Unix domain stream sockets. Portable streams and coroutines are available
through individual headers even without an OS backend. Forge maintains its tasks, runtime contexts,
execution helpers and IO layer as experimental components. See the
[component status table](docs/forge-utilities.md#组件维护状态) for the scope of maintenance.

## Verification

Run the project tests from the repository root.

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

Use `scripts/verify-native.sh llvm` for the LLVM container check with Podman and
`scripts/verify-install-package.sh` for package verification. To check kqueue on an arm64 Mac,
run `scripts/verify-macos-ssh.sh` with `FORGE_VERIFY_MACOS_KQUEUE=1`. The IOCP check requires
Windows and MSVC. See [testing and verification](docs/testing.md) for setup and other configurations.

## Documentation

The [documentation index](docs/README.md), [backport notes](docs/backports/),
[Forge cookbook](docs/forge-cookbook.md) and [roadmap](ROADMAP.md) are in Chinese.
The [example sources](example/) include English comments.

## References

CC Forge draws on standards papers and implementations including NVIDIA/stdexec,
VcDevel/std-simd, Kokkos stdBLAS and ncnn.

## License

[MIT License](LICENSE)
