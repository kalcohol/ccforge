# CC Forge

[English](README.md) | [简体中文](README.zh-CN.md) | 日本語

CC Forge を使うと、C++23 で C++26 標準ライブラリの一部と非同期処理用の機能を利用できます。
**CMake 3.20 以上**で、用途に合わせてヘッダーオンリーのターゲットを選びます。

- `forge::std` をリンクすると、`<execution>`、`<simd>`、`<hive>` などの標準ヘッダーを使えます。
- `forge::forge` をリンクすると、[スレッドプール](example/forge/forge_thread_pool_example.cpp)、
  チャネル、バイトストリームなどの実験的な拡張も使えます。拡張のヘッダーは `<forge/*.hpp>` の形式です。
- `forge::recipes` をリンクすると、[容量制限付きパイプラインなどのレシピ](recipes/README.md)を使えます。
  必要なヘッダーだけをコピーすることもできます。レシピをパッケージに含めるには、
  CC Forge の構成時に `-DFORGE_INSTALL_RECIPES=ON` を指定します。

## サンプルを実行する

リポジトリのルートで、[10 に 1 を足す sender](example/execution/execution_example.cpp) をビルドします。
単一構成のジェネレーターでは、最後のコマンドで `11` と表示されます。

```bash
cmake -S . -B build/examples -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_EXAMPLES=ON -DFORGE_BUILD_TESTS=OFF
cmake --build build/examples --target execution_example
./build/examples/example/execution_example
```

[サンプル一覧](docs/examples.md)でターゲット名、ビルド条件、複数構成での実行パス、CTest のテスト名を確認できます。
標準ライブラリが sender に部分的に対応している場合は、拡張を有効にして
[`forge_scope_exit`](example/forge/forge_scope_exit_example.cpp) を試せます。

## 自分のプロジェクトで使う

[インストール済みのパッケージ](docs/install-options.md)を使う場合は、
`CMAKE_PREFIX_PATH` にインストール先を指定します。次の二つのファイルを
`CMakeLists.txt` と `main.cpp` として保存すると、同じ計算を自分のプロジェクトで実行できます。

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

ソースから直接使う場合は `find_package` の行を `add_subdirectory(ccforge)`
または `include(/path/to/ccforge/forge.cmake)` に置き換えます。拡張を使うにはリンクの行を
`target_link_libraries(myapp PRIVATE forge::forge)` に変更します。GoogleTest が必要なのは CC Forge 自体のテストだけです。
libstdc++ の構成によっては、`<execution>` を使う際に `tbb` のリンクも必要です。

### CMake による実装の選択

Forge を読み込む前に `CMAKE_CXX_STANDARD` を設定します。ソースとインストール済みのパッケージのどちらでも、
その言語モードで[コンパイラと標準ライブラリを調べます](docs/native-handoff.md)。
標準ライブラリが対応済みの機能はそのまま使い、部分的に対応している場合は警告を出して既存の宣言を優先します。
機能がなく、前提条件を満たしている場合はバックポートを使います。
言語モードごとにビルドディレクトリを分けてください。後からターゲットに `cxx_std_26` を指定すると、
検出時とコンパイル時の言語モードが異なる場合があります。

拡張ヘッダーがある場合、拡張は既定で有効です。`FORGE_ENABLE_EXTENSIONS=OFF` でも
`forge::std` とオプションの並列スケジューラ用バックエンドを使えます。
`FORGE_ENABLE_FORGE_RUNTIME` はランタイムのサンプルだけを制御します。
`unique_resource` の移行を伴う更新では、旧版の `memory` と `experimental/` のヘッダーが残らないよう、
新しいインストール先を使うか既存のインストール先を整理してください。

