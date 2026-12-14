# Backport 文档索引

| 接口 | 文档 |
| --- | --- |
| indirect、polymorphic | [值语义的间接存储](value-ownership.md) |
| inplace_vector、optional<T&> | [固定容量序列和可选引用](inplace-vector.md) |
| `saturating_*` | [整数饱和运算](saturation-arithmetic.md) |
| function_ref | [非拥有函数引用](function-ref.md) |
| views::concat | [拼接视图](concat.md) |
| views::as_input | [单遍输入视图](as-input.md) |
| hive | [hive](hive.md) |
| execution | [execution](execution.md) |
| simd | [simd](simd.md) |
| linalg | [linalg](linalg.md) |
| dims、aligned_accessor、is_sufficiently_aligned、submdspan、padded layouts、constant_wrapper | [mdspan 扩展](mdspan.md) |

集成方式见[安装与选项](../install-options.md)，探测策略见[native handoff](../native-handoff.md)。

## 现有回移的核对顺序

2026-12-13 从 `bb8bc117` 出发，按 [N5050 的标准源文](https://github.com/cplusplus/draft/tree/n5050/source)
核对 C++26 接口。另查 [Brno 编辑报告](https://github.com/cplusplus/draft/blob/n5054/papers/n5055.md)
和 [Búzios LWG Motion 3](https://github.com/cplusplus/draft/issues/9409)
的[逐项文字](https://github.com/cplusplus/draft/pull/9434)。后者用到的编辑快照为 `2d764407`。
按[版本方针](../roadmap/execution-conformance-ledger.md#búzios-决议与批次-d3a)，
已通过的 LWG 问题按缺陷决议跟进。对后续论文另核适用版本，例如
[P4453R1](https://github.com/cplusplus/draft/pull/9416) 也适用于 C++26。

[原生交接表](../native-handoff.md#工具链原生进度)给出五组配置的 21 项选择。
探针在 [cmake/probes](../../cmake/probes)，[原生交接用例](../../test/native_handoff)
用可控声明区分完整、部分和缺失。组件测试核对实际行为。下面列出本轮优先级和复查入口，
范围限于上表已有设施。C++23 已由主要工具链提供的依赖继续取自宿主。

| 优先级 | 接口与条款 | 复查重点 |
| --- | --- | --- |
| 高 | [可选引用](inplace-vector.md) · `[optional.optional.ref]` | 依据 LWG 4367、4406 检查后备调用、返回类型和引用保持。与宿主的持值主模板分开验证 |
| 高 | [常量包装](mdspan.md) · `[const.wrap.class]` | 按 [P4206R0 的适用版本](https://github.com/cplusplus/papers/issues/2770)和 LWG 4383、4500 核对运算符参与条件，区分旧声明和完整原生 |
| 高 | [SIMD](simd.md) · `[simd.syn]` | 纯 C++26 的 `__cpp_lib_simd` 为 `202603L`。核对 LWG 4385 的迭代器可见性。原生接管与既有回移的后续功能分开验收 |
| 高 | [hive](hive.md) · `[hive.erasure]`、`[hive.overview]` | 检查按值擦除的函数选择、迭代器推导指引和分配器。保持现有稳定性和异常控制 |
| 高 | [发送者](execution.md) · `[exec.getcomplsigs]`、`[exec.connect]` | 先统一静态签名形式和环境类型，再核对连接的结果、约束和异常规格。用显式环境检查 LWG 4568，保留 LWG 4357、4547 的协程对照，见 [CC.1 台账](../roadmap/execution-conformance-ledger.md#cc1-residuals) |
| 高 | [完成位置查询](../roadmap/execution-conformance-ledger.md#d3-剩余工作如何一起验收) · `[exec.snd.expos]` | 按签名、查询、实际交付三者一致验收整批组合。两个等待接口保留现有回退 |
| 中 | [task 与并行调度](../native-handoff.md#execution-的-task-cohort) · `[task.state]` | 扩大已验收的等待组合，核对原生链接及执行。[默认后端与自定义后端](execution.md#选择并行调度后端)分别验证，按最终映像选择 |
| 中 | [固定容量序列](inplace-vector.md)与[单遍](as-input.md)、[拼接](concat.md)视图 | 按 `[inplace.vector.overview]` 核对比较约束，按 `[range.prim.size.hint]` 核对两种视图共用的容量提示 |
| 中 | [饱和运算](saturation-arithmetic.md) · `[numeric.sat]` | 区分旧命名与 C++26 的五个名字，按 LWG 4593 核对显式提供目标类型的用法 |
| 高 | [维度、对齐、布局与切片](mdspan.md) · `[mdspan.sub]` | 分别检查各项依赖和原生让位，按 LWG 4588、4606 核对切片约束。单独检查自定义布局能否参与切片。保留没有基础 `mdspan` 时仍可用的独立功能 |
| 常规 | [间接存储](value-ownership.md)、[函数引用](function-ref.md) | 分别核对 `[indirect]`、`[polymorphic]` 的分配器和移动语义，以及 `[func.wrap.ref]` 的调用与绑定。原生调用特征仍由宿主提供 |
| 常规 | [线性代数](linalg.md) · `[linalg]` | 维持代理输出、数值尺度、策略可用性及已列明的偏差。热路径变动仍须配对测量 |

## 2026-12-14 复核结果

沿用上述 C++26 基线与缺陷决议。下表列出本轮新增的行为对照，原生选择仍由
[交接表](../native-handoff.md#工具链原生进度)单独记录。覆盖的是所列操作，
各组件文档中的其余实现边界继续适用。

| 范围 | 可复查的行为 |
| --- | --- |
| 容器与视图 | [hive 的分配器指针](../../test/hive/compile/test_hive_fancy_api.cpp)、[固定容量序列的单遍赋值](../../test/inplace_vector/inplace_vector_test.cpp)和[拼接视图的常量求值](../../test/ranges_concat/concat_test.cpp)可与带自定义运算符的用户类型组合 |
| 布局与切片 | [带填充布局的转换约束](../../test/submdspan/compile/test_submdspan_api.cpp)和[切片端点的值类别](../../test/submdspan/runtime/test_submdspan.cpp)分别在构造和切片时验证 |
| 数值 | [单独包含 `<simd>`](../../test/simd/compile/test_simd_include.cpp)可获取迭代器函数。[最大绝对值索引](../../test/linalg/runtime/test_linalg_adl_helpers.cpp)只用小于比较，并列时保留首项 |
| 执行库 | [执行库复核](../roadmap/execution-conformance-ledger.md#c26-执行库复核)记录协程适配、内联调度与子操作环境的对照 |
