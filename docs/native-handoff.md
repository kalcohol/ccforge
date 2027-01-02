# Native handoff 与无感注入

Forge 的核心设计目标：**当未来标准库原生提供相同能力后，下游升级工具链时无需任何源码修改即可自动切换到原生实现。**

应用通过 `forge.cmake` 选择依赖。只用 `<execution>`、`<simd>`、`<mdspan>` 等标准头时链接
`forge::std`。链接 `forge::forge` 会同时获得标准头和扩展头。
可选的 [`forge::recipes`](../recipes/README.md) 在此基础上增加配方头，不改变标准库探测结论。

`FORGE_ENABLE_EXTENSIONS` 默认取决于源码树或安装前缀中是否有扩展头文件目录。
设为 `OFF` 时只创建标准头 target，不加载扩展模块或运行平台 IO probe。该选项
与语言模式和 force flags 共用一个配置指纹，因此同一次 configure 中重复引入时须一致。

维度与对齐分别按 `DIMS`、`ALIGNED_ACCESSOR` 和 `IS_SUFFICIENTLY_ALIGNED` 探测。
每个名字独立让位。例如 LLVM 19 的 C++26 模式可直接使用原生 `dims`，同时
回移后两项。GCC 16 的 C++26 模式三项均让位。第三项属于 `<memory>`，
不需要基础 `<mdspan>`。这三个决定都没有强制注入开关。

## 工具链原生进度

表中使用 `CMAKE_CXX_STANDARD` 选择语言模式，关闭编译器语言扩展和
`FORGE_ENABLE_EXTENSIONS`，未强制注入。GCC 16.2、LLVM 19.1、Zig、AppleClang 21
和 MSVC 19.52 在 CMake 选择 C++23 时的探测结果相同，合并为一列。
下游项目也应检查实际选择的编译选项。比如该版本的 MSVC 在这组配置下将
`__cplusplus` 报告为 `202400L`。请以应用所用工具链的探测结果为准。

**完整原生**表示通过仓库对这一组接口的探测。**部分原生**也使用工具链自己的声明，
具体表达式是否可用要看该工具链。**回移**表示使用仓库实现，范围及偏差见各组件文档。
探测验证的是选用哪份实现，不能证明它满足整章标准。

