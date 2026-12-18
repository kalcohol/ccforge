# `forge::io` 后端接口的设计取舍

> 状态：superseded；最后核对：2026-12-18；取代关系：当前契约见 [IO 使用说明](../forge-io.md)。

这份设计记录解释不同后端能共享哪些接口，以及哪些差异必须保留。
这些内部接口没有公开的插件 ABI。添加平台实现时，另见[可选后端设计原则](forge-backend-proof-policy.md)。

## Portable user-facing shape（用户可见形态）

`forge::io::context` 拥有后端资源。调用方借出系统句柄和字节缓冲区，通过
`async_read_some` 和 `async_write_some` 完成一次读写。有进展的短读或短写会直接交付。
读取固定长度的消息时，协议层负责继续读取并解释 EOF。

Linux 的 `epoll` 和 Windows IOCP 可共用这对读写接口以及 `close()`、`request_stop()`、
`shutdown()`、`wait()` 和按句柄 `cancel(...)` 的词汇。
两者都支持默认的异常错误与可选的类型化错误。只有前者提供读写就绪的单独通知。

## Backend contract（后端契约）

选择后端时，要分别回答三个问题。

1. 操作何时算作已接纳？这决定关闭入口会拒绝哪些工作。
2. 哪个事件决定结果？停止请求可能与正常完成并发，用户仍只能收到一次终态。
3. 何时才能释放操作存储？操作的结果已经确定时，系统或回调仍可能使用其地址。

