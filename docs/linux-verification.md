# Linux 验证与日常开发

完整 Linux 矩阵可以在一台机器上同时跑多个通道。每条通道从同一个已提交版本建立独立副本，使用独立工作目录、构建树、GoogleTest 副本和计时文件。每次容器构建完成后使用该次构建的镜像 ID，其他副本更新同名标签不会切换运行中的工具链。

## 选择验证范围

| 目的 | 建议起点 |
|---|---|
| 检查文档、目录分层或示例登记 | 运行 `scripts/audit-source-style.sh` 和 `scripts/audit-docs-and-examples.sh` |
| 修改一个实现或测试，尽快取得反馈 | 在开发目录中只构建相关目标，用具名 CTest 检查，再补相邻的正反例 |
| 调整 SIMD 或 `submdspan` 编译检查、工作进程或结果回传 | 先跑[编译检查预检](#编译检查预检) |
| 比较 GCC 与 LLVM | 用 `--lanes llvm gcc-exec` 验证 C++26 执行库，原生让位另选 `gcc16` |
| 检查最低语言模式下的优化构建 | 用 `--lanes gcc-exec23` 运行 C++23 执行库与 Forge 扩展测试，保留断言 |
| 标准与扩展分层、配置或模型变化 | 依[验证说明](testing.md)补齐标准独立验证、最低 CMake 版本、平台、链接或模型检查 |

矩阵只验证启动时的提交。多项改动需要相同的验证时，可以先逐项运行相关目标，再对包含所有改动的提交运行完整矩阵。

## 执行库定向预检

改动适配器约束、完成位置或 `bulk` 时，先用工作树中的源码做一次小范围检查。需要
GoogleTest 子模块。从下面三条命令中选择需要的工具链，同一份工作树内依次运行。

```bash
scripts/verify-native.sh preflight-llvm
scripts/verify-native.sh preflight-gcc16
scripts/verify-native.sh preflight-zig
```

[独立测试工程](../test/execution/preflight/CMakeLists.txt)编译并运行
`adaptor_conformance`，另运行 `bulk`、`bulk_d1`、`bulk_routing`、
`adaptor_completion_sites` 和 `nested_completion_sites`。策略对象与正式工程使用同一组
原生探测，运行 `execution_native_policy_gate`，并在实验策略可用时运行
`execution_bulk_routing_experimental`。LLVM 和 GCC 16 使用 C++26，前者还要求 libc++ 实验策略模式，
后者要求默认模式可用。Zig 使用 C++23，缺少实验库时显式跳过该模式。

容器每次从干净的预检目录开始。使用本地编译器时可保留构建目录，增量重编。

```bash
cmake -S test/execution/preflight -B build/dev-execution -G Ninja -DCMAKE_CXX_STANDARD=23
cmake --build build/dev-execution
ctest --test-dir build/dev-execution --no-tests=error --output-on-failure
```

此工程只检查执行库回移。检测到宿主已有完整或部分原生 sender 时，配置会停止。
定向检查没有覆盖完整工程的配置反例、其他测试和平台。合入前仍按变更范围运行正式验证。

## 编译检查预检

修改测试配置时，可以先在 LLVM 容器里比较 `simd` 和 `submdspan` 的两种配置方式。
需要 GoogleTest 子模块，在仓库根目录运行。

```bash
scripts/verify-native.sh preflight-probes
```

脚本先运行 [`submdspan` 配置自测](../test/submdspan/verify_test_gates.cmake)，
覆盖原生能力组合、预期编译结果和调用方取得的返回值。通过后以 C++26、Ninja Debug
配置两个独立的空目录。先为每组启用多个工作进程，再按默认串行配置，比较具名探测结果
和 CTest 登记名称。两组都必须实际分配并行工作。

此预检的并行配置默认用两个工作进程。可用 `FORGE_PROBE_JOBS=4 scripts/verify-native.sh preflight-probes`
调整，并发数至少为 2。普通通道仍默认串行。预检只配置测试工程，不构建测试程序，
也不加入 `all` 或完整矩阵。失败时保留日志中标出的构建目录。合入前仍须按改动范围完成相关验证。

## 同机并行

需要 Linux、Python 3、Git、Podman、已初始化的 `3rdparty/googletest` 和干净的主仓及子模块。以下命令从仓库根执行。

```bash
# Two independent lanes
python3 scripts/verify-linux.py --lanes llvm gcc-exec --workers 2 \
  --build-jobs 8 --fixture-jobs 3 --probe-jobs 4 --prebuild-probes

# All eight lanes, at most three at a time
python3 scripts/verify-linux.py --workers 3 --build-jobs 10 \
  --fixture-jobs 4 --probe-jobs 6 --prebuild-probes
```

不指定 `--lanes` 时运行 llvm、gcc16、gcc-exec、gcc-exec23、zig、asan、tsan 和 std。std 调用 `scripts/verify-standard-only.sh llvm`。其中 gcc16 包含完整原生让位、示例和 C++23 SIMD 子配置。传统入口的 `all` 包含宿主机编译和 gcc16-slim，覆盖范围不同。

| 参数 | 作用与默认值 |
|---|---|
| `--workers` | 同时运行的独立通道数，默认 1 |
| `--build-jobs` | 每条通道主构建的并发数，默认按可用逻辑处理器数除以通道并发数，最少 1 |
| `--fixture-jobs` | 每条通道中带并行标签的独立嵌套测试并发数，默认 4 |
| `--probe-jobs` | 每条通道配置时供独立编译检查使用的工作进程数，默认 1 |
| `--prebuild-probes` | 主构建同时构建正向编译探针，保留原有逐项 CTest、依赖及构建锁，默认关闭 |
| `--keep` | 通过后保留工作副本。失败时自动保留 |

`--probe-jobs` 只并行执行互不依赖的编译检查。执行策略的检查如果只依赖
`Threads::Threads`，且 CMake 确认线程功能来自 libc、该目标不携带任何使用要求，
就能交给工作进程。需要额外的线程选项、TBB 或其他链接依赖时，仍在原配置进程中检查。

任务族的下游测试在注入回移实现时，可以用一次编译同时确认多个名称可见及特性宏的状态。
联合检查未通过时会逐项编译。必须确认名称不可见时，始终单独编译相应表达式。
每次切换模拟标准库后都会重新检查，各个下游工程不共享探测结果。

并发参数按阶段生效。Zig 会为每个编译进程创建工作线程。在容器提供有限的 `pids.max` 时，Zig 通道根据该值和可用 CPU 数量限制构建、配置探针和夹具的并发数。CTest 单独构建的目标也受此限制。多个夹具同时运行时，每个嵌套构建按并发数分摊可用作业数，最少一个。

嵌套项目会启动自己的构建。例如三个通道各跑四个夹具时，可能同时配置十二个子项目。先用一到两个通道测量，再逐项提高并发数。若配置或夹具耗时明显上升，先减少并发通道和夹具数。多套矩阵共用一台机器时，要合计它们的负载。

共享源码树中的传统入口继续串行执行。矩阵运行期间不要将启动它的上级工作树再作为另一个容器的 `:Z` 挂载，避免覆盖子副本的私有标签。其他验证使用与它没有父子关系的目录。

收到非零退出码后，脚本停止分派新通道，等已启动的通道结束后返回非零。失败的通道不会自动重跑。独立副本不会继承原工作树的未提交文件或忽略文件。

## 分给两台 Linux 主机

如果有两台空闲主机，可以把运行大量嵌套工程的通道放在一台，把标准独立检查、执行库和检测器放在另一台。
两边使用同一提交和对应的 GoogleTest 子模块。每台机器分别按可用内存和处理器数设置并发数。

下面的示例使用 util-linux 的 `flock`。同一用户在一台机器的不同副本里沿用相同的本地锁文件，
让每次完整验证独占该用户预留的机器资源。锁只协调采用这一约定的启动命令，单次验证内部仍可并行。
`-n` 在已有验证运行时立即返回非零，此时没有启动新验证。若未设置 `XDG_RUNTIME_DIR`，
请改用本机上该用户独有的可写目录，放在源码树之外。

```bash
# Host A
flock -n "${XDG_RUNTIME_DIR:?}/ccforge-linux.lock" \
  python3 scripts/verify-linux.py --lanes gcc16 llvm zig --workers 3 \
  --build-jobs 8 --fixture-jobs 4 --probe-jobs 6 --prebuild-probes

# Host B
flock -n "${XDG_RUNTIME_DIR:?}/ccforge-linux.lock" \
  python3 scripts/verify-linux.py --lanes std asan tsan gcc-exec gcc-exec23 --workers 5 \
  --build-jobs 8 --fixture-jobs 4 --probe-jobs 6 --prebuild-probes
```

两条命令各自返回成功后，核对两个 `summary.tsv` 的 `head` 和 `googletest` 均与预期一致，
八个通道各有一行且 `rc` 全为零。一个进程停止分派不会停止另一台机器的进程。保留各自的结果目录，
比较整轮耗时时把起跑时间差也算进去。

## 读计时结果

启动时会打印本次结果目录，位于 `build/review` 下。`summary.tsv` 记录两个提交号、通道、开始时间、墙钟耗时和退出码。并发通道的时间不能直接相加。每条通道的 `timing.tsv` 每行依次是 Unix 毫秒、配置名、阶段、start 或 end、退出码、耗时毫秒。最后两列在开始时为 `-`。只有开始记录的阶段尚未完成或已中断。表中 build 为主构建，test 与 fixtures 还可能包含编译和嵌套配置。

```bash
# In the result directory, show completed phases in seconds
awk -F '\t' '$4 == "end" {printf "%-16s %-10s %8.1f s  rc=%s\n", $2,$3,$6/1000,$5}' */timing.tsv
```

在单通道脚本中也可单独设置 `FORGE_TIMING_FILE`、`FORGE_BUILD_JOBS`、`FORGE_FIXTURE_JOBS`、`FORGE_PROBE_JOBS` 及 `FORGE_PREBUILD_PROBES=1`。计时按追加方式写入。每次调用指定单独的普通文件，放在构建脚本会清理的目录之外。

### 选择要调整的并发数

先看最后结束的通道，再看它在哪个阶段花的时间最多。若几条通道交替领先，比较从首条启动到末条结束的时间。
用各自 `timing.tsv` 中的起止时刻检查有几条通道同时构建。通道数乘以 `--build-jobs`
只是主构建的并发上限。若构建错峰，可以在同一提交、同一组通道上试调作业数，
同时核对其余通道是否因为争用而延长。跨主机比较优先使用每组的持续时间，合算起止时间前先检查时钟偏差。

| 较慢的阶段 | 单独调整 | 同时观察 |
|---|---|---|
| `configure` | `--probe-jobs` | 独立编译检查的数量和耗时。增加进程不会加快决定后续配置的串行探测 |
| `build` | `--build-jobs` | 编译器峰值内存。试用 `--prebuild-probes` 时合计构建和常规测试的时间 |
| `fixtures` | `--fixture-jobs` | 最慢的嵌套项目、所有子构建的总内存和剩余时限 |

只修改原生交接测试时，可在已启用 `FORGE_TEST_ENABLE_NATIVE_HANDOFF` 和扩展的构建树中单独运行独立项目。
下面的命令保留每项原有的超时设置。常规组中的运行时检查仍需在正式验证中执行。

```bash
ctest --test-dir build/llvm -L '^forge_fixture_parallel$' -j 4 --no-tests=error --output-on-failure
```

调度器交接测试（如 `native_handoff_parallel_native_cxx26`）会在同一构建目录里依次更换模拟厂商库，
检查先前的探测结果能否正确更新。并行运行时以整个 CTest 测试项为单位，保留项内的切换顺序。
若某一项接近时限，可用 `ctest -R` 单独运行该项，对照各步的 `*-configure.log` 和其他通道的 `timing.tsv`。
如果最慢的几步恰好与其他通道的配置或构建重叠，先试调 `--workers` 或将这些通道错开运行。
`--fixture-jobs` 限制每条通道内同时运行的夹具数。调低它时，其他通道仍可同时配置和构建。

做冷启动对照时，每次使用相同提交、工具链和配置参数的新构建目录。只改变一个并发数，
交换先后次序再测，确认两边运行的测试集合相同。复用同一构建目录适合调试增量修改。

## 增量开发与可选编译缓存

有宿主工具链时，保留同一个 Ninja 构建目录。首次配置之后可以只构建正在修改的目标。下面的命令需要可用的 LLVM 或 GCC 工具链、Ninja 和 ccache。未安装 ccache 时去掉最后一项配置参数。

```bash
cmake -S . -B build/dev -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON \
  -DCMAKE_PROJECT_CCForge_INCLUDE="$PWD/scripts/dev-ccache.cmake"
cmake --build build/dev --target test_unique_resource
ctest --test-dir build/dev -R '^unique_resource_runtime$' --no-tests=error --output-on-failure
```

[开发缓存](../scripts/dev-ccache.cmake)在配置结束时给构建目标加编译启动器，保留已有的目标启动器。它按编译器内容和预处理结果检查复用条件。配置探针和原生头依赖扫描仍按原流程运行。保持 Debug 构建路径稳定，跨目录不保证命中。完整验收入口不启用这个脚本。

Linux 原生 Ninja Debug 配置还可手动设置 `-DFORGE_TEST_PROBE_JOBS=4` 和 `-DFORGE_TEST_PREBUILD_PROBES=ON`。并行配置只对独立的公开编译检查生效。执行库按源文件清单选择。`simd`、`submdspan`、`function_ref`、`mdspan_alignment`、`linalg` 和 `forge` 只并行核对预期成功或失败的断言。各目录依次使用同一份并发预算，在目录结束前收齐结果。标准层和扩展层的工作进程分别使用各自的头文件搜索路径。涉及配置决策、额外链接库或链接目录的检查继续同步运行。交叉编译、指定工具链文件或全局编译启动器时，请保留默认的单进程设置。显式启用并行探针会让这些配置报错。验证驱动自身的隔离和失败传播可运行 `python3 -B scripts/test_verify_linux.py`。

AppleClang 对应的设置见 [macOS SSH 验证](testing.md#macos-ssh-验证)。
