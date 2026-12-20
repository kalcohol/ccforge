# 协程字节 IO 的设计取舍

> 状态：active

`forge::io` 将字节操作、流、协程与平台后端分开。可以先用内存流实现协议和测试，再接入实际 IO。
这里的接口都是 Forge 扩展。公开契约与平台要求见 [IO 使用说明](../forge-io.md)。

## 选择接口

| 目标 | 直接包含的头文件 | 提供的能力 |
| --- | --- | --- |
| 表示结果和内存区域 | `<forge/io/result.hpp>`、`<forge/io/buffer.hpp>` | `io_result<Ts...>`、借用的字节缓冲区及序列操作 |
| 控制测试输入 | `<forge/io/memory_stream.hpp>` | 内存流和可按脚本返回结果的流 |
| 实现同步协议 | `<forge/io/stream.hpp>` | 流概念、`read_exactly`、`write_all`、`read_until` 和同步流类型擦除 |
| 等待一次读写 | `<forge/io/async_stream.hpp>` | 直接返回可等待对象的流、`immediate_async_stream` 和拥有型异步流类型擦除 |
| 传递执行环境 | `<forge/io/env.hpp>` | `executor_ref`、`io_env`，不要求引入协程实现 |
| 组合协程和 sender | `<forge/io/coro.hpp>` | `io_task`、`await_sender`、`as_sender` |
| 等待定时器 | `<forge/io/timer_await.hpp>` | 在 `forge::timer_context` 上实现的 `async_sleep_for`、`async_sleep_until` |
| 等待平台 IO | `<forge/io/context_await.hpp>`、`<forge/io/io_uring_context.hpp>` | `context` 的协程适配器，或 Linux 上独立的 `io_uring_context` |
| 组合两个结果或设置超时 | `<forge/io/combinators.hpp>` | `when_all_results`、`when_any_results`、`with_timeout` |

