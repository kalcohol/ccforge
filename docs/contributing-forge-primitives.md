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

`transfer_just` 和 `runtime_context` 属于公开扩展。共享实现和聚合头沿用所服务组件的
[维护要求](forge-utilities.md#组件维护状态)。

## 提议公开接口变更

新增、扩大或移除公开接口，或调整组件的维护等级时，请先与维护者确认范围。
说明具体调用场景，以及现有接口或配方能否满足需求。提交变更时列出受影响的公开接口，
附上测试和用法说明。对于不兼容的改动，请提供迁移前后的调用示例。

## 取消层级

明确说明停止请求在哪些时刻生效，哪些操作仍会等待完成。可选的取消方式有三种。

- 仅在启动前检查 stop token。
- 仅在原语执行 `close()` 或 `shutdown()` 时唤醒并取消等待中的操作。
- 为每个操作注册停止回调。采用这种方式时，须证明回调的生命周期安全、每个操作只完成一次，并在消毒器下测试。

## Shutdown checklist（关闭检查表）

写一个拥有型 runtime 或 session 时，按这个顺序检查：

1. 新入口是否有 `close()` 或 `shutdown()` 后拒绝策略。
2. Pending operation 是否会被 close/stop 唤醒。
3. Receiver completion 是否在内部锁外调用。
4. Receiver stop-token 的 callback 生命周期是否短于 receiver completion 生命周期。
5. `wait()` 是否只承诺有限 drain，还是需要无界 loop-until-idle。
6. 析构是否可能阻塞；如果会，文档是否写清楚。
7. Examples 是否展示了正常完成和停机路径。
