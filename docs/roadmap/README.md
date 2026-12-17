# 路线图与设计记录索引

> 状态：active；最后核对：2026-12-14，基线 `7c67fabf`；取代关系：无。

## 从哪里查当前状态

- 标准设施见[回移清单](../backports/README.md)和[原生接管规则](../native-handoff.md)。
  清单已覆盖固定容量序列、可选引用、间接值、对齐工具、饱和运算、函数引用和两种视图。
  各工具链的实际选择由 [CMake 探测](../../forge.cmake)决定。
- 扩展按[组件维护状态](../forge-utilities.md#组件维护状态)处理。
  `scope_exit`、`synchronized`、`async_semaphore` 已可独立试用。
  `bounded_channel`、`task`、`async_scope`、各运行时上下文和整个 IO 层均在维护中。
  具体行为见[运行时契约](../forge-runtime.md)和[IO 文档](../forge-io.md)。
- 验证以[测试指南](../testing.md)为准。旧计划中的命令和验收步骤只说明当时的工作。

## 近期验证结论

| 范围 | 结论 | 使用边界 |
| --- | --- | --- |
| [有界通道](../forge-utilities.md#消息通道) | 小消息积压后按需分块，排空后释放 | 满批分配减少。单项往返可能更慢，未满块的峰值内存可能增加 |
| [任务与异步清理](../forge-cookbook.md#限制在途任务并等待异步清理) | 用现有组件限制已接纳与未取结果的总数，排空后显式关闭 | 还需限制待准入数，消费者退出后由所有者接管 |
| [分段缓冲与预读](../forge-cookbook.md#用预读窗口处理分段输入) | 先由调用方持有窗口，按底层块核算共享切片 | 收益依赖输入节奏和消费者积压，未扩大 IO 接口 |

## 并行调度与完成位置

- 默认并行后端已通过验收。需要它的最终可执行文件或常驻共享库可直接链接
  `forge::std_parallel_scheduler`。自行实现替换查询时只链接 `forge::std`。
  参见[选择并行调度后端](../backports/execution.md#选择并行调度后端)和
  [跨平台验证](../testing.md#并行调度后端验收)。[独立基准](../testing.md#默认并行后端的性能测量)可测量启动、往返和批量操作。
- [完成位置查询](execution-conformance-ledger.md#d3-整体验收)已在 `ecbf07e1` 通过整体验收。
  工厂、适配器和生产者按值、错误和停止分别判断可能的交付位置。
  可推导出完成域时，仍可能无法确定唯一的调度器实例。见[实现边界](execution-conformance-ledger.md#完成位置的实现边界)。
  两个等待接口保留现有回退。该次验收对当时冻结的组件只作兼容对照。

## 历史记录与专题文档

表中的状态和日期记录原文的核对范围。`active` 表示文档仍供参考。
长期设想中的新增接口和维护级别调整须另行决定。

| 文档 | 类型 | 状态 | 最后核对 | 提交 |
| --- | --- | --- | --- | --- |
| [coroutine-native-io](coroutine-native-io.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [execution-conformance-ledger](execution-conformance-ledger.md) | 台账 | active | 2026-12-17 | `2f4ed78e` |
| [execution-stop-token-allocator-design](execution-stop-token-allocator-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [execution-wd-convergence-checklist](execution-wd-convergence-checklist.md) | 计划 | done | 2026-12-13 | `f6683ab9` |
| [forge-backend-proof-policy](forge-backend-proof-policy.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-io-backend-spi](forge-io-backend-spi.md) | 设计记录 | superseded | 2026-11-13 | `5e4a9eb` |
| [forge-io-design-notes](forge-io-design-notes.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [forge-runtime-vision](forge-runtime-vision.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [forge-stability-baseline](forge-stability-baseline.md) | 计划 | active | 2026-11-13 | `5e4a9eb` |
| [inplace-stop-callback-design](inplace-stop-callback-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
| [unified-cancellation-design](unified-cancellation-design.md) | 设计记录 | active | 2026-11-13 | `5e4a9eb` |