`<forge/io.hpp>` 按平台选择 `context`。纯字节接口及协程工具可独立包含。
关闭平台后端后，仍可运行[行协议示例](../../example/forge/forge_line_protocol_example.cpp)
和[内存流协议测试](../forge-cookbook.md#用内存流测试协议)。

## 为什么保留复合结果

一次读取可能同时得到一部分字节和 EOF。若只用错误码退出循环，就无法区分成功与 EOF。
`io_result` 用 `status()` 区分成功、EOF 和错误，并保留已经取得的值。
跨 sender 边界时，`as_sender` 将整个 `io_result` 当作一个值交付，调用方可以先处理有效字节，
再按状态决定是否继续读取。具体写法见 [EOF 循环](../forge-io.md#eof-循环)。

两个子任务的组合也遵循这一规则。

- `when_all_results` 在错误、EOF 或停止时请求另一个子任务停止。
  聚合时，`io_result` 的错误优先于 EOF，EOF 优先于停止，最后才是成功。
  子任务抛出异常或结果存储失败时，组合器改为交付 `set_error(std::exception_ptr)`，不返回部分结果。
- `when_any_results` 在共享状态的锁内选出首先登记终态的子任务，然后请求另一个停止。
  两个子任务都结束后才交付。有结果载荷时，另一方在排空过程中返回的 `io_result` 仍可读取。
- `with_timeout` 将用户任务与定时器组合。定时器先成功时返回 `std::errc::timed_out`，
  外部停止请求与超时分别处理。若任务忽略停止，排空时间可能超过设定的期限。

这些组合器限制为两个输入。扩展到更多输入时，需要同时定义结果存储、终态优先级和排空规则。
参见[组合器](../forge-io.md#组合器)及[超时示例](../../example/forge/forge_coro_timeout_example.cpp)。

## 流的所有权和类型擦除

`any_read_stream` 和 `any_write_stream` 借用底层流。需要跨翻译单元移交所有权时，
`owning_any_*` 可以用指定的 PMR 资源持有具体流对象。资源本身仍由调用方管理。

异步流概念要求读写操作直接返回可等待对象，`await_resume()` 返回 `io_result<std::size_t>`。
`immediate_async_stream` 将同步操作包装成已就绪的可等待对象。同步工作仍在调用时执行。

每个拥有型异步流包装器都内置一个 128 字节、按 `alignof(std::max_align_t)` 对齐的槽位，
一次只容纳一个操作。超出容量或对齐要求会在编译期被拒绝，避免悄悄引入逐次分配。
该限制只适用于包装器，直接调用具体流时不受此限。实际流及协程本身仍可能分配。
[跨翻译单元的示例](../../example/forge/forge_owned_async_stream_example.cpp)采用同一构建配置，
跨版本的插件还需要独立的 ABI 约定。

## 协程、环境与恢复位置

父 `io_task` 等待子任务时使用对称转移。也可以用 `as_sender(io_task<T>, env)` 将任务交给
sender 操作状态持有到完成。任务只消费一次，不能脱离这两种所有权关系独立启动。
需要直接作为 sender 使用的协程，参见[两种协程任务](../forge-utilities.md#两种协程任务)。

`io_env` 借用执行器所依赖的运行时、停止源和内存资源。`as_sender` 融合环境和接收方的停止令牌。
`await_sender` 让协程中的 sender 观察此停止令牌。停止完成表现为 `sender_stopped`，
传播出协程后由 `as_sender` 转回停止通道。传播细节见[取消语义](unified-cancellation-design.md)。

同步完成时，`await_sender` 让协程在 `await_suspend` 返回后继续，避免递归恢复。
异步完成时，后续代码可能运行在定时器、轮询线程或源 sender 的完成线程。
若需要特定的执行位置，先在 `io_env` 中传入执行器，再显式
`co_await forge::io::await_sender(env.executor.schedule())`。
默认构造的 `io_env` 没有执行器，向空执行器调度会交付错误。可用 `if (env.executor)` 检查。
参见[定时器示例](../../example/forge/forge_timer_await_example.cpp)。

## 平台边界

`forge::io::context` 以 sender 为基础，协程通过适配器调用它。
Linux `epoll` 和 macOS `kqueue` 在就绪后执行非阻塞读写，只有前者提供单独的就绪等待。
Windows IOCP 收到的是已提交操作的完成包。
Linux `io_uring` 直接提供可等待对象，sender 调用方可以用 `io_task` 和 `as_sender` 桥接。
显式桥接让每种后端只维护一套原生的操作状态、取消和排空协议。

桥接不改变文件描述符、`HANDLE` 和缓冲区的借用约束。对已启动的操作，能否通过销毁任务提前退出，
取决于叶子操作的弃置契约，详见 [IO 设计笔记](forge-io-design-notes.md)。

## 帧分配与测量

协程调用先创建帧，之后才会执行 `await_transform`。此时从 `io_env::memory` 得到的资源
只能用于后续分配。要控制帧本身的分配来源，请将 `std::allocator_arg_t` 和
`std::pmr::memory_resource*` 放在协程参数列表开头。省略这对参数或传入空资源指针时走全局分配路径。
[io_uring 读写示例](../../example/forge/forge_io_uring_read_write_example.cpp)演示了显式传参。

选择内存池时，分别测量仅创建和销毁帧的开销，以及完整读写的延迟和分配次数。
固定编译选项、帧内数据、请求大小和并发度，区分预热分配与稳态分配。
编译器可能消除子帧分配，桥接、停止回调及具体操作也可能产生独立开销。
若分配和释放发生在不同线程，必须保证所用资源支持这种访问并活到最后一次释放。
对齐与宿主对象参数的限制见 [IO 使用说明](../forge-io.md)。

## 提案基线

下表列出影响这些设计的 [WG21 论文](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/) 版本。
论文编号用于追溯设计依据，标准库支持范围以[回移清单](../backports/README.md)为准。

| 设计问题 | 参考版本 |
| --- | --- |
| 字节缓冲区与平台抽象的边界 | P4036R0、P4100R1 |
| 执行环境、可等待对象和不同任务类型的互操作 | P4003R3、P4007R3、P4088R1、P4089R1、P4172R1 |
| 对称转移、恢复位置及双向桥接 | P2583R4、P4092R1、P4093R1、P4126R1 |
| 错误模型、复合结果与组合器 | P4090R1、P4091R1、P4124R0 |
| 显式帧分配、帧可见性与桥接成本 | P4123R0、P4125R1、P4127R0、P4166R0、P4178R0 |

## 验证方法

在仓库根目录运行 C++23 基线即可覆盖当前配置启用的接口。

```sh
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

改变操作状态、停止回调或取消路径时，还应按[扩展的稳定性基线](forge-stability-baseline.md)
核对 sanitizer 测试和实际平台运行结果。
