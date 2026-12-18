# CC Forge 文档

[English](../README.md) · [简体中文](../README.zh-CN.md) · [日本語](../README.ja.md)

## 从这里开始

1. **先运行一个示例。** 按[示例索引](examples.md)构建 `execution_example`，确认输出为 `11`。
   只运行示例可以关闭测试，无需 GoogleTest。
2. **接入自己的工程。** 在引入 Forge 前设置 `CMAKE_CXX_STANDARD`，至少为 23。
   只用 `<execution>` 等标准头文件时链接 `forge::std`。还需要 `<forge/*.hpp>` 时链接 `forge::forge`。
   [最小工程](../README.zh-CN.md#接入自己的工程)和[安装与选项](install-options.md)分别说明用法和打包方式。
3. **按任务选组件。** [Forge 实践手册](forge-cookbook.md)从工作队列、会话关闭、资源分配、
   协程和协议处理等场景出发，给出对应源码与注意事项。
4. **复用一段完整流程。** [配方](../recipes/README.md)把异步排空、有界流水线和按行读写做成独立头文件。
   可选用 `forge::recipes`，也可以只复制一个头文件，在项目内修改策略。

若某个示例没有生成，先对照[构建条件](examples.md#如何看构建条件)，再看[工具链原生支持](native-handoff.md#工具链原生进度)。
标准库已有部分实现时，Forge 会保留原生声明并发出警告。涉及系统头文件或平台后端的功能还要满足各自的依赖。

## 标准库回移

在[回移接口索引](backports/README.md)中按接口查阅用法、标准依据、限制和迁移说明。

| 主题 | 参考 |
| --- | --- |
| 执行库 | [发送者、接收者和任务](backports/execution.md) · [选择并行调度后端](backports/execution.md#选择并行调度后端) |
| 容器与值语义 | [`hive`](backports/hive.md) · [`inplace_vector` 和 `optional<T&>`](backports/inplace-vector.md) · [`indirect` 和 `polymorphic`](backports/value-ownership.md) |
| 视图与回调 | [`views::concat`](backports/concat.md) · [`views::as_input`](backports/as-input.md) · [`views::indices`](backports/indices.md) · [`views::cache_latest`](backports/cache-latest.md) · [`function_ref`](backports/function-ref.md) |
| 常量、维度与布局 | [`constant_wrapper`、`dims`、对齐、填充布局和 `submdspan`](backports/mdspan.md) |
| 数值计算 | [整数饱和运算](backports/saturation-arithmetic.md) · [`simd`](backports/simd.md) · [`linalg`](backports/linalg.md) |

## Forge 扩展

扩展仍处在实验阶段。[工具参考](forge-utilities.md)列出头文件、接口和[组件维护状态](forge-utilities.md#组件维护状态)。

| 主题 | 参考 |
| --- | --- |
| 资源与共享状态 | [`scope_exit`](forge-utilities.md#scope-exit) · [`unique_resource`](forge-utilities.md#unique-resource) · [`synchronized`](forge-utilities.md#synchronized) |
| 调度与关闭 | [线程池与上下文](forge-utilities.md#调度与上下文) · [运行时生命周期](forge-runtime.md) · [关闭和取消](forge-utilities.md#取消与入口关闭) |
| 请求与清理 | [消息通道](forge-utilities.md#消息通道) · [加权信号量](forge-utilities.md#async-semaphore) · [异步排空](forge-utilities.md#async-drain) |
| 执行扩展与类型擦除 | [共享结果与调度](forge-utilities.md#execution-工具) · [串行批处理](forge-utilities.md#串行-bulk) · [类型擦除](forge-utilities.md#类型擦除) · [`erased_sender` 设计与限制](forge-erased-sender-design.md) |
| SIMD | [从向量类型推导 ABI](backports/simd.md#已移除的兼容名称)，直接包含 `<forge/simd.hpp>` |
| 协程与 IO | [两种协程任务](forge-utilities.md#两种协程任务) · [字节流和错误处理](forge-io.md#纯-byte-vocabulary) · [平台后端](forge-io.md) |

## 验证与维护

- [原生探测与回移选择](native-handoff.md)说明为什么某个标准入口使用当前实现。
- [测试与验证](testing.md)列出测试开关、平台和验证命令。[协议模型检验](../formal/README.md)独立于 CMake。
- [贡献指南](contributing-forge-primitives.md)说明如何提议新的原语。[设计与标准符合性](roadmap/README.md)介绍实现选择和已知限制。
