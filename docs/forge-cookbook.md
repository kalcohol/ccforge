# Forge cookbook（实践手册）

这份文档把 `include/forge/` 扩展设施按工程用法串起来。它不是 API
reference；reference 见 [`forge::` 扩展工具](forge-utilities.md)、[runtime
lifecycle contract](forge-runtime.md)、[`forge::io`](forge-io.md) 和
[`forge::erased_sender` 设计与限制](forge-erased-sender-design.md)。

核心心智模型：

- 用 scheduler 表达“在哪里运行”；
- 用 sender 表达“做什么、如何完成”；
- 用 scope/context 表达“谁拥有正在运行的工作”；
- 用 channel 表达“消息与 backpressure”；
- 用 strand 表达“共享状态串行化”；
- 用 resource policy 表达“队列、pending record 和 callback record 从哪里分配”。

## 先读哪几个例子

建议按这个顺序读：

1. `example/forge/forge_thread_pool_example.cpp`：最小 scheduler + `schedule`。
2. `example/forge/forge_runtime_context_example.cpp`：显式拥有 runtime，由析构执行 shutdown 与 drain。
3. `example/forge/forge_channel_example.cpp`：异步 send/recv 与 close/stop 语义。
4. `example/forge/forge_graceful_shutdown_example.cpp`：服务入口 close/drain 与 stop/cancel。
5. `example/forge/forge_bounded_pipeline_example.cpp`：arena、bounded channel、resource_context、strand
   组合成一个受控 pipeline。
6. `example/execution/execution_on_example.cpp`：用 `on` 显式切换起始 scheduler，或在 closure
   内临时切换再切回原 completion scheduler。
7. `example/execution/execution_spawn_future_example.cpp`：对比 scope token 下的 fire-and-forget
   `spawn` 与可等待的 `spawn_future`。
8. `example/execution/execution_affine_example.cpp`：用 `affine` 把完成切回消费方 receiver
   environment 的 start scheduler。
9. `example/execution/execution_unstoppable_example.cpp`：把内层 sender 从外部 stop-token 中隔离。
10. `example/forge/forge_io_read_write_example.cpp`：borrowed buffer async read/write。
11. `example/forge/forge_io_typed_error_example.cpp`：typed IO error 跨 erased sender 边界，
    并用 `forge::wait_result` 消费。
12. `example/forge/forge_io_iocp_example.cpp`：Windows IOCP completion proof。
13. `example/forge/forge_io_pipeline_example.cpp`：Linux fd readiness 与 CPU runtime handoff。
14. `example/forge/forge_memory_stream_example.cpp`：backend-free scripted stream。
15. `example/forge/forge_coro_io_example.cpp`：`io_env` propagation proof。
16. `example/forge/forge_coro_interop_example.cpp`：`io_task` 与 sender / erased sender 互通。
17. `example/forge/forge_context_await_example.cpp`：现有 `forge::io::context` sender 的
    coroutine facade。
18. `example/forge/forge_coro_line_pipeline_example.cpp`：memory stream read -> coroutine parse
    -> strand state update -> response write。

这些例子优先展示“资源在哪里、取消如何传播、何时 drain、谁拥有谁”，不是为了把 API
调用堆到最多。

## 学习路径

CPU service 或 message pipeline 建议按这个顺序读：

1. `example/forge/forge_thread_pool_example.cpp`
2. `example/execution/execution_on_example.cpp`
3. `example/execution/execution_spawn_future_example.cpp`
4. `example/execution/execution_affine_example.cpp`
5. `example/execution/execution_unstoppable_example.cpp`
6. `example/forge/forge_channel_example.cpp`
7. `example/forge/forge_graceful_shutdown_example.cpp`
8. `example/forge/forge_bounded_pipeline_example.cpp`

OS IO handoff 建议按这个顺序读：

1. `example/forge/forge_io_readiness_example.cpp`
2. `example/forge/forge_io_read_write_example.cpp`
3. `example/forge/forge_io_pipeline_example.cpp`
4. `example/forge/forge_io_typed_error_example.cpp`
5. `example/forge/forge_io_iocp_example.cpp`：验证 Windows completion backend。

Coroutine-native byte IO / protocol code 建议按这个顺序读：

1. `example/forge/forge_memory_stream_example.cpp`：scripted reads 上的 length-prefixed parser。
2. `example/forge/forge_stream_erasure_example.cpp`：`any_read_stream` / `any_write_stream`
   上的 protocol boundary。
3. `example/forge/forge_line_protocol_example.cpp`：`read_until` + memory streams 上的 line
   request/response。
