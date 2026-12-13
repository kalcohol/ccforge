# CC Forge

English | [简体中文](README.zh-CN.md) | [日本語](README.ja.md)

CC Forge provides C++26 standard library backports and structured asynchronous
utilities for C++23. The `forge::std` and `forge::forge` targets are header-only.
For the [optional default backend](docs/backports/execution.md#选择并行调度后端) of `std::execution::get_parallel_scheduler()`,
link `forge::std_parallel_scheduler` directly to the final executable or shared
library. It builds one source file in your project. Programs supplying their
own backend keep linking `forge::std`.

The project has two layers:

- `backport/`: standard-header backports such as `<execution>`, `<simd>`,
  `<mdspan>`, `<linalg>`, `<hive>`, and `<utility>`.
- `include/forge/`: non-standard utilities in `namespace forge`, including
  schedulers, scopes, channels, IO proofs, coroutine tasks, and type erasure
  helpers.

`forge.cmake` probes the consumer toolchain at configure time. Complete native
support stands aside, partial native support stands aside with a warning, and
missing native support injects Forge's backport headers.

## Features

| Area | Header | Status |
| --- | --- | --- |
| `std::execution` senders/receivers | `<execution>` | practical P2300 subset |
| `std::simd` | `<simd>` | C++26 [simd.syn] surface |
| `std::indirect`, `std::polymorphic` | `<memory>` | [Indirect storage with value semantics](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [Fixed capacity and optional references](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [Concatenate ranges without copying elements](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [Single-pass input view](docs/backports/as-input.md) |
| `std::hive` | `<hive>` | C++26 backport; [scope and limitations](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [Dimensions and alignment](docs/backports/mdspan.md) |
| `std::submdspan` and padded layouts | `<mdspan>` | current C++26 draft surface |
| `std::linalg` | `<linalg>` | practical BLAS level 1/2/3 subset |
| `std::saturating_*` | `<numeric>` | [Integer saturation arithmetic](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [Non-owning function references](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | C++26 + P4206 DR backport |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [Roll back a change on scope exit](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [Limit in-flight work by weight](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [Access shared state under an exclusive lock](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | scoped resource ownership; [usage and migration](docs/forge-utilities.md#unique-resource) |
| `forge::` runtime utilities | `<forge/execution.hpp>` | structured async support layer: pool, scope, channel, strand, timer |
| `forge::io` | `<forge/io.hpp>` | Linux epoll and io_uring, Windows IOCP; no OS readiness/completion backend on macOS/BSD (portable byte-stream/coroutine targets still build) |
| `forge::io` byte IO | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | Coroutine-native byte IO; include direct headers |
| `forge::io` io_uring proof | `<forge/io/io_uring_context.hpp>` | gated Linux io_uring completion backend, outside the portable context selection |

For exact behavior and caveats, see the [documentation index](docs/README.md).

## Quick Start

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

More examples live in [`example/`](example/) and the
[cookbook](docs/forge-cookbook.md).

## CMake

Installed package:

```cmake
set(CMAKE_CXX_STANDARD 26)
find_package(CCForge CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE forge::forge)
```

Use `forge::std` when a target only needs standard-header backports and native
stand-aside behavior:

```cmake
target_link_libraries(myapp PRIVATE forge::std)
```

The standard backports and Forge extensions are separate layers. `forge::std`
exposes only the standard-header layer. The Forge extensions have their own
[component maintenance tiers](docs/forge-utilities.md#组件维护状态).

Source tree:

```cmake
set(CMAKE_CXX_STANDARD 26)
include(/path/to/ccforge/forge.cmake)
target_link_libraries(myapp PRIVATE forge::forge)
```

or:

```cmake
set(CMAKE_CXX_STANDARD 26)
add_subdirectory(ccforge)
target_link_libraries(myapp PRIVATE forge::forge)
```

GoogleTest is only a dependency of CC Forge's own top-level test build. Direct
`forge.cmake` inclusion, subproject `add_subdirectory`, and installed-package
consumption neither configure nor install GoogleTest, and do not require the
`3rdparty/googletest` submodule.

The installed package config reruns native-vs-backport probes in the consumer
project, so one install prefix can adapt to different compilers, standard
libraries, and `CMAKE_CXX_STANDARD` values.

When upgrading across the `unique_resource` move, clean the existing install
prefix or use a fresh one. Installing over the old prefix leaves Forge's old
`memory` and `experimental/` headers in place.
[Installation and options](docs/install-options.md)

Within one configured build tree, targets consuming the standard-shaped
wrappers must use that configured language mode; target-only `CXX_STANDARD`
overrides require a separate build tree.

Standard-shaped entries intentionally use extensionless headers such as
`<execution>` and `<simd>`. Non-standard `forge::` utilities keep `.hpp`
headers such as `<forge/io.hpp>` to distinguish project extensions from
standard-library headers and avoid directory/header name collisions.

## Requirements

- C++23 or newer
- CMake 3.20 or newer
- Optional: podman for the provided native-verification containers
- Optional: a Windows/MSVC host for the Windows IOCP smoke gate

## Verification

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

Full container entrypoint:

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
scripts/verify-native.sh [gcc16|llvm|zig|local|gcc-exec|tsan|asan|all]
```

Package smoke:

```bash
scripts/verify-install-package.sh
```

See [testing](docs/testing.md) for test groups, sanitizer gates, Windows smoke,
and install-package verification.

## Documentation

- [documentation index](docs/README.md)
- [forge cookbook](docs/forge-cookbook.md)
- [backport notes](docs/backports/)
- [`forge::` utilities](docs/forge-utilities.md)
- [`forge::io`](docs/forge-io.md)
- [native handoff](docs/native-handoff.md)
- [testing and verification](docs/testing.md)
- [roadmap](ROADMAP.md)

## References

Forge's backports are informed by standards papers and existing implementations,
including NVIDIA/stdexec, VcDevel/std-simd, Kokkos stdBLAS, and ncnn.

## License

MIT License. See [LICENSE](LICENSE).

[Installation and options](docs/install-options.md)

`FORGE_ENABLE_EXTENSIONS=OFF` keeps `forge::std` and the optional scheduler
provider. Extensions default to ON when their headers are present.

FORGE_ENABLE_FORGE_RUNTIME controls runtime examples only. Set CMAKE_CXX_STANDARD before Forge probes; a later target cxx_std_26 can otherwise disagree with the probe language mode.