接收方完成和协程恢复均在内部锁外进行。应用层不得把一个后端允许的提前销毁方式外推到另一个后端。
参见[弃置仲裁](forge-io-design-notes.md#弃置仲裁)。

## Linux readiness 策略

`epoll` 使用水平触发。`readable(fd)` 或 `writable(fd)` 成功时只交付 `set_value()`。
随后执行的系统调用才报告 EOF、错误或实际字节数。其他消费者可能已经取走数据，
因此非阻塞调用仍可能返回 `EAGAIN` 或 `EWOULDBLOCK`。
同一文件描述符可同时有一个待读和一个待写操作。

取消等待者时可以从用户态注册表摘除记录。重新注册后仍可能看到轮询线程已经取回的就绪提示，
因此协议层应始终根据实际读写结果推进。就绪通知本身无法表达已提交给内核的异步读写何时结束。

## Windows IOCP 策略

调用方提供支持重叠 IO 的 `HANDLE`。完成包对应已提交的操作，
`CancelIoEx` 返回后仍须排空完成包。句柄和缓冲区必须保持有效直至操作完成。
上下文按句柄跟踪在飞操作。只有计数归零且系统报告句柄值无效后，
才会保守地移除空闲关联记录。这项缓存策略不接管句柄所有权。

## 为什么单独提供 io_uring

提交队列与完成队列适用于需要向内核提交具体操作的程序。
Linux 的 [`io_uring_context`](../../include/forge/io/io_uring_context.hpp)
独立于 `forge::io::context`，让应用程序显式选择所需模型，保留 `epoll` 的就绪等待语义。

### 协程入口与 sender 桥接

`io_uring` 的单次读写直接返回 `io_awaitable` 对象。
`await_suspend` 登记操作并交给常驻轮询线程。该线程统一提交数据、取消和生命周期请求，收取完成项后在锁外恢复协程。
业务代码若需在特定执行器上继续，应显式切换执行器。

sender 调用方可以在 `io_task` 中等待操作，再用 `as_sender` 转换。
桥接可能分配协程帧，但能复用同一套提交和取消状态。原生操作的大小超过拥有型异步流的 128 字节内联槽位，
直接调用不受影响。适配方式见 [io_uring 配置与装箱](../forge-io.md#io_uring-配置与装箱)。

### Linux 接口与能力探测

[底层实现](../../include/forge/io/detail/linux_io_uring_context.hpp)直接使用 Linux UAPI，
只需要环映射、提交、收取完成项和少量操作码，无需链接 liburing。
数据操作使用 `IORING_OP_READ` 和 `IORING_OP_WRITE`，偏移量固定为 `-1`，
适用于流或当前文件位置。显式偏移量、注册缓冲区、链式提交和多次完成需要各自的所有权协议。

配置时检查头文件和系统调用声明。运行时以可用能力为准，避免仅依赖内核版本号。
环需要 `IORING_FEAT_NODROP`，`IORING_REGISTER_PROBE` 需报告支持 `NOP`、`READ`、
`WRITE` 和 `ASYNC_CANCEL`。构造时还执行一次同步 NOP 往返。
`IORING_FEAT_SINGLE_MMAP` 只影响映射方式。

### 取消、结果与排空

对已提交的读写，目标请求的完成项决定用户结果。`IORING_OP_ASYNC_CANCEL` 的完成项只用于回收和记账。
发送取消请求后，后端仍可能收到原操作的成功、EOF 或错误。

| 条件 | 观察结果 |
| --- | --- |
| 进入等待时环境已请求停止 | 不提交，`await_resume()` 抛出 `sender_stopped` |
| 通过停止预检后发现缓冲区为空 | 不查询上下文，内联成功，字节数为 0 |
| 非空操作遇到已关闭入口，或在提交前被取消 | 不提交，交付停止 |
| 提交队列经尝试刷新后仍不能接纳数据操作 | `std::errc::no_buffer_space` |
| 非空读操作返回 0 | EOF |
| 其他非负结果 | 成功，交付实际字节数 |
| 目标请求在取消后返回 `-ECANCELED` | `sender_stopped` |
| 其他负结果，包括未请求取消时的 `-ECANCELED` | `io_result` 错误，使用 `std::generic_category()` 和正 errno |
| 取消请求本身返回成功、`-ENOENT` 或 `-EALREADY` | 不产生用户结果，仍按目标完成项处理 |

操作节点内嵌在可等待对象中，地址用作 `user_data`。为防止旧完成项命中新操作，
`pending_cqes` 为目标操作保留一个计数，发布取消请求时再增加一个。
只有相关完成项全部收取后，节点才能离开注册表并进入待恢复链表。
队列饱和时，`cancel_requested` 与 `cancel_published` 区分等待重试和已经发布的取消。
轮询线程在注册表中重试，目标操作先结束时可直接撤下未发布的取消。

`close()` 关闭入口并允许已接纳的工作自然完成。`request_stop()` 同时拒绝新操作并请求取消。
`shutdown()` 组合两者，`wait()` 从外部线程等待排空并汇合轮询线程。
析构会触发关闭和等待，可能阻塞。外部提交线程由调用方停止并汇合。
若在轮询线程的完成回调内销毁上下文，外部内存资源仍须覆盖分离线程的最终释放。

### 提交进展与诊断

- 轮询线程同时观察环的完成通知和独立的控制 `eventfd`。生命周期操作和取消可以唤醒它，
  即使提交队列已满。提交重试由轮询线程驱动，`wait()` 只负责等待。
- 数据请求发布后若提交失败，只有共享队列头能证明内核还未消费尾项时，才可安全回退。
  内核已接手的请求保持登记直到收完完成项。
- `last_error()` 记录导致轮询线程退出的硬错误。此时已经悬挂的等待者可能无法恢复。
  `last_flush_diagnostic()` 单独记录可重试的提交错误和队列压力。
- 在恢复前，操作节点可能仍挂在待恢复链表上。即使完成项已经收完，调用方仍须维持协程帧、
  可等待对象、缓冲区、文件描述符和上下文的生命周期。

### 验证方法

在 Linux 上，可用以下脚本检查环创建、映射、必需操作码以及 NOP 的提交和收取。

```sh
scripts/probe-io-uring.sh
```

主机探针退出码 `77` 表示运行条件不满足。配置选项 `FORGE_ENABLE_FORGE_IO_URING=AUTO`
允许运行时测试明确跳过受限环境，显式 `ON` 要求运行成功。父选项 `FORGE_ENABLE_FORGE_IO=OFF`
会关闭子后端，与显式启用子后端冲突。

容器探针单独检查容器是否能执行同一组系统调用。脚本使用专用的容器安全配置，
包括放行三个相关系统调用和禁用容器标签，仅供隔离验证。默认关闭网络、丢弃能力并以只读方式挂载源码。

```sh
podman build -t forge-tsan -f containers/Containerfile.tsan .
FORGE_IO_URING_REQUIRE_RUNTIME=1 scripts/probe-io-uring-container.sh
```

`FORGE_IO_URING_REQUIRE_RUNTIME=1` 要求实际运行，避免把跳过视为平台支持证据。
可用 `FORGE_IO_URING_TEST_BUILD_DIRS` 指定已有构建目录，在同一环境运行读写与上下文测试。
另需验证小环背压、并发取消、正常完成和关闭排空，具体入口见[测试指南](../testing.md)。
