# Forge 运行时的设计范围

> 状态：active

Forge 为异步程序提供可组合的调度、消息传递、资源管理和字节 IO 原语。应用程序自行选择执行上下文、
错误处理和关闭策略。现有接口及维护范围见[组件维护状态](../forge-utilities.md#组件维护状态)，
行为验证见[扩展的稳定性基线](forge-stability-baseline.md)。

## 代码应该放在哪里

| 需要表达的内容 | 归属 | 例子 |
| --- | --- | --- |
| 可以随标准库支持而退位的标准接口 | `backport/`，链接 `forge::std` | `std::execution::when_all` |
| 跨应用复用的资源、并发或 IO 原语 | `include/forge/`，链接 `forge::forge` | `forge::bounded_channel`、`forge::io::context` |
| 通过公开接口组合出的使用模式 | [配方](../../recipes/README.md)，可链接 `forge::recipes` | `run_with_async_drain`、`bounded_pipeline` |
| 展示特定用法的完整程序 | [示例](../../example/forge/) | [优雅停机](../../example/forge/forge_graceful_shutdown_example.cpp) |

标准层可以独立使用。扩展通过公开标准接口组合 sender，配方只依赖下层公开接口。
评估新的通用原语时，关键问题是现有接口能否表达它的所有权、取消和排空约束。
如果差异只在协议或应用策略，优先用配方或示例展示选择。具体要求见[贡献指南](../contributing-forge-primitives.md)。

## 生命周期和调度

[运行时契约](../forge-runtime.md)区分关闭入口、协作停止和等待排空。
`close()` 阻止新工作，`request_stop()` 请求停止，`shutdown()` 合并关闭与停止，`wait()` 阻塞等待排空。
各组件只提供适用的操作。定时器请求停止时还会永久关闭入口。

以[有界流水线](../../example/forge/forge_bounded_pipeline_example.cpp)为例，
单个工作线程驱动消费者，strand 串行化更新，通道限制积压。主线程关闭通道，等待消费者发出完成信号，
再等待 strand 和上下文排空，最后释放操作状态及借用的资源。
在同一工作线程上等待依赖该线程的任务会阻碍排空。
需要异步清理时可参考[排空后再关闭资源](../forge-cookbook.md#排空后再关闭资源)。

## Resource policy（资源策略）

内存来源与队列容量是两个独立问题。`std::pmr::memory_resource*` 指定组件内部一部分对象的分配路径，
容量决定能够积压多少工作。满队、分配失败和取消的交付方式取决于具体原语。

例如，线程池将排队的可调用对象分配给指定资源，定时器还让该资源管理队列和回调记录。
作用域的操作节点、strand 的运行节点以及拥有型流包装器保存的具体流对象也可使用指定资源。
这些选择不覆盖系统线程、内核对象、用户代码或所有类型擦除开销。
参见[资源策略示例](../../example/forge/forge_resource_policy_example.cpp)、
[分配范围](../forge-utilities.md#分配审计)与[停止令牌的分配策略](execution-stop-token-allocator-design.md)。

## IO backend（IO 后端）

Linux `epoll` 和 macOS `kqueue` 报告就绪，Windows IOCP 报告完成。
`forge::io::context` 在三个平台上提供异步读写，只有 Linux 版本提供文件描述符的单独就绪等待。
macOS 的读写范围限于[已连接的非阻塞本地流套接字](../forge-io.md#macos-本地流)。
Linux `io_uring_context` 单独提供完成通知，使用独立的功能开关。

字节流、缓冲区和停止协议可以复用于其他传输介质。套接字地址解析、TLS 证书策略和应用协议由上层处理。
评估新的平台接口时，需要给出可复现的工作负载、句柄和缓冲区的所有权模型，以及覆盖取消和排空的运行环境。
例如，注册缓冲区需要说明何时允许注销或复用，硬件传输还需要可验证的完成与内存可见性保证。
具体约束见[可选后端设计原则](forge-backend-proof-policy.md)。

## Coroutine-native byte IO

每个后端选择一个原生异步协议，其他调用方式通过显式桥接获得。
`forge::io::context` 的基本操作返回 sender，`<forge/io/context_await.hpp>` 提供协程入口。
`io_uring` 的基本操作是可等待对象，可在 `io_task` 内等待后通过 `as_sender` 组合。
桥接保留句柄、缓冲区和环境的借用约束。`await_sender` 不自动切回原来的执行器。

[协程字节 IO 设计](coroutine-native-io.md)说明流类型擦除、帧分配和停止传播。
[拥有型异步流示例](../../example/forge/forge_owned_async_stream_example.cpp)展示如何跨翻译单元传递流，
[行处理示例](../../example/forge/forge_coro_line_pipeline_example.cpp)展示如何用 strand 更新会话状态。
头文件中的类型擦除不提供跨版本插件 ABI。

## Typed-error erased sender（类型化错误擦除 sender）

`forge::erased_sender` 保留目标 `CompletionSignatures` 中声明的值和错误类型。
默认 IO sender 用 `std::exception_ptr` 报错。需要稳定错误分类时可使用 `_typed` 操作，
并在同步边界用 `forge::wait_result` 区分成功、错误和停止。
[类型化 IO 错误示例](../../example/forge/forge_io_typed_error_example.cpp)演示跨类型擦除边界保留错误值。

## Feature gates（功能 gate）

[扩展配置](../../cmake/ForgeExtensions.cmake)与测试选择相互独立。

- `FORGE_ENABLE_FORGE_RUNTIME` 和 `FORGE_ENABLE_FORGE_RESOURCE_POLICY` 选择相应的示例。
  运行时和资源策略头文件无需各自的功能开关。
- `FORGE_ENABLE_FORGE_IO` 和 `FORGE_ENABLE_FORGE_IO_URING` 选择平台后端。
  关闭它们仍可使用内存流、字节操作及不依赖操作系统后端的协程接口。
- `FORGE_TEST_ENABLE_FORGE_RUNTIME`、`FORGE_TEST_ENABLE_FORGE_RESOURCE`、
  `FORGE_TEST_ENABLE_FORGE_IO` 和 `FORGE_TEST_ENABLE_FORGE_ERASURE` 分别选择扩展测试组。

各平台的配置和测试入口见[测试指南](../testing.md)。