4. `example/forge/forge_coro_io_example.cpp`：`io_env` propagation proof。
5. `example/forge/forge_coro_interop_example.cpp`：`io_task` 与 sender/erased sender 互通。
6. `example/forge/forge_context_await_example.cpp`：现有 `forge::io::context` sender 的
   coroutine facade。
7. `example/forge/forge_coro_line_pipeline_example.cpp`：memory stream read -> coroutine parse
   -> strand state update -> response write。

这些路径刻意保持 example-first。详细契约放在各 feature docs 中，因此 cookbook 只是地图，
不是重复的 API reference。

## 覆盖地图

| 场景 | 示例 |
| --- | --- |
| execution scope work | `example/execution/execution_scope_example.cpp`, `example/execution/execution_spawn_future_example.cpp` |
| execution scheduler adaptors | `example/execution/execution_on_example.cpp`, `example/execution/execution_affine_example.cpp`, `example/execution/execution_unstoppable_example.cpp` |
| CPU scheduler basics | `example/forge/forge_thread_pool_example.cpp`, `example/forge/forge_runtime_context_example.cpp` |
| timer / single-thread / system context | `example/forge/forge_timer_context_example.cpp`, `example/forge/forge_single_thread_context_example.cpp`, `example/forge/forge_system_context_example.cpp` |
| channel backpressure | `example/forge/forge_channel_example.cpp`, `example/forge/forge_bounded_pipeline_example.cpp` |
| graceful close vs stop | `example/forge/forge_graceful_shutdown_example.cpp` |
| PMR / bounded allocation | `example/forge/forge_resource_policy_example.cpp`, `example/forge/forge_bounded_pipeline_example.cpp` |
| C++26 constant / padded layout foundations | `example/utilities/constant_wrapper_example.cpp`, `example/numerics/padded_mdspan_layout_example.cpp` |
| serialized session state | `example/forge/forge_strand_example.cpp`, `example/forge/forge_bounded_pipeline_example.cpp` |
| type-erased boundary | `example/forge/forge_type_erased_boundary_example.cpp`, `example/forge/forge_io_typed_error_example.cpp` |
| backend-free protocol streams | `example/forge/forge_memory_stream_example.cpp`, `example/forge/forge_stream_erasure_example.cpp`, `example/forge/forge_line_protocol_example.cpp` |
| coroutine-native byte IO proofs | `example/forge/forge_coro_io_example.cpp`, `example/forge/forge_coro_interop_example.cpp`, `example/forge/forge_context_await_example.cpp`, `example/forge/forge_coro_line_pipeline_example.cpp` |
| Linux IO readiness/read-write | `example/forge/forge_io_readiness_example.cpp`, `example/forge/forge_io_read_write_example.cpp`, `example/forge/forge_io_pipeline_example.cpp` |
| Windows IOCP proof | `example/forge/forge_io_iocp_example.cpp` |

`example/CMakeLists.txt` 会把已构建的示例注册成 `example_<target>_smoke`，所以这些
路径不是只编译不运行的文档片段；各类门控见[示例表](examples.md)，只有 target 存在时才注册 smoke test。

## Recipe：CPU work queue（CPU 工作队列）

适用场景：把一批 CPU work 放到固定线程池里执行，最后等待所有已接受 work 完成。

使用：

- `forge::static_thread_pool` 或 `forge::runtime_context`
- `std::execution::schedule(scheduler)`
- `std::this_thread::sync_wait(...)` 用于示例或边界同步

关键点：

- `shutdown()` 拒绝未来 work，但已接受 work 会 drain；
- `wait()` 等队列和正在运行的任务清空；
- 有界队列满时，schedule operation 以 stopped 完成，而不是无限增长。

参考：

- `example/forge/forge_thread_pool_example.cpp`
- `example/forge/forge_runtime_context_example.cpp`
- `example/forge/forge_graceful_shutdown_example.cpp`
- `example/forge/forge_resource_context_example.cpp`

## Recipe：bounded producer/consumer（有界生产消费）

适用场景：消息系统、协议请求队列、跨线程 backpressure。

使用：

- `forge::bounded_channel<T>`
- `async_send(value)` / `async_recv()`
- `close()` 表示 producer 不再发送，consumer drain 剩余值后收到 stopped；
- `request_stop()` 表示取消 pending operation 并丢弃 buffer。

关键点：

- channel 的 completion 不在内部 mutex 下调用，receiver 可以安全 re-enter；
- pending send/recv 支持 receiver stop-token 取消；
- 对长期运行的 consumer，推荐由 `async_scope` 或 `resource_context` 拥有。