バックポート版の `std::execution::get_parallel_scheduler()` を使う場合は、
[最終ターゲットごとにバックエンドを一つ選びます](docs/backports/execution.md#选择并行调度后端)。
既定のバックエンドを使うには、実行ファイルまたは共有ライブラリに `forge::std_parallel_scheduler` を
`PRIVATE` で直接リンクします。ソースファイルが一つコンパイルされます。その共有ライブラリは
プロセス終了までロードしたままにしてください。独自のバックエンドを使う場合は `forge::std` をリンクし、照会関数を定義します。

## 機能概要

| 機能 | ヘッダー | 用途と解説 |
| --- | --- | --- |
| `std::execution` | `<execution>` | [P2300 の送信側と受信側](docs/backports/execution.md)（一部対応） |
| `std::simd` | `<simd>` | [ベクトル、マスク、リダクション](docs/backports/simd.md) |
| `std::indirect`, `std::polymorphic` | `<memory>` | [値セマンティクスと間接格納](docs/backports/value-ownership.md) |
| `std::inplace_vector`, `std::optional<T&>` | `<inplace_vector>`, `<optional>` | [固定容量のコンテナと参照の optional](docs/backports/inplace-vector.md) |
| `std::views::concat` | `<ranges>` | [複数の範囲を連結するビュー](docs/backports/concat.md) |
| `std::views::as_input` | `<ranges>` | [単一パスの入力ビュー](docs/backports/as-input.md) |
| `std::views::indices` | `<ranges>` | [ゼロから始まるインデックス範囲](docs/backports/indices.md) |
| `std::views::cache_latest` | `<ranges>` | [単一パスで現在の要素をキャッシュするビュー](docs/backports/cache-latest.md) |
| `std::hive` | `<hive>` | [要素の安定性と無効化の規則](docs/backports/hive.md) |
| `std::dims`, `std::aligned_accessor`, `std::is_sufficiently_aligned` | `<mdspan>`, `<memory>` | [次元とアライメント](docs/backports/mdspan.md) |
| `std::submdspan` とパディング付きレイアウト | `<mdspan>` | [スライスとストライド](docs/backports/mdspan.md) |
| `std::linalg` | `<linalg>` | [BLAS レベル 1～3](docs/backports/linalg.md)（一部対応） |
| `std::saturating_*` | `<numeric>` | [整数の飽和演算](docs/backports/saturation-arithmetic.md) |
| `std::function_ref` | `<functional>` | [非所有の関数参照](docs/backports/function-ref.md) |
| `std::constant_wrapper` | `<utility>` | [コンパイル時定数](docs/backports/mdspan.md)（C++26 と P4206 の修正） |
| `forge::scope_exit` | `<forge/scope_exit.hpp>` | [スコープ終了時に変更を取り消す](docs/forge-utilities.md#scope-exit) |
| `forge::async_semaphore` | `<forge/async_semaphore.hpp>` | [重みに応じて同時処理量を制限する](docs/forge-utilities.md#async-semaphore) |
| `forge::synchronized` | `<forge/synchronized.hpp>` | [排他ロックで共有データを保護する](docs/forge-utilities.md#synchronized) |
| `forge::unique_resource` | `<forge/unique_resource.hpp>` | [リソースの所有権と移行](docs/forge-utilities.md#unique-resource) |
| `forge::` ランタイム | `<forge/execution.hpp>` | [スレッドプール、スコープ、チャネル、直列化、タイマー](docs/forge-utilities.md) |
| `forge::io` | `<forge/io.hpp>` | [Linux の epoll、macOS の kqueue、Windows の IOCP](docs/forge-io.md) |
| `forge::io` バイトストリーム | `<forge/io/coro.hpp>`, `<forge/io/memory_stream.hpp>` | [移植可能なバイトストリームとコルーチン](docs/forge-io.md#纯-byte-vocabulary) |
| `forge::io` io_uring | `<forge/io/io_uring_context.hpp>` | [個別に選択する Linux の完了通知バックエンド](docs/forge-io.md) |

macOS の kqueue バックエンドは、ネイティブ arm64 向けでデプロイメントターゲットが 12.0 以上の場合に、
接続済みのノンブロッキング UNIX ドメインストリームソケットを扱えます。
OS のバックエンドがなくても、個別のヘッダーからバイトストリームとコルーチンを使えます。
Forge ではタスク、実行コンテキスト、
実行用の補助機能、IO 層全体を実験的な機能として保守しています。詳細は
[コンポーネントの保守状況](docs/forge-utilities.md#组件维护状态)で確認できます。

## 検証

リポジトリのルートでプロジェクトのテストを実行します。

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

Podman があれば `scripts/verify-native.sh llvm` で LLVM コンテナの検証を実行できます。
パッケージの検証には `scripts/verify-install-package.sh` を使います。arm64 Mac で kqueue を検証するには、
`FORGE_VERIFY_MACOS_KQUEUE=1` を設定して `scripts/verify-macos-ssh.sh` を実行します。
IOCP の検証には Windows と MSVC が必要です。
その他の構成は[テストと検証](docs/testing.md)を参照してください。

## ドキュメント

[ドキュメント索引](docs/README.md)、[バックポートの解説](docs/backports/)、
[Forge の実践ガイド](docs/forge-cookbook.md)、[ロードマップ](ROADMAP.md)は中国語です。
[サンプルコード](example/)には英語のコメントがあります。

## 参考

CC Forge は標準化提案と NVIDIA/stdexec、VcDevel/std-simd、Kokkos stdBLAS、ncnn などの実装を参考にしています。

## ライセンス

[MIT License](LICENSE)