| 设施 | 配置输出中的名称 | 五组 C++23 | GCC 16 C++26 | LLVM 19 C++26 | AppleClang 21 C++26 |
| --- | --- | --- | --- | --- | --- |
| [SIMD](backports/simd.md) | `SIMD` | 回移 | 部分原生 | 回移 | 回移 |
| [发送者与接收者](backports/execution.md) | `SENDERS` | 回移 | 回移 | 回移 | 回移 |
| [标准 task](#execution-的-task-cohort) | `TASK` | 回移 | 回移 | 回移 | 回移 |
| 并行调度前端 | `PARALLEL_SCHEDULER` | 回移 | 回移 | 回移 | 回移 |
| 并行调度后端替换接口 | `PARALLEL_SPI` | 回移 | 回移 | 回移 | 回移 |
| [constant_wrapper](backports/mdspan.md) | `CONSTANT_WRAPPER` | 回移 | 部分原生 | 回移 | 回移 |
| [function_ref](backports/function-ref.md) | `FUNCTION_REF` | 回移 | 部分原生 | 回移 | 回移 |
| [饱和运算](backports/saturation-arithmetic.md) | `SATURATION_ARITHMETIC` | 回移 | 完整原生 | 回移 | 回移 |
| [hive](backports/hive.md) | `HIVE` | 回移 | 回移 | 回移 | 回移 |
| [可选引用](backports/inplace-vector.md) | `OPTIONAL_REF` | 回移 | 完整原生 | 回移 | 部分原生 |
| [views::as_input](backports/as-input.md) | `RANGES_AS_INPUT` | 回移 | 部分原生 | 回移 | 回移 |
| [views::indices](backports/indices.md) | `RANGES_INDICES` | 回移 | 完整原生 | 回移 | 完整原生 |
| [views::cache_latest](backports/cache-latest.md) | `RANGES_CACHE_LATEST` | 回移 | 部分原生 | 回移 | 回移 |
| [views::concat](backports/concat.md) | `RANGES_CONCAT` | 回移 | 部分原生 | 回移 | 回移 |
| [inplace_vector](backports/inplace-vector.md) | `INPLACE_VECTOR` | 回移 | 完整原生 | 回移 | 回移 |
| [indirect](backports/value-ownership.md) | `INDIRECT` | 回移 | 部分原生 | 回移 | 回移 |
| [polymorphic](backports/value-ownership.md) | `POLYMORPHIC` | 回移 | 完整原生 | 回移 | 回移 |
| [is_sufficiently_aligned](backports/mdspan.md) | `IS_SUFFICIENTLY_ALIGNED` | 回移 | 完整原生 | 回移 | 完整原生 |
| [dims](backports/mdspan.md) | `DIMS` | 回移 | 完整原生 | 完整原生 | 完整原生 |
| [aligned_accessor](backports/mdspan.md) | `ALIGNED_ACCESSOR` | 回移 | 完整原生 | 回移 | 完整原生 |
| [带填充的布局](backports/mdspan.md) | `MDSPAN_PADDED_LAYOUTS` | 回移 | 部分原生 | 回移 | 回移 |
| [submdspan](backports/mdspan.md) | `SUBMDSPAN` | 回移 | 完整原生 | 回移 | 回移 |
| [linalg](backports/linalg.md) | `LINALG` | 回移 | 回移 | 回移 | 回移 |

- `PARALLEL_SCHEDULER=BACKPORT` 表示有调度前端。最终程序可直接链接
  `forge::std_parallel_scheduler` 选用默认后端，也可[自行提供查询函数](roadmap/execution-conformance-ledger.md#i2a-parallel-frontend-with-a-supplied-backend)。
- GCC 16 在 C++26 下报告 `202603L` 的 `function_ref`，完整接口探测仍只判为部分原生。
  `constant_wrapper`、带填充布局和 `indirect` 也按各自的表达式探测让位。
- 饱和运算检查 P4052 的五个名称。LLVM 19 在 C++26 下只提供 `202311L` 的旧名称，
  因此仍需补齐新名称。回移 `views::as_input` 和 `views::cache_latest` 都需要宿主提供
  C++23 的 `std::ranges::range_adaptor_closure`。

## 三态探测

`forge.cmake` 在项目选定的 C++ 模式下使用 `try_compile()` 检查原生声明和可用性。
声明检查编译静态库，使用检查还会按需要链接程序。

- 完整原生 -> 不注入 backport
- 部分原生（已声明符号但 `__cpp_lib_*` 宏未定义，或 surface 不完整）-> 仍主动让位并 `WARNING`
- 无原生 -> 注入 backport

检测到原生时，`forge.cmake` 会通过 `FORGE_HAS_NATIVE_*` 宏通知 wrapper 头一并退场。部分原生也让位，是为了避免在 `namespace std` 中 on-top 注入造成 ODR 冲突。

`<hive>` 同样采用三态策略：完整与 partial native 均让位，partial 会警告；无原生
声明时才注入 backport。包含 `<hive>` 后 backport 提供 `__cpp_lib_hive >= 202502L`；
不承诺只包含 `<version>` 就能发现该宏。详见 [Hive 说明](backports/hive.md)。

### PARTIAL

`SIMD=PARTIAL` 或 `SENDERS=PARTIAL` 时，警告会指出未通过的完整检查，
并列出部分单项检查未能确认的名字或表达式。即使单项都通过，组合、链接或其他检查仍可能失败。
这些信息复用当前配置的结果，没有列出的操作仍需按应用需要验证。

| 完整检查 | 警告采用的单项检查 | 应用可以再检查什么 |
| --- | --- | --- |
| [`FORGE_SIMD_FULL`](../cmake/probes/ForgeProbeSimd.cmake) | `__cpp_lib_simd`、`basic_vec<float>` 和 `basic_mask` 模板 | 实际元素类型、向量宽度、数学函数和内存访问方式 |
| [`FORGE_SENDERS_FULL`](../cmake/probes/ForgeProbeExecution.cmake) | `__cpp_lib_senders`、`std::execution::just(1)`、`std::get_scheduler_allocator` 及其类型 | 带实际环境的完成签名、调度器和等待调用，编译后还要链接 |

例如，GCC 16.2 验证镜像在 C++26 模式下报告 `SIMD=PARTIAL`，并设置 `FORGE_HAS_NATIVE_SIMD=1`。
这时 `std::simd::reduce` 可以对 `std::simd::vec<float, 4>` 求和，
但 `std::simd::sin` 和 `std::simd::partial_gather_from` 的调用无法编译。
可以将实际用到的调用放在带 `main` 的 `check.cpp` 中，复用应用的编译选项和链接依赖。
只用标准接口时，最小目标可以写成

```cmake
add_executable(check_usage EXCLUDE_FROM_ALL check.cpp)
target_link_libraries(check_usage PRIVATE forge::std)
```

在应用的构建目录运行 `cmake --build . --target check_usage`。
如果缺少需要的操作，换用满足需求的工具链，或在独立目录中验证另一种语言模式。
已有原生声明时保持强制注入关闭，避免重复声明和 ODR 冲突。

## 回归验证口径

Native handoff 的回归应优先看“是否正确让位”和“是否正确注册/不注册对应测试”，不要依赖单个全局 CTest 数量：

- `scripts/verify-native.sh gcc16` 是 native stand-aside 的主线验证：当前固定镜像在
  C++26 要求 `std::simd`、padded mdspan layouts、`std::function_ref` 与
  `std::constant_wrapper` 命中 partial-native 让位分支，并要求
  `std::submdspan` 和 `std::saturating_*` 通过完整原生 probe。随后
  以 C++23 运行 SIMD-only suite，要求 declaration-free `<simd>` 命中 BACKPORT。
  脚本分别匹配这些诊断；FULL probe 覆盖各主要 public sub-surface，不以少数 core
  符号代替完整性证据。
- `native_handoff_probe_surface_{sampled,independent_roots}` 分别模拟 `<numeric>` 只提供当前宏和只在旧宏下声明 `saturating_cast` 两种情况，核对 PARTIAL、配置警告和消费方退位。
- `native_handoff_partial_simd_configure` 使用合成的 incomplete `<simd>` 头验证
  partial-native 分支；`native_handoff_probe_surface_{sampled,independent_roots}`
  进一步让 `<execution>`、`<simd>`、padded mdspan、submdspan 和 linalg 分别只暴露
  “被旧探针采样的表面”或“未被采样的独立 marker/completion/connection/query 根”。每个
  execution 根都有隔离 fixture；两类都必须报告 PARTIAL 并让 wrapper
  stand aside。`native_handoff_senders_complete_configure` 则使用独立维护的、符合当前
  `202506L` 表面形状的 synthetic native `<execution>` / `<stop_token>` fixture，避免
  用 Forge backport 证明自身完整。FULL probe 必须命中 `env<>`、四个当前 protocol
  marker、`get_env` receiver query、`connect`/`start` operation protocol、完整 scheduler concept 所需的
  `schedule`/forward-progress 表面、`get_await_completion_adaptor`、
  `std::get_scheduler_allocator` 对象及其类型，以及对 allocator 环境的实际调用与精确结果类型、stop token、
  transfer/composition、精确 completion/result shape 和 `std::this_thread::sync_wait`，
  并能承载 Forge 自有的 `any_stop_token`。
  按 [`exec.getcomplsigs`](https://eel.is/c++draft/exec.getcomplsigs)，完整探针还会
  在常量求值中调用 `std::execution::get_completion_signatures<S, Env...>()`。
  它核对带环境的调用能回退到单模板实参静态成员，并用只接受指定环境的发送者
  检查 `dependent_sender`、`sender_in` 与查询结果。仅有签名别名或仅能运行期
  查询的实现按部分原生处理。独立声明查询、`dependent_sender` 或
  `dependent_sender_error` 也会触发让位。
  `native_handoff_senders_missing_scheduler_allocator_configure` 验证仅缺少该查询的
  fixture 降为 PARTIAL；仅提供该查询的类型、仅提供对象、或同时提供两者的独立 fixture
  也都必须命中 PARTIAL。
- `scripts/verify-native.sh llvm` / `zig` 覆盖 backport inject path。
- `scripts/verify-native.sh gcc-exec23 gcc-exec` 在 libstdc++ 上分别以 C++23 和 C++26 验证 `std::execution` 回移及依赖它的扩展。
- `scripts/probe-stdexec-feasibility.sh` 只是可选 reference probe。它可以帮助比较 sender/receiver 语义，但 stdexec 使用 `stdexec::` surface，不能证明 Forge `<execution>` 已经完成 native handoff。

改动 `forge.cmake` probe、wrapper guard 或 feature macro 时，至少运行对应的 native stand-aside lane 和 inject-path lane，并检查相关测试/示例的注册形态。
标准声明探针使用 CMake 为当前 `CMAKE_CXX_STANDARD` 与 extensions 模式选择的
compile option，不自行拼接编译器特定的 `-std=` 方言名字。
探针结论属于当前 configure 的全局语言模式；通过 `forge::forge` 或 `forge::std`
接收 Forge 编译要求的 C++ translation unit 必须使用该模式。需要以不同模式直接消费
Forge 时，应使用独立 build tree。

直接 `include(forge.cmake)` 或 `find_package(CCForge CONFIG REQUIRED)` 前，必须显式
设置 `CMAKE_CXX_STANDARD` 为 23 或更新版本；未设置时配置会报告
`CC Forge requires an explicit CMAKE_CXX_STANDARD`。仅调用
`target_compile_features(app PRIVATE cxx_std_26)` 无法指定 Forge probe 的语言模式。
通过 `add_subdirectory` 或 FetchContent 引入源码工程时，工程仍保留 C++23 默认值；
需要其他模式时应在引入前设置 `CMAKE_CXX_STANDARD`。

`FORGE_PROBE_CXX_STANDARD` 记录 probe 请求的标准。`forge::forge` 和 `forge::std`
通过 INTERFACE usage requirement 传递一个轻量的强制包含校验头，随 CMake 的编译要求
传播；语言模式不一致时，在编译阶段报告 `CC Forge language standard mismatch`。
消息包含 consumer 的实际语言阶段、probe 的语言阶段与请求的 `CMAKE_CXX_STANDARD`，
并提示在引入 Forge 前设置该变量、统一 consumer 的 compile features 与 flags。
GCC、Clang、AppleClang 和 Zig 使用 `-include`，MSVC frontend 使用 `/FI`。
安装包在 consumer build tree 重新生成该头，单配置与多配置 generator 使用同一检查。

检查读取 `__cplusplus`，定义了 `_MSVC_LANG` 时优先用后者。语言阶段按实际宏值划分，
包括草案值与 `/std:c++latest`。C++23 之后的值中，小于 `202700L` 的归入 C++26，
从 `202700L` 起归入实验性 C++2d 及以后。这是区分编译模式的约定，不表示
支持 `CMAKE_CXX_STANDARD=29`，也无法识别宏值相同的不同标准库选项。
例如 probe 使用 C++26 时，target 的 `CXX_STANDARD=23` 经自身或传递的
`cxx_std_26` 提升到相同阶段，仍可正常编译。
校验头无需手动包含，不引入声明，也不保留辅助 macro。整个头仅在定义
`__cplusplus` 时生效；即使 generator 将强制包含选项传给混合 target 的 C 源文件，
C translation unit 也不会执行语言检查。

同一次 configure 中，重复引入 Forge 必须使用相同设置。
`CMAKE_REQUIRED_*` 等附加 flags、include / library 列表的未定义与空值视为等价；
`CMAKE_CXX_EXTENSIONS` 仍独立参与比较，因为 GNU 扩展方言可能改变标准库 feature macros。
全局 fingerprint 包含
标准、force flags、runtime / IO 选项及 probe 共用的输入清单，包括编译器、编译与链接
选项、sysroot、deployment target、自定义 try-compile platform variables 和头文件搜索
环境变量等输入，以及解析到的 toolchain、probe source 与头文件内容摘要；
路径不变而文件内容变化也会报告冲突。
相同 fingerprint 直接复用首次配置；不同 fingerprint 会以
`CC Forge configuration changed after first inclusion` 终止，并列出变化的输入及前后值。
该规则也适用于跨目录引入；修改配置后重新运行 CMake 属于新的 configure，仍可正常
重新探测。

partial-native 工具链上，Forge 仍严格让位。依赖该标准 surface 完整实现的 examples
会跳过注册，而不是强行混入 backport；完整原生和无原生声明的 inject path 仍构建这些
examples。

## 库和应用之间的语言要求

如果库的公开头文件需要 Forge，在 `target_link_libraries` 中用 `PUBLIC` 传递相应目标，
纯头文件库用 `INTERFACE`。只有实现文件用到 Forge 时可以选 `PRIVATE`。
例如，`target_link_libraries(codec PRIVATE forge::forge)` 让 `codec` 自身接受检查。
即使 `codec` 是静态库，传给应用的链接依赖也不会因此传递 Forge 的编译选项。
若接口兼容 C++20，应用可以使用 C++20，前提是没有其他路径传来 Forge 编译要求。
应用自身使用 Forge 时应直接链接相应目标。

应用使用已编译的库时，`find_package(CCForge)` 只会为当前构建重新探测。
生成的校验头无法核对已有库当初的编译选项。
如果项目要求多个库和应用请求相同的 C++ 标准，可以用
[兼容接口属性](https://cmake.org/cmake/help/v3.20/prop_tgt/COMPATIBLE_INTERFACE_STRING.html)
让 CMake 在生成时检查这一约定。下面的 `ACME_CXX` 由项目自行命名，
两端都通过 `include(forge.cmake)` 或 `find_package(CCForge)` 获取探测设置。

```cmake
# In each producer, before exporting the library.
set_property(TARGET codec PROPERTY INTERFACE_ACME_CXX "${FORGE_PROBE_CXX_STANDARD}")
set_property(TARGET codec APPEND PROPERTY COMPATIBLE_INTERFACE_STRING ACME_CXX)

# In the consuming project, on the application that links these libraries.
set_property(TARGET app PROPERTY ACME_CXX "${FORGE_PROBE_CXX_STANDARD}")
```

CMake 只比较已设置的值。请求标准相同也不能保证标准库版本、功能开关或 ABI 一致。

## `<execution>` 的 task cohort

`task` 一族（`task`、`task_scheduler`、`with_error`、`__cpp_lib_task`）、`parallel_scheduler`
一族（`parallel_scheduler`、`get_parallel_scheduler`、`__cpp_lib_parallel_scheduler`）以及二者共用的
`parallel_scheduler_replacement` 接口（`receiver_proxy`、`bulk_item_receiver_proxy`、
`parallel_scheduler_backend`、`query_parallel_scheduler_backend`）与 sender core 一起构成一个注入
单元。Forge 对整个单元做一次归属决定。

如果完整 sender 检查未通过，CMake 会先尝试用[一次编译](../cmake/probes/ForgeProbeExecutionMarkers.cmake)
确认这些原生标记均缺失。许多标准库只提供并行算法的执行策略，此时可以省去逐个探测名字的开销。
遇到同名声明、特性宏或无法确认缺失的情况，就继续检查各个名字。重新配置时会再次确认，
包括工具链无法提供头文件依赖信息的情况。

逐项检查 task、parallel 和共享接口时，名字探针使用
using-declaration，不要求完整类型、默认模板实参或定义，所以前向声明也会被看到。名字和特性宏的
探针以及 sender core 的各个痕迹探针只编译、不链接可执行文件：声明存在而其运行时要到最终程序才提供时，声明仍然会被看到，Forge
不会因为一次链接失败就在工具链的名字上注入。和其他探针一样，它们在 shadow include root 加入之前
运行，只看到原生头。

每次 configure 报告四个组件的状态，包括`SENDERS`、`TASK`、`PARALLEL_SCHEDULER` 和 `PARALLEL_SPI`。

| 原生证据 | 选择 | 报告 |
|---|---|---|
| 没有 core、task、parallel 或接口的任何痕迹 | 注入 core、task 与 parallel scheduler 前端及替换接口。默认后端由最终程序选择 | `SENDERS=BACKPORT`、`TASK=BACKPORT`、`PARALLEL_SCHEDULER=BACKPORT`、`PARALLEL_SPI=BACKPORT` |
| 只有不完整的 core | 警告并让位，`namespace std` 归工具链所有，不注入 | `SENDERS=PARTIAL`、`TASK=UNAVAILABLE` |
| 只有完整的 core | 使用原生 core，说明缺少 `task`、`task_scheduler`、`with_error`；Forge 不在原生 core 上补 task | `SENDERS=COMPLETE`、`TASK=UNAVAILABLE` |
| 只有 task 的名字或特性宏，没有 core | 警告 task cohort 不完整并让位，不注入；工具链的宏保持原值 | `SENDERS=PARTIAL`、`TASK=PARTIAL` |
| 只有共享接口的名字（例如前向声明的 `receiver_proxy`） | 警告接口名归工具链所有并让位，不声明第二套接口 | `SENDERS=PARTIAL`、`PARALLEL_SPI=PARTIAL` |
| 只有 `parallel_scheduler` 一族的名字或特性宏 | 警告并让位，不注入，不提供后端 | `SENDERS=PARTIAL`、`PARALLEL_SCHEDULER=PARTIAL` |
| 完整 core 加不完整的 task | 警告并指出缺失的部分；`std::execution::task` 在这里不可通过 Forge 使用 | `SENDERS=COMPLETE`、`TASK=PARTIAL` |
| 完整 core 加完整的 task | 两者都用原生 | `SENDERS=COMPLETE`、`TASK=COMPLETE` |

上表中 `SENDERS=PARTIAL` 的各行都定义 `FORGE_HAS_NATIVE_SENDERS=1` 和
`FORGE_NATIVE_SENDERS_COMPLETE=0`。`FORGE_HAS_NATIVE_SENDERS` 的含义是“wrapper 整体让位”，不是
“有可用的原生 senders”：在只有 task 宏、只有接口名或只有 parallel 痕迹的几行里，工具链可能一个
sender 声明都没有，`std::execution::just` 之类的名字并不存在。需要判断原生 senders 是否可用时，
看 `FORGE_NATIVE_SENDERS_COMPLETE == 1`。

core 的完整探针同样必须链接成可执行文件：“完整”指可用并且可链接。完整 task 的探针只在 core
完整时运行，分两步，两步都必须链接成可执行文件（即使工具链文件把
try-compile 设成静态库），声明了却链接不上的 task 按不完整处理。第一步编译一个实际的 coroutine
（`co_return`、带类型的 `co_yield`、默认别名、右值 `connect` 与 `start`），经公开查询取得
completion signatures 并按集合比较 value、所配置的 error 和 stopped，再用非 `std::allocator` 的
allocator 构造 `task_scheduler`，做两种相等比较并连接和启动 `schedule` 的结果。
按 [`exec.task.scheduler`](https://eel.is/c++draft/exec.task.scheduler)，
该发送者在不可停止的环境中只有 `set_value_t()`，在可停止的环境中还应有
`set_stopped_t()`。探针对两组签名分别检查，允许不同的排列顺序。
第二步用一个只能由 scheduler allocator 构造的
start scheduler 实例化 `start`（[task.state]/4）；该 scheduler 与它的 schedule sender 对 value
completion scheduler 的回答一致。只有 scheduler 与默认构造两级的旧 task 在第二步失败，诊断会指出
这一点。

原生 core 完整时，配置分别报告 `SENDERS_PLAIN_WAIT` 和 `TASK_PLAIN_WAIT`。
两组都编译并链接 `sync_wait` 和 `sync_wait_with_variant` 的实际调用，各有独立对照。

- sender 对照明确回答 `set_value_t` 的完成域，被测程序去掉同一 sender 的属性。
- 原生 task 完整时，task 对照把协程返回的 `task<int>` 放进适配器。适配器转发完成签名和连接，
  补充值完成域。被测程序直接等待同一个协程的返回值。

每组对照通过后，原样调用两个 wait 都通过记为 `ACCEPTED`，否则记为 `REJECTED` 并告警。
某组对照不通过则该组为 `UNKNOWN`。缺少完整 task 时第二组也为 `UNKNOWN`。
结果只说明这次调用能否编译并链接，不能单独证明拒绝的原因。观察不改变 `SENDERS`、`TASK`
或 `FORGE_NATIVE_SENDERS_COMPLETE`，也不会触发注入。按 [exec.sync.wait]/4 字面实现的库
可能拒绝无值完成域的 sender，详见 [Wait portability](backports/execution.md#wait-portability)。

完整 core 旁一旦出现并行调度的名字或宏，探测会独立于 task 检查调度器、代理、三个
虚函数、两个查询入口以及原生策略可用时的两种 bulk 调用。声明完整时会报告
`PARALLEL_SURFACE=DECLARED`，再用调用方的链接配置实际引用两个查询入口。
`PARALLEL_LINK=PASSED` 时，前端与替换接口都报告 `COMPLETE`。声明不完整
（`PARALLEL_SURFACE=INCOMPLETE`）或链接失败（`PARALLEL_LINK=FAILED`）时，
有原生痕迹的组件报告 `PARTIAL` 并警告，其余报告 `UNAVAILABLE`。这些情况下
Forge 都让位，组件目标仅传递 `forge::std` 的使用要求。

注入前端后，`<execution>` 定义 `FORGE_HAS_STD_PARALLEL_SCHEDULER=1`。CMake
另行检查线程设施能否链接。在 `forge::std_parallel_scheduler` 上查询属性
`FORGE_HAS_STD_PARALLEL_SCHEDULER_DEFAULT` 可判断能否选用 Forge 默认后端。
若线程设施无法链接，自带后端的程序仍能使用前端，直接选用默认后端的目标会在生成时收到
`forge::std_parallel_scheduler_requires_std_thread` 诊断。所有模式都保留工具链原有的标准特性宏。

配置时只编译和链接探针。完整原生 task 另有 `native_handoff_task_runtime` 消费程序，
用 `inline_scheduler` 检查一次调度、正常返回和带类型的错误各完成一次。
交叉编译时保留编译链接检查，跳过本机运行。

这组决定作为 `forge::std` 的 target property 发布，在任何能看到该 target 的目录里读取：

```cmake
get_target_property(has_std_task forge::std FORGE_HAS_STD_TASK)
get_target_property(has_native_task forge::std FORGE_HAS_NATIVE_TASK)
```

`FORGE_HAS_STD_TASK` 仅在 Forge 注入 task backport 且配置的语言模式支持 coroutine
（`__cpp_impl_coroutine >= 201902L`）时为真。没有 coroutine 时，即使报告 `TASK=BACKPORT`，
这个 property 也为假。`FORGE_HAS_NATIVE_TASK` 单独表示原生 task 完整。直接 `include(forge.cmake)`
或 `find_package` 时同名的普通变量也可用；经 `add_subdirectory` 或 FetchContent 引入时普通变量
留在 Forge 自己的目录作用域里，父项目必须读 property。需要判断任一路 task 是否可用时，检查这两个
property 的逻辑或。

单配置生成器使用 `CMAKE_BUILD_TYPE` 对应的编译标志检查 coroutine。多配置生成器的 property
只有一个值，反映 `CMAKE_TRY_COMPILE_CONFIGURATION` 指定的配置。未设置时使用生成器的
`try_compile` 默认配置。需要按配置判断 backport 能力时，应直接检查头文件宏。

包含 `<execution>` 后，同名的 `FORGE_HAS_STD_TASK` 能力宏只由启用了 coroutine 的 task backport
头文件定义。Forge 对完整或部分原生实现让位时都不定义它，也不改动工具链的特性宏。

同一构建目录重新配置时，原生 core、task 和两个等待观察沿用[探针缓存规则](#重新配置与探针缓存)。
程序检查不复用成功链接的结论。就地更新标准库或链接依赖后应主动重新配置。

**同一链接映像内的归属必须一致。** 这组设施包含带虚函数的 replacement 接口和类型擦除的
scheduler。原生实现与 Forge backport 的同名类型布局和 vtable 不保证相同，内联函数的符号也可能
重名。把一部分 translation unit 用原生 `<execution>` 编译、另一部分用 Forge backport 编译，再链接
进同一个映像，可能产生符号冲突或者 proxy/vtable 布局不一致，属于 ODR 违规。Forge 只保证一个链接
映像内所有 translation unit 归属一致时的行为；跨映像混用、混合标准模式的归属不在保证之内。

回归由 `native_handoff_task_family_*` 覆盖：合成的原生头经公开的 `forge.cmake` 入口，在 C++23 和
C++26 下各配置一次，语言模式由各 fixture 自己决定，与外层构建的模式无关；四个名字以 `_sequence` 结尾的用例
各自在同一个 build tree 内依次切换多个 fixture：`toolchain_sequence`、`synthetic_sequence` 和
`task_sequence` 每一步都改变探针输入，检查指纹随之变化、回到同一 fixture 时指纹复原；
`control_sequence` 另含一组在相同路径上就地修改模拟库的步骤，检查指纹不变而“完整”结论仍然跟着
改变。`schedule_signatures` 分别控制两种停止环境和调度的运行时链接。
`subdirectory` 经 `add_subdirectory` 引入并从父项目读取 property。
完整的合成 task 和 `forge_as_native` 对照都复用上述消费程序。
这些 fixture 不在 MSVC 上注册。

## Force flags（诊断开关）

以下开关仅用于诊断 backport 本身：

- `FORGE_FORCE_SIMD_BACKPORT`
- `FORGE_FORCE_HIVE_BACKPORT`
- `FORGE_FORCE_SENDERS_BACKPORT`
- `FORGE_FORCE_CONSTANT_WRAPPER_BACKPORT`
- `FORGE_FORCE_MDSPAN_PADDED_LAYOUTS_BACKPORT`
- `FORGE_FORCE_SUBMDSPAN_BACKPORT`
- `FORGE_FORCE_LINALG_BACKPORT`

这些开关会要求 wrapper 走 backport guard，但不会移除标准库已经声明的同名实体。
因此它们只在 declaration-free 的语言模式 / 标准库组合上可靠；partial-native 或
complete-native 工具链可能直接因 `namespace std` 重定义而编译失败，也可能形成 ODR
风险。它们不是 partial-native 的兼容逃生通道，更不能作为 production 配置。遇到
partial native 时，应等待工具链补全，或选择尚未暴露这些声明的语言模式。

## 注入方式

Forge backport 满足以下要素：

- **标准入口不变**：下游继续使用 `#include <execution>`、`#include <linalg>` 等标准头名
- **命名空间不变**：API 以 `std::` / `std::execution::` / `std::linalg::` 形式出现
- **API 形状优先对齐标准**：公开接口跟随工作草案，具体偏差见对应特性章节
- **自动开关（三态让位）**：完整原生和部分原生均让位，无原生才注入 backport

至少有一个标准 backport 需要注入时，`forge.cmake` 才将 `backport/` 前置到
include path。与标准同名的包装头（如 `backport/linalg`）先包含可用的原生标准库头，
再按探测结果注入实现。全部让位时，include path 不含该目录。
`forge::forge` 始终提供 `<forge/unique_resource.hpp>` 等扩展头。
非 MSVC 的 `native_handoff_probe_surface_no_shadow_root` 用合成原生头覆盖全部让位
的分支，并通过普通编译探测验证扩展头可用且 backport 目录未暴露。
`native_handoff_probe_surface_no_shadow_root_no_mdspan` 还验证缺少可用的基础
`<mdspan>` 时的消费方式。消费者包含 `<forge/unique_resource.hpp>`，在合成的 `<linalg>` 与
`<mdspan>` 头可被找到且实际包含会报错的条件下，检查 `FORGE_NO_BASE_MDSPAN` 已传播到
消费者，并确认 backport include root 仍不可见。

受支持的消费方式是链接 `forge::std` / `forge::forge`（或使用安装包导出的同名
target），让 `forge.cmake` 的探针宏与 include path 一起传播。仅手工添加
`-I backport` 不属于兼容契约：在已有 partial/native 声明的工具链上，缺少
`FORGE_HAS_NATIVE_*` 决策宏可能产生重定义。`dims`、`aligned_accessor`、padded layouts、
`submdspan` 和 `linalg` 还依赖工具链先提供可用的 C++23 base `<mdspan>`；没有该 foundation 时 CMake 会把这些
依赖面报告为 `UNAVAILABLE`，不会声称已注入。

标准入口保持无后缀头名；`forge::` 扩展入口保持 `.hpp` 头名。这是有意边界：
extensionless 头只模拟标准库入口，项目扩展不伪装成标准库头。

> 注意：向 `namespace std` 注入声明/定义在严格意义上属于未定义行为。这是 backport 为达成“无感切换”的工程性权衡，通过“仅在工具链缺失该特性时启用”来降低风险面。

## 重新配置与探针缓存

用同一构建目录再次配置时，Forge 用两层指纹判断能否沿用结果。外层包含工具链、语言版本、选项、环境、探针源码和直接包含的候选文件。对支持的本机编译器，内层在配置时重新预处理各探针的依赖副本。GCC 和 Clang 输出依赖文件，MSVC 使用 `/sourceDependencies`。指纹覆盖编译器这次实际选择的直接和传递头文件路径、内容以及预处理结果。即使只改动传递头文件的注释也会重新探测。换一个更靠前的同名头文件、新增缺失的头文件或改变 `__has_include` 的分支，同样可以使旧结果失效。

依赖副本用条件包含和标记代替会提前中断扫描的指令。对需要 `<hive>`、`<mdspan>`、`<simd>`、`<linalg>` 或 `<inplace_vector>` 的探针，若活跃分支中必需的头文件缺失，本次配置可以直接判定该探针失败。仅查 `<version>` 或兼容空头的声明检查仍独立执行。实际编译检查沿用原有源码和编译选项。

源码和安装包使用相同的失效规则。探针通过 [`try_compile` 的 `OUTPUT_VARIABLE`](https://cmake.org/cmake/help/v3.20/command/try_compile.html)
取得当次编译日志。只有依赖记录齐全且诊断明确指向探针源码中的语言拒绝时才复用否定结论，
例如静态断言失败、找不到成员或没有匹配的重载。无法识别的诊断、临时资源错误和链接失败会重试。
程序可用性检查会重新链接，避免忽略原路径上的库文件更新。

依赖扫描在每次适用的配置中运行，冷、热配置都支付预处理和读取依赖的成本。
它限于能够还原编译规则的单配置 Ninja、Unix Makefiles 和 NMake Makefiles。
启用位置独立代码、编译启动器、多配置生成器、交叉编译或带链接项的线程目标时，
以及搜索路径、编译选项或导入目标要求无法还原时，Forge 回退到外层指纹。
MSVC 的 `CL` 或 `_CL_` 非空时也走这条路径。两个环境变量分别计入外层指纹，
单独更改或清空其中一个都会触发重新试编译。更新到包含这两项的指纹后，
已有构建目录会在首次重新配置时重新探测。
外层指纹、探针源码、结果变量和试编译目标类型都未变化时，可沿用上一次的成功结果。
这个路径不缓存拒绝，也不按缺头短路。程序可用性检查仍会重新链接。

设置 `CMAKE_TOOLCHAIN_FILE` 时，脚本能通过试编译工程的目录属性改变头文件搜索或编译选项。
这时总是重新试编译，避免沿用外层指纹看不到的结果。已开始的依赖扫描如果失败，
本次也会重新试编译。替换标准库头文件后应主动重新配置。仅凭外层指纹无法发现全部
间接头文件、条件包含或启动器内部的变化。

编译器路径和版本参与指纹，编译器文件内容不参与。原地替换编译器，或回退时改变了
指纹未覆盖的输入，请新建构建目录，或删除构建目录里的 `CMakeCache.txt` 后重新配置。
