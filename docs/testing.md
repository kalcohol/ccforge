# 测试与验证

## 本地基线

```bash
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

如果 host 没有可用 C++ 编译器，使用 podman 验证镜像和 `scripts/verify-native.sh`，不要猜测工具链配置。

### 最低 CMake 版本

修改消费者配置经过的 `forge.cmake`、`cmake/`、顶层 `CMakeLists.txt` 或安装包配置文件时，
合入前必须用官方 CMake 3.20 运行 `scripts/verify-cmake-minimum.sh`。
容器的默认 CMake 都更新，常规通道不能验证这个下限。脚本用同一份程序配置源码和安装包消费者，
再构建并运行标准层消费者。运行环境需要 Ninja 和 C++23 编译器。

以 Linux x86-64 为例，从 [Kitware 的 3.20.0 发布页](https://github.com/Kitware/CMake/releases/tag/v3.20.0)
取得便携归档和官方校验表，校验成功后解压。在仓库根目录运行以下命令即可，无需安装或替换系统 CMake。

```bash
(
  set -euo pipefail
  mkdir -p build/cmake-minimum
  cd build/cmake-minimum
  url=https://github.com/Kitware/CMake/releases/download/v3.20.0
  pkg=cmake-3.20.0-linux-x86_64.tar.gz
  curl -fLO "$url/$pkg"
  curl -fLO "$url/cmake-3.20.0-SHA-256.txt"
  grep "  $pkg$" cmake-3.20.0-SHA-256.txt | sha256sum --check -
  tar -xzf "$pkg"
  cd ../..
  scripts/verify-cmake-minimum.sh build/cmake-minimum/cmake-3.20.0-linux-x86_64/bin/cmake
)
```

Unix 验证辅助脚本需要 GNU `realpath -m` 或 Python 3.6+ 来解析临时工作目录；
macOS 自带的 `realpath` 不支持该选项时会使用 Python。此要求不影响 header-only 消费者。

## Self-hosted verification floor（自托管验证基线）

Forge 不把验证流程绑定到 GitHub hosted CI。当前标准是本地或 self-hosted
verification floor：稳定机器直接调用仓库脚本，未来要迁移到 Jenkins、Buildkite、
GitHub self-hosted runner 或其它 CI 时，只需要挂接这些入口。

默认 owner-neutral 行为变更建议跑：

```bash
scripts/verify-selfhosted-floor.sh
```

该脚本按顺序调用现有验证入口，默认 native lanes 为 `gcc16-slim llvm gcc-exec tsan asan`，
先运行 source-style 与 docs/examples audits，随后运行 install-package smoke。它不会
并发运行 podman `:Z` bind mount lane。
如需增加或替换 native lane，直接传参或设置环境变量：

```bash
scripts/verify-selfhosted-floor.sh llvm gcc16 gcc-exec tsan asan
FORGE_VERIFY_FLOOR_NATIVE_LANES='llvm zig gcc-exec tsan asan' scripts/verify-selfhosted-floor.sh
```

install-package smoke 是 floor 的默认组成部分。只有在诊断 floor wrapper 本身，或同一
变更已经由独立、可追溯的安装包验证覆盖时，才可临时跳过：

```bash
FORGE_VERIFY_FLOOR_SKIP_INSTALL=1 scripts/verify-selfhosted-floor.sh
```

Windows/MSVC smoke 默认不跑，因为它需要一台 Windows 主机。需要把 Windows 纳入同一
floor 时，设置 `FORGE_VERIFY_FLOOR_WINDOWS=1`，并通过 `FORGE_WINDOWS_*` 环境变量把
主机、MSVC、source/ref 等信息传给 Windows wrapper：

```bash
FORGE_VERIFY_FLOOR_WINDOWS=1 \
FORGE_WINDOWS_HOST=<windows-host> \
FORGE_WINDOWS_VC_VARS='C:\path\to\VC\Auxiliary\Build\vcvars64.bat' \
scripts/verify-selfhosted-floor.sh
```

公开文档和脚本不得写入私有主机名、用户名或本地安装路径。运行日志可以打印本机实际
选择的路径以便调试，但这些值只属于调用环境。

Release evidence 需要证明 Linux `io_uring` runtime 实际可用时，显式启用严格 gate：

```bash
FORGE_VERIFY_FLOOR_REQUIRE_IO_URING_RUNTIME=1 \
scripts/verify-selfhosted-floor.sh
```

严格 gate 会把 raw probe 的 exit 77 从有界 skip 升级为失败。它只适用于 Linux；Windows
主机和 `FORGE_VERIFY_FLOOR_WINDOWS` 不参与这项判断。普通 portable floor 保持可跳过行为。

## Source-style audit（源码风格审计）

`scripts/audit-source-style.sh` 对 tracked 的 C++、CMake、Shell 和 PowerShell
源文件执行低噪声检查：禁止 tab、尾随空白与 CRLF，并要求非空文件以换行结束。
`.editorconfig` 为支持它的编辑器固定同一组基础规则和四空格缩进。

该审计刻意不强制 formatter、命名风格或全仓行宽，避免机械重排标准措辞和模板代码。
`verify-selfhosted-floor.sh` 默认运行它；只在诊断验证脚本本身时才应跳过：

```bash
FORGE_VERIFY_FLOOR_SKIP_STYLE_AUDIT=1 scripts/verify-selfhosted-floor.sh
```

### 标准层与 Forge 扩展的分层 gate

`scripts/audit-source-style.sh` 同时调用 `scripts/check-layering.py`。gate 检查
Git 已跟踪以及未忽略的新文件。`include/forge/`、`recipes/include/forge/recipes/`、`test/forge/`、
`test/unique_resource/`、`test/source_consumer/`、`test/install_consumer/`
以及 `example/` 下文件名以 `forge_` 开头的文件归 Forge，其余归标准层。

1. 标准 C++ 源文件及头文件不得包含 `<forge/...>` 或 `"forge/..."`，也不能用
   相对路径访问同一扩展目录。gate 按字面归一化 header 路径，处理 C++23 续行并报告
   物理行号，只在字符串之外识别 `__has_include`。
   三个 header 不可见性检查按文件和头文件精确放行，且只允许原有的
   `__has_include` 加 `#error` guard。`test/install_consumer` 内的标准版 TU
   也受这条规则约束。
2. `include/forge/` 和配方头只使用公开标准接口。gate 拒绝 `std::…::__`、指向 `std`
   的 namespace alias，以及含 `__forge_` 的标识符。
3. 标准测试和示例的 CMake 不得直接使用扩展或配方的包含根。
   对 `FORGE_INCLUDE_DIR`，只有
   `test/TestOwner.cmake` 及两个设置真实配置输入的 fixture 例外：
   `test/probe_fingerprint/test_configuration_inputs.cmake` 和
   `test/submdspan/gate_fixture/CMakeLists.txt`。生产配置不受此规则约束，
   配置指纹仍以 `FORGE_INCLUDE_DIR` 为键。
4. 配方头、`backport/`、`include/forge/` 和 `src/std/parallel_scheduler/` 不得把 gate 的保留名称当作标识符：MSVC `<sal.h>`
   定义为宏的名称，例如 `__nothrow`、`__in`、`__out`、`__allocator` 和 `__valid`，以及
   Apple Blocks 扩展的关键字 `__block`。此规则按完整标识符匹配。
5. 标准测试和示例的 CMake 探针通过 owner-aware helper 执行。
   `check_cxx_source_compiles` 和 `check_cxx_source_runs` 只允许在
   `test/TestOwner.cmake` 的指定函数中调用，字面的 `cmake_language(CALL ...)`
   也受此规则约束。未过滤的编译后端仅限共享 helper 的指定调用方。
   文件探针 `_forge_detect_cxx_source_compiles` 仅允许由
   `test/CMakeLists.txt` 中先准备探针输入的 `forge_detect_cxx_source_compiles`
   和 `forge_expect_cxx_source_compiles` 调用。
6. 扩展头不得依赖配方。每份配方只通过公开接口使用其他层，不引入其他配方、
   Forge 的 `detail/` 头或回移层的内部实现。配方的包含根单独提供给 `forge::recipes`。
   纯标准构建会移除 `include/forge/` 和 `recipes/`，编译其余所有可用的标准示例。

每次 source audit 都先在仓库之外的临时目录运行自测。自测植入违规源码，确认六条
规则均会拒绝对应样例，并验证放行项。单独运行可用
`python3 -I scripts/check-layering.py --self-test`。自测不注册额外的 CTest。

**词法 gate 的已知限制。** gate 不是 C++ 或 CMake 解析器，可能漏检未加引号的
CMake 参数中的转义 `\#`、`cmake_language(DEFER CALL ...)`、`#include` 指令内的
块注释、模板参数中的移位运算符，以及不区分大小写的文件系统上 `forge/` 的大小写变体。
大小写不匹配的 include 在区分大小写的 Linux lanes 上无法解析。标准层隔离以 staged
standard-only 构建为准，常规构建则验证各自的配置。

### Standard-only qualification（仅标准层验证）

维护者在普通容器 lanes 之外串行执行以下命令（先准备 `3rdparty/googletest`）。

```bash
scripts/verify-standard-only.sh llvm
```

该脚本以当前工作树为源，复制已跟踪和未忽略的新文件及已检出的 GoogleTest，
但对应副本中没有 `include/forge/`。脚本使用 LLVM/libc++ 的 C++26 lane，在
`FORGE_ENABLE_EXTENSIONS=OFF` 下构建并运行该模式注册的标准测试和示例。
也可用 `zig` 运行 C++23 lane。日志保存在 `build/review` 的单独运行目录。

