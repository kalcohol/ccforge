# 路线图与设计记录索引

> 状态：active；最后核对：2026-12-13，基线 `182885c6`；取代关系：无。

## 从哪里查当前状态

- 标准设施见[回移清单](../backports/README.md)和[原生接管规则](../native-handoff.md)。
  清单已覆盖固定容量序列、可选引用、间接值、对齐工具、饱和运算、函数引用和两种视图。
  各工具链的实际选择由 [CMake 探测](../../forge.cmake)决定。
- 扩展按[组件维护状态](../forge-utilities.md#组件维护状态)处理。
  `scope_exit`、`synchronized`、`async_semaphore` 已可独立试用。
  `bounded_channel` 在维护中。`task`、`async_scope` 和整个 IO 层仍冻结。
  具体行为见[运行时契约](../forge-runtime.md)和[IO 文档](../forge-io.md)。
- 验证以[测试指南](../testing.md)为准。旧计划中的命令和验收步骤只说明当时的工作。

## 接下来验证什么

| 范围 | 要回答的问题 | 边界 |
| --- | --- | --- |
| 有界通道 | 按需分块能否降低真实发送和接收中的分配次数？稀疏队列要多占多少内存？ | 保留公开接口、零容量直交、顺序、取消与资源契约 |
| 有界任务与异步清理 | 多个生产者能否靠现有组件限制在途工作、汇总错误，并在取消时排空后清理？ | 先验证组合，再决定是否需要独立接口 |
| 分段缓冲与预读 | 真实短读、跨段消费和慢消费者下，能否在减少复制的同时控制保留内存？ | 隔离验证，保持当前 IO 接口和维护状态 |

## 暂停的工作

- [Execution 一致性台账](execution-conformance-ledger.md)记录与草案的差异。
  D3b.1 已完成。D3b.2–D3b.4 和 D3c 的生产者部分需要一起规划，先约定复核轮数。
  下方收敛清单的 `done` 只覆盖当次清单。
- 默认并行调度后端停在 I1a′ 的 G1 决策点。主干沿用 I2a，
  使用 `get_parallel_scheduler()` 的程序提供
  `parallel_scheduler_replacement::query_parallel_scheduler_backend()`。
  重启须单独决定，I1b 验收前不合入默认后端。

## 历史记录与专题文档

表中的状态和日期记录原文的核对范围。`active` 表示文档仍供参考。
长期设想中的新增接口、解冻和维护级别调整须另行决定。

| 文档 | 类型 | 状态 | 最后核对 | 提交 |
| --- | --- | --- | --- | --- |
| [coroutine-native-io](coroutine-native-io.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [execution-conformance-ledger](execution-conformance-ledger.md) | 台账 | active | 2026-11-13 | `5e4a9eb` |
| [execution-stop-token-allocator-design](execution-stop-token-allocator-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [execution-wd-convergence-checklist](execution-wd-convergence-checklist.md) | 计划 | done | 2026-11-13 | `5e4a9eb` |
| [forge-backend-proof-policy](forge-backend-proof-policy.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-io-backend-spi](forge-io-backend-spi.md) | 设计记录 | superseded | 2026-11-13 | `5e4a9eb` |
| [forge-io-design-notes](forge-io-design-notes.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-runtime-vision](forge-runtime-vision.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [forge-stability-baseline](forge-stability-baseline.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [inplace-stop-callback-design](inplace-stop-callback-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [unified-cancellation-design](unified-cancellation-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
