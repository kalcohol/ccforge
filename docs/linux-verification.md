# Linux 验证与日常开发

完整 Linux 矩阵可以在一台机器上同时跑多个通道。每条通道从同一个已提交版本建立独立副本，使用独立工作目录、构建树、GoogleTest 副本和计时文件。每次容器构建完成后使用该次构建的镜像 ID，其他副本更新同名标签不会切换运行中的工具链。

## 选择验证范围

| 目的 | 建议起点 |
|---|---|
| 检查文档、目录分层或示例登记 | 运行 `scripts/audit-source-style.sh` 和 `scripts/audit-docs-and-examples.sh` |
| 修改一个实现或测试，尽快取得反馈 | 在开发目录中只构建相关目标，用具名 CTest 检查，再补相邻的正反例 |
| 比较 GCC 与 LLVM | 用 `--lanes llvm gcc-exec` 验证 execution，原生让位另选 `gcc16` |
| 交付多项相关改动 | 各自提交，在同一候选上跑共同要求的通道，记录起止提交和实际范围 |
| 标准与扩展分层、配置或模型变化 | 依[验证说明](testing.md)补齐标准独立验证、最低 CMake 版本、平台、链接或模型检查 |

这些选择用于安排先后顺序。专项验收仍按改动范围执行。多个改动若要求分开验收，应各用自己的提交。合并验证后的结果只适用于实际验证的那个版本。新改动落在其他分支或尚未提交时，不会进入运行中的矩阵。

## 同机并行

需要 Linux、Python 3、Git、Podman、已初始化的 `3rdparty/googletest` 和干净的主仓及子模块。以下命令从仓库根执行。

```bash
# Two independent lanes
python3 scripts/verify-linux.py --lanes llvm gcc-exec --workers 2 \
  --build-jobs 8 --fixture-jobs 3 --probe-jobs 4 --prebuild-probes

# All seven lanes on a large build host
python3 scripts/verify-linux.py --workers 7 --build-jobs 16 \
  --fixture-jobs 10 --probe-jobs 12 --prebuild-probes
```

不指定 `--lanes` 时运行 llvm、gcc16、gcc-exec、zig、asan、tsan 和 std。std 调用 `scripts/verify-standard-only.sh llvm`。其中 gcc16 包含完整原生让位、示例和 C++23 子配置。传统入口的 `all` 包含宿主机编译和 gcc16-slim，覆盖范围不同。

| 参数 | 作用与默认值 |
|---|---|
| `--workers` | 同时运行的独立通道数，默认 1 |
| `--build-jobs` | 每条通道主构建的并发数，默认按可用逻辑处理器数除以通道并发数，最少 1 |
| `--fixture-jobs` | 每条通道中带并行标签的独立嵌套测试并发数，默认 4 |
| `--probe-jobs` | 每条通道配置时独立的公开 execution 检查使用的工作进程数，默认 1 |
| `--prebuild-probes` | 主构建同时构建正向编译探针，保留原有逐项 CTest、依赖及构建锁，默认关闭 |
| `--keep` | 通过后保留工作副本。失败时自动保留 |

并发参数按阶段生效。Zig 会为每个编译进程创建工作线程。在容器提供有限的 `pids.max` 时，Zig 通道根据该值和可用 CPU 数量限制构建、配置探针和夹具的并发数。命令行设置的是上限。

嵌套项目仍会启动自己的构建，调大并发前要给内存和磁盘留余量。小主机从两条通道开始。共享源码树中的传统入口继续串行执行。矩阵运行期间不要将启动它的上级工作树再作为另一个容器的 `:Z` 挂载，避免覆盖子副本的私有标签。其他验证使用与它没有父子关系的目录。

收到非零退出码后，脚本停止分派新通道，等已启动的通道结束后返回非零。失败的通道不会自动重跑。独立副本不会继承原工作树的未提交文件或忽略文件。

## 读计时结果

启动时会打印本次结果目录，位于 `build/review` 下。`summary.tsv` 记录两个提交号、通道、开始时间、墙钟耗时和退出码。并发通道的时间不能直接相加。每条通道的 `timing.tsv` 每行依次是 Unix 毫秒、配置名、阶段、start 或 end、退出码、耗时毫秒。最后两列在开始时为 `-`。只有开始记录的阶段尚未完成或已中断。表中 build 为主构建，test 与 fixtures 还可能包含编译和嵌套配置。

```bash
# In the result directory, show completed phases in seconds
awk -F '\t' '$4 == "end" {printf "%-16s %-10s %8.1f s  rc=%s\n", $2,$3,$6/1000,$5}' */timing.tsv
```

在单通道脚本中也可单独设置 `FORGE_TIMING_FILE`、`FORGE_BUILD_JOBS`、`FORGE_FIXTURE_JOBS`、`FORGE_PROBE_JOBS` 及 `FORGE_PREBUILD_PROBES=1`。计时按追加方式写入。每次调用指定单独的普通文件，放在构建脚本会清理的目录之外。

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

Linux 原生 Ninja Debug 配置还可手动设置 `-DFORGE_TEST_PROBE_JOBS=4` 和 `-DFORGE_TEST_PREBUILD_PROBES=ON`。并行配置只对列明的独立公开检查生效。涉及配置决策、额外链接库或链接目录的检查继续同步运行。交叉编译、指定工具链文件或全局编译启动器时，请保留默认的单进程设置。显式启用并行探针会让这些配置报错。验证驱动自身的隔离和失败传播可运行 `python3 -B scripts/test_verify_linux.py`。
