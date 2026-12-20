# Forge 扩展的稳定性基线

> 状态：active

维护 `include/forge/` 中的扩展时，优先验证调用方可观察的行为。
接口是否接纳工作、何时响应取消、在哪里完成、哪一方持有资源，都应能在契约和测试中对照。
各组件的支持范围见[组件维护状态](../forge-utilities.md#组件维护状态)。

## 验证入口

在已准备好验证镜像和测试依赖的仓库根目录运行自托管验证。

```sh
scripts/verify-selfhosted-floor.sh
```

[脚本](../../scripts/verify-selfhosted-floor.sh)默认执行源码和文档审计、协议模型快速检查、
Linux 编译及测试、安装包消费检查。Linux 默认配置包括 `gcc16-slim`、`llvm`、`gcc-exec`、
`tsan` 和 `asan`。同一工作树的容器验证依次执行。

可通过环境变量加入平台检查。工具链、镜像和主机配置见[测试指南](../testing.md)。

| 选项 | 检查范围 |
| --- | --- |
| `FORGE_VERIFY_FLOOR_WINDOWS=1` | Windows/MSVC 矩阵及 IOCP 开关 |
| `FORGE_VERIFY_FLOOR_MACOS=1` | macOS 工具链与平台兼容性 |
| `FORGE_VERIFY_FLOOR_REQUIRE_IO_URING_RUNTIME=1` | 要求 Linux 容器中的 `io_uring` 运行探针实际通过 |

## 按变更选择检查

| 涉及的行为 | 核对内容 | 示例与测试 |
| --- | --- | --- |
| 分配与容量 | [内存资源](../forge-utilities.md#分配审计)覆盖哪些分配，容量用尽和分配失败如何交付 | [资源策略示例](../../example/forge/forge_resource_policy_example.cpp)、`forge_resource_policy` |
| 关闭和排空 | [运行时契约](../forge-runtime.md)中的入口关闭、停止、等待及析构顺序，含外部提交线程 | [优雅停机](../../example/forge/forge_graceful_shutdown_example.cpp)、[有界流水线](../../example/forge/forge_bounded_pipeline_example.cpp) |
| 操作生命周期 | [取消传播](unified-cancellation-design.md)、回调注销、完成时自毁及资源最终释放 | [停止回调验证](inplace-stop-callback-design.md)、`tsan` 与 `asan` |
| 系统 IO | [句柄和缓冲区](../forge-io.md)借用范围、取消与正常完成并发、每种后端的排空条件 | [异步读写示例](../../example/forge/forge_io_read_write_example.cpp)、`forge_io_readiness`、`forge_io_kqueue`、`forge_io_iocp`、`io_uring` 运行测试 |
| 类型擦除与错误 | 值、类型化错误和停止能否分别穿过擦除层与同步消费边界 | [类型化错误示例](../../example/forge/forge_io_typed_error_example.cpp)、`forge_erased_sender`、`forge_wait_result` |
| 可选平台接口 | 关闭时不注册相应测试和示例，安装包在消费者工具链上重新探测 | [后端设计原则](forge-backend-proof-policy.md)、`scripts/verify-install-package.sh` |

测试总数会随配置和平台变化。使用组件名检查测试注册和执行情况，公开示例可用 `^example_` 筛选。
运行时测试使用 `forge_` 前缀，以便纳入 sanitizer 测试组。

## IO 功能开关

- `FORGE_ENABLE_FORGE_IO=AUTO` 在支持的平台注册 Linux `epoll/eventfd`、macOS `kqueue` 或 Windows IOCP 测试和示例。
  若无可用后端，`AUTO` 跳过该部分，显式 `ON` 使配置失败。
- `FORGE_ENABLE_FORGE_IO=OFF` 禁用所有系统 IO 后端，仍应能使用内存流等纯头文件接口。
- `FORGE_ENABLE_FORGE_IO_URING` 单独选择 Linux 完成队列后端，父开关关闭时不可显式设为 `ON`。
  在 `AUTO` 配置中，运行时测试退出码 `77` 表示受环境限制而跳过，不能证明内核实际支持所需操作。

## 唤醒与取消

修改定时器、队列、停止回调或关闭路径时，可先用 `scripts/audit-runtime-wakeups.sh`
列出需要人工检查的位置。脚本只定位候选代码，仍需检查以下顺序。

1. 若等待方在互斥锁下检查条件并通过 `condition_variable` 等待，修改唤醒条件的一方应在同一把锁下发布变化，再通知等待方。
   仅使用原子变量存储条件，仍可能让通知落在检查与进入等待之间。
2. 取消和正常完成竞争时，明确由哪个操作取得唯一的交付权。调用接收方前释放内部锁。
3. 允许回调内销毁操作时，确认回调返回后的代码只访问仍有独立所有权的数据。
   所有可能访问借用存储的线程和回调都必须在回收前退出相应路径。
