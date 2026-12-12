# 路线图与设计记录索引

> 状态：active；最后核对：2026-12-13，基线 `bb8bc117`；取代关系：无。

## 从哪里查当前状态

- 标准设施见[回移清单](../backports/README.md)和[原生接管规则](../native-handoff.md)。
  清单已覆盖固定容量序列、可选引用、间接值、对齐工具、饱和运算、函数引用和两种视图。
  各工具链的实际选择由 [CMake 探测](../../forge.cmake)决定。
- 扩展按[组件维护状态](../forge-utilities.md#组件维护状态)处理。
  `scope_exit`、`synchronized`、`async_semaphore` 已可独立试用。
  `bounded_channel` 在维护中。`task`、`async_scope` 和整个 IO 层仍冻结。
  具体行为见[运行时契约](../forge-runtime.md)和[IO 文档](../forge-io.md)。
- 验证以[测试指南](../testing.md)为准。旧计划中的命令和验收步骤只说明当时的工作。

## 近期验证结论

| 范围 | 结论 | 使用边界 |
| --- | --- | --- |
| [有界通道](../forge-utilities.md#消息通道) | 小消息积压后按需分块，排空后释放 | 满批分配减少。单项往返可能更慢，未满块的峰值内存可能增加 |
| [任务与异步清理](../forge-cookbook.md#限制在途任务并等待异步清理) | 用现有组件限制已接纳与未取结果的总数，排空后显式关闭 | 还需限制待准入数，消费者退出后由所有者接管 |
| [分段缓冲与预读](../forge-cookbook.md#用预读窗口处理分段输入) | 先由调用方持有窗口，按底层块核算共享切片 | 收益依赖输入节奏和消费者积压，未扩大 IO 接口 |

## 正在复核的工作

- [Execution 一致性台账](execution-conformance-ledger.md)记录与草案的差异。
  D3b.1 已完成。D3b.2–D3b.4 和 D3c 的生产者部分已获准[整体验收](execution-conformance-ledger.md#d3-剩余工作如何一起验收)，最多两轮独立复核。
  下方收敛清单的 `done` 只覆盖当次清单。
- 默认并行调度后端的 I1a′ 获准在隔离副本修订现有记录与证据的对应关系，再独立复核一次。
  若仍有实质争议则停止，通过后执行原计划剩余的代码复核与验证。主干沿用 I2a，
  使用 `get_parallel_scheduler()` 的程序提供
  `parallel_scheduler_replacement::query_parallel_scheduler_backend()`。
  I1b 须另行决定，在此阶段验收前不合入默认后端。

## 历史记录与专题文档

表中的状态和日期记录原文的核对范围。`active` 表示文档仍供参考。
长期设想中的新增接口、解冻和维护级别调整须另行决定。

| 文档 | 类型 | 状态 | 最后核对 | 提交 |
| --- | --- | --- | --- | --- |
| [coroutine-native-io](coroutine-native-io.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [execution-conformance-ledger](execution-conformance-ledger.md) | 台账 | active | 2026-12-13 | `bb8bc117` |
| [execution-stop-token-allocator-design](execution-stop-token-allocator-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [execution-wd-convergence-checklist](execution-wd-convergence-checklist.md) | 计划 | done | 2026-12-13 | `f6683ab9` |
| [forge-backend-proof-policy](forge-backend-proof-policy.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-io-backend-spi](forge-io-backend-spi.md) | 设计记录 | superseded | 2026-11-13 | `5e4a9eb` |
| [forge-io-design-notes](forge-io-design-notes.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-runtime-vision](forge-runtime-vision.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [forge-stability-baseline](forge-stability-baseline.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [inplace-stop-callback-design](inplace-stop-callback-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [unified-cancellation-design](unified-cancellation-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