标准层的头文件搜索路径过滤器使用 `get_filename_component(REALPATH)`。
先经符号链接再用 `..` 返回时，归一化结果
可能与实际访问的路径不同，因而漏滤扩展根目录。`file(REAL_PATH)` 是另一条命令，
从 CMake 3.28 起在 [CMP0152](https://cmake.org/cmake/help/v3.28/policy/CMP0152.html)
为 `NEW` 时先解析符号链接，再消解 `..`。gate 不尝试解析这些路径；上面的验证在
物理缺失扩展头的副本中运行，是这一边界的权威检验。

## Docs/example audit（文档与示例审计）

`scripts/audit-docs-and-examples.sh` 是轻量防回归脚本。它检查：

- 示例目录及各子目录中的翻译单元是否存在且在[示例索引](examples.md)中列出
- `example/CMakeLists.txt` 中注册的 example source 是否存在；
- 每个示例源文件（含辅助翻译单元）是否在 `example/CMakeLists.txt` 注册
- 文档、README 和配方说明中的本地 Markdown 链接是否有效，检查链接时跳过围栏代码块
- docs / README / example 中引用的 `<forge/...>` 头文件是否存在；
- committed docs/scripts/tests 是否泄漏私有主机名或本地路径；
- 非 WD 的 `std::execution::ensure_started` / `std::execution::start_detached`
  是否只出现在“已移除”说明中；
- 公开文档和 example 中带限定的 `sync_wait` 是否写作 `std::this_thread::sync_wait`
  （Forge 扩展入口 `forge::sync_wait` 与列出迁移后拼写的对照表除外）；
- 三语 README 的特性表、代码块和链接结构是否一致；
- `test/CMakeLists.txt` 声明的 `FORGE_TEST_ENABLE_*`、`forge.cmake` 声明的
  `FORGE_ENABLE_EXTENSIONS`，以及 `cmake/ForgeExtensions.cmake` 声明的四个
  `FORGE_ENABLE_FORGE_*` 是否与 `docs/testing.md` / `docs/install-options.md` 记载的集合完全一致；
- 治理守卫：`FORGE_FORCE_*_BACKPORT` 与 backport 定义的 `__cpp_lib_*` 宏有文档；
  标准 example 被对应的 backport 页面链接；`docs/roadmap/` 下各文档的状态与索引一致，已取代的文档链接到现行说明。
  example 带用途头注释，且 env / bulk 写法
  可移植。每个守卫谓词都有一对正反自测样例。

该脚本不编译代码，也不证明 API correctness；它只负责文档和 example registry 的
机械一致性。`verify-selfhosted-floor.sh` 默认运行它；特殊情况下可设置：

```bash
FORGE_VERIFY_FLOOR_SKIP_DOC_AUDIT=1 scripts/verify-selfhosted-floor.sh
```

## 容器验证

[Linux 并行验证与日常开发](linux-verification.md)介绍独立副本、阶段计时、增量验证和编译缓存。

完整验证入口：

```bash
scripts/verify-native.sh [gcc16|gcc16-slim|llvm|zig|local|gcc-exec|gcc-exec23|tsan|asan|all]
```

`FORGE_TEST_ENABLE_MDSPAN_ALIGNMENT` 的初始值跟随 `FORGE_TEST_ENABLE_SUBMDSPAN`。
可以独立打开前者，验证维度、对齐查询、访问器转换及行切片。Windows 主测试单独
打开它。配置阶段同时验证回移对无效对齐的诊断。

目标含义：

- `llvm`：LLVM/libc++ 容器，`-std=c++26`，覆盖 libc++ 回移路径全量测试及原生 `dims` 交接
- `zig`：Zig 容器，C++23 backport inject path；Debug/O0 下保留 UB checks，
  使用 `-fsanitize=undefined -fsanitize-trap=undefined`。Zig 0.14 的 reporting
  runtime 会连带引入精度不足的 `long double` 数学实现并覆盖系统 libm，
  trap 模式避免这条 reporting 依赖，不放宽数值测试；违规仍立即失败，
  但没有详细 UBSan 报告。这只是该验证 lane 的 workaround，其他依赖仍
  可能引入 compiler-rt；详细 sanitizer 诊断由独立的 `asan` / `tsan` lanes
  提供。`test_simd_math_primitives` 检查实际链接后的
  `long double` 精度与范围
- `gcc16`：GCC 16 容器，在 C++26 验证 `std::simd`、pre-P4206
  `std::constant_wrapper` 与 padded mdspan layouts 的 partial-native stand-aside，
  以及 `std::submdspan` 的 complete-native stand-aside；构建并运行 linalg 测试组，
  验证 linalg backport 与 native padded layouts、native submdspan 的组合；另在 C++23 运行
  SIMD-only suite，确认
  declaration-free `<simd>` 不会被误判为 partial native，而会正常注入 backport
- `gcc16-slim`：GCC 16 C++26，断言上述五项 probe 状态，只构建并运行 `NativeHandoff`
  单翻译单元检查；配置时启用 linalg 测试组（包含 configure probes），但不构建或运行其测试目标；
  省去完整 Hive suite、嵌套配置测试、示例与 C++23 SIMD suite。
  默认验证使用此精简入口；需要完整覆盖时显式运行 `gcc16`
- `gcc-exec`：GCC 16 容器，使用 C++26 覆盖 libstdc++ 上的 `std::execution` backport 与全部
  `forge::` runtime、resource、IO、erasure 测试子组，不跑 SIMD probes。
  io_uring 保留默认 `AUTO` 能力探测和 runtime exit 77 跳过规则
- `gcc-exec23` 使用同一镜像和测试组，在 `build/gcc-exec23` 中以 C++23 构建。
  主工程的 Debug 编译选项为 `-O2 -UNDEBUG`，便于在启用优化时核对断言。
  两条通道都要求原生执行策略可用。可用 `scripts/verify-native.sh gcc-exec23 gcc-exec`
  依次验证两种语言模式
- `tsan`：LLVM/libc++ 容器，`-fsanitize=thread`，覆盖 execution 与 `forge::` 扩展子集
- `asan`：LLVM/libc++ 容器，`-fsanitize=address,undefined`，覆盖 execution、
  `forge::` 扩展子集与 Hive runtime/compile/model，并额外运行 7 个 focused SIMD
  memory/operator/math/special-math/bit tests；脚本精确校验选中数量，零匹配不能通过
- `all`（无参数时的默认值）：`gcc16-slim + llvm + zig + local + gcc-exec + gcc-exec23 + tsan + asan`

`llvm`、`zig`、`local` 以及 `gcc16` 的 C++26 测试流程先串行运行其余测试，
再并行运行带 `forge_fixture_parallel` 标签的独立 native-handoff 嵌套项目测试。
并发数由 `FORGE_FIXTURE_JOBS` 控制，默认 4。单独运行这组测试和分阶段计时的方法见
[选择要调整的并发数](linux-verification.md#选择要调整的并发数)。

SIMD special-math fallback 的结果证据必须来自 fallback 真正生效的 lane。当前
LLVM/libc++ lane 不定义 `__cpp_lib_math_special_functions`，因此 public
`std::simd` 调用会进入 Forge fallback；libstdc++ 通常定义该宏并把调用委托给
原生标量 special math，不能拿该 lane 的“backport 对比 `std::cyl_bessel_*`”
作为 fallback 正确性证据。测试同时直接调用内部 fallback，并在 libc++ lane
通过 public API 覆盖同一组数值，以避免原生分派让 oracle 空转。

手动运行容器时，使用：

```bash
podman run --rm --userns=keep-id -v "$PWD:/src:Z" -w /src ...
```

这样可以避免 root-owned build artifacts 和 orphaned containers。

## AArch64 和 RISC-V 数值验证

在 Linux x86-64 主机上安装 Podman。运行 `smoke` 或 `full` 前还需初始化 `3rdparty/googletest` 子模块。
首次构建镜像需要联网，测试容器离线运行。同一份工作树内串行运行下列命令。
默认使用 4 个构建和测试作业，内存紧张时可设 `FORGE_BUILD_JOBS=1`。

```bash
scripts/verify-numerics.sh aarch64 smoke
scripts/verify-numerics.sh sve smoke
scripts/verify-numerics.sh riscv64 full
scripts/verify-numerics.sh rvv full
scripts/verify-numerics.sh sve lengths
scripts/verify-numerics.sh rvv lengths
scripts/verify-numerics.sh sve lengths gcc16
scripts/verify-numerics.sh rvv smoke gcc16
```

四个目标均可选择 `smoke`（默认）或 `full`。第三个参数选择独立的 C++23 交叉工具链镜像。
默认的 `clang` 使用 Clang 19 和目标架构的 libc++ 动态库。`gcc16` 使用 Debian sid 的
GCC 16 和 libstdc++，静态链接目标程序。两种镜像各自提供编译器、标准库和 QEMU，
版本可能不同。复验前记录镜像和工具版本，不能仅凭结果差异判断成因。

这两组测试用 QEMU 用户态分别运行 Armv8-A、Armv8-A 加 SVE、
RV64GC（关闭 V）以及 RV64GCV（VLEN 为 256 位）。这些检查覆盖目标 ABI
和指定 CPU 配置下的数值结果，不能说明真机吞吐或某个循环使用了哪些指令。

脚本先运行 `linalg_residual`，再移动只含标准层的安装树。独立消费工程从新位置
查找 CCForge，链接 `forge::std` 并要求 SIMD 与 linalg 两个回移都生效。
[投影协方差](../test/numerics/projected_covariance.cpp)用带步长的矩阵乘法直接写入
按字段组织的数据，随后用不同向量宽度筛选并归约，按整数参考值检查尾段和掩码写入。
[滑动窗口](../test/numerics/sliding_window.cpp)在有行间填充的二维数据上移动 3×3 滤波器。
每次移动窗口并修改一小块输入后，复用未受影响的重叠区域，重新计算边缘和受影响的单元。
测试逐格对照完整重算的结果，同时检查重算量和填充区。
残差、投影和滑动窗口均以 `-O3` 编译。矩阵乘法布局穷举程序仅在 `full` 中运行，
同样使用 `-O3`，并关闭快速数学和浮点收缩，逐位核对结果。`smoke` 和 `full` 中其余测试以 `-O0` 编译。

- `smoke` 运行投影和滑动窗口，以及 6 个覆盖运算、内存、数学函数和线性代数的测试程序。
- `full` 运行投影和滑动窗口，以及 SIMD 和 linalg 的运行时测试。两种工具链选取相同的程序，
  均排除目标 libc++ 配置无法运行的 `test_linalg_execution_policy`。程序内部的 GoogleTest 用例
  可随标准库变化，例如原生标量特殊函数可用时，部分回退测试不注册或跳过。
  编译期探针和原生交接仍由常规通道检查。
- `lengths` 仅用于 `sve` 和 `rvv`，无需 GoogleTest。每个目标只构建一次，在 128、256、512、1024 位
  四种模拟向量长度下分别运行投影、滑动窗口和两个版本的[向量长度检查程序](../test/numerics/vector_length.cpp)，
  共 16 项。检查程序读取运行时向量长度，核对 0 至 257 个元素的逐元素乘积、写入范围和点积。
  两个版本均使用 `-O3`，对照版本额外关闭循环和 SLP 自动向量化。

若 GCC 16 的 RVV 静态链接在大型测试上耗时过长，可单独比较关闭链接松弛的构建。

```bash
FORGE_NUMERICS_NO_RELAX=1 scripts/verify-numerics.sh rvv full gcc16
```

该选项仅限 `rvv` 与 `gcc16` 组合，为可执行文件的链接器添加 `--no-relax`。
它会改变生成的程序，复核默认构建时请移除该选项。

脚本打印本次的 `build/numerics-<目标>.<随机后缀>` 目录。`results.xml` 记录消费工程
实际运行的程序，`package/` 和 `consumer/` 下的 `compile_commands.json` 可核对编译参数。
`lengths` 还在 `consumer/CMakeFiles/vector_length.dir/` 和 `consumer/CMakeFiles/vector_length_control.dir/`
中保留汇编文件，Clang 生成 `vector_length.s`，GCC 生成 `vector_length.cpp.s`。
可对照 `product_default`、`product_eight` 与 `inner_product` 的汇编，
区分编译期元素数、生成的指令和运行时向量长度。关闭自动向量化仍允许显式向量运算。
汇编只能说明当前构建生成了哪些指令，实际执行的分支和耗时还需在目标设备上测量。

若要在 x86-64 上区分自动向量化与归约分组的影响，请另见
[点积与逐元素乘法的测量方法](../test/linalg/benchmark/MEASUREMENT_PROTOCOL.txt)。

## macOS SSH 验证

`bash scripts/verify-macos-ssh.sh` 通过 `FORGE_MACOS_HOST` 指定 SSH 主机，默认依次运行
C++23 和 C++26 的 configure/build/test，启用 tests 与 examples。每种语言模式先串行
运行常规测试，再并行运行带 `forge_fixture_parallel` 标签、各自使用独立构建目录和
安装目录的嵌套项目。发送端可设置 `FORGE_FIXTURE_JOBS` 指定并发数，默认 4，
设为 1 可串行复核。两组都会执行，任一组失败都会使该语言模式失败。

配置、构建和两组测试会分别报告耗时与退出码。使用原生单架构 AppleClang
和 Ninja 时，可并行执行 `execution`、`simd` 和 `submdspan` 的独立编译检查，
也可在主构建中预编译正向探针。

```bash
FORGE_PROBE_JOBS=5 FORGE_PREBUILD_PROBES=1 bash scripts/verify-macos-ssh.sh "$FORGE_MACOS_HOST"
```

两种语言模式的配置耗时较长且远端有空闲资源时，可再设置 `FORGE_MACOS_PARALLEL_CONFIGURE=1`。
脚本把同一份源码和 GoogleTest 分别解包到两个目录，并行配置 C++23 和 C++26。
`FORGE_PROBE_JOBS` 对每个目录单独生效。例如每档设为 5 时，两档合计最多使用 10 个探测工作进程。
请为第二份源码留出磁盘空间，并按两组编译器同时工作的内存需求选择并发数。

两次配置都结束后，脚本按 C++23、C++26 的顺序输出对应配置日志，构建并测试配置成功的模式。
任一模式失败都会使整轮失败。启用 `FORGE_VERIFY_PARALLEL_LINK=1` 时，脚本保持原来的串行顺序。

`FORGE_PROBE_JOBS` 默认为 1，使用 Make 时请保持该值。决定后续配置的探测
始终串行。`FORGE_PREBUILD_PROBES` 默认为 0，设为 1 仍保留逐项 CTest
检查、依赖关系和构建锁。两项可独立设置。

主机需要 arm64 macOS、
支持两种语言模式的 Xcode command line tools（AppleClang、Apple libc++）、CMake/CTest
与 Make；Ninja 可选，存在时优先使用。远端执行前，脚本将
`FORGE_MACOS_PATH_PREFIX`（默认 `/opt/homebrew/bin:/usr/local/bin`）添加到 `PATH` 开头，
可用该变量指定自定义工具目录（冒号分隔，空值表示不添加）；不读取 login profile。
运行前须在主机安装 CMake（包含 `cmake` 与 `ctest`），例如使用 Homebrew 执行
`brew install cmake`；也可将 `FORGE_MACOS_PATH_PREFIX` 指向 portable CMake 的 `bin`
目录。可选的 Ninja 可通过 `brew install ninja` 安装；未安装时使用 Make。
脚本打印解析后的 Xcode、CMake、CTest 与 Ninja/Make 工具路径。验证辅助脚本还需要 Python 3.6+ 或支持
`realpath -m` 的工具。SSH 应支持非交互认证；脚本不调用 sudo，也不修改主机设置。

```bash
FORGE_MACOS_HOST=<macos-host> bash scripts/verify-macos-ssh.sh
FORGE_MACOS_HOST=<macos-host> FORGE_MACOS_REF=HEAD bash scripts/verify-macos-ssh.sh
```

发送端需要 Bash、Git、tar、SSH，并已初始化 `3rdparty/googletest`。默认上传 tracked 与
untracked-not-ignored 文件，保留未提交修改；GoogleTest 单独打包，排除 `.git` 元数据。
设置 `FORGE_MACOS_REF` 时上传本地可解析 ref 的归档及其 gitlink 指定的 GoogleTest commit，
发送端的 GoogleTest checkout 必须包含该 commit。远端使用独立临时目录，成功或失败均清理；
`FORGE_MACOS_KEEP=1` 可保留源码与构建目录供诊断。各步骤打印 `[macos]` 标签，失败状态
通过 SSH 返回；每个语言模式打印退出状态摘要，任一模式失败仍继续另一模式，最后返回
首个非零状态。configure/build 失败时跳过该模式的后续步骤。清理失败也会使原本成功的验证失败。

该通道覆盖 arm64、AppleClang、Apple libc++，包括 SIMD NEON 与 Hive runtime。
[本地流后端](forge-io.md#macos-本地流)要求原生 arm64 macOS，部署目标至少为 12.0。
部署下限用于编译和链接判断。实机运行覆盖 macOS 27.2.1 arm64，未在 12.x 或 x86_64 上验证。

命中 kqueue 探测时，脚本在每种语言模式的常规测试中核对以下项目实际通过，漏项或跳过均算失败。

| CTest 名称 | 覆盖范围 |
| --- | --- |
| `forge_io_kqueue` | 非阻塞本地流读写、取消与退出 |
| `forge_io_kqueue_fault` | 登记、通知及轮询等操作的失败处理 |
| `forge_io_kqueue_config` | 同目录重配部署目标、架构、链接条件和三态选项 |
| `forge_stop_callback_strict_lifetime_io_kqueue` | 严格停止回调生命周期检查 |
| `example_forge_io_half_close_smoke` | 通过同一连接发送请求、写半关闭和接收响应 |

验证后端时，在发送端设置 `FORGE_VERIFY_MACOS_KQUEUE=1`，要求两种语言模式都选中并执行这些项目。
默认允许验证较低部署目标或不含此后端的版本。可移植字节流和协程测试不依赖 kqueue。

```bash
FORGE_VERIFY_MACOS_KQUEUE=1 bash scripts/verify-macos-ssh.sh "$FORGE_MACOS_HOST"
```

仅在 x86 上注册的 `native_abi_*` 测试不在此通道覆盖范围内。源码归档没有 Git 元数据时，
`windows_ssh_transport` 先运行不依赖 Git 的断言，再以 exit 77 向 CTest 报告
真实 Git 集成检查不可用；checkout 中缺少 Git 时仍通过独立断言。

可选接入自托管基线：

```bash
FORGE_VERIFY_FLOOR_MACOS=1 FORGE_MACOS_HOST=<macos-host> scripts/verify-selfhosted-floor.sh
```

`macos_ssh_transport` 是离线 CTest，在独立 Bash 进程中使用 SSH/Git 替身检查步骤调度、失败状态、interrupt 与清理行为，
不连接主机，也不替代真实 macOS 构建。

## Windows/MSVC smoke（Windows 冒烟验证）

Windows 验证是可选的本机或 self-hosted smoke gate。它不替代 Linux/podman 全量矩阵；
主配置覆盖 `std::execution`、`forge::unique_resource`、部分运行时工具、Windows IOCP
以及可用的范围、多维数组、线性代数和原生接管测试。两个独立的 C++23 SIMD 构建分别使用
默认 x64 指令集与 `/arch:AVX2`。
这条 lane 的定位是可移植的 self-hosted floor：脚本不依赖 GitHub hosted CI，也不写入
私有主机名或工具链路径。Jenkins、Buildkite、GitHub self-hosted runner 或人工 SSH
调用都应使用同一组入口，只从外部传入 host、source/ref、MSVC discovery 信息和可选
CTest regex。

主入口是 Windows 主机上直接运行的 PowerShell 脚本：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\verify-windows-msvc.ps1 `
  -Vcvars "C:\path\to\VC\Auxiliary\Build\vcvars64.bat"
```

默认最多同时配置 4 个独立构建目录。主测试与 IO 的 `AUTO`、`ON`、`OFF` 各用一个
目录。主测试完成后，两组 SIMD 配置可并行。每批配置按提交顺序输出结果，全部已启动
的进程退出后才报告失败。构建、CTest 和安装包消费仍按各自的依赖顺序执行。
PowerShell 参数 `-ConfigureJobs` 可取 1 到 4，设为 1 可串行复核。

从 Linux/macOS 通过 SSH 调用远端 Windows 主机时，SSH wrapper 只是 transport
layer；真正的验证逻辑仍在远端执行同一个 PowerShell 脚本：

```bash
FORGE_WINDOWS_HOST=<windows-host> \
FORGE_WINDOWS_VC_VARS='C:\path\to\VC\Auxiliary\Build\vcvars64.bat' \
scripts/verify-windows-msvc-ssh.sh
```

SSH wrapper 的参数只描述验证环境，不改变测试语义：

- `FORGE_WINDOWS_HOST`：远端 Windows SSH 主机；
- `FORGE_WINDOWS_VS_VERSION` / `FORGE_WINDOWS_VS_ROOT` / `FORGE_WINDOWS_VC_VARS`：
  MSVC discovery override；
- `FORGE_WINDOWS_REPO` / `FORGE_WINDOWS_REF`：远端 clone 模式的 source；
- `FORGE_WINDOWS_BUILD_NAME` / `FORGE_WINDOWS_GENERATOR` /
  `FORGE_WINDOWS_CONFIGURATION`：构建目录 basename、CMake generator 和配置；
- `FORGE_WINDOWS_CONFIGURE_JOBS` 对应 `-ConfigureJobs`，限制同时运行的 CMake 配置数。
- `FORGE_WINDOWS_USE_LOCAL_SOURCE=1`：把当前 worktree 打包到远端临时目录，适合验证
  尚未 push 的改动；
- `FORGE_WINDOWS_CTEST_REGEX`：focused smoke，例如 `forge_io_iocp`；
- `FORGE_WINDOWS_SKIP_GATE_CHECKS` / `FORGE_WINDOWS_SKIP_INSTALL_PACKAGE_CHECK`：
  临时缩小 smoke；默认不建议跳过。

可通过 wrapper 运行自托管或手工 smoke 矩阵。默认 VS lane 为 `18`，默认使用 local-source 模式：

```bash
FORGE_WINDOWS_HOST=<windows-host> \
FORGE_WINDOWS_VS_VERSIONS='18' \
scripts/verify-windows-msvc-matrix.sh
```

旧 MSVC lane 属于探索性验证。例如 `FORGE_WINDOWS_VS_VERSIONS='18 17'` 可测量 VS 2026 与 VS 2022 兼容性；不为旧 lane 改写现代 C++ 接口或降低代码生成要求。

默认 SSH wrapper 会在远端 clone `FORGE_WINDOWS_REPO`，并使用调用方仓库当前 `HEAD`
commit 作为不可变 ref；显式提供 symbolic `FORGE_WINDOWS_REF` 时，远端会在本次运行开始时
解析成 commit、detached checkout 并把 commit id 写入日志。验证本地尚未 push 的工作树时，
使用 local-source 模式；wrapper 只打包 tracked 和非 ignored 文件，不携带 `.git`、构建目录、
agent cache 或 GoogleTest submodule worktree；后者由 Windows verifier 按固定 gitlink commit
获取。wrapper 在传输前后校验、记录 archive SHA-256，运行结束后清理远端临时目录：

```bash
FORGE_WINDOWS_HOST=<windows-host> \
FORGE_WINDOWS_USE_LOCAL_SOURCE=1 \
FORGE_WINDOWS_CTEST_REGEX=forge_io_iocp \
FORGE_WINDOWS_SKIP_INSTALL_PACKAGE_CHECK=1 \
scripts/verify-windows-msvc-ssh.sh
```

`FORGE_WINDOWS_CTEST_REGEX` 用于 focused smoke，例如只跑 `forge_io_iocp`。省略时使用
[Get-ForgeSmokeTestPattern](../scripts/lib/WindowsVerification.ps1) 的默认选择。
显式传入正则只改变 CTest 运行范围，已启用的目标仍会构建。`FORGE_WINDOWS_KEEP=1`
可保留远端临时源码/clone 以便调试；不要把具体主机名、用户目录或工具链安装路径写进
仓库文档。

SSH transport 使用 PowerShell encoded command 传递参数；远端脚本只通过一次受控的
`vcvars64.bat` 调用导入 MSVC 环境，之后按 argv 启动 `git`、`cmake`、`ctest` 和编译器，
不会把路径或 CTest regex 再拼接成 `cmd /c` 字符串。没有 `.git` metadata 的 source
archive 若缺少 GoogleTest，会固定获取仓库 gitlink 对应的 commit，而不是跟随上游默认分支。

如果 Visual Studio 使用标准安装位置，也可以省略 `FORGE_WINDOWS_VC_VARS`，
让脚本按 `VsVersion` 或 `vswhere` 查找。脚本会打印 MSVC compiler version、
关键 Forge gate 状态和最终 CTest 数量。它还会做 gate 注册检查：
Windows 上 `FORGE_ENABLE_FORGE_IO=AUTO` / `ON` 应启用 IOCP backend 并注册
backend-specific `forge_io|example_forge_io` tests/examples，`FORGE_ENABLE_FORGE_IO=OFF`
应在同一 backend regex 下注册 0 个 tests/examples。`forge_coro_*`、memory stream 和
byte vocabulary 等 backend-free IO tests/examples 不属于这个 OS backend gate。
因此 `forge_io` / `example_forge_io` 测试名前缀保留给 backend gate 控制的注册；
backend-free 的 IO/coroutine 设施测试必须取其它前缀（如 `forge_coro_*`），否则
该审计会在 OFF gate 下误报。
gate 检查还会实际 build/run 少量稳定 examples，例如 IOCP example。这保证 Windows
smoke 覆盖 cookbook 的关键路径，而不把所有 examples 都塞进默认主测试。脚本避免使用单个硬编码全局 CTest 数量作为验收标准，
因为测试总数会随覆盖增长而变化；但 targeted regex lane 会先断言至少选中 1 个测试，
gate-off 检查则显式断言注册数为 0。可设置 `FORGE_WINDOWS_SKIP_GATE_CHECKS=1` 临时跳过
这些 gate 检查。默认 smoke 也会执行 install package consumer check；可设置
`FORGE_WINDOWS_SKIP_INSTALL_PACKAGE_CHECK=1` 临时跳过。

默认另建 `<build-name>-simd-default` 和 `<build-name>-simd-avx2`，只启用
`FORGE_TEST_ENABLE_SIMD=ON`（其余测试组关闭），使用 C++23，第二个 build 经
`CMAKE_CXX_FLAGS="/EHsc /arch:AVX2"` 选择 ISA 并保留异常展开。两者均执行 configure probes、编译 runtime
targets，并用独立 `ctest -R simd --output-on-failure` 运行 runtime 和 compile tests，
不受主 smoke 的 `FORGE_WINDOWS_CTEST_REGEX` 影响；每个 build 先检查注册数非零。
AVX2 运行要求支持该 ISA 的 x64 主机。可用 PowerShell `-SkipSimdChecks` 或 wrapper
`FORGE_WINDOWS_SKIP_SIMD_CHECKS=1` 跳过（matrix 同样转发该环境变量）。
SIMD 验证覆盖 x64 上的默认 ISA 与 `/arch:AVX2`。不覆盖 `/arch:AVX`、
`/arch:AVX512`、ARM64、x86 32-bit 或 clang-cl。
现有 CMake guards 对无 `__int128` 的编译器跳过对应 rejection
probe，GNU/Clang 专用 mixed-ISA fixture 因 `cpuid.h` / `-m` flags 不在 MSVC 注册；
其余 SIMD tests 没有 MSVC 专属排除。

主配置启用可用的 Forge IO 后端。默认筛选包含 `submdspan` 的直接运行和编译检查、
`linalg_` 组、`NativeHandoff` 及符合工具链条件的 `native_handoff_task_runtime`。
子视图与线性代数按宿主的 `<mdspan>` 和特性宏注册。嵌套配置项目可用显式正则单独运行。

```cmake
FORGE_ENABLE_FORGE_IO=AUTO
FORGE_TEST_ENABLE_SIMD=OFF
FORGE_TEST_ENABLE_CONSTANT_WRAPPER=ON
FORGE_TEST_ENABLE_SUBMDSPAN=ON
FORGE_TEST_ENABLE_LINALG=ON
FORGE_TEST_ENABLE_NATIVE_HANDOFF=ON
```

Windows 验证基线为 VS 2026 Build Tools / MSVC 19.51、x64、Debug 和 Ninja。VS 2022 /
MSVC 19.44 可以 configure，但在 P2300/domain/write_env 的 constrained CPO
模板路径上仍有编译器兼容缺口；它目前不是强制 gate。

## Optional stdexec feasibility probe（可选 stdexec 探针）

`scripts/probe-stdexec-feasibility.sh` 可在本地单独运行，默认验证不调用它。
它要求调用者提供 `STDEXEC_ROOT=/path/to/stdexec`，验证本地 stdexec checkout
能编译最小 smoke program，同时运行一组命名的 Forge execution/utility checks
（`sync_wait`、`wait_result` typed error、`erased_sender` typed error、
`any_scheduler` 和 receiver env stop-token 传播）。它不 fetch、不 vendor，也不
声明 stdexec 已经是 Forge 的 native `std::execution` handoff lane。
未设置 `STDEXEC_ROOT` 时脚本返回 77 并打印 `result=skipped`，方便把它接入本地
可选验证而不把 skip 误判为失败。

## 检查草案条文变化

[条款索引工具](../scripts/clause-ledger.py)按条款标签、段落和规范元素对工作草案的
LaTeX 源码计算 SHA-256。比较两个版本时，给它同一组条款标签，先生成基线再检查新版。

```bash
python3 -B scripts/clause-ledger.py --self-test
mkdir -p build
python3 -B scripts/clause-ledger.py "$old/source/exec.tex" task.class task.state > build/task.tsv
python3 -B scripts/clause-ledger.py "$new/source/exec.tex" task.class task.state --check build/task.tsv
```

`old` 和 `new` 分别指向两个 cplusplus/draft 工作树。有增删或哈希变化时，检查返回非零。
换行或排版变化也可能改变哈希，仍需对照条文判断实现是否受影响。
[任务与并行调度器的参考表](roadmap/pilot-p0-clause-ledger.tsv)使用叠加过决议文本的草案，
不能直接用未经处理的草案版本复现。要在内存中依次应用补丁，可重复指定 `--overlay`。

## Execution 多实现对照

`scripts/probe-execution-comparison.sh` 是可选的 C++23 对照。它不下载依赖，
不参与原生接管判定或默认测试。准备
[NVIDIA stdexec 225947df](https://github.com/NVIDIA/stdexec/tree/225947df8188fe48ebf04f5fd5084cf4bf76f7df)
和 [Beman execution 92752700](https://github.com/bemanproject/execution/tree/9275270055b34aa9e319632128d89e8ea401858b)
这两个提交的原始 `include/` 目录。CMake 核对文件名和内容的 SHA-256 摘要，
换行转换或额外文件也会改变结果。运行需要 Bash、CMake、Ninja、`awk` 和 `diff`。

```bash
STDEXEC_ROOT=../stdexec BEMAN_EXECUTION_ROOT=../execution \
  bash scripts/probe-execution-comparison.sh
```

同一份[用例](../test/execution/comparison/behavior.cpp)分别编译为三个独立程序。
Forge 消费者只链接 `forge::std` 和线程库，两个参考程序各自只添加本实现的头文件目录。
三个程序先与[共同预期](../test/execution/comparison/expected.txt)比较移动值传递、
`when_all` 的结果顺序、类型化错误、回调异常和停止，再逐行核对
[观察表](../test/execution/comparison/observations.txt)中本实现的一列。

- [接受性检查](../test/execution/comparison/observations.hpp)用 `std::invocable`
  或 `requires` 对照仅可移动 sender 的右值和左值、调度器和普通 sender、promise
  的左值和右值，以及五类自定义 sender 的完成查询。
  [`as_awaitable` /7](https://eel.is/c++draft/exec.as.awaitable#7) 要求 promise
  是左值。固定版 stdexec 对右值的可调用性检测也成立，Forge 和 Beman 拒绝。
  此项只检测表达式，不实际使用临时 promise。
- 类型检查比较 `just` 和 `just_error` 的完整完成签名、两种 wait 的确切结果类型，
  以及在 `with_awaitable_senders` 协程中对单值和多参数值执行 `co_await` 的结果类型。
  `tuple(42)` 和 `variant(42)` 同时验证返回类型、启动次数为一和交付的值。
- 等待对照使用只提供单参数成员查询的样本。公开查询传一个 `env<>{}`，
  实际等待调用由各实现提供自身的等待环境。`guarded-` 行只记录公开查询层的差异，
  `deferred` 表示加上值完成域查询条件后直接返回原 sender，未启动。
- `tagless-custom`、`both-custom` 和 `value-custom` 分别提供无标签域 D、D 与值完成域 E、
  仅值完成域 E。`wait-calls` 和 `variant-calls` 按调用顺序记录域的 `apply_sender` 定制。
  每项写成 `域:标签:sender`，`W` 和 `V` 分别表示普通和变体等待，`orig` 是原 sender，
  `iv` 是 `into_variant(sndr)`，`none` 表示未调用定制。`iv-domain` 和 `iv-tagless`
  分别查询适配后的值完成域和无标签域。stdexec 的 `into_variant` 会把子 sender 仅有的
  无标签域 D 当作值完成域，所以 `tagless-custom.variant-calls` 记录了内层的 `D:W:iv`。
  GCC 16.2/libstdc++ 与 Clang 19.1/libc++ 的实测结果见
  [两个 wait 的完成域](roadmap/execution-conformance-ledger.md#两个-wait-的完成域)。

脚本输出日志目录，`<实现>.txt` 是实测记录，`<实现>.expected` 是预期记录，
`<实现>.diff` 给出偏差。匹配表示符合登记的观察结果，已知实现差异保留在表中。

| 退出码 | 含义 |
| --- | --- |
| 0 | 三个程序均匹配预期 |
| 1 | 程序均已运行完毕，至少一份记录与预期不同 |
| 2 | 参考头或版本不符，或配置、编译、运行未成功，无法比较 |
| 77 | 任一参考根目录变量未设置，或工具链已接管 `<execution>` 中的 sender 接口 |

### 可选的组合观察

[组合程序](../test/execution/comparison/composition.cpp)的目标从默认构建排除。
使用上面脚本输出的 `logs` 目录作为构建目录，在相同环境下逐项执行。
在带有 `timeout` 的 Linux 环境中，用 Bash 将该目录赋给 `dir`，再运行以下命令。
每个可构建的组合运行三次，每次限时 25 秒。构建日志、标准输出和标准错误分别记录。

```bash
for impl in forge stdexec beman; do
  for case_name in when_all bulk bulk_default bulk_direct bulk_default_direct; do
    target="observe_${case_name}_${impl}"
    if cmake --build "$dir" --target "$target" >"$dir/$target.build" 2>&1; then
      echo "$target"
      for run in 1 2 3; do
        timeout 25 "$dir/$target" || echo "$target status=$?"
      done >"$dir/$target.txt" 2>"$dir/$target.stderr"
      cat "$dir/$target.txt"
    else
      echo "$target unavailable"
    fi
  done
done
```

`when_all` 记录默认等待和自定义域的选择。`bulk` 显式指定 task 的起始调度器类型，
`bulk_default` 使用默认 task。这两项使用管道写法，分别加上 `_direct` 后改成直接调用，
可以在 policy 无法复制进闭包时独立观察另一种写法。四个 bulk 目标都需要并行调度器和
execution policy。Forge 使用 `forge::std_parallel_scheduler`，后端不可用时省略这四个目标。
使用需要实验库的 libc++ 时，先把 `-fexperimental-library` 追加到原有 `CXXFLAGS` 再运行对照脚本。
对比管道和直接调用时，需核对各自的 `ex::par`。GCC 16.2 下三家都使用 libstdc++ 的
同一对象。Clang 19.1 下，libc++ 19 启用实验库后仍未定义 `__cpp_lib_execution`，
只有 Forge 使用 libc++ 的不可复制策略。固定版本的 stdexec 和 Beman 各用自己的
可复制策略，管道能编译不代表它们接受不可复制策略。
组合观察只记录可用性和运行结果，未参与脚本退出码或预期表的判定。

## Native handoff 与 partial-native guards

改 wrapper、probe 或 feature-test macro 时，优先使用 lane-specific evidence，不要只看
单个全局 CTest 数量：

- `scripts/verify-native.sh gcc16` 同时检查 GCC 在 C++26 已暴露标准库特性时的
  complete/partial-native stand-aside path，以及同一工具链在 C++23
  declaration-free `<simd>` 上的 backport inject path。
- `scripts/verify-native.sh llvm` 和 `scripts/verify-native.sh zig` 检查仍缺这些特性
  的工具链上的 backport inject path。
- `gcc-exec23` 与 `gcc-exec` 分别检查 libstdc++ 上的 C++23 和 C++26 执行库回移。
- `<execution>` 的完整原生探针还要在常量求值中取得固定签名与依赖环境的签名，
  核对 `sender_in`、`dependent_sender` 和 `completion_signatures_of_t`。
  单独声明 `get_completion_signatures`、`dependent_sender` 或 `dependent_sender_error`
  已足以触发部分原生让位。详见[原生接管](native-handoff.md)。
- `scripts/probe-stdexec-feasibility.sh` 只是 optional reference probe，因为 stdexec 使用
  自己的 `stdexec::` headers 和 namespace。

Force-backport flags 只用于诊断。在 partial-native toolchain 上，它们可能制造
`namespace std` redefinition / ODR hazard，因此 forced configuration 不能作为
production handoff safety 的证据。

## Runtime wakeup audit helper（唤醒审计）

`scripts/audit-runtime-wakeups.sh` 列出 `include/forge` 与 execution backport 中的 condition-variable、notify、stop callback 和取消位置，用于修改取消或 shutdown 后的人工检查，不能替代正确性验证。关键规则是：

> 如果 waiter 在 mutex 下观察 predicate，那么修改该 predicate 也应在同一把 mutex 下
> publish，然后再 `notify_one` / `notify_all`。

Atomic predicate 加 unlocked notify 仍可能 lost wakeup。

当前 high-risk wakeup coverage map：

| 区域 | 代表性 wakeup / cancellation site | 覆盖 |
| --- | --- | --- |
| execution scope join | `simple_counting_scope` / `counting_scope` join registration 和最后一次 association release | `execution_counting_scope` deterministic tests 与 `execution_counting_scope_stress` 覆盖 empty-inline、delayed start-scheduler handoff、`join start` vs last release、多 joiner、completion self-destroy，以及 join completion 内再次启动 join |
| `forge::timer_context` | deadline wakeup、per-item stop callback、`wait()` pending drain | `forge_timer_context` 覆盖 long-deadline cancellation、stop-vs-deadline、self-destroying receiver 和 repeated prompt wake；`forge_runtime_stress` 竞争 short deadline completion 与 receiver stop |
| `forge::bounded_channel` | pending send/recv stop callback 与 close/stop drain | `forge_channel` 覆盖 rendezvous、backpressure、close-drain、cancellation 和 self-destroying receiver；`forge_runtime_stress` 竞争 pending recv/send stop callback 与 direct send/recv handoff |
| `forge::async_scope` | active-count drain 与 request-stop propagation | `forge_async_scope` 覆盖 spawn lifetime、blocking destructor/wait、stop propagation 和 first-error handling；`forge_runtime_stress` 竞争 `wait()` 与 last scheduled completion |
| `forge::strand` / pool | serialized queue drain、shutdown 和 worker handoff | `forge_strand`、`forge_thread_pool` 和 scheduler roundtrip tests 覆盖 FIFO、reentrant scheduling、bounded queues、shutdown 和 worker self-wait；`forge_runtime_stress` 覆盖 concurrent strand scheduling 与 pool schedule-vs-shutdown completion |
| `forge::io` | backend stop callback、pending record completion 和 context drain | `forge_io_*` 覆盖 exactly-once completion、typed error、stop/drain，以及支持处的 self-destroying receiver |

这张表是 representative map，不是“每一条 audit line 都有独立 stress”的证明。修改
wakeup site 后，应指向一个覆盖同类 predicate/notify discipline 的现有测试，或补一个
focused stress case，再把该 audit 视为 closed。

## 测试分组开关

测试子目录可用 CMake 开关独立启停，默认全开：

- `FORGE_TEST_ENABLE_EXECUTION`
- `FORGE_TEST_ENABLE_SIMD`
- `FORGE_TEST_ENABLE_INDIRECT`
- `FORGE_TEST_ENABLE_POLYMORPHIC`
- `FORGE_TEST_ENABLE_SATURATION_ARITHMETIC`
- `FORGE_TEST_ENABLE_OPTIONAL_REF`
- `FORGE_TEST_ENABLE_INPLACE_VECTOR`
- `FORGE_TEST_ENABLE_RANGES_AS_INPUT`
- `FORGE_TEST_ENABLE_RANGES_INDICES`
- `FORGE_TEST_ENABLE_RANGES_CACHE_LATEST`
- `FORGE_TEST_ENABLE_RANGES_CONCAT`
- `FORGE_TEST_ENABLE_HIVE`
- `FORGE_TEST_ENABLE_FUNCTION_REF`
- `FORGE_TEST_ENABLE_CONSTANT_WRAPPER`
- `FORGE_TEST_ENABLE_UNIQUE_RESOURCE`
- `FORGE_TEST_ENABLE_SUBMDSPAN`
- `FORGE_TEST_ENABLE_LINALG`
- `FORGE_TEST_ENABLE_FORGE`
- `FORGE_TEST_ENABLE_FORGE_RUNTIME`
- `FORGE_TEST_ENABLE_FORGE_RESOURCE`
- `FORGE_TEST_ENABLE_FORGE_IO`
- `FORGE_TEST_ENABLE_FORGE_ERASURE`
- `FORGE_TEST_ENABLE_NATIVE_HANDOFF`

`FORGE_TEST_ENABLE_UNIQUE_RESOURCE` 独立控制 `forge::unique_resource` 的 runtime
测试、编译探测及配置阶段的旧接口移除检查。配置探测验证 Forge 入口，并分别检查
旧的实验性命名空间和标准命名空间中均无法查找到类模板与工厂函数。

`FORGE_TEST_ENABLE_CONSTANT_WRAPPER` 覆盖 P2781/P3978/P4206 的专用 compile-time
与 runtime matrix。检测到 pre-P4206 partial-native 声明时该组会跳过，因为 Forge
必须让位且不能在同一 `namespace std` 中补声明；`gcc16` lane 另外断言这个
stand-aside 决策。纯 execution、TSan 和 ASan 子集会显式关闭该组，完整 `llvm`、
`zig` 与本地完整 lanes 则保留覆盖。Windows 主 smoke 保留该组的 CMake 默认 ON，
但默认筛选不选择
constant_wrapper 专用 tests，因此不计作该组的 runtime / CTest compile-probe 覆盖；
需要时显式用 `FORGE_WINDOWS_CTEST_REGEX=constant_wrapper` 运行。独立 SIMD builds
关闭该组。

Execution、SIMD 与 linalg 的 conformance suites 会在对应 Forge backport 实际注入时
运行；完整或 partial native 实现触发 stand-aside 时，这些依赖 Forge 私有测试辅助符号
的 suites 会跳过，native handoff fixtures 负责验证探测和让位边界。
x86-64 上的 GCC/Clang 在 SIMD backport 实际注入且配置主机能执行 AVX2 与 POPCNT 时，
另以 `-mavx2 -mpopcnt` 构建 `test_simd_mask_int_avx2`，覆盖只在启用这两项 ISA 扩展时
才使用的 mask 归约路径；交叉编译或主机不支持时不注册。

`indirect_runtime` 与 `polymorphic_runtime` 分别检查值语义、分配器传播、PMR、异常清理及具体类型的保留。原生 `indirect` 若通过接口探测但未通过移动后置条件检查，保留通用测试，由单独的配置探针报告差异。

`saturation_arithmetic_runtime` 在完整原生与回移模式下检查五个饱和运算函数的参与类型、常量求值与边界。若 `CHAR_BIT == 8`，还会遍历有符号与无符号 8 位整数的所有合法操作数组合。

`function_ref_runtime` 验证非拥有调用、限定符、成员绑定和推导。完整实现还检查兼容特化之间的复制和赋值。回移模式增加空目标和常量调用的编译拒绝测试。独立的原生交接测试覆盖仅有声明、仅有宏和旧式常量包装。详见[非拥有函数引用](backports/function-ref.md)。

`optional_ref_runtime` 和 `inplace_vector_runtime` 在完整原生与回移模式下运行。原生实现不完整或依赖不可用时跳过对应组。它们分别检查引用绑定、单子操作与借用范围，以及容量、插入位置、异常回滚和元素生命期。

`ranges_as_input_runtime` 检查单遍输入、迭代器转发、借用、大小和容量估计。仅有早期原生支持时，若核心表面探测通过，保留单遍迭代测试。

`ranges_indices_runtime` 检查边界类型、单次求值和索引范围与转换适配器的组合。

`ranges_cache_latest_runtime` 检查重复取值、引用和代理、不可移动结果、迭代与异常清理。若早期原生实现已通过核心探测，仅跳过容量估计相关测试。

`ranges_concat_runtime` 检查空段、混合引用、双向和随机访问、单遍流与无界末段。完整接口还检查大小提示和哨兵距离。

`FORGE_TEST_ENABLE_HIVE` 控制 Hive 测试组。backport、完整或 partial native 下均注册
`hive_portable_runtime`、可移植编译检查和 `hive_test_gate_matrix`；可移植测试仅依赖
工作草案的公开 API 与语义保证。`hive_runtime`、`hive_multi_tu`、实现专属编译检查及
model/mutation 等实现测试仅在启用 backport 时注册。Native handoff 的 synthetic
fixtures 检查上述注册集合，只构建共享头文件路径的 `hive_consumer`，不编译或运行
可移植测试；其中不完整或故意损坏的模拟头文件只用于验证探测与让位边界，
不证明真实标准库实现的质量。`FORGE_FORCE_HIVE_BACKPORT` 仅供
诊断，在已有 native 声明时可能导致重定义或 ODR 问题。

Hive 基准运行方法见[测量说明](../test/hive/benchmark/MEASUREMENT_PROTOCOL.txt)。

`FORGE_ENABLE_EXTENSIONS` 在有扩展头文件目录时默认 ON。设为 `OFF` 时不创建
`forge::forge`，不运行平台 IO probe，也不注册 `forge_` 示例、`test/forge` 或
`test/unique_resource`。包含完整产品集成 fixture 的 native-handoff 组也不注册，
其余标准测试组仍可运行，测试注册和 configure probe 默认采用 `forge::std`。

`FORGE_TEST_ENABLE_FORGE` 是 `include/forge/` extension tests 的 parent switch。
更窄的 `FORGE_TEST_ENABLE_FORGE_*` 开关默认仍启用当前测试，同时允许 future
resource、IO 和 erasure subsets 被独立配置。Resource-policy tests 还要求
`FORGE_ENABLE_FORGE_RESOURCE_POLICY=ON`。

也可以独立设置 Forge extension feature gates：

- `FORGE_ENABLE_FORGE_RUNTIME`
- `FORGE_ENABLE_FORGE_RESOURCE_POLICY`
- `FORGE_ENABLE_FORGE_IO`
- `FORGE_ENABLE_FORGE_IO_URING`

`FORGE_ENABLE_FORGE_IO=AUTO` 在平台支持时启用 Linux epoll、macOS kqueue 或 Windows IOCP。
其余情况跳过系统后端的测试和示例。`ON` 在没有可用后端时使配置失败。
`OFF` 跳过系统后端、`forge::io::context` 和对应的测试与示例。可移植的字节流和协程测试仍由
`FORGE_TEST_ENABLE_FORGE_IO` 控制。Erasure facilities 是 header-only 且总是可用；用
`FORGE_TEST_ENABLE_FORGE_ERASURE` 控制是否运行对应测试。

`FORGE_ENABLE_FORGE_IO_URING` 单独选择 Linux 完成队列后端，受 `FORGE_ENABLE_FORGE_IO` 控制。
父开关为 `OFF` 时，io_uring 后端与其测试和示例一并关闭。`FORGE_ENABLE_FORGE_IO_URING=ON`
与父 gate `OFF` 的组合是 configure 错误。`AUTO` 在 Linux UAPI header、
setup/enter/register syscall numbers、`NOP`/`READ`/`WRITE`/`ASYNC_CANCEL` 和
`NODROP` compile probe 通过时启用；`ON` 缺任一 build requirement 会 configure 失败；
`OFF` 不执行该 probe，也不注册 io_uring tests/examples。Runtime kernel 或 sandbox
capability 由专用 probe/test 处理，不在 configure 时执行 target binary。

io_uring runtime tests 在受限沙箱（如容器默认 seccomp 阻断 `io_uring_setup`）下检测
构造期 `ENOSYS`/`EPERM`/`EACCES` 并以 exit 77 skip；宿主或放行 io_uring 的容器 lane
才执行完整 runtime 断言。容器内的放行验证通道使用
`scripts/probe-io-uring-container.sh`（自定义 allow-io_uring seccomp profile）：默认
只跑 raw syscall probe；设置 `FORGE_IO_URING_TEST_BUILD_DIRS=<build-dir...>`（配合
`FORGE_IO_URING_PROBE_IMAGE` 选择匹配二进制的镜像）时在同一容器内继续运行这些
build 目录下的 io_uring context/read-write tests，且此处 skip 视为失败——probe 刚证明
环境可用。raw probe 本身若以 77 报告 kernel/policy 不可用，则整段 runtime 扩展作为
有界 skip 返回成功；设置 `FORGE_IO_URING_REQUIRE_RUNTIME=1` 时，同一个 77 会成为失败，
用于 release gate 明确区分 runtime unavailable。所有 probe/test 都有 120 秒默认上限，可用
`FORGE_IO_URING_TEST_TIMEOUT_SECONDS` 调整。`scripts/verify-native.sh` 的 `tsan` 与
`asan` lane 在构建出 io_uring tests 时自动走这条通道，并转发各自 sanitizer options
与 ptrace capability，因此 io_uring runtime 使用和主 lane 相同的诊断/停止策略。
严格模式仍是 Linux-only；它与任何 Windows/MSVC 验证无关。

`forge_io_uring_fault` 是链接器支持 `--wrap=syscall` 时额外注册的注入式测试：拦截
submit-only 的 `io_uring_enter`（不带 GETEVENTS flag 且 `to_submit > 0`）注入
`ENOMEM`/`EBUSY`，钉住数据 SQE flush 硬失败时基于 shared head 的 ownership 判定、
未消费尾项的安全拒绝（`no_buffer_space`）、已消费项保持注册直到 CQE、poller 不绕过
submission mutex、生命周期唤醒链自愈，以及唤醒 NOP 无法发布进饱和 SQ 后的重驱动。
链接器不支持 `--wrap` 时该目标不注册（configure 输出提示），容器
放行通道对缺失的该二进制打印说明而不失败。

## 已移除的 API 与标准形式检查

配置阶段以实际调用检查 wait 消费者的 Mandates。一个 value completion signature
的正控制必须编译，零个、多个及不是 sender 的调用必须编译失败。domain 正控制返回规定的
optional tuple，错误返回类型必须编译失败。具有相同 decayed tuple
的两个签名也属于多个签名。正控制还检查 `forge::sync_wait` 与标准对象地址相同。
`sync_wait_with_variant` 的正控制覆盖默认调用和对原 sender 的 domain dispatch，
并断言单签名得到 `optional<variant<tuple<int>>>`，两个 value 签名得到
`optional<variant<tuple<int>, tuple<double>>>`，两种结果均排除草案字面规定的嵌套类型。
domain 返回错误的 variant 类型或草案的嵌套类型时必须编译失败，stopped-only 和
error-only sender 的默认调用也必须编译失败。
`execution_when_all` 检查多 value child 使 `when_all` 的 `sender_in` 为 false，
并以 `when_all_with_variant` 为正控制；多形态 runtime 测试保留实际 variant 内容与
静态 operation-state 分配检查。零 value 的 stopped、error 测试直接连接并启动
operation，由 receiver 记录相应 completion channel。

`execution_removed_forms_compile` 用 requires-expression 或概念检查已移除的重载与 pipe
形式，同一源文件包含标准正控制。`execution_removed_forms` 运行两阶段 domain
transform 的选择回归。`execution_standard_forms_compile` 构建标准调用示例，
`execution_standard_forms` 运行这些调用。
配置阶段通过 [标准移除探针](../test/execution/compile/test_execution_reject_removed_names.cpp)
和 [Forge 移除探针](../test/forge/compile/test_forge_reject_removed_observers.cpp)
分别检查第 1–33 项和第 34–35 项。旧签名查询类型和值参数形式
另由[签名与连接探针](#完成签名与连接)检查。未显式限定的名称按
`std::execution` 中的旧拼写检查，scope 成员按所属类型检查。

| 编号 | 检查移除的名称或调用形式 |
| --- | --- |
| 1–7 | `empty_env`、`make_prop`、`transfer_just`、`env_domain_t`、`receiver_domain_t`、`sender_domain_t`、`read_env_t` |
| 8–12 | `value_types_of`、`error_types_of`、`sends_stopped_v`、`receiver_of` 的旧调用形式、`sync_wait_with_variant` |
| 13–19 | `forwarding_query`、`forwarding_query_t`、`get_stop_token`、`get_stop_token_t`、`get_allocator`、`get_allocator_t`、`stop_token_of_t` 的旧命名空间拼写 |
| 20–29 | `receiver_t`、`sender_t`、`operation_state_t`、`scheduler_t`、`make_env`、`queryable`、`sender_to`、`std::stoppable_token_for`、`split`、`sync_wait` |
| 30–33 | `simple_counting_scope` 与 `counting_scope` 各自的 `count()` 和 `is_closed()` |
| 34–35 | `forge::scope_count` 与 `forge::scope_is_closed`，分别检查 |

每项正向对照都必须编译并链接为可执行文件。前 29 项使用有效的标准形式作对照，第 30–33 项检查对应 scope 的标准 `close()` 和 `join()`。
第 34 和 35 项的对照包含仍可用的 `<forge/execution_extensions.hpp>` 并验证
`forge::transfer_just`，以确认头文件和保留的接口仍可用。该函数不是快照观察接口的迁移目标。
配置期反例使用静态库目标，以编译错误判定拒绝。MSVC、GCC 和 Clang 系工具链在这些反例中
禁用警告，同组选项下只有警告的控制代码必须能够编译。
配置 MSVC 测试探针时，请勿在 `CL` 或 `_CL_` 环境变量中设置 `/WX`，因为 MSVC 会将
`CL` 的选项加在命令行选项之前，将 `_CL_` 的选项加在命令行选项之后。
`forge_serial_bulk` 覆盖 Forge 三种串行算法的 direct 与 pipe 调用、索引顺序、
chunk 边界、stopped 与 error 传递。该测试针对 execution backport，并在配置时检查
原生 execution policy 对象。默认 libc++ 模式没有这些对象，因此不注册该模式的
`forge_serial_bulk`；`llvm`、`tsan` 和 `asan` lanes 改为要求带
`-fexperimental-library` 的 `forge_serial_bulk_experimental`，Zig 显式跳过（见下文
“原生 execution policy 模式”）。该测试源文件不含条件编译，没有 `forge::bulk` 时无法编译，
因此不会出现零用例通过。Forge bulk 可用时，configure 编译并链接显式 `const` shape 的
direct 与 pipe 调用；不可用时分别验证三个名字均未声明，并用同组选项验证头文件仍可包含。

## Example smoke tests（示例冒烟）

当 `FORGE_BUILD_EXAMPLES=ON` 且 `FORGE_BUILD_TESTS=ON` 时，实际构建出来的 examples
也会注册为 CTest smoke tests，名称为 `example_<target>_smoke`。这样 cookbook 中的路径
不是只 compile-check，而是可执行的 smoke。受 feature gate 控制的 examples，例如
platform IO 或 mdspan-based linalg examples，只在对应 target 存在时注册 smoke。

Example smoke tests 按决定 target 是否构建的 feature gates 分组。它们不逐一镜像所有
`FORGE_TEST_ENABLE_FORGE_*` 细分测试开关。这样 examples 聚焦 public build surface，
test tree 则继续保留 runtime、resource、IO 和 erasure coverage 的细粒度启停。

Focused example 检查：

```bash
ctest --test-dir build/local -R '^example_' --output-on-failure
```

## Backend proof gates（后端验证 gate）

可选 backend proof 需要同时验证 registration shape 和 runtime tests。对一个
backend feature gate：

- `AUTO` 只在 probe 成功时注册 backend tests/examples；
- `ON` 要求 backend 可用，缺失时 configure 失败；
- `OFF` 应注册 0 个 backend tests/examples。

使用 regex-specific checks，不要依赖 global test count。例如：

```bash
cmake -S . -B build/gate-io-off -G Ninja \
  -DFORGE_BUILD_TESTS=ON \
  -DFORGE_BUILD_EXAMPLES=ON \
  -DFORGE_ENABLE_FORGE_IO=OFF
ctest --test-dir build/gate-io-off -N -R 'forge_io|example_forge_io'

cmake -S . -B build/gate-io-uring-off -G Ninja \
  -DFORGE_BUILD_TESTS=ON \
  -DFORGE_ENABLE_FORGE_IO_URING=OFF
ctest --test-dir build/gate-io-uring-off -N -R 'io_uring'
```

未来 platform/vendor backend proofs 也必须记录 focused tests、sanitizer expectation、
install-package behavior，以及任何 manual/self-hosted platform smoke。不要把私有
hostname 或本地安装路径写进已提交的 docs/scripts。

focused execution 示例：

```bash
cmake --build build/llvm --target test_execution_wave1
ctest --test-dir build/llvm -R 'execution_wave1' --output-on-failure
```

## 并行调度后端验收

`execution_parallel_default` 和 `execution_parallel_replacement` 分别从最终程序选用默认对象和自带的查询函数。
另有四个进程在退出处理函数或静态析构期间提交并等待任务，覆盖首次启动和已启动的线程池。
`native_handoff_parallel_*` 在独立项目里切换模拟的工具链，分别验证原生声明、链接、线程支持和组件让位。
常规测试只使用公开入口。[默认线程池](#i1a-default-pool-core)和[批量调度](#i1b-bulk-join-candidate)专项测试还检查私有实现。

```bash
ctest --test-dir build/local --output-on-failure -R '^(execution_parallel_|native_handoff_parallel_)'
scripts/verify-parallel-link.sh all
```

ELF 链接矩阵需要已有的容器镜像。可以单独选择 `gcc16`、`clang-gnu`、`clang-lld`、
`libcxx-gnu`、`libcxx-lld`、`zig` 或 `handoff`。同一源码树中的容器依次运行。
每组结果写入 `build/parallel-link/<lane>/manifest.tsv`。链接用例对源码树和移动后的安装目录分别
运行 Debug、Release 和 LTO 构建。矩阵检查链接输入、目标文件中的定义，以及在每个程序或常驻共享库内
实际选择的后端。`exports.tsv` 记录各映像导出查询函数和工厂的情况。跨映像比较和混合两种提供者的结果只作观察。
开启 `FORGE_VERIFY_PARALLEL_LINK=1` 后，macOS 与 Windows 的远程验证脚本也运行本平台的链接矩阵。
macOS 使用 C++23 和 C++26，Windows 在已配置的 MSVC 环境下使用 C++23。专项链接矩阵需要 Ninja Multi-Config。
使用 `FORGE_MACOS_REF=HEAD` 可固定 macOS 的送测提交。上传工作树时，脚本用归档哈希标识输入。
请保留远端验证输出。`[parallel-link] begin evidence` 与 `[parallel-link] end evidence` 之间
是 Base64 编码的 tar.gz，解码后可核对编译与链接命令、目标文件符号、运行记录和链接器诊断。

链接矩阵还分别用源码子目录和移动后的安装包检查默认后端的消费者类型。
`native_handoff_configuration_*_provider_*` 使用相同的用例，检查直接链接默认对象的静态库得到一次迁移警告、
可卸载模块在配置阶段被拒绝。可执行文件、常驻共享库以及仅传递使用要求的中间目标作为对照。

链接项目在独立进程中运行 `query_cold` 和 `query_warm`，分别检查默认对象的首次查询和后续查询。
测试先禁止分配并检查计数，再用一次受控的分配验证计数器，最后独立记录首次提交的分配，
让工作线程释放最后一个句柄。测试在查询前后和首次提交后统计进程中的存活线程，启动总数由池内的专用测试另查。
Linux 和 macOS 分别在保持加载的共享库中验证静态析构时的提交与完成顺序。
在 MSVC 上，目标文件检查另编译一个只使用标准同步设施的对照对象，核对工具链自身引入的字符串符号。

安装测试还覆盖静态中间库与共享库的导出、同一构建树的重复引用，以及未选用后端时不编译默认对象。
同一配置的子项目共用一份对象，需要兼容的编译和链接选项。在具备对应 UBSan 运行库的 Linux 工具链上，
另有两个子项目分别使用匹配与不匹配的插桩选项，检查编译选项的作用范围。

### 默认并行后端的性能测量

[独立基准](../test/execution/benchmark/parallel_scheduler/MEASUREMENT_PROTOCOL.txt)
通过公开目标使用默认后端。按测量规程构建 Release 版本，在没有其他测试负载时运行。
首次获取调度器和首次提交分别计时。稳态结果给出单次调度往返的 p50、p99，
以及不同在途请求上限下的吞吐量。工具链提供执行策略对象时，再用相同计算量
对比直接循环和两种并行批量操作。保留各轮原始数据，跨版本比较采用交错配对。
这些结果只描述实测环境，不作为 CTest 通过条件。

#### 单机测量示例

在 `bb71396c` 上用 Linux x86-64、Core i9-13900（32 个逻辑处理器）、
GCC 16.2 和 libstdc++ 16，以 C++23 Release 构建。其他验证结束后运行
`--runs 10 --jobs 8192`，每轮使用新进程，正反顺序交替。下表是各轮统计量的中位数和四分位区间。

| 指标 | 中位数 | 第 25 至 75 百分位 |
| --- | ---: | ---: |
| 首次调度往返（含线程启动） | 678 µs | 489–823 µs |
| 稳态单次往返 p50 | 15.1 µs | 14.4–20.9 µs |
| 稳态单次往返 p99 | 27.2 µs | 24.5–39.7 µs |
| 至多 1 个在途请求 | 70,353 次/秒 | 55,105–76,848 次/秒 |
| 至多 8 个在途请求 | 79,966 次/秒 | 73,976–83,392 次/秒 |
| 至多 64 个在途请求 | 77,743 次/秒 | 73,628–83,022 次/秒 |

批量操作在每个元素上执行 32 轮整数运算。各进程内比较直接循环、
`bulk_chunked` 和 `bulk_unchunked` 的用时。64 项时直接循环在全部 10 轮最快，
16,384 项时分块执行在全部 10 轮最快。1,024 项时两者各有 5 轮最快。
这一组数据不足以设定通用的分块阈值，也未测量策略变更前后的收益。

## CMake consumer / install package smoke（CMake 消费与安装包冒烟）

安装测试通过 `include(forge.cmake)`、`add_subdirectory` 和 `FetchContent` 构建并运行
`test/source_consumer`。独立项目 `test/install_consumer` 通过 `find_package(CCForge CONFIG REQUIRED)`
加载移动后的安装包。测试同时检查标准头、可选后端源码与 CMake 配置，并验证纯标准安装。

三种源码入口和移动后的可选配方包都运行两个目标。每个[配方](../recipes/README.md)
使用独立的翻译单元，首先包含被测头文件。即使启用了合并编译，这两个目标也单独编译各源文件。

- `ccforge_recipe` 直接链接 `forge::recipes`。
- `ccforge_copied_recipe` 只链接 `forge::forge`。每个源文件旁仅复制对应的一个配方头，
  并检查原配方包含目录未从依赖传入。

两种用法都验证行协议、二进制帧和预读窗口。支持 sender 时还验证异步排空、有界流水线和
乱序任务的并发上限与结果。部分原生 sender 让位时，两个目标仍可单独构建并运行同步流配方。
默认安装不含配方，下游关闭扩展时不创建配方目标。

四条路径都检查消费者没有创建 GoogleTest target。安装测试还会检查安装目录中没有
GoogleTest artifact。`3rdparty/googletest` 只用于 CC Forge 自身的顶层测试构建，普通
header-only consumer 不需要初始化该 submodule：

```bash
scripts/verify-install-package.sh
```

默认使用 `Ninja` 和 `Debug`。可通过 `FORGE_INSTALL_CMAKE_GENERATOR`、
`FORGE_INSTALL_CONFIG` 和 `FORGE_INSTALL_CXX_STANDARD` 覆盖；脚本会对 single-config
和 multi-config generator 使用同一选定配置。例如：

```bash
FORGE_INSTALL_CMAKE_GENERATOR='Ninja Multi-Config' \
FORGE_INSTALL_CONFIG=Release scripts/verify-install-package.sh
```

只验证标准安装时可以单独运行：

```bash
scripts/verify-install-package.sh --standard-only build/install-package-standard
```

该场景从没有 `include/forge` 的源码副本安装到新前缀，移动前缀后只用
`forge::std` 构建外部消费者。它还检查导出、语言 guard、无平台 IO probe、
无扩展头文件，以及消费者显式要求开启扩展时的诊断。

这个检查故意不放进 default CTest，因为它会执行第二轮 configure / install / build cycle。
修改 CMake packaging 或 install layout、以及 release-oriented change 前应运行它。

## 注意事项

- 只有构建 CC Forge 自身测试时，`test/CMakeLists.txt` 才需要
  `3rdparty/googletest`；fresh checkout 可用
  `git submodule update --init --depth 1 -- 3rdparty/googletest` 初始化
- 不要意外 stage vendored/untracked `3rdparty/` 内容
- SIMD configure probes 在 CMake configure 阶段运行；configure failure 可能是 probe failure，还没进入 build target
- `linalg` 和 `submdspan` tests/examples 依赖 `<mdspan>`，在较旧标准库上会跳过
- 某些 libstdc++/PSTL 发行版中，`<execution>`（并行策略实现）在链接期可能需要 `tbb`；Forge tests/examples 会在检测到 `tbb` 时自动链接

## 示例与负面编译测试的解释

无编译器主机请显式选择容器目标 `scripts/verify-native.sh gcc16 llvm zig gcc-exec gcc-exec23 tsan asan`，排除依赖主机工具链的 `local`；不要使用包含 local 的默认 all。
同一工作树中的容器流程串行执行。跨通道并行用 [Linux 独立副本入口](linux-verification.md)。镜像对应关系见[容器说明](../containers/README.md)。
负面编译测试分为两类：固定工作草案规则（例如 noexcept completion、receiver 不抛异常移动）与固定 Forge 自身子集偏差（例如 creation 时延迟验证的形状）。测试通过只说明拒绝了该输入，不代表所有拒绝都是标准规则。


gcc16 的示例流程启用 `FORGE_BUILD_TESTS=ON`、关闭全部 `FORGE_TEST_ENABLE_*` 测试组、构建示例后运行 `ctest --test-dir build/gcc16-examples -R '^example_' --output-on-failure`，因此 libstdc++ 上的示例也有运行覆盖。

`FORGE_ENABLE_FORGE_RUNTIME` 只控制 runtime 示例；runtime 测试由 `FORGE_TEST_ENABLE_FORGE_RUNTIME` 独立控制，公共头文件始终可包含。文档审计还覆盖三语 README 一致性、测试开关文档、路线图状态、特性宏、用途头与扩展拼写，并逐项运行正反自测。

## Execution 成员定制测试

`execution_member_dispatch_compile` 检查 ADL-only 的 completion、start、connect、
schedule、signatures 及环境查询不可作为定制，并配对成员形式。一个同时是
awaitable 的旧 sender 走 awaitable fallback。普通环境测试检查 ADL-only
`get_env` 返回 `env<>`、stop token 使用 `never_stop_token`、缺失 scheduler
及 domain 默认规则。配置期 `FORGE_EXECUTION_QUERY_MEMBER_MANDATE_*` 检查
throwing / 错误结果查询、无效完成签名等硬错误。用例 10、11 分别拒绝可能抛出的
forwarding member 和返回 `int` 的 forwarding member，各自有只修改目标条件的正控制。

`execution_env_queries_compile` 固定环境的具名 query、借用子环境的 cv/ref、引用结果、
variadic 参数、条件 `noexcept` 及成员选择。Completion scheduler / domain 探针覆盖
TRY-QUERY、递归终止、HIDE-SCHED 以及 `continues_on` destination attributes 优先于
scheduler 的 domain 选择。为 child 提供各 completion domain 并使 destination 查询缺失，
以检查 child domain 不经转发泄漏。Schedule sender 及其 `write_env` 包装还覆盖
`connect` / `start` 对 receiver 复制与移动的异常规格。

`execution_scheduler_env_queries` 覆盖不同 loop 的 scheduler identity、inline
scheduler 和 attrs 的环境相关答案、stop token 传递及三个 `let` adaptor 的
completion-scheduler 选择。在 receiver 缺少 scheduler 时，inline predecessor
的 start scheduler 仍为 inline scheduler。SCHED-ENV 控制检查直接 `get_domain` 在保存的 scheduler 的 const 左值上查询、指向 scheduler
内部的 domain 答案的生存期、重复的按值查询不消耗保存的 scheduler，以及复制构造声明为 `noexcept(false)` 的 scheduler 仍得到
非抛出的 `get_start_scheduler` 答案。`execution_borrowed_env` 通过公开的 `let_*`、
`starts_on`、两种形式的 `on`、`continues_on`、`write_env`、共享 adaptor、
`stopped_as_error`、`affine`、锁定的 `associate` 与用户包装 sender 检查 successor / child
环境类型只取决于去除引用与 const 的环境类型（借用、右值引用和按值的环境得到同一类型，签名与
连接对非 volatile 的控制环境一致）。它还检查 volatile 与 const volatile 左值环境的
借用，`then`、`let_value`、`continues_on` 和 `write_env` 各自拒绝无法绑定的 volatile
右值引用环境。`affine` 对照签名与实际运行的调度器。其余检查包括
物化环境由 `get_env` 的纯右值直接初始化并归 operation state 所有（转发构造函数的环境与库的
tag 类型）、视图副本在原视图销毁后仍有效且不调用环境的复制或移动、各 adaptor
对 child 的参与检查、数组环境，以及静态 signature 成员的常量求值。配置期
query Mandate 探针的第 36 例检查非常量 `forwarding_query(Q{})` 得到约束诊断。
第 37–39 例各有配对的正控制，分别拒绝可能抛出的 `get_scheduler_allocator` 成员、
经该 CPO 回退到可能抛出的 `get_allocator` 成员，以及不满足 `simple-allocator` 的结果。
反例只在依赖的 `requires` 表达式允许调用时调用 CPO，以区分硬性 Mandate 与约束移除。
`execution_wave1` 使用不同的
predecessor 与 receiver scheduler，分别检查 `get_start_scheduler` 和 `get_scheduler`。
`execution_query_conformance_compile` 与 `execution_query_conformance` 检查 query
命名空间、constexpr、env/prop 的 CTAD 与赋值约束、scheduler 和 receiver 类别、
domain 函数及 utilities、scheduler 递归和环境单次求值。
Allocator 查询用例检查专用成员的优先级、普通 allocator 回退、缺失时不可调用、
constexpr forwarding 分类、借用结果的引用身份，以及经 FWD-ENV 与 `then` 转发的
`prop`/`env` overlay。具名查询的控制通过 `consteval` 转换取得全局 query object 的地址，
包含从 CPO 副本调用、`get_scheduler` 的底层成员只求值一次、completion-scheduler
初始 tag 与递归 value tag、pack 优先及 unary 回退、同型相等与不等、跨类型递归和终端借用引用。
`get_scheduler_allocator` 的两个分支均验证所选对象。两种 allocator 查询均接受 fancy pointer
和非 `void` deallocate。静态签名检查精确匹配环境实参，分别区分对象、
左值引用、const 左值引用和右值引用。

### 完成签名与连接

重新配置启用 execution 测试的构建目录，才能检查配置期正反例。只重跑 CTest
不会重新编译这些探针。M 的覆盖可分三部分核对。

- [连接要求探针](../test/execution/compile/test_execution_connect_requirements.cpp)
  的 `FORGE_CONNECT_REQUIREMENTS_CONTROL` 要求正例编译并链接。
  `FORGE_CONNECT_REJECT_*` 分别拒绝旧的 `get_completion_signatures_t`、一个或两个
  值参数的查询、无效或引用类型的操作结果、缺少签名或未接收全部完成等情形。
  用例把 `connect_result_t`、`requires` 和 `noexcept` 与实际连接分开，
  只在求值的调用中触发 `connect` 的 Mandates。还对照了 `associate` 内外、
  volatile 右值 receiver 与 start domain 换成 awaitable 的情况，确保不会对变换结果
  重新发起一轮签名查询。
- `execution_connect_cc2` 检查静态成员优先、实例成员不参与、非常量或无效结果
  不回退，以及无环境和 `E&&` 在直接查询、嵌套包装与 `associate` 中的差别。
  运行时对照 start domain 返回稳定左值，以及直接连接和 `when_all` 组合中
  不可移动的 `Op` 与 `const Op`。`execution_stopped_optional_constraints_compile`
  对直接与管道两种形式强制求值查询，另用四个拒绝单元检查实际调用。
- [B-D1-23](../test/execution/stage2_heldout_d1.cmake) 每个有 policy 对象的模式下
  对 `bulk`、`bulk_chunked`、`bulk_unchunked` 各检查 TH、MIXED 两种回调。
  六个正例必须编译链接，六个缺少 `exception_ptr` 完成的连接必须编译失败。
  这些检查在配置期执行，不计入 CTest 测试数。

`execution_connect_cc1` 检查定制 domain 替换 sender 后不实例化原签名成员、
receiver 环境类别和协程实际发送的 stopped。`ConnectCC1Preservation` 对照
volatile 左值环境在直接、关联和 `let_value` 组合中的签名与交付，完成后等待 scope
排空。另对照 volatile 左值 receiver 选择协程连接和 volatile 右值使用空环境。
`execution_connect_cc1_resolver` 检查终端直接构造、递归次数、借用身份、
[混合 cv 或引用类别的查询结果（R6）](roadmap/execution-conformance-ledger.md#cc1-residuals)、
volatile 右值终止及副本回退的异常规格。`execution_connect_cc1_sweep` 与
`SplitTest.CC1LibrarySweep` 检查三个环境下的双向签名集合相等和交付次数。
启用 policy 时覆盖 policy bulk，实验配置另有 `execution_connect_cc1_sweep_experimental`。

普通 Forge runtime、erasure 和 IO 测试使用成员定制。`forge_task_member_queries`
涵盖 task promise 的查询。`forge_member_queries` 编译探针随
`FORGE_TEST_ENABLE_FORGE_RUNTIME`、`FORGE_TEST_ENABLE_FORGE_ERASURE` 和
`FORGE_TEST_ENABLE_FORGE_IO` 的任一组启用，并只检查已启用的组。

`forge_execution_extensions` 使用依赖 scheduler 查询的 source，检查 `forge::split`
在有无 scheduler 的订阅环境中都公布空环境下的缓存签名，并验证实际交付。
它还检查同一 source 类型的左值和右值连接各自使用对应的 operation 类型与 completion signatures。
`forge_split_allocations` 验证所选 allocator、唯一一次 start、交付和 teardown。
非 TSan lane 另验证没有全局分配。TSan 运行同名用例但不替换全局分配函数。
`forge_member_queries` 的 backport 专用编译用例检查仅支持右值 `co_await` 的可复制 awaitable
以左值传入时被 `forge::split` 拒绝，以右值传入时被接受。
完整原生 senders 路径下，`forge_execution_extensions_native_compile` 构建原生探针，
`forge_execution_extensions_native` 运行同一程序，检查惰性缓存、单次执行与重放。

<a id="i1a-default-pool-core"></a>

## 默认线程池的生命周期与调度测试

The runtime tests are in the injected execution suite and owned by the
standard layer. They use a private test provider. The link matrix exercises the shipped default
provider separately. Select them with `ctest --test-dir build/local -R '^execution_i1a_' --output-on-failure`.
On the Windows multi-config lane add `-C Debug` or `-C Release`. Run the existing
Windows MSVC matrix and macOS verification lanes; the test selection applies
to their injected configurations too.

| Fixture | What to look for |
|---|---|
| I1a-01 | Held/queued and delayed schedules, worker-side value or stopped, one dequeue poll, no token, a live unrequested token, and per-submission linked-record and allocation counts for both fits and both spills. The spill is released before terminal entry. |
| I1a-02 | Separate cold and warm allocation children, concurrent first use, static/exit lifetime and live-handler identity. |
| I1a-03 | Two distinct held workers in both external release orders, and finite drain with one or two. A timeout diagnoses a failure, not progress. |
| I1a-04 | Launch, allocation, core and detach faults, held start with one live worker followed by success or partial failure, and zero-worker retry with two recorded waiters and a late arrival. The retry keeps the same slot block, and the replacement control must fail that assertion. The Linux real-limit child checks effectiveness and restoration. Status 77 means the limit was not exercised. |
| I1a-05 | Receiver self-destruction on all three channels, worker and caller agents, nested publication and spill faults, and last-handle release. Use the registered sanitizer controls. |
| I1a-06 | A separate process per exit case, with captured status and diagnostics. Pending-work children prove the intended phase without prescribing post-exit results. A visible SDK skip for `quick_exit` is separate from `_Exit`. |
| I1a-07 | Production-policy object emission and omission/lifetime controls, outside any instrumented test image. |
| I1a-08 | Non-updating full comparison with resources, source check, fidelity assessment and docs audit. |

Use `scripts/verify-native.sh tsan` for the designated container and preserve
its at-exit wait. Run
[`scripts/verify-i1a-gcc-sanitizers.sh`](../scripts/verify-i1a-gcc-sanitizers.sh)
from the checkout for the separate GCC ASan/LSan and UBSan lanes at `-O2`.
The Clang TSan runtime owns the replaceable allocation functions. The
allocation-dependent rows report explicit skips there, while the ordinary
terminal, queue, ungated progress and retry, and teardown rows still run.

CTest prepares the instrument-specific control children for the selected
configuration first. Clean rows count only with their sanitizer controls
firing, including the LSan leak on Linux, ASan lifetime violation,
TSan thread leak and exit race, and UBSan overflow. Report-mode UBSan
must print the signed-overflow diagnostic. Trap-mode UBSan must terminate
by the trap signal, and a trap in a clean row fails by process status.
Both modes write the same overflow proof for the selected build and
configuration. Fixture binaries check sanitizer feature macros, including
UBSan in trap mode. On ELF and Mach-O they also have a fallback witness
based on ASan, TSan and UBSan references in the fixture or provider
objects. Unregistered instrumentation fails the control check.
Run `python3 -B test/execution/parallel_backend_review_checks.py --registration`
to check which Debug and Release rows CTest selects, or `--self-test` to
exercise the matcher and trap child status checks. With a C++23 ELF or
Mach-O toolchain that supports `-fsanitize-trap=undefined`, use
`--instrumentation` to check unregistered UBSan report and trap builds and
an ASan-instrumented provider alongside an ordinary Release build.
Do not add suppressions. The quick-exit and immediate-exit rows do not
qualify sanitizer finalizers that the exit API bypasses. The synchronized
teardown fixtures check that the handler acquired the completion signal
before returning, that the state is still live afterward, and that the
cold handler makes its first real slot-block allocation. Worker launches
are counted independently of the C++ runtime's own allocations. The allocation
probe uses process-lifetime counters filtered to the submitting thread.

The P3 retry row (`04_start-block`, D10) injects a first slot-allocation
failure, then checks the engine's retained slot pointer at the retry's
`make_core` seam, before the engine forms a slot reference. The pointer must
fall inside an array allocation observed on the retrying thread. The new
`04_start-block-unrelated-array-control` runs under the same allocation
skip policy. It supplies a retained block from outside the probe and a live,
unrelated array allocation inside it, and CTest requires the child to fail
with `retry did not allocate the slot block after its allocation failed`.
`04_start-retry-waiters` (D11) still checks legal reuse, and
`04_start-retry-block-control` (D12) still requires its own child assertion.

The P4 one-shot spill rows (`05_spill-one-shot` and
`05_spill-one-shot-control`, D16 and D17) scope a nonallocating, returning
new-handler around the submission and restore the previous handler. Both
require zero handler calls on the frozen source. The failure row checks
one attempted aligned allocation, the original exception exactly once on
the submitting thread, and no publication. The successful control checks
one allocation, one publication, and deallocation before terminal entry.
V19 calls the handler and retries, so D16 must report
`spill allocation attempted more than once` while D17 passes.

The `execution_parallel_worker_count` test feeds synthetic v1, v2 and hybrid
hierarchies to the Linux worker policy. It covers finite and unlimited quotas,
visible ancestors, delegated mounts, fractional limits and the hardware fallback.
It also checks that sampling leaves a deferred pthread cancellation pending.
On glibc with Clang TSan and libc++, this test requires a linkable libgcc_s,
even with compiler-rt and LLVM libunwind. CMake links libgcc_s first for this
test so glibc and the TSan cleanup use the same unwinder. If CMake cannot
find it, this combination is unsupported and the check still runs.

The `exit-native-hc` child checks the count sampled by the pool against actual
worker starts. Windows also checks restricted process affinity. Both Windows
and macOS keep the hardware count with a floor of two.

For a live Linux check, choose one and then two CPUs from the current affinity
mask. Run both commands in a fresh process for each list.

```sh
taskset -c "$cpus" "$build/test/execution/test_execution_parallel_worker_count" --print
taskset -c "$cpus" "$build/test/execution/test_execution_parallel_backend" exit-affinity-hc
```

The first command must print 2. Exit code 77 means discovery was unavailable,
so record the restriction check as skipped. Otherwise require the second command
to report `W=2`. Where a container can enforce a CPU limit, use `--print` and
`exit-native-hc` without `taskset` in that container. Compare both results with
the effective affinity and the tightest visible quota, rounded up and floored
at two. Record an unavailable quota control separately from a passing run.

Run the plain object gate with the compiler/runtime pair under test.

```sh
python3 -B test/execution/parallel_backend_object.py --cxx g++ --nm gcc-nm \
    --out build/i1a-object-gcc16
python3 -B test/execution/parallel_backend_object.py --cxx clang++-19 --nm llvm-nm-19 \
    --runtime /path/to/libstdc++.so.6 --out build/i1a-object-clang19
python3 -B test/execution/parallel_backend_object.py --cxx clang++ --out build/i1a-object-macos
```

The first two commands require GCC 16/libstdc++16 and Clang 19/libstdc++14,
respectively. For Clang, choose the matching GCC 14 headers as well, using
`--flag=--gcc-toolchain=/path/to/gcc14` if needed. Clang ELF LTO uses
`ld.lld` to materialize native code. For the bitcode symbol listing,
`--nm llvm-nm-19` and GNU `--nm nm` with the LLVM plugin installed both
work. The parser controls cover their addressless and addressed forms.
For PE object checks in
an MSVC Developer Command Prompt run
`python -B test/execution/parallel_backend_object.py --cxx cl --flag=/MDd --out build/i1a-object-msvc`.
The ELF scanner compares the `-O2` and LTO object definitions with runtime
exports and records `-O0` overlap. Isolated entry probes require a reachable
engine dependency for start, publication, dequeue and ordinary submit.
Lifetime and export checks cover those same objects as well as the combined
image. Omission controls keep their external wrappers and remove only the
engine call, including an ordinary omission in the combined image.
Lifetime inspection uses native objects, including materialized ELF LTO,
and requires separate exit-registration and constructor-only controls from
the same toolchain. A separate SDK probe decides whether quick-exit
registration is available. Ordinary exit registration cannot satisfy the
quick-exit predicate.

Run `scripts/verify-standard-only.sh llvm`, both audits and
`python3 -B scripts/check-layering.py --self-test` for the component
directory gate. The [parallel backend model](../formal/parallel_backend/README.md)
covers the ordinary queue and the [bulk fixtures](#i1b-bulk-join-candidate).
Follow the [requalification procedure](../formal/parallel_backend/REQUALIFICATION.md)
for pool changes. A full run compares the checked-in results, replays the
witnesses, and checks the source variants on ten configurations. The
[lock](../formal/parallel_backend/source.lock) preserves the last full run
even after a quick refresh.

For a comment-only edit to `default_pool.cpp`, start with a clean, qualified
commit. Keep checked-out submodules clean as well. The shortcut uses
`git diff --ignore-submodules=none` to include submodule changes. It rejects
untracked files that Git reports, but settings such as
`status.showUntrackedFiles=no` can hide them inside a submodule.
Save the commit ID with `BASE=$(git rev-parse --verify HEAD)` and run
`python3 -B formal/parallel_backend/check.py --check-source`. After editing,
use the following checks before updating the lock.

```bash
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE" --sync-variants
python3 -B scripts/check-parallel-backend-comments.py --base "$BASE"
python3 -B scripts/replay-parallel-backend-variants.py prepare
```

The shortcut requires the same code spelling and exact patch contexts, with
line offsets allowed. For manual repairs, repeat both checks with `--rebased ID`
per affected variant and replay those variants with V00. Follow the procedure
for the quick comparison, written assessment, lock verification and evidence
checks. Repeat the read-only `--base "$BASE"` command on the finished tree
with the original ID and the same repair list. Use full qualification for
other changes or an inconclusive comparison.

The [signed kind table](../formal/parallel_backend/KIND-TABLE.md) defines the
evidence for each requirement. Its [frozen designation list](../formal/parallel_backend/KIND-TABLE.md#6-frozen-designation-list)
records the CTest names, configurations and policies. Prepare and replay the
tracked source variants V01–V19, V10b, and the V99 publication canary against
the V00 pristine baseline with the commands for each configuration in the
[variant runbook](../formal/parallel_backend/variants/README.md).

```bash
python3 -B scripts/replay-parallel-backend-variants.py prepare
python3 -B scripts/replay-parallel-backend-variants.py run --source-root . --build-dir path/to/configured-build \
    --output-dir build/i1a-variants/logs/replay-plain --all --regex '^execution_i1a_' --parallel 1 --build-jobs 4 \
    --targets test_execution_parallel_backend test_execution_parallel_backend_static
```

Use `reclassify` to apply the current classifier to earlier replay directories.
It reads their `results.json` and saved CTest logs and JUnit XML (when generated),
prints changed classifications, and rewrites `results.json` and `matrix.md`
without building or running any tests.

```bash
python3 -B scripts/replay-parallel-backend-variants.py reclassify build/i1a-variants/logs/replay-plain
```

The parallel backend evidence package lives in
`formal/evidence/parallel_backend/`. Word counts are informational.
Revisions may expand the prose and add registered claims. They still need
the correction manifest, protected tool and configuration checks, and
consistent assertion text for retained claim IDs. The docs audit exercises
these checks together with the generated regions, index cell, signed
quotations, registry and comment checker. See each tool's `--help` for
the inputs needed when checking an external correction record.

```bash
python3 -I -B scripts/check-parallel-backend-comments.py --self-test
for tool in evidence-generate evidence-quotes evidence-registry evidence-budget; do
    python3 -I -B "scripts/${tool}.py" --self-test
    python3 -I -B "scripts/${tool}.py" check --root . --strict
done
```

<a id="i1b-bulk-join-candidate"></a>

## 批量调度与汇合测试

The I1b tests supply their own query and exercise the pool through the standard SPI.
See the [provider contract](roadmap/execution-conformance-ledger.md#i2a-parallel-frontend-with-a-supplied-backend).
On the C++23 and C++26 lanes, select both test sets with
`ctest --test-dir build/local -R '^execution_i1[ab]_' --no-tests=error --output-on-failure`.
Use the matching `-C` configuration for a multi-config build.

| Fixture | What to check |
|---|---|
| I1b-01 | Both bulk virtuals at 0, 1, 2, 5, worker count ± 1 and 65,537. Check record count, worker identity, interval bounds and one visit per index. Hold two workers inside one batch and release them in both orders. |
| I1b-02 | Compare partial and complete coverage on stop, caller and worker failures, receiver destruction, and translated stop during callback removal. The allocation control adds a worker allocation per item and must fail the constant-count check. The protocol rows hold a poll, pause the publisher after unlock and delay the report of a non-final decrement until after terminal entry. |
| I1b-03 | Observe the SPI and downstream terminals separately. Check shapes 0, 1 and 5 with `par`, `par_unseq`, `seq` and, when available, `unseq`. Call `bulk_chunked` and `bulk_unchunked` directly and also through a pipe when the policy is copyable. Include child bypass, capture errors, callable exceptions and the empty one-item chunk. |
| I1b-04 | An external waiter observes a nested batch drain after all workers were busy. Exercise one retained worker and two workers, including last-handle release on a worker. |
| I1b-05 | Check sizing overflow before publication, race two claimers for the interval ending at `SIZE_MAX`, then check both exhausted reads. Record and replay both orders of final claim and cancellation. |

The SPI rows run even without native policies. CMake registers
`execution_i1b_03_bulk-public` only when the default mode has native policy
objects. With experimental libc++ policies it builds a separate provider and
`test_execution_parallel_backend_experimental` with `-fexperimental-library`
for `execution_i1b_03_bulk-public-experimental`. Only those public rows count
as native policy evidence. The [I1a sanitizer controls](#i1a-default-pool-core)
also apply to I1b. Clang TSan skips `bulk-allocations` and
`bulk-allocation-control` because its runtime owns the allocation functions.
The independent fit, sizing, retirement and wake checks stay enabled.

### Comparing the controlled traces

For I1b-06, set `build` to the configured build directory and `log` to a
fresh diagnostic log. From the repository root, save the verbose output of
one successful `protocol-orders` run and compare it separately.

```sh
ctest --test-dir "$build" -R '^execution_i1b_05_protocol-orders$' --no-tests=error -V \
    >"$log" 2>&1 &&
    python3 -B test/execution/parallel_backend_trace.py "$log"
```

Each seed from 40 to 43 has one recording and one replay. The controller
acknowledges each contested transition before granting the next. The
[comparator](../test/execution/parallel_backend_trace.py) checks the bootstrap
election separately, then searches `m03_stop_un2_w2.sc_hb` for a history
consistent with queue order, cursor and credit results, poll answers, local
order and non-overlapping clock intervals. It compares the grants and each
actor's results across the pair. Log line order carries no scheduling
information. Use `--self-test` alone for the comparator controls.

### Requalification and source controls

For S8, revisit all five I1a [FORM records](../formal/parallel_backend/FORM-RECORDS.md)
when a batch can have two or more records. F5 becomes observable. Preserve
the earlier designated rows, controls and skip rules. Replay the rebased
variants against V00 with the replay tool's combined `^execution_i1[ab]_`
selection. Include the experimental target where registered. Check the
following named failures on top of the I1a requirements.

| Variant | CTest row | Required diagnostic |
|---|---|---|
| V04, unconditional cleanup | `execution_i1b_05_protocol-orders` | `non-final credit attempted cleanup` |
| V14, single wake | `execution_i1b_02_protocol-wake` | `multi-record publication must wake all waiters` |
| V17, omitted alignment adjustment | `execution_i1b_05_protocol-fit` | `adjusted fit did not return aligned address` |

The T10-07 fit check compares the adjusted address before constructing a
header or record. It can diagnose V17 even in a trapping configuration.
It also checks the last representable block size and the first overflow.
The earlier P8 observations remain corroboration. A trap, crash or timeout
cannot discharge a named assertion.

The plain object gate above also compiles `default_pool.cpp` on its own
and checks the private factory, vtable and all three overrides with omission
controls. I1b-07 requires full model requalification and a written fidelity
assessment before refreshing the expanded source lock. Keep the
non-updating full comparison, mutant and witness checks and documentation
audit. For the default full-tier output, run
`python3 -B formal/parallel_backend/drain_inventory.py build/formal/parallel_backend/full/results.jsonl`.
The inventory checks the complete journal against the selected drain
analysis and rejects passing cyclic graphs without whole-graph analysis.

## Protocol model check（协议模型检验）

[formal/](../formal/README.md) 保存不进入 CMake test build 的协议模型。
[split](../formal/split/README.md) 锁定 `<forge/split.hpp>`，覆盖惰性缓存广播、共享所有权与 abandonment；[when_all](../formal/when_all/README.md) 覆盖 child credit、取消与结果仲裁；[run_loop](../formal/run_loop/README.md) 覆盖 queue/wait 与 teardown；[sync_wait](../formal/sync_wait/README.md) 覆盖 result publication 与 stack lifetime；[spawn](../formal/spawn/README.md) 覆盖 detached state 与 allocator/association 顺序；[associate](../formal/associate/README.md) 覆盖 sender/operation association 与 receiver 自毁；[spawn_future](../formal/spawn_future/README.md) 覆盖 future 的完成、取消及所有权；[counting_scope](../formal/counting_scope/README.md) 覆盖 join、scope stop 和 fused callback；[stop_token](../formal/stop_token/README.md) 覆盖底层 stop 协议。
Python explicit-state checker 要求 **Python 3.9+**，标准库即可；此要求独立于既有 helper 的 Python 3.6+ 要求。

```bash
python3 -B formal/split/check.py --check-source
python3 -B formal/split/check.py --tier quick
python3 -B formal/split/check.py --tier full --jobs 8
python3 -B formal/when_all/check.py --check-source
python3 -B formal/when_all/check.py --tier quick
python3 -B formal/when_all/check.py --tier full --jobs 8
python3 -B formal/run_loop/check.py --check-source
python3 -B formal/run_loop/check.py --tier quick
python3 -B formal/run_loop/check.py --tier full --jobs 8
python3 -B formal/sync_wait/check.py --check-source
python3 -B formal/sync_wait/check.py --tier quick
python3 -B formal/sync_wait/check.py --tier full --jobs 8
python3 -B formal/spawn/check.py --check-source
python3 -B formal/spawn/check.py --tier quick
python3 -B formal/spawn/check.py --tier full --jobs 8
python3 -B formal/associate/check.py --check-source
python3 -B formal/associate/check.py --tier quick
python3 -B formal/associate/check.py --tier full --jobs 8
python3 -B formal/spawn_future/check.py --check-source
python3 -B formal/spawn_future/check.py --tier quick
python3 -B formal/spawn_future/check.py --tier full --jobs 8
python3 -B formal/counting_scope/check.py --check-source
python3 -B formal/counting_scope/check.py --tier quick
python3 -B formal/counting_scope/check.py --tier full --jobs 8
python3 -B formal/parallel_backend/check.py --check-source
python3 -B formal/parallel_backend/check.py --tier full --jobs 8
python3 -B formal/stop_token/check.py --check-source
python3 -B formal/stop_token/check.py --tier quick
python3 -B formal/stop_token/check.py --tier full --jobs 8
```

文档审计检查 source lock；verification floor 默认运行每个模型的 quick tier，
可用 `FORGE_VERIFY_FLOOR_SKIP_FORMAL=1` 跳过。lock 只检测变更；更新前必须审查
C++ 与模型的对应关系。C++ 变化不需要修改模型时可用 quick，assessment 必须说明模型为何不变。
任何 checker 文件（包括 CLI）或 expected 数据变化都要求 full。quick 必须沿用上次 full 的 checker 和 expected-data digests；
lock 同时保留最近资格运行和上次 full 的日期、配置数与结果摘要。
Python 不变时 full 会重现相同结果，因此 C++ 单独变化的真正保障是 assessment 中的对应关系审查，tier 本身不能证明 fidelity。
头文件的每次编辑（包括注释和空白）都要求刷新 source lock；source digest 是仅将 CRLF 转成 LF 后的字节 SHA-256。纯注释或纯空白改动可用 quick 重新确认，assessment 必须明确改动类型并说明模型为何不受影响。
维护命令及 assessment 规则见 [stop_token 模型说明](../formal/stop_token/README.md)。


### Linalg 完整重载回归

`FORGE_TEST_ENABLE_LINALG=ON` 且基础 `<mdspan>` 可用并定义 `__cpp_lib_mdspan` 时，`linalg_feature_macro_compile`
检查注入时的特性宏。Backport 注入时，`linalg_level1` 检查标准范数与 Givens 旋转，
包括复数与访问代理。
非 MSVC 模式下，基础 `<mdspan>` 可用且 native handoff 测试组启用时，
`native_handoff_probe_surface_linalg_empty_namespace` 通过正式配置探测验证空 `std::linalg`
命名空间且无特性宏时会注入 backport。
`linalg_forced_feature_macro_compile` 在 GNU、Clang、AppleClang 及 Zig 的非 MSVC 模式下
通过 `#include_next` 加载只定义旧特性宏的测试头，再验证强制注入后的特性宏。MSVC 模式由
配置时解析的 `FORGE_MSVC_LINALG_HEADER` 选择原生头，因此该测试夹具只注册在 `#include_next` 路径上。
`linalg_include_compile` 与 `linalg_overload_scalars` 在 backport 注入或 complete native 时注册。
前者检查代表性的标准范数、Givens 和可用的 policy 调用，后者用全部 78 个非 policy twin
的独立小整数期望验证标准入口。Forge 头文件的可用性及迁移见
[linalg 迁移表](backports/linalg.md#已移除的非草案形式)。

其余依赖 backport 约束诊断、marker 或特定算术路径的测试及 configure probes，均要求
实际 backport 注入：`FORGE_FORCE_LINALG_BACKPORT`，或 `FORGE_LINALG_FULL` 与
`FORGE_LINALG_PARTIAL` 同时为假。原生 full/partial 让位时不注册这些测试，configure 明示
跳过；原生 policy 模式的探测由 execution、linalg 和 Forge 测试共用，与 linalg 是否注入无关。
该组包括既有 auxiliary / level1/2/3、proxy、布局/性能回归、
静态约束与 packed negative probes，以及新增：

- `linalg_draft_surface_compile`：用正向草案调用对照，检查旧重载和较宽类型域已移除；
  configure 单独验证 SSQ 的两个标准命名空间入口均不存在；
- `linalg_missing_overloads`：23 个新增非 policy 入口，naive product / multiply-back
  solve oracle，upper/lower × explicit/unit、静态/动态、左右布局、stride、两种 packed
  storage order、lazy views 与每个 updating alias 许可；
- `linalg_conformance` / `linalg_conformance_compile`：可写 proxy、非交换 divide、
  conjugation 的元素转换、实数对角赋值、混合类型 Hermitian 乘法、scalar / assignability /
  packed 约束、member signatures 与 solve 重载选择；mixed RHS proxy 的三种 solve、
  assignment-only SYMV/HEMV/swap 和 complex proxy dotc 同时在可用的 policy 路径实例化；
- `linalg_native_execution_only_compile`：包含 `<linalg>` 不加载 Forge P2300；
- `linalg_policy_include_order_compile` / `linalg_policy_include_order`：两个翻译单元分别在
  `<linalg>` 前后包含 `<execution>`，检查可用性一致、78 个返回类型、policy value
  category 和 policy 类型约束。

上述注入 gate 内，`linalg_execution_policy` 覆盖每个可用标准 policy 的独立结果、调用线程
行为和异常 terminate（accessor 与算术异常，GoogleTest subprocess exit-code 检查）。
该源文件在没有 policy 重载时无法编译，只在有 policy 对象的模式中注册。默认模式没有
policy 对象时 configure 明示原因，并注册可见的 `linalg_execution_policy_unavailable`
skip。没有 death-test 支持的平台仅跳过 terminate cases。TBB 可用时由 linalg helpers 链接。

完整 `scripts/verify-native.sh llvm`、`zig`、`gcc16` 运行新 linalg 组；`gcc16-slim`
只配置，`gcc-exec`、`gcc-exec23`、`tsan`、`asan` 关闭 linalg。macOS 完整 lane 保留 linalg。
Windows 主配置启用 linalg，IO 和 SIMD 专用构建保持关闭。CMake 通过
`FORGE_MSVC_EXECUTION_HEADER` 加载原生策略。可在已配置的构建目录中运行
`ctest -R '^linalg_' --output-on-failure` 聚焦该组；policy skip 必须结合 configure 记录解释。

`execution_adaptor_conformance_compile`
检查条件 connect noexcept、let/starts_on 的 exception_ptr 集合、无效 callable/结果/查询的
sender_in 与 connectability、FWD-ENV 的本地查询拒绝和 forwarding 查询保留。
配套 runtime 测试 `execution_adaptor_conformance`
覆盖 starts_on 在目标 agent 连接 child、late-connect error、associate predecessor 先释放再 join、
locked predecessor 的 completion 内替换、PMR values/errors 与 then/bulk callable 的 receiver allocator，
以及无 allocator 的移动/复制计数；嵌套 const-lvalue child 覆盖普通复制抛出与 allocator 重建成功，所有相关 adaptor 的 signature、connect 类别及 noexcept 一致。配置期 `FORGE_EXECUTION_ADAPTOR_CONTROL_*` 与
`FORGE_EXECUTION_ADAPTOR_REJECT_*` 逐项配对 creation constraint 的正反例，失败不依赖链接。
既有 static-opstate 测试同时固定 predecessor 在 successor 函数前销毁、参数复制失败时 predecessor
仍保留，以及 starts_on/on 的 child connect 失败改走 runtime error channel。

`execution_scheduling_conformance_compile`
覆盖 continues_on 按环境/实际 completion tag 的 query 参与条件、infallible destination 的 error
scheduler、不能保存的 payload、schedule_from/on 的 attribute 过滤、unstoppable 的精确结果类型，
以及 affine 的 infallible scheduler、member customization 与 scheduler query 转发。
mutable-only start scheduler 的正例由环境按值返回；`prop` 返回 const 引用，用作
[exec.get.start.scheduler]/2 与 [exec.affine]/7 的拒绝控制。删除 `operator&` 的环境仍须选择
scheduler-derived domain，并使 source 的 int 签名转换为 long，连接后交付转换所得的值。
同名 runtime 目标去掉 `_compile` 后缀，覆盖 affine 的四种 cv/ref member customization、
mutable-only scheduler 的实际调度及 wrapper 的类别转发，以及 `&` / `&&` 返回不同 sender、
不同 completion 集合及不同 connectability 的调度控制。Forge pool/strand 在无 stop token
环境的正常完成与拒绝 stopped 由 `forge_strand` 检查，对应签名由 `forge_execution_header` 检查。`FORGE_AFFINE_FORGE_CONTROL_*` / `FORGE_AFFINE_FORGE_REJECT_*`
逐一配对 pool/strand 的 stoppable 正例与无 token、never_stop_token 负例；另有 env<> 的
sender_in 拒绝控制。
allocator 控制按 /28 检查有无 allocator 的 get-state prvalue/reference 构造；有效 receiver 的移动项恒为 true，throwing-move receiver 用负例检查概念与连接拒绝；
不执行会在 noexcept get-state 内 terminate 的重建。带有效 signatures 却无法连接的 child，
以及仅接受 signature receiver 的 successor，均检查 connect 的软拒绝。

`forge_predecessor_lifetime`
将 pool、strand、timer、channel recv、`forge::task` 和 `erased_sender` 直接接入 `let_value`，
在同步可用路径和其他线程完成路径中销毁 predecessor；另有 pool/timer 的同步 stopped 与 task
的同步/跨线程 error 控制。Pool 和 timer 的 value completion 始终由 worker 发出；strand 以
inline scheduler 提供同步 value 对照。Channel 在启动 pending recv 后由另一线程发送，task 在
final_suspend 完成，erased sender 覆盖同步与 pool 来源。两个 sanitizer lane 的
`execution|forge` 选择器均包含此测试，两个 lane 均启用 Forge runtime 测试。

### 原生 execution policy 模式

库按翻译单元判定原生 policy 对象（`backport/forge_native_execution.hpp`）：

| 原生标准库 | `FORGE_NATIVE_EXECUTION_POLICY_OBJECTS` | `FORGE_NATIVE_EXECUTION_POLICY_UNSEQ` |
| --- | --- | --- |
| libc++ 20 及以上 | C++17 起且 `_LIBCPP_HAS_EXPERIMENTAL_PSTL` 为真 | 前者成立且为 C++20 起 |
| libc++ 17 至 19 | C++17 起且未定义 `_LIBCPP_HAS_NO_INCOMPLETE_PSTL` | 前者成立且为 C++20 起 |
| libc++ 16 及更早 | 0（下限，不看 `_LIBCPP_HAS_PARALLEL_ALGORITHMS`） | 0 |
| libstdc++、MSVC STL | `__cpp_lib_execution >= 201603L` | `__cpp_lib_execution >= 201902L` |
| 没有原生 `<execution>` | 0 | 0 |

libc++ 16 及更早一律报告 0：没有任何验证 lane 能使用这样的库，保守的结果只是不声明 policy
重载。若这样的库启用了外置 PSTL，配置期的原生名字测量会与头文件判定不一致并报错，该组合
不受支持。libc++ 17、18 和 20 及以上的条件取自各版本的头文件，尚未经任何 lane 运行
（derived, not exercised）；经过运行的是 libc++ 19（`llvm`、`tsan`、`asan`）、Zig 自带的
libc++ 和 Apple 的 libc++。

测试在配置时独立测量同一件事（`test/NativePolicyTests.cmake`），分两种模式：

- `DEFAULT`：构建本身的配置。
- `EXPERIMENTAL`：仅 libc++，在专用测试目标的编译和链接上加 `-fexperimental-library`。

每种模式先不带 shadow include root，直接包含系统 `<execution>`，逐个编译并链接
`seq`、`par`、`par_unseq` 和 `unseq`（取地址并检查 `is_execution_policy_v`），再测
`par` 是否可复制，并在 configure 输出一行
`Forge: native execution policies (<mode>): objects=… unseq=… copyable=…`。前三个对象
全部可链接才算有 policy 对象。随后 wrapper 探针 `native_policy_gate.cpp` 用同样的
选项经 `<forge_native_execution.hpp>` 编译，要求两个宏与测量值相等，不相等即 configure
失败。没有注入任何 backport 时不存在 wrapper，只有 Forge bulk 另行检查其 feature-test
macro 回退规则。有 wrapper 时，同一个源文件还作为普通的默认模式目标
`test_native_policy_gate` 参与构建（CTest `execution_native_policy_gate`），不论测量结果
和所选测试组如何，因此只启用 Forge 测试的构建也有一个默认模式目标来发现不一致。

测量值通过 `forge_policy_test_target(<target> DEFAULT|EXPERIMENTAL)` 交给各 policy
测试目标，源文件包含 `native_policy_config.hpp`，在该目标的真实编译选项下再次断言头文件
判定与测量值一致。依赖 policy 对象的运行期用例放在不含条件编译的源文件里
（`test_execution_bulk_native_policy.cpp`、`test_forge_serial_bulk.cpp`、
`test_linalg_execution_policy.cpp`），只在有对象的模式中注册，在其他模式下无法编译，
所以已注册的测试不可能不含用例。这三个源文件的 CTest 通过
`test/RunGoogleTestCases.cmake` 运行：忽略环境中继承的用例选择（`GTEST_FILTER`、分片变量
等，并以 `--gtest_filter=*` 运行整个套件），保留进程退出状态，并要求 GoogleTest 自己的
汇总行 `[  PASSED  ] N tests.` 完整出现且 N 至少为 1。直接运行可执行文件时，filter 和
`--gtest_list_tests` 不受影响。

支持范围：与 Forge 其他 configure 探针一样，测量只能看到编译器、`CMAKE_CXX_FLAGS` 和
toolchain file。通过其他途径改变 policy 模式的选项（按配置区分的
`CMAKE_CXX_FLAGS_<CONFIG>`、多配置生成器中各配置不同的模式、外层工程的
`add_compile_options`）不在测试套件的支持范围内。这类配置不会被静默放过：
`native_policy_config.hpp` 的 `static_assert` 会让不一致的测试目标构建失败，
`test_execution_task_scheduler_bulk` 则因找不到 policy 名字而无法编译。库头文件本身按翻译
单元判定，不受此限制。

`EXPERIMENTAL` 模式可用时注册：

- `execution_bulk_native_policy_experimental`：三个标准 bulk adaptor 对四种 policy 的
  直接调用；
- `execution_bulk_policy_constraints_experimental_compile`：同一组约束探针；
- `forge_serial_bulk_experimental`：Forge 的 direct 与 pipe 形式；
- `linalg_execution_policy_experimental`、`linalg_policy_selection_experimental_compile`、
  `linalg_policy_include_order_experimental` 及其 `_compile`；默认模式没有 policy 对象时，
  已有的 `linalg_draft_surface_compile` 目标也改用该选项，其源文件断言 policy 重载的有无
  与该目标的模式一致。

`EXPERIMENTAL` 模式要求四个对象全部可链接：只有三个 C++17 对象而没有 `unseq` 时该模式
视为不可用（默认模式下这样的标准库仍照常支持）。模式可用时，不论是否开启下面的 lane 选项，
configure 都按适用的测试组（execution backport 已注入、linalg backport 已注入且有
mdspan）核对上述 CTest 均已注册，且对应目标的编译和链接选项确实带有
`-fexperimental-library`。

普通 libc++ 仍验证无 policy 的路径。`par` 不可复制的模式（libc++）另有 configure 探针：
对三个标准 bulk CPO，直接调用必须编译并链接，pipe 形式必须被拒绝（[exec.adapt.obj]
要求 decay-copy 绑定的实参）。policy 可复制的库（libstdc++、MSVC STL）由
`execution_bulk_native_policy` 在运行期执行 pipe 形式，该源文件同时断言 `par` 的可复制性
与测量值一致。

Lane 断言通过两个 CMake 选项表达，默认关闭：

- `FORGE_TEST_REQUIRE_NATIVE_POLICIES`：默认模式必须有全部四个对象。`gcc16`、`gcc-exec`、`gcc-exec23`
  和 Windows 主配置开启。普通构建不作此要求，没有 `<execution>` 或只有三个 C++17 对象的
  标准库照常配置。
- `FORGE_TEST_REQUIRE_LIBCPP_EXPERIMENTAL_POLICIES`：`EXPERIMENTAL` 模式必须可用（四个
  对象）。`llvm`、`tsan`、`asan` 和 macOS 脚本开启。

受支持的 `EXPERIMENTAL` 配置就是 libc++ 文档中的实验模式：编译和链接都带
`-fexperimental-library`，链接时带上 `libc++experimental`。`clang++` 会自行加入该库。
未开启该选项的 libc++ 主机（例如 Zig lane）上该模式是可选的：四个对象在这一配置下无法
链接时，configure 说明原因并注册可见的 `execution_policy_experimental_unavailable` skip。

`zig c++` 接受该选项，四个 policy 对象也能以纯头文件方式编译并链接。
为统一两种驱动程序的判定标准，探针在 Zig 上也要求显式链接 `libc++experimental`。
Zig 未提供此库，因此该通道会跳过实验配置。

### Awaitable 与 sender 双向桥接

`execution_awaitable_conformance_compile`
固定 marker short-circuit、enable_sender specialization、void / int / int& 的独立 signatures、
member / ADL co_await、as_awaitable member、domain transform 与 noexcept。
对 Forge 入口的编译期约束检查归入 `forge_member_queries`。
配套 runtime `execution_awaitable_conformance`
覆盖 value / void / error / stopped completion 内销毁 coroutine operation、跨线程恢复后自毁、
when_all 混合 awaitable / sender 和 scope wrap / associate / spawn_future。
准备链用例区分桥保留的 promise 环境与连接期间的临时环境，检查两阶段变换中的移动、
实际借值地址和完成前后的销毁顺序。抛出时只销毁已构造的中间对象。
`forge_task` 的 backport 专用用例覆盖 split 重放，以及 Forge scope、resource_context、
start_detached、any_sender_of、erased_sender、wait_result、task 与 IO bridge。
两条 sanitizer lanes 均选择这两个 runtime 目标。
对照用例还覆盖 completion / start 两种 domain transform、内部 completion awaiter 的
receiver/value ADL 隔离、operation move 所有权、split 的 rvalue-only awaitable 类别，
以及 any_sender_of 的 lvalue-only marked source 精确结果。Error / stopped 的 task
控制检查 awaiting expression 后的代码没有执行。
`forge_task` 与 `forge_task_member_queries` 由两条 sanitizer lanes 选择，
覆盖 just_stopped / closed channel / nested stopped task 的 value/void task 控制，
每种均验证恰好一次 stopped、owner 保留 suspended frame，以及同步/另一线程 completion 内自毁。

配置期 `FORGE_EXECUTION_AWAITABLE_CONTROL_*` / `FORGE_EXECUTION_AWAITABLE_REJECT_*`
以同一 TU 的正反控制检查 member-result Mandate、无 stopped handler 的 promise、
class-type（含 cv/ref）、continuation handler 返回类型、固定 exception_ptr 导致的 spawn 拒绝，
以及缺少 error / stopped completion 的 receiver。失败必须发生在编译阶段，不能依赖未定义符号。
wave3 还检查零参数和多参数值、multi-alternative identity fallback 与完成时的 frame 销毁。

### 可控时间与协程测量

`forge_manual_time` 用测试专用的时钟逐步推进 sender，检查同一截止时间的顺序、嵌套调度、
`split` 的共享结果，以及通道收取和停止请求的两种先后次序。用 `elapse(dt)` 只推进时钟，
`step()` 触发一个到期的计时器，`run_ready()` 执行所有已到期的计时器并返回执行次数。
`advance(dt)` 则沿途按各自的截止时间依次触发。测试保留了 `forge_timer_context` 的真实线程覆盖。

同时启用 Forge runtime 和 IO 测试后，可以在不同编译器和优化级别下重复以下测量。

```bash
cmake --build build/local --target test_forge_manual_time test_forge_coro_stack test_forge_coro_frames
ctest --test-dir build/local -R '^forge_(manual_time|coro_stack|coro_frames)$' --no-tests=error -V
```

- `forge_coro_stack` 在连续 64 次同步等待后逐次采样，比较 `std::execution::task`（可用时）、
  `forge::task` 和 `forge::io::io_task`。记录刷新栈深的次数和相对首次采样的最大增长字节数。
  校准失败时保留功能检查并标记测量不可用。数值受编译器和优化影响，不设跨平台阈值。
- `forge_coro_frames` 比较同线程和跨线程消费，核对执行与析构线程以及创建期间分配的内存块
  在何处释放。字节数包括创建时的附加存储，编译器可能省略帧分配。ASan 和 TSan 下由运行时
  接管分配函数，仅检查执行和析构。

若要比较通道的逐条接收、先尝试接收和连续消费，可运行独立的
[通道接收与调度测量](../test/forge/benchmark/CHANNEL_MEASUREMENT.txt)。
它固定消息数和缓存容量，分别记录非阻塞接收的命中次数、异步接收后的线程位置、
消费端调度次数和总耗时。

若要比较调度位置和帧释放位置，可运行独立的
[io_task 分配与调度测量](../test/forge/benchmark/MEASUREMENT_PROTOCOL.txt)。
它分别观测同线程、任务内切换线程和转交整个任务三条路径。计时和内存计数分轮执行，
不改变默认分配策略。
