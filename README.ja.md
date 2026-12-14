# CC Forge

[English](README.md) | [简体中文](README.zh-CN.md) | 日本語

CC Forge は C++23 向けに、C++26 標準ライブラリのバックポートと構造化された非同期処理のための機能を提供します。
`forge::std` と `forge::forge` はヘッダーオンリーです。
`std::execution::get_parallel_scheduler()` の[既定のバックエンド](docs/backports/execution.md#选择并行调度后端)を使う場合は、
実行ファイルまたは共有ライブラリに `forge::std_parallel_scheduler` を直接リンクします。
利用側でソースファイルが一つコンパイルされます。独自のバックエンドを提供する場合は、
引き続き `forge::std` をリンクしてください。

このプロジェクトは二つの層に分かれています。

- `backport/`: `<execution>`、`<simd>`、`<mdspan>`、`<linalg>`、
  `<hive>`、`<utility>` など、標準ヘッダー名で公開される backport。
- `include/forge/`: `namespace forge` に置かれる非標準の拡張。scheduler、
  scope、channel、strand、IO proof、coroutine task、型消去 helper
  などを含みます。

`forge.cmake` は consumer の configure 時に、compiler、standard library、
`CMAKE_CXX_STANDARD` に合わせてネイティブ実装を検出します。完全なネイティブ実装があれば
Forge は退き、部分的なネイティブ実装なら警告して退き、ネイティブ実装がなければ Forge の
backport ヘッダーを注入します。

## 機能概要

| 領域 | 入口 | 状態 |
| --- | --- | --- |
| `std::execution` senders/receivers | `<execution>` | 実用的な P2300 subset |
| `std::simd` | `<simd>` | C++26 [simd.syn] surface |
| `std::indirect`, `std::polymorphic` | `<memory>` | [値セマンティクスと間接格納](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [固定容量のコンテナと参照の optional](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [複数の範囲を連結するビュー](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [単一パスの入力ビュー](docs/backports/as-input.md) |
| `std::hive` | `<hive>` | C++26 backport；[範囲と制限](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [次元とアライメント](docs/backports/mdspan.md) |
| `std::submdspan` と padded layouts | `<mdspan>` | 現行 C++26 draft surface |
| `std::linalg` | `<linalg>` | 実用的な BLAS level 1/2/3 subset |
| `std::saturating_*` | `<numeric>` | [整数の飽和演算](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [非所有の関数参照](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | C++26 + P4206 DR backport |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [スコープ終了時に変更を取り消す](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [重みに応じて同時処理量を制限する](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [排他ロックで共有データを保護する](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | スコープに基づくリソース管理。[使い方と移行](docs/forge-utilities.md#unique-resource) |
| `forge::` runtime utilities | `<forge/execution.hpp>` | 構造化 async support：pool、scope、channel、strand、timer |
| `forge::io` | `<forge/io.hpp>` | Linux epoll と io_uring、Windows IOCP；macOS/BSD では OS readiness/completion backend を提供せず、portable byte-stream/coroutine targets は引き続きビルドする |
| `forge::io` byte IO | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | コルーチン byte IO；個別ヘッダーを使用 |
| `forge::io` io_uring proof | `<forge/io/io_uring_context.hpp>` | gated Linux io_uring completion backend（portable context 選択の対象外） |

正確な意味、制限、現在の状態については [ドキュメント索引](docs/README.md) を参照してください。

## クイックスタート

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

より多くの例は [`example/`](example/) と [cookbook](docs/forge-cookbook.md) にあります。

## CMake

インストール済み package:

```cmake
set(CMAKE_CXX_STANDARD 26)
find_package(CCForge CONFIG REQUIRED)
target_link_libraries(myapp PRIVATE forge::forge)
```

標準ヘッダー backport と native stand-aside だけが必要で、`forge::` 拡張を使わない
target は `forge::std` にリンクできます。

```cmake
target_link_libraries(myapp PRIVATE forge::std)
```

標準 backport と Forge 拡張は別のレイヤーです。`forge::std` は標準ヘッダーの
レイヤーだけを提供します。Forge 拡張については
[コンポーネントのメンテナンス区分](docs/forge-utilities.md#组件维护状态)を参照してください。

ソースツリーを直接使う場合:

```cmake
set(CMAKE_CXX_STANDARD 26)
include(/path/to/ccforge/forge.cmake)
target_link_libraries(myapp PRIVATE forge::forge)
```

または:

```cmake
set(CMAKE_CXX_STANDARD 26)
add_subdirectory(ccforge)
target_link_libraries(myapp PRIVATE forge::forge)
```

GoogleTest は CC Forge 自身のトップレベル test build だけで使う依存です。
`forge.cmake` の直接 include、subproject としての `add_subdirectory`、install 済み
package の利用では GoogleTest を configure/install せず、`3rdparty/googletest`
submodule の初期化も不要です。

インストールされた package config は consumer project 側で native-vs-backport probes
を再実行します。そのため、一つの install prefix を異なる compiler、standard library、
`CMAKE_CXX_STANDARD` に適応させられます。

`unique_resource` の移行を含むアップグレードでは、既存のインストール先を事前に
クリーンアップするか、新しいインストール先を使用してください。上書きインストールでは
旧版 Forge の `memory` と `experimental/` のヘッダーが残ります。
[インストールとオプション](docs/install-options.md)を参照してください。

一つの configure 済み build tree では、標準形 wrapper を利用する target はその
グローバル言語モードを使う必要があります。target 単位で `CXX_STANDARD` を変える場合は、
別の build tree を使用してください。

標準形の入口は `<execution>` や `<simd>` のように拡張子なしです。一方、非標準の
`forge::` utilities は `<forge/io.hpp>` のような `.hpp` ヘッダーを使い続けます。
これにより、標準ライブラリヘッダーとプロジェクト拡張を明確に区別し、directory 名と
header 名の衝突も避けられます。

## 要件と検証

- C++23 以上
- CMake 3.20 以上
- 任意: podman。提供されている native-verification containers に使用します。
- 任意: Windows/MSVC host。Windows IOCP smoke gate に使用します。

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

全体の container entrypoint:

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
scripts/verify-native.sh [gcc16|llvm|zig|local|gcc-exec|tsan|asan|all]
```

Package smoke テスト:

```bash
scripts/verify-install-package.sh
```

テストグループ、sanitizer gate、Windows smoke、install-package verification については
[testing](docs/testing.md) を参照してください。

## ドキュメント

- [ドキュメント索引](docs/README.md)
- [forge cookbook](docs/forge-cookbook.md)
- [backport notes](docs/backports/)
- [`forge::` utilities](docs/forge-utilities.md)
- [`forge::io`](docs/forge-io.md)
- [native handoff](docs/native-handoff.md)
- [testing and verification](docs/testing.md)
- [roadmap](ROADMAP.md)

## 参考

Forge の backport は標準提案と既存実装を参考にしています。主な参考先は
NVIDIA/stdexec、VcDevel/std-simd、Kokkos stdBLAS、ncnn です。

## ライセンス

MIT License。[LICENSE](LICENSE) を参照してください。

[インストールとオプション](docs/install-options.md)

`FORGE_ENABLE_EXTENSIONS=OFF` でも `forge::std` とオプションの並列スケジューラのバックエンドを利用できます。
拡張ヘッダーがある場合、このオプションの既定値は ON です。

FORGE_ENABLE_FORGE_RUNTIME は runtime サンプルのみを制御します。Forge の検出前に CMAKE_CXX_STANDARD を設定してください。後から target に cxx_std_26 を指定すると検出時の言語モードと異なる場合があります。