参考：

- `example/forge/forge_channel_example.cpp`
- `example/forge/forge_graceful_shutdown_example.cpp`
- `example/forge/forge_bounded_pipeline_example.cpp`

## 限制在途任务并等待异步清理

假设两个生产者持续读取请求，结果按完成顺序交给一个消费者。要限制内存，
先确定**什么时候归还额度**。如果任务刚完成就归还，慢消费者面前仍可能积累任意多份结果。

1. 每个生产者最多持有一项待准入的请求。向同一个
   [`forge::async_semaphore`](forge-utilities.md#async-semaphore) 申请额度，拿到凭证才启动工作。
   例如共享 3 个额度、每项申请 1 个时，系统最多持有 2 项待准入和 3 项已接纳的请求。
   这个上界按项计，未计输入源已有的缓存。
2. 把凭证随任务编号一起移入结果。成功、错误和停止都要为每个已接纳项提交一份报告。
   消费者处理完报告才释放凭证。释放可能直接启动下一个申请，先退出结果队列的临界区。
   消费者要边生产边取结果，等全部任务结束才消费会卡住后续申请。
3. 准入前的输入错误由生产者记录。准入后的构造、连接和分配异常也要能产生报告。
   若分配失败时仍要求可靠报告，可按额度预留结果槽。只设通道容量不会预分配这些槽。
4. 消费者提前退出时，所有者先关闭准入，等提交者及其准入回调退出，再封闭工作作用域。
   对尚未完成的工作请求停止，由所有者继续接收余下的报告，释放凭证。
   不要在唯一的工作线程上阻塞等待它自己，也不要对仍需排空的结果通道调用 `request_stop()`。

### 排空后再关闭资源

结果已经取完时，子工作仍可能在执行收尾动作。下面沿用
[单线程排空示例](../example/forge/forge_async_drain_example.cpp) 的 `scope` 和 `result`。
让持有资源的调用方在 `join()` 完成后发起异步关闭，并单独保存关闭错误。

```cpp
namespace ex = std::execution;
std::exception_ptr close_error;
auto tail = scope.join() | ex::let_value([&] {
    return close_async()
        | ex::upon_error([&] (std::exception_ptr error) noexcept {
              close_error = std::move(error);
          });
});
auto finished = ex::when_all(std::move(result), ex::unstoppable(std::move(tail)));
```

这里的 `close_async()` 由应用提供，返回无值成功或以 `std::exception_ptr` 报错的 sender。
调用方在启动前准备好关闭所需的资源，保证发起和连接关闭操作不会抛出异常。
连接并启动 `finished`，等最终完成后再读 `close_error`。
只屏蔽排空与关闭分支的外部停止请求，生产者仍然可以停止。把关闭放到生产者的
`then` 中会漏掉错误和停止路径。

这套组合要求资源、结果存储和操作状态都活到最终完成，且工作与关闭操作最终会完成。
若生产者已经启动而最终组合还没连上，调用方仍要像示例那样负责排空，并另行发起关闭。
相关测试见[乱序消费](../test/forge/runtime/test_forge_async_semaphore.cpp)和
[等待异步清理](../test/forge/runtime/test_forge_async_drain.cpp)。

## Recipe：serialize shared state（串行化共享状态）

适用场景：session 状态、protocol state machine、统计结果、非线程安全资源。

使用：

- `forge::strand`
- `std::execution::schedule(strand.get_scheduler())`
- `std::execution::continues_on(sender, strand.get_scheduler())`

关键点：

- strand 保证 FIFO 且同一时间最多一个 task 处于用户 completion；
- completion 在锁外执行，允许在 completion 内继续向同一 strand 提交后续 work；
- 直接使用 `static_thread_pool::scheduler` 时，满队拒绝会保留 FIFO，容量通知驱动 runner
  重新入队，无需后续提交；pool 关闭会通知停驻的 strand，将 pending work 以 stopped 完成；
  其他 scheduler（包括 `any_scheduler`）仍采用拒绝即永久关闭的策略；
- `shutdown()` 会把 pending/future work 以 stopped 完成。

参考：

- `example/forge/forge_strand_example.cpp`
- `example/forge/forge_bounded_pipeline_example.cpp`
- `example/forge/forge_io_pipeline_example.cpp`

## Recipe：own a session（拥有会话生命周期）

适用场景：一个连接、一个协议会话、一个资源型服务实例。

使用：

- `forge::resource_context`
- `spawn(sender)` 让 context 拥有 eager-start work；
- `close()` 停止接受新 work；
- `request_stop()` 协作取消；
- `wait()` drain runtime 和 scope。

关键点：

- 析构会 `shutdown()` + `wait()`，所以可能阻塞；
- 如果要清楚控制停机时序，显式调用 `shutdown()` / `wait()`；
- session 内部 worker 循环通常从 channel 读请求，channel close 后自然退出。

参考：

- `example/forge/forge_resource_context_example.cpp`
- `example/forge/forge_graceful_shutdown_example.cpp`
- `example/forge/forge_bounded_pipeline_example.cpp`

## Recipe：bounded allocations（有界分配）

适用场景：嵌入式、实时-ish pipeline、服务端热路径中的稳定分配边界。

使用：

- `std::pmr::synchronized_pool_resource`，或其他适合跨线程访问的自定义
  `std::pmr::memory_resource`
- `static_thread_pool_options{.memory = resource}`
- `bounded_channel_options{.memory = resource}`
- `strand_options{.memory = resource}`
- `timer_context_options{.memory = resource}` 或 `runtime_context_options{.memory = resource}`

关键点：

- pool 的 queue node 和 queued task callable record 受 resource 控制；
- channel、strand、timer callback/queue records 的受控路径使用传入 resource；
- 如果同一个 resource 会被多个 runtime primitive 或 worker 线程共享，不要直接使用裸
  `std::pmr::monotonic_buffer_resource`；可把固定 buffer 放在 monotonic upstream
  后面，再由 `std::pmr::synchronized_pool_resource` 作为对外 resource；
- `async_scope` op-state、strand runner keepalive node 和 timer callback callable record
  已受 resource 控制。

参考：

- `example/forge/forge_resource_policy_example.cpp`
- `example/forge/forge_bounded_pipeline_example.cpp`

## Recipe：IO into protocol work（IO 转协议工作）

适用场景：Linux fd readiness 或 Windows IOCP completion 边界，随后切回 CPU runtime
处理协议状态。

使用：

- `forge::io::context`
- Linux: `readable(fd)` / `writable(fd)`
- Linux/Windows: `async_read_some(...)` / `async_write_some(...)`
- `std::execution::continues_on(..., strand.get_scheduler())`

关键点：

- fd / `HANDLE` 和 buffer 是 borrowed，调用方负责生命周期；
- `readable` / `writable` 是 readiness；`async_read_some` / `async_write_some`
  是 borrowed-span convenience，不拥有 buffer；
- Linux pending readiness 支持 close/stop wakeup 和 receiver stop-token 取消；
- Windows IOCP V1 是 completion backend，不提供 `readable` / `writable` readiness
  sender；入队后取消通过 `cancel` / `request_stop` / `shutdown` 触发 `CancelIoEx`。

参考：

- `example/forge/forge_io_readiness_example.cpp`
- `example/forge/forge_io_read_write_example.cpp`
- `example/forge/forge_io_typed_error_example.cpp`
- `example/forge/forge_io_iocp_example.cpp`
- `example/forge/forge_io_pipeline_example.cpp`

## 用预读窗口处理分段输入

[`io::read_until`](forge-io.md#组合器) 每次只向输入流要一个字节。若输入流直接对应
系统读取，短记录也可能需要多次系统调用。可以让调用方持有一块固定大小的存储，
在它上面实现 `io::read_stream`，把这个流传给 `read_until`。用同一个流读后续记录。

- 记录未消费区间 `[begin, end)`。先从这个区间复制到本次请求的目标，耗尽后才补读。
  目标为空时直接返回。若底层同时报告进展和终态，先交付字节，保留终态供消费完毕后处理。
  对成功但没有进展的读取按底层契约处理，避免空转。
- 例如一次读入 64 字节，首条记录含换行共 8 字节。余下 56 字节只在窗口里。
  解析暂停后继续使用这个窗口，切换读者时把余量一并交接。分别设置记录长度上限和窗口大小。
- 异步补读期间让操作状态和目标内存保持有效。发出停止请求后仍要等本次操作完成，
  再释放借用。即便操作已经结束，只要还有未消费数据或下游持有视图，就不能覆盖那段内存。

在 Linux 本地流式 socket 对上发送 1024 条各 8 字节的记录，收到一批后才发送下一批。
下表是一次对照中的 `recv` 次数，含最后一次 EOF。窗口可以减少系统调用，
但逐字节从窗口复制到读取目标仍有成本。调用次数无法直接换算为吞吐量。

| 发送批次 | 直接读取 | 64 字节预读窗口 |
| --- | ---: | ---: |
| 一次发完 | 8193 | 129 |
| 每批最多 13 字节 | 8193 | 632 |
| 每批 1 字节 | 8193 | 8193 |

### 共享切片还是复制

向两个消费者发送同一段数据时，可以为每个消费者单独保存头部和偏移量，共享只读的
载荷存储。用 [`const_buffer`](forge-io.md#缓冲区) 描述各段，按实际传输量推进偏移。
视图不延长存储的生命期，每个还在使用它的消费者都要持有相应的所有者。

按**仍被引用的底层块**计算保留内存。假设慢消费者积压 12 条记录，每条只用独立的
4096 字节块中的 32 字节。共享切片会保留 49152 字节，复制这 12 段只保留 384 字节，
两者都未计元数据。整块都要交付时，共享可省去各做一份副本的成本。选择时同时计量
复制量和最慢消费者造成的积压，必要时[限制在途工作](#限制在途任务并等待异步清理)。

## Recipe：coroutine-native protocol work（协程协议工作）

适用场景：希望把 byte stream protocol 写成 `co_await` 流程，同时仍能和 sender/runtime
设施互通。

使用：

- `forge::io::memory_read_stream` / `memory_write_stream` 做 backend-free 测试；
- `forge::io::read_exactly` / `write_all` / `read_until` 做小型 stream algorithm；
- `forge::io::io_task<T>` 表达 coroutine-native byte IO flow；
- `forge::io::await_sender` / `as_sender` 桥接 sender 与 coroutine；
- `<forge/io/context_await.hpp>` 提供
  `forge::io::async_read_some(context, handle, span)` /
  `async_write_some(...)` coroutine facade；Linux 另有
  `readable(context, fd)` / `writable(context, fd)`。

关键点：

- stream erasure 是 borrowed wrapper，不拥有底层 stream；
- `as_sender(io_task<T>)` 是 single-use bridge；
- IO context 的 fd / `HANDLE` / buffer 仍由调用方拥有；
- Windows IOCP named-pipe coroutine smoke 是后续验证 gate，不是当前默认 Linux lane 的一部分。

参考：

- `example/forge/forge_memory_stream_example.cpp`
- `example/forge/forge_stream_erasure_example.cpp`
- `example/forge/forge_line_protocol_example.cpp`
- `example/forge/forge_coro_io_example.cpp`
- `example/forge/forge_coro_interop_example.cpp`
- `example/forge/forge_context_await_example.cpp`
- `example/forge/forge_coro_line_pipeline_example.cpp`

## Recipe：type erase at boundaries（边界类型擦除）

适用场景：插件边界、队列中存放异构 sender、将具体 scheduler 隐藏在运行时配置后面。

使用：

- `forge::any_scheduler` 擦除 `schedule()` 形状；
- `forge::erased_sender<CompletionSignatures>` 擦除 connectable sender；
- `forge::any_sender_of` / `forge::any_receiver_of` 只用于窄便利场景。

关键点：

- `erased_sender` 支持多个 value shape，并保留声明内的 typed error 形状；
- error 类型必须在目标 `CompletionSignatures` 中显式声明，未声明 typed error 会被编译期拒绝；
- `forge::wait_result(sender)` 可同步消费 value / typed error / stopped 三种结果；
- 如果只需要保存 scheduler，优先 `any_scheduler`，不要在 scheduler 边界上强行使用
  `erased_sender`。

参考：

- `example/forge/forge_any_scheduler_example.cpp`
- `example/forge/forge_type_erased_boundary_example.cpp`
- `example/forge/forge_io_typed_error_example.cpp`
- `example/forge/forge_any_sender_example.cpp`
- `example/forge/forge_any_receiver_example.cpp`

新增原语的评审要求见[贡献指南](contributing-forge-primitives.md)。

## 消费循环与线程预算

推荐 `forge_bounded_pipeline_example.cpp` 的 `forge::task` 消费循环：`co_await` 挂起时释放 worker，单 worker 也能处理后续 strand 工作。其他示例在 worker 内调用 `sync_wait` 会占用线程，可能因线程耗尽死锁，应为阻塞和调度跳转留足线程预算。
阅读 sender 协程和拥有工作时，依次看 [task](../example/forge/forge_task_example.cpp)、[async_scope](../example/forge/forge_async_scope_example.cpp)；`forge::start_detached` 适合外部已保证寿命且不需要观察 error 的工作。
PMR 仅控制明确接入的路径：strand 的 `any_scheduler` 和 timer/channel 的 stop-token 擦除仍走全局堆。
