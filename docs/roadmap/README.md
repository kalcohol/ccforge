# 路线图与设计记录索引

> 状态：active；最后核对：2026-12-18；取代关系：无。

## 从哪里查当前状态

- 要判断某个标准头来自系统还是 CC Forge，请查[回移清单](../backports/README.md)和
  [原生接管规则](../native-handoff.md)。实际选择由 [CMake 探测](../../forge.cmake)决定。
- 要选择扩展组件，请查[组件维护状态](../forge-utilities.md#组件维护状态)、
  [运行时契约](../forge-runtime.md)和 [IO 文档](../forge-io.md)。
  [实践手册](../forge-cookbook.md)和[可选配方](../../recipes/README.md)展示如何组合这些接口。
- 要复现测试或核对平台支持，请查[测试指南](../testing.md)。

## 常见设计取舍

| 问题 | 选择依据 |
| --- | --- |
| [有界通道](../forge-utilities.md#消息通道)能否减少分配？ | 小消息积压后按需分块，排空后释放。满批时分配更少，单项往返可能更慢，未满块可能增加峰值内存。 |
| [异步清理](../forge-cookbook.md#限制在途任务并等待异步清理)如何与背压配合？ | 同时限制已接纳工作、未取结果和等待准入的请求。消费者提前退出时由所有者接管排空，再关闭资源。 |
| [分段输入](../forge-cookbook.md#用预读窗口处理分段输入)该共享还是复制？ | 共享切片要按底层块计算占用。权衡预读量、输入节奏和消费者积压。 |
| [并行调度后端](../backports/execution.md#选择并行调度后端)应链接哪个目标？ | 使用默认实现的最终可执行文件或常驻共享库直接私有链接 `forge::std_parallel_scheduler`。程序自行定义替换查询时只链接 `forge::std`。 |
| [完成位置](execution-conformance-ledger.md#完成位置的实现边界)能否确定？ | 分别检查值、错误和停止三种交付。能推导出完成域时，仍可能无法确定唯一的调度器实例。 |

## 专题文档

`active` 表示仍供参考，`done` 表示对应的核对工作已结束，`superseded` 表示当前契约已由文中所指的文档取代。
设计设想不构成可用性或兼容性承诺。

| 文档 | 类型 | 状态 | 适用问题 |
| --- | --- | --- | --- |
| [执行库与草案的差异](execution-conformance-ledger.md) | 台账 | active | 哪些行为受回移实现限制 |
| [执行库迁移与验证清单](execution-wd-convergence-checklist.md) | 核对表 | done | 从早期接口迁移时需要核对哪些行为 |
| [运行时设计范围](forge-runtime-vision.md) | 设计方向 | active | 标准回移、扩展、配方和平台接口的边界 |
| [扩展的稳定性基线](forge-stability-baseline.md) | 维护指南 | active | 如何验证资源、取消和跨平台行为 |
| [取消语义](unified-cancellation-design.md) | 设计记录 | active | 哪些操作响应停止，何时能释放资源 |
| [停止回调的生命周期](inplace-stop-callback-design.md) | 设计记录 | active | 请求停止与注销回调如何同步 |
| [停止令牌的分配策略](execution-stop-token-allocator-design.md) | 设计记录 | active | 类型擦除引入哪些分配 |
| [协程字节 IO](coroutine-native-io.md) | 设计方向 | active | 如何组合流、协程和 sender |
| [IO 弃置与帧布局](forge-io-design-notes.md) | 设计记录 | active | 如何仲裁析构和并发完成 |
| [可选后端设计原则](forge-backend-proof-policy.md) | 维护指南 | active | 探测、所有权和错误处理的要求 |
| [IO 后端的设计取舍](forge-io-backend-spi.md) | 设计记录 | superseded | 为什么区分就绪通知与完成通知 |
