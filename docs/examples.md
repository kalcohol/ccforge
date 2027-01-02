# CC Forge 示例索引

[标准执行库](#标准执行库) · [容器与数值](#容器与数值) · [Forge 工具](#forge-工具) ·
[调度与任务](#调度与任务) · [类型擦除](#类型擦除) · [字节流与协程](#字节流与协程) · [系统 IO](#系统-io)

[可直接复用的配方](#可直接复用的配方)也有单独的调用示例。

## 跑通第一个示例

在仓库根目录运行以下命令。只构建示例时可关闭测试，跳过 GoogleTest。
单配置生成器下，`execution_example` 会打印 `11`。

```bash
cmake -S . -B build/examples -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_EXAMPLES=ON -DFORGE_BUILD_TESTS=OFF
cmake --build build/examples --target execution_example
./build/examples/example/execution_example
```

若工具链只提供部分原生 sender，可先运行 [`forge_scope_exit`](../example/forge/forge_scope_exit_example.cpp)，
将构建命令和程序路径中的目标名替换为 `forge_scope_exit` 即可，预期输出 `Accepted 42`。
多配置生成器可在构建时加 `--config Release`，从 `build/examples/example/Release/` 运行对应程序。

要用 CTest 核对结果，在另一个构建目录同时启用示例和测试。

```bash
git submodule update --init --depth 1 -- 3rdparty/googletest
cmake -S . -B build/smoke -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_EXAMPLES=ON -DFORGE_BUILD_TESTS=ON
cmake --build build/smoke --target execution_example
ctest --test-dir build/smoke -R '^example_execution_example_smoke$' --output-on-failure
```

用 `ctest --test-dir build/smoke -N -R '^example_.*_smoke$'` 列出本配置注册的示例。
多配置生成器给构建和 CTest 分别加 `--config Release` 和 `-C Release`。
[注册规则](../example/CMakeLists.txt)只为生成的目标添加测试。
指定了 `SKIP77` 的程序返回 77 时，CTest 标为跳过。例如 Linux 能编译 io_uring 示例，
运行环境却可能不支持创建上下文。更多选项见[测试说明](testing.md)。

## 运行实践程序

同时启用扩展、运行时、示例和测试，并且 sender 可用时，可单独运行 `example/practice/` 下的程序。

```bash
cmake --build build/smoke --target forge_practice_programs
ctest --test-dir build/smoke -L '^forge_practice$' --no-tests=error --output-on-failure
```

这组检查包括二进制文件统计和订阅者停机。多重网格与 Cholesky 分解还需要
`mdspan`、`submdspan` 和 `linalg`，分块底片扫描还需要 SIMD。
具体构建条件见下表。只有工具链支持的程序才会构建和登记。

## 如何看构建条件

第一列是传给 `--target` 的名字，点击可读源码。最后一列可直接用于 CTest 的 `-R`。

- 标准示例链接 `forge::std`。表中的 `SENDERS`、`HIVE` 等对应[原生探测](native-handoff.md)的功能名。
  满足依赖后，原生实现完整或已启用对应回移时构建，部分原生时省略。
  诊断用的 `FORGE_FORCE_*_BACKPORT` 会覆盖此判断，
  在已有原生声明时可能导致冲突。标有 `mdspan` 的目标还要能包含系统的 `<mdspan>`。
- 所有 `forge_` 目标都链接 `forge::forge`，需要 `FORGE_ENABLE_EXTENSIONS=ON`。
  “扩展”表示无额外 CMake 开关。用到 sender 或协程的源码仍需相应的语言和库支持。
- “运行时”表示 `FORGE_ENABLE_FORGE_RUNTIME=ON`，“资源策略”还需
  `FORGE_ENABLE_FORGE_RESOURCE_POLICY=ON`。这两个选项默认开启。
  后端名称表示还需对应的平台探测通过，详见[安装与选项](install-options.md)。

## 标准执行库

默认并行调度器的示例还需直接链接 `forge::std_parallel_scheduler`。
若由程序提供后端，参见[替换示例与链接方式](backports/execution.md#选择并行调度后端)。

从 `just` 和 `then` 开始，接着看如何[组合 sender、选择调度器和管理作用域](backports/execution.md)。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`execution_example`](../example/execution/execution_example.cpp) | 用 `just` 送入 10，`then` 加一，从 `sync_wait` 的结果中取出 11 | SENDERS | `example_execution_example_smoke` |
| [`execution_let`](../example/execution/execution_let_example.cpp) | 用 `let_value` 返回下一个 sender，将 7 乘以 3 后得到 21 | SENDERS | `example_execution_let_smoke` |
| [`execution_lookup`](../example/execution/execution_lookup_example.cpp) | 用 `when_all_with_variant` 同时保留两次查询各自的缓存视图或带版本号的回源结果 | SENDERS | `example_execution_lookup_smoke` |
| [`execution_combinators_example`](../example/execution/execution_combinators_example.cpp) | 用 `when_all` 一次取得整数和浮点数，再用 `spawn` 和 `join` 等待无返回值的工作 | SENDERS | `example_execution_combinators_example_smoke` |
| [`execution_schedulers`](../example/execution/execution_schedulers_example.cpp) | 先原地执行，再用 `starts_on` 把任务交给另一线程的 `run_loop` | SENDERS | `example_execution_schedulers_smoke` |
| [`execution_on`](../example/execution/execution_on_example.cpp) | 用两个事件循环核对 `on` 的两种形式，观察临时切换调度器后在哪个线程继续 | SENDERS | `example_execution_on_smoke` |
| [`execution_affine`](../example/execution/execution_affine_example.cpp) | 让接收者提供起始调度器，用 `affine` 把计算结果交回指定线程 | SENDERS | `example_execution_affine_smoke` |
| [`execution_scope`](../example/execution/execution_scope_example.cpp) | 向 `simple_counting_scope` 提交任务，关闭入口，在 `join` 完成后检查任务标志 | SENDERS | `example_execution_scope_smoke` |
| [`execution_spawn_future`](../example/execution/execution_spawn_future_example.cpp) | 在同一作用域调用 `spawn` 和 `spawn_future`，取回 42 后等待整个作用域 | SENDERS | `example_execution_spawn_future_smoke` |
| [`execution_stop_token`](../example/execution/execution_stop_token_example.cpp) | 注册 `inplace_stop_callback`，请求停止并检查令牌状态与回调 | SENDERS | `example_execution_stop_token_smoke` |
| [`execution_unstoppable`](../example/execution/execution_unstoppable_example.cpp) | 把已请求停止的令牌写入环境，对照 `unstoppable` 内外读到的停止状态 | SENDERS | `example_execution_unstoppable_smoke` |
| [`execution_coro`](../example/execution/execution_coro_example.cpp) | 为自定义协程的 promise 引入 `with_awaitable_senders`，直接 `co_await` 得到 42 | SENDERS | `example_execution_coro_smoke` |
| [`execution_parallel_scheduler`](../example/execution/execution_parallel_scheduler_example.cpp) | 用默认后端调度两个批次，以 `when_all` 汇合求和结果 | `forge::std_parallel_scheduler` 的 `FORGE_HAS_STD_PARALLEL_SCHEDULER_DEFAULT` 为真 | `example_execution_parallel_scheduler_smoke` |
| [`execution_task`](../example/execution/execution_task_example.cpp) | 在标准 `task` 中等待商品小计并返回含运费的订单总额 | `FORGE_HAS_STD_TASK` 或 `FORGE_HAS_NATIVE_TASK` | `example_execution_task_smoke` |

## 容器与数值

### 值、引用和范围

[固定容量与可选引用](backports/inplace-vector.md) · [间接存储](backports/value-ownership.md) ·
[函数引用](backports/function-ref.md) · [范围拼接](backports/concat.md) ·
[单遍输入](backports/as-input.md) · [索引范围](backports/indices.md) · [缓存当前元素](backports/cache-latest.md) · [饱和算术](backports/saturation-arithmetic.md)

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`function_ref`](../example/utilities/function_ref_example.cpp) | 借用捕获局部变量的回调，统计超过阈值的读数 | `FUNCTION_REF` 完整原生或已注入回移 | `example_function_ref_smoke` |
| [`indirect`](../example/utilities/indirect_example.cpp) | 复制文档后独立修改草稿的排版设置 | `INDIRECT` 完整原生或已注入回移 | `example_indirect_smoke` |
| [`inplace_vector`](../example/containers/inplace_vector_example.cpp) | 通过 `try_push_back` 的返回值校准读数并处理批次已满的情况 | `INPLACE_VECTOR` 完整原生或已注入回移 | `example_inplace_vector_smoke` |
| [`optional_ref`](../example/utilities/optional_ref_example.cpp) | 按品名获取库存引用，改绑到另一件商品并更新数量 | `OPTIONAL_REF` 完整原生或已注入回移 | `example_optional_ref_smoke` |
| [`polymorphic`](../example/utilities/polymorphic_example.cpp) | 复制派生类套餐，分别按席位数计算费用 | `POLYMORPHIC` 完整原生或已注入回移 | `example_polymorphic_smoke` |
| [`ranges_as_input`](../example/containers/ranges_as_input_example.cpp) | 把数组视作单遍输入，逐笔计算最高余额 | `RANGES_AS_INPUT` 完整原生或已注入回移 | `example_ranges_as_input_smoke` |
| [`ranges_indices`](../example/containers/ranges_indices_example.cpp) | 比较对应位置的两组读数并统计增量 | `RANGES_INDICES` 完整原生或已注入回移 | `example_ranges_indices_smoke` |
| [`ranges_cache_latest`](../example/containers/ranges_cache_latest_example.cpp) | 解析读数字段，过滤后复用当前记录的结果 | `RANGES_CACHE_LATEST` 完整原生或已注入回移 | `example_ranges_cache_latest_smoke` |
| [`ranges_concat`](../example/containers/ranges_concat_example.cpp) | 拼接早晚两组读数，通过视图修正第二组的首个元素 | `RANGES_CONCAT` 完整原生或已注入回移 | `example_ranges_concat_smoke` |
| [`saturation_arithmetic`](../example/numerics/saturation_arithmetic_example.cpp) | 调节亮度时将结果限制在通道的取值范围内 | `SATURATION_ARITHMETIC` 完整原生或已注入回移 | `example_saturation_arithmetic_smoke` |

### 保存和回收对象

[`std::hive` 的失效规则](backports/hive.md#失效与稳定性)解释哪些操作后可以继续用旧指针和迭代器。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`hive_example`](../example/containers/hive_example.cpp) | 删除 20 后插入 40，验证指向 30 的迭代器仍然有效。遍历顺序不保证等于插入顺序 | HIVE | `example_hive_example_smoke` |
| [`hive_stable_handles`](../example/containers/hive_stable_handles_example.cpp) | 逐帧生成和清除短寿命粒子，核对长期保留的发射器指针与迭代器 | HIVE | `example_hive_stable_handles_smoke` |
| [`hive_get_iterator`](../example/containers/hive_get_iterator_example.cpp) | 用 `get_iterator` 从仍存活的对象指针恢复迭代器，再按回调记录删除对象 | HIVE | `example_hive_get_iterator_smoke` |
| [`hive_capacity_limits`](../example/containers/hive_capacity_limits_example.cpp) | 用 `reserve` 应对连接高峰，回收空块，`reshape` 后重新遍历并核对连接编号 | HIVE | `example_hive_capacity_limits_smoke` |
| [`hive_sort_unique`](../example/containers/hive_sort_unique_example.cpp) | 删除无效读数，按传感器和时间排序，再用 `unique` 去掉相邻重复项 | HIVE | `example_hive_sort_unique_smoke` |
| [`hive_splice`](../example/containers/hive_splice_example.cpp) | 合并两个结果集后继续使用原指针，并检查块容量不兼容时两边均保持原状 | HIVE | `example_hive_splice_smoke` |

### 编译期常量与多维视图

[常量包装与布局](backports/mdspan.md)介绍静态维度、步长和切片时布局的保留条件。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`constant_wrapper_example`](../example/utilities/constant_wrapper_example.cpp) | 用 `std::cw` 计算元素数、调用函数和取下标，静态检查结果仍是常量包装类型 | CONSTANT_WRAPPER | `example_constant_wrapper_example_smoke` |
| [`submdspan_example`](../example/numerics/submdspan_example.cpp) | 取行、列、矩形和隔行切片，再逐平面清零三维网格边界，留下 8 个内部单元 | SUBMDSPAN＋mdspan | `example_submdspan_example_smoke` |
| [`padded_mdspan_layout_example`](../example/numerics/padded_mdspan_layout_example.cpp) | 比较左右填充布局中同一元素的偏移，并用 `submdspan` 验证完整切片保留左填充布局 | MDSPAN_PADDED_LAYOUTS＋mdspan | `example_padded_mdspan_layout_example_smoke` |

### 向量与矩阵

[`simd`](backports/simd.md) 的 `simd_complete_example` 使用回移版本的拼写，
标为 `NATIVE_INCOMPATIBLE`，正常配置仅在注入 SIMD 回移时生成。
[`linalg`](backports/linalg.md) 的点积示例可以独立于 SIMD 示例构建。
`linalg_residual` 同时使用 `<linalg>` 和 `<simd>`。若其中一项仅有[部分原生支持](native-handoff.md)，
CMake 会跳过该目标。下游仍可按需检查自己用到的向量构造、乘法和归约等表达式。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`simd_example`](../example/numerics/simd_example.cpp) | 逐项相加两个四元素向量，用 `reduce_count` 统计左侧较大的两个位置 | SIMD | `example_simd_example_smoke` |
| [`simd_scanline_example`](../example/numerics/simd_scanline_example.cpp) | 将带行填充的 RGB 数据转为灰度，每次最多交付两个达到阈值的像素位置，暂停后从上次的位置继续 | SIMD | `example_simd_scanline_example_smoke` |
| [`simd_complete_example`](../example/numerics/simd_complete_example.cpp) | 读写不足一个向量的尾部，转换元素类型，用掩码计数、倒序排列并拆分再拼接向量 | SIMD 回移 | `example_simd_complete_example_smoke` |
| [`linalg_simd_example`](../example/numerics/linalg_simd_example.cpp) | 用一组数和对应的倒数做点积，再验证向量 (3, 4, 0, 0) 的二范数为 5 | LINALG＋mdspan | `example_linalg_simd_example_smoke` |
| [`linalg_residual`](../example/numerics/linalg_residual_example.cpp) | 用矩阵向量乘法预测 2、4、7 个观测值，按四个一组计算残差平方和，尾组补零并用整数结果核对 | LINALG＋SIMD＋mdspan | `example_linalg_residual_smoke` |
| [`linalg_level2`](../example/numerics/linalg_level2_example.cpp) | 用 `matrix_vector_product` 将 3×3 矩阵乘以列向量，得到 (8, 6, 17) | LINALG＋mdspan | `example_linalg_level2_smoke` |
| [`linalg_level3`](../example/numerics/linalg_level3_example.cpp) | 用 `matrix_product` 将 3×3 矩阵右乘单位矩阵，逐项核对输出 | LINALG＋mdspan | `example_linalg_level3_smoke` |
| [`linalg_views`](../example/numerics/linalg_views_example.cpp) | 把原矩阵的 `scaled` 和 `transposed` 视图分别乘以同一向量，比较结果 | LINALG＋mdspan | `example_linalg_views_smoke` |

## Forge 工具

先选[同步清理与共享状态工具](forge-utilities.md)，或用[执行扩展](forge-utilities.md#execution-工具)共享一次计算的结果。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_scope_exit`](../example/forge/forge_scope_exit_example.cpp) | 整数解析成功后调用 `release()`，遇到 `7x` 则在提前返回时撤销追加 | 扩展 | `example_forge_scope_exit_smoke` |
| [`forge_synchronized`](../example/forge/forge_synchronized_example.cpp) | 两个线程用 `with_lock` 更新进度，一次复制两个字段后在锁外打印快照 | 扩展 | `example_forge_synchronized_smoke` |
| [`forge_unique_resource_example`](../example/forge/forge_unique_resource_example.cpp) | 用 `make_unique_resource_checked` 跳过无效句柄，用自定义清理函数关闭一组临时文件 | 扩展 | `example_forge_unique_resource_example_smoke` |
| [`forge_execution_combinators_example`](../example/forge/forge_execution_combinators_example.cpp) | 两次读取 `split` 缓存的 200。有原生执行策略对象时，再用 `forge::bulk` 串行累加索引 | SENDERS | `example_forge_execution_combinators_example_smoke` |

## 调度与任务

### 选择执行位置

[调度与上下文](forge-utilities.md#调度与上下文)列出线程的所有者和各个上下文的关闭行为。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_thread_pool`](../example/forge/forge_thread_pool_example.cpp) | 把任务提交给双线程池，比较线程 ID 确认任务在工作线程运行 | 运行时 | `example_forge_thread_pool_smoke` |
| [`forge_single_thread_context`](../example/forge/forge_single_thread_context_example.cpp) | 连续调度两次，检查两次返回的线程 ID 相同 | 运行时 | `example_forge_single_thread_context_smoke` |
| [`forge_system_context`](../example/forge/forge_system_context_example.cpp) | 用 `system_context::get()` 取得共享上下文并在任务中查询线程数 | 运行时 | `example_forge_system_context_smoke` |
| [`forge_timer_context`](../example/forge/forge_timer_context_example.cpp) | 用独立定时器的 `schedule_after` 等待一次 1 毫秒的延迟 | 运行时 | `example_forge_timer_context_smoke` |
| [`forge_timed_batch`](../example/forge/forge_timed_batch_example.cpp) | 样本满三条或首条已等五毫秒时交付，区分正常结束与停止时的余项 | 运行时＋SENDERS | `example_forge_timed_batch_smoke` |
| [`forge_read_at`](../example/forge/forge_read_at_example.cpp) | 为固定偏移的缓存页读取设置次数和截止时间，有部分进度时直接交还调用方 | 运行时＋SENDERS | `example_forge_read_at_smoke` |
| [`forge_runtime_context`](../example/forge/forge_runtime_context_example.cpp) | 从同一上下文取得 CPU 调度器和定时器，先计算 42，再等待定时任务 | 运行时 | `example_forge_runtime_context_smoke` |
| [`forge_strand`](../example/forge/forge_strand_example.cpp) | 在双线程池上用 `start_detached` 提交两个写操作，等待 `strand` 并核对写入顺序 | 运行时 | `example_forge_strand_smoke` |

### 实践中的并行计算

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_film_scan`](../example/practice/forge_film_scan_example.cpp) | 将灰度负片反相并顺时针旋转 90°，每次核对一批完整的输出行 | 运行时＋SENDERS＋mdspan＋SUBMDSPAN＋SIMD＋LINALG | `example_forge_film_scan_smoke` |
| [`forge_mg`](../example/practice/forge_mg_example.cpp) | 在三维周期网格上分别用串行和双线程计算，核对四次 V 循环后的残差 | 运行时＋SENDERS＋mdspan＋SUBMDSPAN＋LINALG | `example_forge_mg_smoke` |
| [`forge_cholesky`](../example/practice/forge_cholesky_example.cpp) | 将正定矩阵按 3、3、2 分块，原地分解并核对下三角因子 | 运行时＋SENDERS＋mdspan＋SUBMDSPAN＋LINALG | `example_forge_cholesky_smoke` |

`forge_film_scan` 处理按行对齐的 29 × 13 图像。两个任务各自处理互不重叠的图块，
在小块内用 SIMD 反相并颠倒行序，再用 `linalg::copy` 将行主序图块写入列主序视图，完成转置。
`when_all` 返回后才能交出这些输出行。示例每次都按原图坐标独立验算像素，并检查行尾填充和待写区域。

`forge_mg` 在求解前为每种分辨率分配残差和修正量网格，四次 V 循环复用这些存储。
每次递归用 `span` 把余下的层传给下一步，用 `mdspan` 访问本层数据。
从最粗层开始，每层都先覆盖上一轮的修正量。对边长至少为 16 的网格，双线程版本沿 z 轴
把输出分成两块，每块只写自己的内部点。`when_all` 等两块都算完，才用 `submdspan`
取出边界平面，用 `linalg::copy` 更新周期边界。更小的网格直接在调用线程上计算。

直接运行 `forge_mg` 会选择 S 级（32³），运行 `forge_mg W` 可验算 W 级（128³）。
程序离线运行，分别检查两次求解的残差均方根与参考值的相对误差是否在 `1e-8` 以内。
算法见 [NAS Parallel Benchmarks 的 MG 说明](https://www.nas.nasa.gov/assets/nas/pdf/techreports/1994/rnr-94-007.pdf#page=16)，
参考值取自 [NPB 3.4.4](https://www.nas.nasa.gov/assets/npb/NPB3.4.4.tar.gz)。
示例只校验数值结果，不提供基准计时。

`forge_cholesky` 从已知下三角矩阵 `L` 构造 `A = L Lᵀ`。每一轮先在调用线程分解对角块，
再把下方的块行交替分给两个任务，求解当前块列。两个任务的写入区域互不重叠。
调用线程在池外用 `std::this_thread::sync_wait` 等待 `when_all`，随后两路只读已完成的块列，
按相同的行分工更新右下方矩阵的下三角。第二次汇合后才开始下一轮。

示例离线检查 8×8 矩阵的分块结果与串行结果相同，下三角等于 `L`，上三角保持原值。
这组小整数可精确计算，一般浮点输入需要另选误差界。程序还验证尾块出现非正主元和线程池
停止接纳时的返回值。分解失败时，已写入的块不会回滚。

### 有界流水线与停机

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_sample_log`](../example/practice/forge_sample_log_example.cpp) | 在读取线程与统计线程之间传递可变长度的记录块 | 运行时＋SENDERS＋协程 | `example_forge_sample_log_smoke` |
| [`forge_subscribers`](../example/practice/forge_subscribers_example.cpp) | 让快、慢两个订阅者分别排队，核对正常排空和期限到达时的交付 | 运行时＋SENDERS＋协程 | `example_forge_subscribers_smoke` |

`forge_sample_log` 不带参数时执行自检。运行 `forge_sample_log samples.bin` 可读取文件。
每块以一个字节表示样本数（1 至 255），随后每个字节是一项百分比（0 至 100）。
例如十六进制字节 `03 19 64 19` 表示 25、100、25，输出 `25 2` 和 `100 1` 两行。
先读块长，再申请额度并读取样本，正常到达文件末尾才输出统计结果。
文件读取在专用线程上同步完成，停止请求无法打断正在阻塞的读取，输入应为有限文件。
通道最多排队两块，信号量另将读取中、
已排队和统计中的样本总量限制在 255 字节，不计容器开销和流的内部缓冲。

`forge_subscribers` 用容量为零的通道模拟等待对端接收的写操作。
每位订阅者可以保留一个在途发送和两个排队位置。
慢订阅者排满时，快订阅者仍能接收下一条。停止接纳后，示例分别让对端读完和让期限立即到达，
核对七条已接纳消息里实际交付了几条。定时任务在写入组之外运行，因此可以在等待排空时请求停止。

### 管理任务和请求

[运行时契约](forge-runtime.md)区分关闭、停止和等待。
[实践手册](forge-cookbook.md)说明如何限制并发和安排清理。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_task`](../example/forge/forge_task_example.cpp) | 在 `forge::task<int>` 中 `co_return`，从调用方通过 `sync_wait` 取回 42 | 运行时 | `example_forge_task_smoke` |
| [`forge_async_scope`](../example/forge/forge_async_scope_example.cpp) | 用 `spawn` 在池中启动任务，等待计数更新并确认 `close` 后拒绝提交 | 运行时 | `example_forge_async_scope_smoke` |
| [`forge_channel`](../example/forge/forge_channel_example.cpp) | 向容量为 2 的通道发送并取出 7，验证关闭空通道后接收以 stopped 完成 | 运行时 | `example_forge_channel_smoke` |
| [`forge_resource_context`](../example/forge/forge_resource_context_example.cpp) | 让上下文持有工作任务，从命令通道读取 6，向事件通道回送 7 | 运行时 | `example_forge_resource_context_smoke` |
| [`forge_graceful_shutdown`](../example/forge/forge_graceful_shutdown_example.cpp) | 对比服务处理完已接收请求再关闭和立即请求停止，检查两种路径都拒绝新请求 | 运行时 | `example_forge_graceful_shutdown_smoke` |
| [`forge_async_semaphore`](../example/forge/forge_async_semaphore_example.cpp) | 三个任务共享 8192 字节额度，先取得加权凭证再分配缓冲区，累计处理 12288 字节 | 运行时 | `example_forge_async_semaphore_smoke` |
| [`forge_async_drain`](../example/forge/forge_async_drain_example.cpp) | 用 `when_all` 等待生产者和受 `unstoppable` 保护的 `join`，在单线程池排空子任务后核对总量 | 运行时 | `example_forge_async_drain_smoke` |
| [`forge_resource_policy`](../example/forge/forge_resource_policy_example.cpp) | 从固定缓冲区建立线程安全的 PMR 资源，供线程池和通道共享 | 资源策略 | `example_forge_resource_policy_smoke` |
| [`forge_bounded_pipeline`](../example/forge/forge_bounded_pipeline_example.cpp) | 单个工作线程用协程接收命令，切到 `strand` 依次写入翻倍结果，关闭通道后排空 | 资源策略 | `example_forge_bounded_pipeline_smoke` |

## 类型擦除

[工具参考](forge-utilities.md#类型擦除)和[`erased_sender` 的限制](forge-erased-sender-design.md)说明每种包装保留哪些操作与完成签名。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_any_scheduler`](../example/forge/forge_any_scheduler_example.cpp) | 把线程池调度器装入 `any_scheduler`，通过 `schedule` 运行返回 7 的任务 | 运行时 | `example_forge_any_scheduler_smoke` |
| [`forge_any_receiver`](../example/forge/forge_any_receiver_example.cpp) | 把自定义接收者装入 `any_receiver_of`，通过 `set_value` 把 7 写回调用方 | 运行时 | `example_forge_any_receiver_smoke` |
| [`forge_any_sender`](../example/forge/forge_any_sender_example.cpp) | 用 `any_sender_of` 保存具体的计算管线，再调用包装对象的 `sync_wait()` 取出 42 | 运行时 | `example_forge_any_sender_smoke` |
| [`forge_type_erased_boundary`](../example/forge/forge_type_erased_boundary_example.cpp) | 插件函数接收 `any_scheduler`，返回声明了值、错误与停止签名的 `erased_sender` | 运行时 | `example_forge_type_erased_boundary_smoke` |

## 字节流与协程

这些示例在 `FORGE_ENABLE_FORGE_IO=OFF` 时也会生成。
按需包含[字节流和协程头文件](forge-io.md#纯-byte-vocabulary)。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_byte_vocabulary`](../example/forge/forge_byte_vocabulary_example.cpp) | 用 `buffer_copy` 将 `forge` 复制到借用缓冲区，从 `io_result` 解出错误码和字节数 | 扩展 | `example_forge_byte_vocabulary_smoke` |
| [`forge_memory_stream`](../example/forge/forge_memory_stream_example.cpp) | 先读一个长度字节，再循环拼出两段到达的 `hello`，把载荷写入内存流 | 扩展 | `example_forge_memory_stream_smoke` |
| [`forge_stream_erasure`](../example/forge/forge_stream_erasure_example.cpp) | 借用读写流，通过 `read_exactly` 读满长度和载荷，再用 `write_all` 写回 | 扩展 | `example_forge_stream_erasure_smoke` |
| [`forge_line_protocol`](../example/forge/forge_line_protocol_example.cpp) | 用长度上限为 32 的 `read_until` 读取分段的 `PING`，写出一行 `PONG` | 扩展 | `example_forge_line_protocol_smoke` |
| [`forge_owned_async_stream`](../example/forge/forge_owned_async_stream_example.cpp) | 把流移入 `owning_any_async_read_stream`，由[独立的协议实现](../example/forge/forge_owned_async_stream_protocol.cc)分块读到 EOF | 扩展 | `example_forge_owned_async_stream_smoke` |
| [`forge_coro_io`](../example/forge/forge_coro_io_example.cpp) | 通过 `as_sender` 传入环境，在协程内核对执行器、已停止的令牌和内存资源 | 扩展 | `example_forge_coro_io_smoke` |
| [`forge_coro_interop`](../example/forge/forge_coro_interop_example.cpp) | 在 `io_task` 内等待 sender，计算帧长后把任务转回 sender 并擦除类型 | 扩展 | `example_forge_coro_interop_smoke` |
| [`forge_coro_executor_hop`](../example/forge/forge_coro_executor_hop_example.cpp) | 从 `this_io_env()` 取出执行器，显式调度并比较挂起前后的线程 ID | 扩展 | `example_forge_coro_executor_hop_smoke` |
| [`forge_timer_await`](../example/forge/forge_timer_await_example.cpp) | 等待 `async_sleep_for`，再从定时器线程切到环境指定的线程池 | 扩展 | `example_forge_timer_await_smoke` |
| [`forge_coro_combinator`](../example/forge/forge_coro_combinator_example.cpp) | 用 `when_all_results` 组合两次操作，检查 EOF 和写入错误下保留的部分进度 | 扩展 | `example_forge_coro_combinator_smoke` |
| [`forge_coro_timeout`](../example/forge/forge_coro_timeout_example.cpp) | 用 `with_timeout` 分别等待立即读取和延迟读取，核对完成方及超时错误 | 扩展 | `example_forge_coro_timeout_smoke` |
| [`forge_coro_line_pipeline`](../example/forge/forge_coro_line_pipeline_example.cpp) | 读取分段请求，在 CPU 线程池解析 `PING`，切到 `strand` 更新状态并写回 `PONG` | 扩展 | `example_forge_coro_line_pipeline_smoke` |

## 系统 IO

[`forge::io::context`](forge-io.md) 在 Linux 上使用 epoll，在 macOS 上使用 kqueue，在 Windows 上使用 IOCP。
[macOS 后端](forge-io.md#macos-本地流)只接受已连接的非阻塞本地流套接字。
`io_uring_context` 独立探测，还受 `FORGE_ENABLE_FORGE_IO_URING` 控制。
前两个协程目标只需扩展和 epoll，其余目标还需运行时示例开关。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_context_await`](../example/forge/forge_context_await_example.cpp) | 在协程中等待管道写入和可读通知，再用 `read` 取回 5 个字节 | epoll | `example_forge_context_await_smoke` |
| [`forge_context_cancel`](../example/forge/forge_context_cancel_example.cpp) | 对已挂起的可读等待请求停止，检查接收者收到 `set_stopped` | epoll | `example_forge_context_cancel_smoke` |
| [`forge_io_readiness`](../example/forge/forge_io_readiness_example.cpp) | 等待非阻塞管道的 `readable` 通知，再自行读取并核对字符 | 运行时＋epoll | `example_forge_io_readiness_smoke` |
| [`forge_io_read_write`](../example/forge/forge_io_read_write_example.cpp) | 把借用的 `span` 交给异步读写操作，检查管道两端的字节数与内容 | 运行时＋epoll | `example_forge_io_read_write_smoke` |
| [`forge_io_batch`](../example/forge/forge_io_batch_example.cpp) | 从管道分批读取双字节采样值，在工作线程求和并区分短末批和截断记录 | 运行时＋SENDERS＋epoll | `example_forge_io_batch_smoke` |
| [`forge_io_timeout`](../example/forge/forge_io_timeout_example.cpp) | 用计时器限制挂起的管道读取，排空后确认到期时已读走的字节 | 运行时＋SENDERS＋epoll | `example_forge_io_timeout_smoke` |
| [`forge_io_half_close`](../example/forge/forge_io_half_close_example.cpp) | 用写半关闭标记请求结束，对端读到 EOF 后通过同一连接回复 | 运行时＋（epoll 或 kqueue） | `example_forge_io_half_close_smoke` |
| [`forge_io_shared_reads`](../example/forge/forge_io_shared_reads_example.cpp) | 保持一条连接挂起，逐次回收另一条连接的限时读操作 | 运行时＋SENDERS＋（epoll 或 kqueue） | `example_forge_io_shared_reads_smoke` |
| [`forge_io_write_drain`](../example/forge/forge_io_write_drain_example.cpp) | 让对端暂停读取，核对取消、超时和恢复写入后的实际进度 | 运行时＋SENDERS＋（epoll 或 kqueue） | `example_forge_io_write_drain_smoke` |
| [`forge_io_pipeline`](../example/forge/forge_io_pipeline_example.cpp) | 管道可读后用 `continues_on` 切到 `strand`，读出一个字符并发到通道 | 运行时＋epoll | `example_forge_io_pipeline_smoke` |
| [`forge_io_typed_error`](../example/forge/forge_io_typed_error_example.cpp) | 将无效描述符的就绪操作装入 `erased_sender`，通过 `wait_result` 读取 `invalid_handle` | 运行时＋epoll | `example_forge_io_typed_error_smoke` |
| [`forge_io_iocp`](../example/forge/forge_io_iocp_example.cpp) | 通过 Windows 命名管道执行重叠读写，核对 `forge` 这 5 个字节 | 运行时＋IOCP | `example_forge_io_iocp_smoke` |
| [`forge_io_uring_read_write`](../example/forge/forge_io_uring_read_write_example.cpp) | 用 PMR 分配协程帧，在 `io_uring_context` 中依次等待读写并核对回传内容 | 运行时＋io_uring | `example_forge_io_uring_read_write_smoke` |

## 可直接复用的配方

配方头文件各自独立，示例可以组合多个配方。链接 `forge::recipes` 或复制其中一个头文件，
详见[配方用法和取舍](../recipes/README.md)。执行类配方需要运行时示例开关和 sender 支持。
行协议和预读窗口使用内存流，可关闭所有系统 IO 后端。

| CMake 目标与源码 | 示例做了什么 | 构建条件 | CTest 冒烟测试 |
| --- | --- | --- | --- |
| [`forge_recipe_async_drain`](../example/recipes/forge_recipe_async_drain_example.cpp) | 等待生产者派发的任务排空，再读取合计 | 配方＋运行时＋SENDERS | `example_forge_recipe_async_drain_smoke` |
| [`forge_recipe_async_flush`](../example/recipes/forge_recipe_async_flush_example.cpp) | 等待日志记录写入缓冲，再在工作线程刷写，同时保留请求结果和已写字节数 | 配方＋运行时＋SENDERS | `example_forge_recipe_async_flush_smoke` |
| [`forge_recipe_batch_import`](../example/recipes/forge_recipe_batch_import_example.cpp) | 按批次暂存输入，成功后提交，停止或失败时仍归还暂存区 | 配方＋运行时＋SENDERS | `example_forge_recipe_batch_import_smoke` |
| [`forge_recipe_bounded_pipeline`](../example/recipes/forge_recipe_bounded_pipeline_example.cpp) | 用一个工作线程和容量为 1 的队列按顺序处理输入 | 配方＋运行时＋SENDERS | `example_forge_recipe_bounded_pipeline_smoke` |
| [`forge_recipe_bounded_unordered`](../example/recipes/forge_recipe_bounded_unordered_example.cpp) | 限制未消费的任务数，先处理已经完成的结果 | 配方＋运行时＋SENDERS | `example_forge_recipe_bounded_unordered_smoke` |
| [`forge_recipe_borrowed_rows`](../example/recipes/forge_recipe_borrowed_rows_example.cpp) | 在读取下一行前保存当前行，分别验证读到末尾和提前停止 | 配方＋运行时＋SENDERS | `example_forge_recipe_borrowed_rows_smoke` |
| [`forge_recipe_ordered`](../example/recipes/forge_recipe_ordered_example.cpp) | 并发计算订单行小计，每批到齐后按输入顺序发布，限制待排结果的数量 | 配方＋运行时＋SENDERS | `example_forge_recipe_ordered_smoke` |
| [`forge_recipe_window`](../example/recipes/forge_recipe_window_example.cpp) | 按页码交付渲染结果，每发布一页就可补入一页，最多两页尚未发布 | 配方＋运行时＋SENDERS | `example_forge_recipe_window_smoke` |
| [`forge_recipe_frame16`](../example/recipes/forge_recipe_frame16_example.cpp) | 在同一预读窗口中区分二进制正文、空帧与 EOF | 配方 | `example_forge_recipe_frame16_smoke` |
| [`forge_recipe_dispatch`](../example/recipes/forge_recipe_dispatch_example.cpp) | 让工作线程借用完整消息，按结果编号回收缓冲区 | 配方＋运行时＋SENDERS | `example_forge_recipe_dispatch_smoke` |
| [`forge_recipe_socket_frames`](../example/recipes/forge_recipe_socket_frames_example.cpp) | 从本地套接字预读二进制帧，按实际长度复制给有界并发任务 | 配方＋运行时＋SENDERS＋（epoll 或 kqueue） | `example_forge_recipe_socket_frames_smoke` |
| [`forge_recipe_chat`](../example/recipes/forge_recipe_chat_example.cpp) | 向两个本地客户端广播消息，隔离慢端积压，关闭时分别排空 | 配方＋运行时＋SENDERS＋（epoll 或 kqueue） | `example_forge_recipe_chat_smoke` |
| [`forge_recipe_line_protocol`](../example/recipes/forge_recipe_line_protocol_example.cpp) | 把分段收到的 PING 读成一行，回复 PONG | 配方 | `example_forge_recipe_line_protocol_smoke` |
| [`forge_recipe_read_ahead`](../example/recipes/forge_recipe_read_ahead_example.cpp) | 保留命令行之后预读到的正文 | 配方 | `example_forge_recipe_read_ahead_smoke` |
