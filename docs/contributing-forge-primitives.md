# Forge 原语贡献指南

本文面向新增或维护 `forge::` 原语的贡献者。用户契约见 [runtime](forge-runtime.md) 和 [IO](forge-io.md)。

## 新增代码放在哪里

查阅[公开头文件](forge-utilities.md#按用途选择头文件)，确认现有接口能否表达所需行为。
以接收消息为例，先区分哪些部分需要复用。

| 需要复用的部分 | 位置和依据 |
| --- | --- |
| 独立的能力和契约 | `include/forge/`。例如 `bounded_channel` 自己管理队列和等待中的操作，需规定关闭、取消和完成语义。 |
| 一套可调整的工作流程 | `recipes/include/forge/recipes/`。例如 [有界流水线](../recipes/include/forge/recipes/execution/bounded_pipeline.hpp) 用现有通道和 strand，规定结束标记和回调执行位置。 |
| 单个程序的配置和输入 | `example/forge/`。例如[停机示例](../example/forge/forge_graceful_shutdown_example.cpp)选择请求结构、队列容量和工作线程数。 |

配方放在 `forge::recipes` 命名空间，只调用公开的标准库和 Forge 接口，彼此独立。
在 `example/recipes/` 放最小调用示例，在 `test/forge/runtime/` 验证正常与异常路径。
说明谁持有资源、谁等待完成，以及哪些策略可由使用方调整。标准层和 Forge 扩展都不依赖配方。

已有组合接口（如 `transfer_just` 和 `runtime_context`）保持原位。
共享实现和聚合头沿用所服务组件的[维护要求](forge-utilities.md#组件维护状态)。
新增公开能力、扩大接口或改变维护等级须由项目负责人决定。删除公开组件前须先征得用户同意。
提议时给出具体调用场景，交付时提供相应测试和文档，并在批次报告中列出新增的公开接口。
对公开接口做不兼容改动时，须附迁移说明，并在同一报告中列出这些改动。

## 取消层级

Forge primitive 应优先提供小而明确的 guarantee，而不是半正确的大 guarantee。

对 pending operation cancellation，v1 primitive 可以选择以下层级之一：

- 只在 pre-start 观察 stop token；
- 只通过 primitive-owned close/shutdown wakeup 取消；
- full per-operation stop-callback cancellation。只有在 callback lifetime 和 exactly-once
  completion 已证明并在 sanitizer 下测试后，才应选择这个层级。

如果没有实现 full callback cancellation，文档必须明确写出缺失的 case。

## Shutdown checklist（关闭检查表）

写一个拥有型 runtime 或 session 时，按这个顺序检查：

1. 新入口是否有 `close()` 或 `shutdown()` 后拒绝策略。
2. Pending operation 是否会被 close/stop 唤醒。
3. Receiver completion 是否在内部锁外调用。
4. Receiver stop-token 的 callback 生命周期是否短于 receiver completion 生命周期。
5. `wait()` 是否只承诺有限 drain，还是需要无界 loop-until-idle。
6. 析构是否可能阻塞；如果会，文档是否写清楚。
7. Examples 是否展示了正常完成和停机路径。
