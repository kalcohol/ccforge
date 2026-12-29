# `forge::io` 使用说明

`forge::io` 提供字节流、协程与 sender 之间的转换，以及可选的系统 IO 后端。
它属于 Forge 扩展，所有接口都在 `forge::io` 下。字节流和协程可以独立于系统后端使用。

| 使用场景 | 接口与平台 |
| --- | --- |
| 可移植的字节读写、协程和测试 | 直接包含下列头文件。macOS 和 BSD 也会构建这部分测试和示例。 |
| 等待文件描述符就绪 | Linux 上用 `forge::io::context` 的 `readable` / `writable`。 |
| 提交一次读写，用 sender 接收实际传输量 | `forge::io::context` 在 Linux 上使用 epoll 和 eventfd，在 macOS 上使用 kqueue，在 Windows 上使用 IOCP。 |
| 从协程直接等待完成队列 | Linux 上单独启用 `forge::io::io_uring_context`。 |

[macOS 后端](#macos-本地流)支持已连接的非阻塞本地流套接字。其他 BSD 平台仍可使用可移植接口。
网络连接管理、地址解析、套接字选项和 TLS 由应用负责。
有关平台探测、取消和错误处理的取舍，见[可选后端设计原则](roadmap/forge-backend-proof-policy.md)。

## 纯 byte vocabulary

按需包含对应的头文件。即使禁用系统后端，仍可使用内存流和协程。
接口的设计依据见[协程与字节流](roadmap/coroutine-native-io.md)。

```cpp
#include <forge/io/result.hpp>
#include <forge/io/buffer.hpp>
#include <forge/io/memory_stream.hpp>
#include <forge/io/stream.hpp>
#include <forge/io/async_stream.hpp> // direct-awaitable concepts and owning erasure
#include <forge/io/env.hpp> // executor_ref and io_env without coroutine machinery
#include <forge/io/coro.hpp> // io_task and sender interop
#include <forge/io/timer_await.hpp> // backend-free timer coroutine facade
#include <forge/io/context_await.hpp> // coroutine facade over context backend
#include <forge/io/combinators.hpp> // two-task IO result combinators
```

`<forge/io.hpp>` 是系统 IO 后端的入口。即使没有可用后端也可包含此头文件，
此时不声明 `forge::io::context`。字节流、协程和组合器需直接包含上面的头文件。

### 结果与 EOF

`forge::io::io_result<Ts...>` 是以 `std::error_code` 为首元素的 compound result，
同时带一个轻量状态位：`value`、`eof` 或 `error`。它保留原有 structured binding
形状：

```cpp
forge::io::io_result<std::size_t> result{
    std::make_error_code(std::errc::connection_reset),
    12};

auto [ec, n] = result;
```

`ec` 永远存在；`result.has_value()` / `static_cast<bool>(result)` 表示成功，
`result.eof()` 表示 EOF，`ec` 非空表示 routine error。EOF 不使用 error channel，
但 payload 仍保留，用于表达 partial IO progress。普通 IO 失败不需要通过异常传播。
保留 `std::error_code` 作为 tuple element 0 是为了让既有 structured-binding 代码继续编译；
需要区分 EOF 的代码必须检查 `result` 或 `result.eof()`，不能只检查 `ec`。
Tuple access 通过 `forge::io` 中的 ADL `get` 提供；支持 structured binding，未承诺
`std::get<0>(result)` 这一非必要拼写。

### 缓冲区

`forge::io::const_buffer` 和 `forge::io::mutable_buffer` 是 borrowed byte-region
descriptors。它们不拥有内存，只记录 pointer 和 byte count。`buffer_size`、
`buffer_empty`、`buffer_prefix` 和 `buffer_copy` 覆盖单 buffer 与 scatter/gather
buffer sequence 的最小用法；单个 source/destination region 即使重叠也按
`memmove` 语义复制。纯 vocabulary 不受 `FORGE_ENABLE_FORGE_IO` backend gate
控制；backend gate 仍只控制 OS IO context、backend examples 和 backend tests。

### 内存流

`forge::io::memory_read_stream`、`forge::io::memory_write_stream`、
`forge::io::memory_stream` 和 `forge::io::scripted_read_stream` 是同一条路线的第二批
backend-free 测试设施。它们提供与真实 byte stream 相同的 `read_some` /
`write_some` 结果形状，但不打开 socket、pipe、file，也不依赖 `forge::io::context`。

- `memory_read_stream` 从 borrowed input 读取，支持配置单次最大读量，用于稳定复现
  short read 和 EOF；调用方必须保证输入 memory 活过 stream 使用期。为避免常见悬垂误用，
  直接从临时 `std::string` 构造会被拒绝。`max_read_size == 0` 是显式的 no-limit 值，
  等价于默认的 `dynamic_extent_limit`。
- `memory_write_stream` 写入 owned storage，或写入 borrowed output buffer；只有容量
  限制会造成 short write。`bytes()` 返回的是 view；owned storage 后续写入可能 reallocate，
  因而会使之前取得的 span 失效。若一次 owned-storage 写入会使总长度超出 container
  可表示范围，则返回 `std::errc::value_too_large` 和 `0` byte progress。
- `memory_stream` 把一个 read side 和一个 write side 合在一起，适合 request/response
  风格的小型协议测试；`written_bytes()` 与 `memory_write_stream::bytes()` 有相同的 span
  invalidation 规则。
- `scripted_read_stream` 按脚本返回 bytes、EOF、错误，或 “bytes 后错误”。EOF 使用
  `result.eof()` 状态，通常由 `io_result<T...>::end_of_file(...)` 构造；error code
  为空，byte count 保留。错误路径仍返回
  `0` byte progress；需要 partial progress 时使用 “bytes 后错误”，这样返回的 byte count
  一定对应已经写入 caller buffer 的 bytes。

这些类型的直接价值是让 length-prefixed、line-oriented、frame parser 等协议层可以在
没有 OS backend 的构建里测试 partial IO、EOF 和错误传播。它们不是网络库，不提供 TCP、
DNS、TLS、地址解析、listener、连接管理或 buffer policy framework。

`<forge/io/stream.hpp>` 在这些测试流之上定义最小同步 byte stream 边界：

- `read_stream<T>`：`T&` 支持用 prvalue `mutable_buffer` 调用 `read_some(...)`，返回
  `io_result<std::size_t>`。
- `write_stream<T>`：`T&` 支持用 prvalue `const_buffer` 调用 `write_some(...)`，返回
  `io_result<std::size_t>`。
- `read_write_stream<T>`：同时满足 read/write 两侧。
- `read_exactly(stream, mutable_buffer)` 和 `write_all(stream, const_buffer)` 是小型验证
  算法；遇到 stream error 时返回累计 byte count。`read_exactly` 遇到提前 EOF 时返回
  EOF 状态和累计 byte count，包括一次 read 同时报告 progress 与 EOF 的情况；
  如果同一次 read 的 progress 恰好填满目标 buffer，则完整读取优先并返回 value；
  `write_all` 遇到容量耗尽导致的 `0` byte progress 时仍返回
  `std::errc::io_error` 和累计 byte count，因为 write side 没有 EOF 语义。
- `read_until(stream, std::string&, delimiter, max_bytes)` 是小型 line/record helper；
  它逐 byte 读取直到 delimiter，输出包含 delimiter，routine error 仍通过
  `io_result` 返回并保留已读取文本。提前 EOF 返回 EOF 状态并保留 partial line；
  若同一次 read 同时读到 delimiter 和 EOF，则 delimiter 完成优先并返回成功；
  超过 `max_bytes` 时返回
  `std::errc::message_size` 和累计 byte count。注意 `max_bytes` 缺省值为
  `SIZE_MAX`（不设上限）：面对不可信 peer 时必须传入显式上限，否则一条永不出现
  delimiter 的流会让 output 无界增长直至内存耗尽。
  处理连续记录时，参见[调用方持有的预读窗口和共享切片](forge-cookbook.md#用预读窗口处理分段输入)。
- `any_read_stream` 和 `any_write_stream` 是 non-owning borrowed wrappers。构造时只保存
  目标 stream 的地址和一个函数指针；copy/move 只复制这条引用，调用方必须保证 concrete
  stream 比 erased wrapper 活得更久。空 wrapper 调用会返回
  `std::errc::bad_address`，不抛异常。
- `owning_any_read_stream` 和 `owning_any_write_stream` 是 move-only owning wrappers。
  构造时用可注入的 `std::pmr::memory_resource*` 为 concrete stream object 做一次分配；
  `read_some` / `write_some` 仍是直接 vtable 调用，不做 operation allocation。Resource
  是 borrowed，必须比 wrapper 活得更久；concrete stream 自己借用的 buffer 或其它资源仍由
  调用方保证生命周期。移动后的 source 与 reset 后的 wrapper 都为空，调用返回
  `std::errc::bad_address`。

这层的设计目标是 separate-compilation friendly 的协议边界：协议函数可以接收
`any_read_stream&` / `any_write_stream&`，测试时传入 `memory_read_stream` 或
`scripted_read_stream`；需要跨调用边界转移 concrete object 所有权时可改收对应
`owning_any_*` 类型。这些包装器仅由头文件提供，不承诺跨版本稳定 ABI 或固定
wrapper 对象布局。

`<forge/io/async_stream.hpp>` 在同一 byte-stream vocabulary 上增加 direct-awaitable
protocol 和 owning async erasure：

- `async_read_stream<T>` 要求 `T&.read_some(mutable_buffer{})` 返回 prvalue object；
  该对象满足 `io_awaitable`，且 `await_resume()` 精确返回
  `io_result<std::size_t>`。`async_write_stream<T>` 对
  `write_some(const_buffer{})` 有同样规则；`async_read_write_stream<T>` 同时满足两侧。
  返回 `io_task` 的 stream 不属于这个 direct-awaitable concept。
- `immediate_async_stream<Stream>` 拥有一个同步 `read_stream` / `write_stream`，调用时立即
  执行同步 operation，再返回 ready awaitable。它是 backend-free 的测试与迁移适配器，
  不会把同步工作异步调度。
- `owning_any_async_read_stream` / `owning_any_async_write_stream` 用可注入 PMR resource
  持有 concrete stream object，并把每次 concrete awaitable 构造到 wrapper 内的
  128-byte、`alignof(std::max_align_t)` operation slot。超出 size/alignment 的 awaitable
  在 owning wrapper 构造约束处被 compile-time 拒绝，不会隐式退化成 heap allocation。
- Erasure layer 自己只在 wrapper 构造/析构时分配/释放 concrete stream object；每次
  `read_some` / `write_some` 不向该 resource 分配。这个声明不覆盖 concrete
  stream/awaitable、`io_task` coroutine frame、sender bridge 或标准库内部 allocation。
- 每个 read wrapper 或 write wrapper 只允许一个 in-flight operation。重叠调用返回 ready
  awaitable，其 result error 是 `std::errc::operation_in_progress`；空 wrapper 返回
  `std::errc::bad_address`。未开始 await 就丢弃 operation handle 会释放 slot。
- `erased_io_awaitable`、buffer、concrete stream 的 borrowed dependencies 和 PMR resource
  都必须活到 `await_resume()` 完成。Active operation 存在时 move/reset 抛
  `std::logic_error`；销毁 active wrapper 会 `std::terminate()`。通用 erasure 无法替
  concrete backend 发明 cancel/drain，因此等待 coroutine 也不得在 suspension 中途销毁。

固定 vtable 和 inline operation slot 让同一构建中的 separate-TU 协议边界不需要知道
concrete stream 类型，但这不是 plugin ABI 承诺。
`example/forge/forge_owned_async_stream_example.cpp` 与
`forge_owned_async_stream_protocol.cc` 分属不同 translation units：main TU 构造
`immediate_async_stream<memory_read_stream>`，protocol TU 只通过
`owning_any_async_read_stream&` 执行 coroutine read loop。

### 组合器

以下三个组合器采用 P4124 风格的错误和停止处理。
`when_all_results(first, second, env)`、`when_any_results(first, second, env)` 和基于后者的
`with_timeout(task, duration, timer_context, env)`。它们只接受
`io_task<io_result<...>>`，并返回 sender；它们不是 `std::execution::when_all` /
`when_any` 的替代品，也不组合任意 sender。

`when_all_results` 的 value payload 是
`when_all_result<First, Second>`，其中 `first` / `second` 是各自 child
`io_result` 的 `std::optional` slot。这样 routine error 或 EOF 触发 sibling stop 时，
已经完成的子任务结果仍可保留。
子任务抛出异常，或存储、移动结果时抛出异常，组合器会交付 `set_error(std::exception_ptr)`，
此时无法读取部分结果。没有异常时，按以下顺序确定聚合结果。

1. 任一 child `io_result` 为 error：aggregate `io_result` 为 error，使用 index 最小的
   child error code，并保留 child slots；
2. 否则任一 child 为 EOF：aggregate `io_result` 为 EOF，并保留 child slots；
3. 否则任一 child stopped 或被 sibling stop 后没有产出 `io_result`：aggregate sender
   交付 `set_stopped()`；
4. 否则两个 child 都是 value：aggregate `io_result` 为 value。

child error / EOF / stopped 都会请求 shared stop source，pending sibling 会通过
`as_sender` 的 fused stop-token 观察到 stop。组合器只处理两个子操作的 IO 结果，
不支持可变数量的输入、自定义优先级策略或独立拥有的结果存储。
`when_all_results` 允许 consumer receiver 在 terminal completion callback 内同步销毁
已连接的 operation-state；value 路径和 sibling-stop 重入路径都有 sanitizer
regression test。这个保证不改变 `as_sender` 的 source-sender lifetime 约束：
source operation-state 仍必须允许在其 receiver completion callback 内销毁。
`example/forge/forge_coro_combinator_example.cpp` 展示了 value+EOF 和 value+error
组合时如何检查 aggregate status，并读取保留下来的 child partial result。

`when_any_results` 的 value payload 是
`when_any_result<First, Second>`：除两个 optional result slot 外，还包含 `winner`
index。Winner 是 shared-state mutex 下第一个被接受的 terminal callback；不是跨线程不可观测的
wall-clock 时刻。两个 callback 并发时，`0` 或 `1` 都是合法 winner。实现先启动 first child，
再启动 second child，因此 first inline-complete 时会在 second 启动前获胜。

选出 winner 后会请求 shared stop，但 aggregate 仍等两个 child 都到达 terminal callback 才
交付。Loser 若响应 stop，其 slot 为空；若忽略 stop 并经 value channel 交付 late
`io_result`，该 result（包括 EOF/error 和 partial progress）保留在 slot 中，但不会覆盖
winner 状态。Downstream stop request 本身不是 terminal；如果 child 忽略 stop 并先交付
value，它仍可成为 winner。行为表如下：

| # | 首个 terminal | loser | aggregate / payload |
| --- | --- | --- | --- |
| 1 | value | stopped | value；仅 winner slot |
| 2 | value | late value | value；两个 slots |
| 3 | error `io_result` | stopped | winner error code；仅 winner slot |
| 4 | error `io_result` | late value/error/EOF result | winner error code；两个 slots，loser 状态保留 |
| 5 | EOF `io_result` | stopped | EOF；仅 winner slot |
| 6 | EOF `io_result` | late value/error/EOF result | EOF；两个 slots，loser 状态保留 |
| 7 | stopped | stopped | `set_stopped()`；无 payload |
| 8 | stopped | late value | `set_stopped()`；late child 只用于 drain |
| 9 | downstream stop，两个 child 响应 | first observed stopped | `set_stopped()` |
| 10 | downstream stop，某 child 忽略并先 value-complete | stopped 或 late result | value；可用 slots |
| 11 | 两个 terminal 并发 | 任一完成顺序 | winner `0`/`1` 均允许；winner 状态控制 aggregate |
| 12 | winner sender `set_error` / start throw，或 aggregate move 失败 | drain | `set_error(exception_ptr)` |

Loser 的 sender `set_error` 不覆盖已选 winner；它没有 `io_result` slot。Completion 在 helper
mutex 外交付且 exactly-once。`when_any_results` 的 consumer receiver 不得在 aggregate
terminal completion callback 内同步销毁 connected operation-state；应在 callback 返回后再
销毁。该限制是当前支持的 aggregate contract，不推断其他 `as_sender` 用法的保证。

`with_timeout` 把用户 task 放在 index `0`，把 `async_sleep_for` 放在 index `1`。Timer
value 先完成时，aggregate 映射为 `std::errc::timed_out`，仍保留用户 task 在 drain 期间产生的
late partial slot；用户 task 先完成时，它的原 value/error/EOF 状态保持不变并请求停止 timer。
对仍 pending 的 task，零或负 duration 会走 timeout；若 task 在 first-child start 中 inline
完成，则 task 先获胜。External stop 继续交付 stopped，而不是伪装成 timeout。
`example/forge/forge_coro_timeout_example.cpp` 用 scripted memory read 展示 task-first 与
timer-first 两条路径。

[挂起读取示例](../example/forge/forge_io_timeout_example.cpp)先在写端仍打开的空管道上启动读取。
数据和计时器都可能先到。即使聚合结果为 `timed_out`，也应查看 `payload.first` 是否保存了读取结果。
若有，按实际字节数处理已读数据。示例仅在没有读取结果且已知管道里有数据时才再次读取。
正常 EOF、外部停止和超时分别处理。

[共享上下文示例](../example/forge/forge_io_shared_reads_example.cpp)让两条连接共用一个 IO 上下文
和一个定时器。第一条连接保持待读，第二条连续接收单字节采样。接收者通知外部持有者时，
两个子操作的回调可能还在返回途中。若每次都调用 `timers.wait()`，还会等到第一条连接的
定时器结束。

这里的回调只可能在外部持有者、单个 IO 轮询线程和单个定时器线程上运行。
持有者等 `start` 返回并收到终态通知后，向两个工作线程各提交一个后续操作。
一项读取独立控制连接上的一个字节，另一项等待零时长定时器。两个工作线程各自串行交付，
所以两项都成功且确认在各自的工作线程上执行后，持有者就可以销毁本次限时读的操作状态。
这样不需要等业务连接可写。示例也检查了一次无数据时的超时。

这套做法每次多用两项操作，要求上下文持续运行，且没有其他线程同时取消或关闭连接。
只能由工作线程之外的持有者阻塞等待。示例遇到确认失败会终止程序。
服务若要处理这类失败，应继续持有操作状态并安排受控排空。多线程 IOCP、可重入的执行器或
会转交其他线程的子任务需要各自的回调退出保证。

[写入与排空示例](../example/forge/forge_io_write_drain_example.cpp)让本地套接字的对端暂停读取，
直到发送缓冲区写满，再分别尝试取消、超时和恢复读取。计时器先完成时，排空期间仍可能写入
部分数据。若 `payload.first` 保存了成功的写入结果，将其中的字节数加到此前已写的偏移量上。
若协议允许续写，只提交剩余部分。写入完成只说明本端已接受这些字节，对端是否处理了消息
要由协议确认。示例选择结束写方向，让对端逐字节核对已写前缀并读取 EOF。

示例为一次会话独占两个上下文。外部线程收到终止信号后关闭 IO 入口，等待轮询线程和计时器回调退出，
再销毁连接的操作并归还缓冲区。共享上下文的应用应由所有者统一排空，单个请求不能关闭其他请求的入口。

同一连接允许多条消息在途时，按序号分别记录写入进度和对端确认。停止发起新写入后，
若协议仍允许接收确认，可以继续读到确认齐全或期限届满。等待读写各自结束，
计入排空期间的实际进度，再结算每条消息。

以逐条确认的长度前缀协议为例。假设关闭时收到第 3 条、第 1 条和重复的第 3 条确认，
第 2 条的确认只读到一半。

| 本端进度 | 如何结算 |
| --- | --- |
| 前三帧已完整写入 | 第 1、3 条各确认一次。第 2 条结果未知，不能从第 3 条的确认推断成功。 |
| 第四帧写完了长度前缀和部分正文 | 保留已写偏移。若要沿用同一字节流，须先补完该帧，否则对端会把下一帧的字节读作正文。 |
| 第五帧仍在队列中 | 记为已接纳但未发出，与队满时未接纳的消息分开处理。 |

如果无需保留正文以备续写或重发，可以在最后一次借用结束后归还缓冲区，
仅保存序号和进度用于后续确认。另见[最新状态和必须确认的命令](forge-cookbook.md#最新状态和必须确认的命令)。

`<forge/io/env.hpp>` 独立提供 `executor_ref` 和 `io_env`。
`<forge/io/coro.hpp>` 包含该头文件，提供 `io_task` 及其与 sender 互通的接口。

- `executor_ref` 是对现有 Forge scheduler 的窄适配，内部使用 `forge::any_scheduler`，
  当前只承诺能产生 schedule sender。
- `io_env` 携带 `executor_ref`、`std::inplace_stop_token` 和可选
  `std::pmr::memory_resource*`。它是轻量 borrowed environment：`executor_ref`、
  stop token 和 memory resource pointer 都不拥有底层 runtime。若使用
  `std::inplace_stop_source` 提供 token，source 必须活过使用该 `io_env` 的
  `as_sender(io_task<T>, env)` operation 或父 `io_task` await 链。
- `io_awaitable<T>` 检查 awaitable 是否提供
  `await_suspend(std::coroutine_handle<>, io_env const*)` 形态。
- `io_task` 的 `co_await` 保留 awaitable 的值类别：lvalue awaitable 是 borrowed，必须活过
  对应 suspension；rvalue awaitable 会被 coroutine frame 持有。
- `io_task<T>` 把 `io_env` 传给能读取环境的 awaitable。它本身不满足 sender 概念，
  也不提供独立启动的 `start()`。
  支持的 ownership 形态只有两种：在父 `io_task` 内 `co_await` 子 task，或用
  `as_sender(io_task<T>, env)` 交给 sender operation-state 持有到 terminal completion。
- `this_io_env()` 是 immediate awaitable，用于在 coroutine 内读取当前 `io_env`。

`io_env` 可以跨协程传递停止令牌、资源指针和调度器句柄。父子 `io_task` 之间使用
对称转移。定时器和 `context` 通过适配器等待已有的 sender，io_uring 直接提供 awaitable。

弃置任务链所用的栈空间不随链长增长。timer、epoll 与 kqueue 的源操作可安全弃置，析构返回后不再访问其状态或借用缓冲区。
io_uring、IOCP 和 erased async stream 的 in-flight operation 不允许弃置，违反 borrowed 契约会 `std::terminate()`。
机制说明见[IO 设计笔记](roadmap/forge-io-design-notes.md)。

`io_task` 帧分配支持 P4127 的显式参数路径：coroutine 参数列表以
`(std::allocator_arg_t, std::pmr::memory_resource*)` 开头时，coroutine frame 从该
resource 分配；其余 coroutine 保持全局 operator new 路径。

```cpp
auto parse(std::allocator_arg_t, std::pmr::memory_resource*, int seed)
    -> forge::io::io_task<int> {
    co_return seed + 1;
}

std::pmr::unsynchronized_pool_resource pool;
auto task = parse(std::allocator_arg, &pool, 40);
```

规则与边界：

- 显式帧分配的 resource 接收配对的释放请求；机制见[IO 设计笔记](roadmap/forge-io-design-notes.md)。
- resource 为 null 时回退全局路径。
- 帧分配失败以异常从 coroutine 调用表达式传播；刻意不提供
  `get_return_object_on_allocation_failure`，避免把 throwing resource 误判成空 task。
- 传播是显式的：父 coroutine 以 `co_await child(std::allocator_arg, env.memory, ...)`
  转传。HALO 可能合法地 elide 被内联的子帧，此时 resource 观察到的分配次数减少。
- member/lambda coroutine 同样被识别：[dcl.fct.def.coroutine]/9 允许实现把
  implicit object 参数排在声明参数之前传给 `operator new`（GCC 传，Clang 目前
  不传），promise 按 `std::generator` 的 allocator 协议提供 This-aware 重载，
  两类编译器上都命中显式 resource 而不是静默回退全局堆。
- 线程安全由调用方保证：帧的 deallocate 发生在 coroutine 最终完成或被弃置的
  线程上，不保证与 allocate 同线程。跨线程 resume 的 task（如经由
  `runtime_context` 或 `io_uring` 完成路径）必须使用线程安全 resource
  （`synchronized_pool_resource`、`new_delete_resource`）；
  `unsynchronized_pool_resource` 仅适用于单线程 event loop 或外部同步的场景。
- 对齐边界（陷阱警告）：coroutine 帧分配不参与 aligned-new 重载选择，帧对齐
  需求超过 `__STDCPP_DEFAULT_NEW_ALIGNMENT__` 的 coroutine（例如持有
  `alignas(64)` local）会静默拿到默认对齐的存储，没有任何编译期或运行期
  诊断（GCC 16 / Clang 19 实测：local 落在 mod 64 == 16 的地址上）。过对齐
  状态必须放到间接持有的 storage（堆分配或对齐 buffer）里，不要放帧内。

调用 `await_transform` 时子协程的帧已经分配，`io_env::memory` 只能提示
awaitable 或 operation 如何分配内部存储，无法为已经创建的帧选择资源。
显式传参让调用方在创建协程时就能确定分配来源，避免依赖线程局部状态。

显式帧分配用于控制分配来源和次数；具体性能应在应用负载下测量。

### Sender 桥接

Sender interop 分两层：

- 对 `forge::task`，使用 `<execution>` 中的
  `std::execution::with_awaitable_senders` / `as_awaitable`。
- 对 `forge::io::io_task<T>`，使用显式
  `forge::io::await_sender(sender)` 在 coroutine 内 await sender。它会把
  sender value 作为 `std::tuple<...>`（或多 value alternative 的 `std::variant`）返回，
  error 以异常重新抛出，stopped 以 `sender_stopped` 抛出，并把 `io_env` 的 stop token
  暴露给 receiver env。
- `forge::io::as_sender(io_task<T>, io_env)` 把简单 `io_task<T>` 暴露成
  sender，completion shape 是 `set_value(T)` / `set_error(std::exception_ptr)` /
  `set_stopped()`；`io_task<void>` 使用 `set_value()`。该 bridge 是 single-use：
  connect 会 move 走 task，并由 operation-state 持有 task 与 `io_env` 副本直到完成。
  operation-state 会把传入的 `io_env.stop_token` 与连接方 receiver/env stop token
  融合；任一 stop source 请求都会让 coroutine 内的 `await_sender` 观察到 stopped。
  与 `forge::task`（backport `std::execution` 的 task）不同，`as_sender` 的 receiver
  可以在 completion callback 内同步销毁已连接的 operation-state：task 链的弃置仲裁
  会把 frame 销毁推迟到正在回卷的 resume 尾部（见弃置语义一节），
  `when_all_results` 的自毁聚合测试钉住该行为。
- `io_result<Ts...>` 不会被 `as_sender` 隐式拆成 sender value/error channels。若 coroutine
  返回 `io_result<std::size_t>`，它作为单个 value 传出，保留 error code 与 partial byte count。
  需要把 compound I/O result 转成 sender channels 时，应写显式 adapter，避免静默丢失
  partial progress。

`forge::io::sender_stopped` 是可复制、nothrow 构造的独立类型，不派生自
`std::exception`；`what() const noexcept` 仍返回稳定诊断字符串。这是有意的行为变更：
`catch (const std::exception&)` 不再吞掉 stopped。需要观察取消时可显式捕获
`const forge::io::sender_stopped&` 并 `throw;` 保留 stopped completion；通用
`catch (...)` 也应重新抛出取消。显式捕获后正常返回仍交付 value，抛出其他异常则交付
error，`io_task` 不保存 sticky stopped 状态。

`await_sender(sender)` 当前在源 sender 的 completion 线程上 resume coroutine，不会自动
hop 到 `io_env.executor`。如果源 sender inline 完成，awaiter 会在 `await_suspend`
返回后继续 coroutine，避免从 completion callback 递归 resume。经 `context_await.hpp`
等待后端操作时，协程可能在 Linux 或 macOS 的轮询线程、Windows 的 IOCP 完成线程上继续执行。
需要切回业务 executor 时，应显式
`co_await await_sender(env.executor.schedule())`。

`await_sender` 的 source sender 还必须满足常见 sender-awaitable 的 lifetime 约束：它的
operation-state 不能要求 receiver completion callback 返回后才允许销毁。`await_sender`
会在 completion 中 resume coroutine；若 coroutine 随即完成，awaiter 会随 frame 一起析构。
这与 `forge::task` 对自定义 receiver 的 final-suspend 约束同类。需要 await 不满足该约束的
sender 时，应先经由一个 owning/queued adapter 把 completion hop 到安全 owner 上。

`<forge/io/timer_await.hpp>` 是对既有 `forge::timer_context` sender 的 backend-free
coroutine facade：

- `async_sleep_for(context, duration)` 和 `async_sleep_until(context, deadline)` 返回
  `io_task<io_result<>>`。正常到期返回 value 状态。
- Timer sender 的 stopped completion 不会被压成 `io_result` error；经
  `as_sender(io_task<T>)` 消费时仍交付 stopped。Timer sender 只有 value/stopped channel；
  connect-time exception 中的 `std::system_error` 保留 error code，其它异常映射为
  `std::errc::io_error`。
- 正常到期在 timer worker thread 上恢复 coroutine；pre-stopped、shutdown 后启动或
  start-time allocation failure 可以在启动线程同步恢复。两条路径都不会自动 hop 到
  `io_env.executor`，需要时应显式 await `env.executor.schedule()`。
- `timer_context&` 只在 facade 调用期间 borrowed；返回 task 持有 timer sender 的共享
  state。销毁 context 会 shutdown 该 state，使尚未完成的 sleep 观察 stopped。
- 使用自定义 receiver 连接 `as_sender(async_sleep_...)` 时，仍必须遵守
  `as_sender(io_task<T>)` 的 operation-state lifetime 约束。观察 terminal signal 后若要立即
  销毁 operation-state，应先用 `timer_context::wait()` drain source callback。

`<forge/io/context_await.hpp>` 是 `forge::io` 下对现有
`forge::io::context` 的 coroutine facade。它不是新的 backend contract，也不是 socket API；
在 backend 关闭时可以直接 include，但不会暴露需要 `forge::io::context` 的函数。

- `async_read_some(context, handle, std::span<std::byte>)` 和
  `async_write_some(context, handle, std::span<const std::byte>)` 返回
  `io_task<io_result<std::size_t>>`。成功时 byte count 来自现有 backend sender。
- backend 的 `set_error(std::exception_ptr)` 会映射成 `io_result` 的 `std::error_code`；
  `std::system_error` 保留原始 code，其它异常退化为 `std::errc::io_error`。当前 backend
  error path 没有 partial byte count，因此 failure payload 是 `0`。
- `async_read_some(context, handle, non_empty_buffer)` 看到 byte count `0` 时会映射成
  EOF 状态；零长度 read 仍是成功 `0`。`async_write_some` 不合成 EOF。
  Windows pipe 上对端的合法零字节写也可能让非空 read 成功返回 `0`；facade 同样将其
  映射为 EOF，因此适用协议不能用零字节写作为非 EOF 信号。这是 facade 的语义限制；
  raw byte sender 仍交付 `set_value(0)`，不会自动重试。
- backend 的 `set_stopped()` 不会被压成 error code；`as_sender(io_task<T>)` 仍把它交付为
  stopped channel。
- Linux `readable(context, fd)` / `writable(context, fd)` 返回 `io_task<io_result<>>`，
  只表示 readiness 完成，没有 byte count。真实 `read(2)` / `write(2)` 仍由用户代码执行。
- handle、span buffer 和 `context` 都是 borrowed；调用方必须保证它们活到 operation
  完成。`context` 析构仍可能因为 `shutdown()` / `wait()` 而阻塞。

## 使用选择

- 协议 parser/unit test：优先用 `memory_read_stream`、`memory_write_stream` 和
  `scripted_read_stream`，覆盖 short read、EOF、错误和 partial progress。
- non-owning separate-compilation 边界：接收 `any_read_stream&` /
  `any_write_stream&`，让调用方保持 concrete stream 存活。
- 需要转移 concrete stream ownership 的边界：同步使用 `owning_any_read_stream` /
  `owning_any_write_stream`；direct-awaitable coroutine protocol 使用
  `owning_any_async_read_stream` / `owning_any_async_write_stream`，并遵守 single-flight
  与 active-operation lifetime 规则。
- coroutine 与 sender runtime 互通：在 `io_task` 内使用 `await_sender(sender)`，
  或用 `as_sender(io_task<T>)` 把 coroutine operation 暴露给 sender consumer。
- Coroutine sleep：使用 backend-free `<forge/io/timer_await.hpp>`；需要回到业务 executor
  时在 sleep 后显式 await `env.executor.schedule()`。
- Two-child race/deadline：使用 `when_any_results` 或 `with_timeout`，并保留 connected
  operation-state 直到两个 child 的 terminal callbacks 均已返回。
- 已有 OS backend handoff：只在需要现有 `forge::io::context` 时使用
  `<forge/io/context_await.hpp>`；fd/HANDLE、buffer 和 context lifetime 仍由调用方负责。
- Linux io_uring 完成队列：使用
  `<forge/io/io_uring_context.hpp>` 的 `async_read_some` / `async_write_some`；
  awaitable/fd/buffer 是 borrowed，coroutine 恢复发生在 poller thread 上。

## 平台与 gate

- `FORGE_ENABLE_FORGE_IO=AUTO` 在探测成功时启用 Linux epoll、macOS kqueue 或 Windows IOCP。
  没有可用后端时跳过系统上下文及其测试和示例。
- `FORGE_ENABLE_FORGE_IO=ON` 要求目标平台有可用的系统后端，否则配置失败。
- `FORGE_ENABLE_FORGE_IO=OFF`：禁用 OS backend、`forge::io::context` 以及
  backend-specific examples/tests。`error.hpp`、`result.hpp`、`buffer.hpp`、
  `memory_stream.hpp`、`stream.hpp`、`async_stream.hpp`、`coro.hpp`、
  `timer_await.hpp`、`combinators.hpp` 和 `context_await.hpp` 等 direct headers 仍可使用；对应的
  backend-free tests/examples 仍由 `FORGE_TEST_ENABLE_FORGE_IO` 和 example build 开关控制。

`<forge/io.hpp>` 在没有 backend 时可以 include，但不会暴露 `forge::io::context`。
链接 `forge::forge` 时，CMake target 会提供一组一致的 backend feature macros；consumer
不应手工定义它们：

- `FORGE_HAS_FORGE_IO_BACKEND`：至少选中了一个 OS backend，因而可以使用
  `<forge/io/context.hpp>`；
- `FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND`：选中 Linux epoll backend，并提供
  `readable` / `writable` / `*_typed` readiness surface；
- `FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND` 表示可用[本地流字节读写](#macos-本地流)。
- `FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND`：选中 Windows IOCP backend，提供
  completion-based byte IO surface，不提供 Linux readiness surface。
- `FORGE_HAS_FORGE_IO_URING_BACKEND`：由 gate
  `FORGE_ENABLE_FORGE_IO_URING=AUTO/ON/OFF` 控制的 Linux io_uring
  完成后端，暴露 `<forge/io/io_uring_context.hpp>`。它不参与
  `<forge/io.hpp>` 的 portable context 选择，与 epoll readiness backend 并存。
  该 gate 从属于父 gate：`FORGE_ENABLE_FORGE_IO=OFF` 时 io_uring backend 与其
  测试/示例一并关闭（`FORGE_ENABLE_FORGE_IO_URING=ON` 与父 gate OFF 的组合是
  configure 错误），保证 `forge_io|example_forge_io` 审计不变量成立。

Portable source 应使用 per-backend macro 守卫 backend-specific API；参考
`example/forge/forge_context_await_example.cpp`。

## API 概览

```cpp
#include <forge/io.hpp>

forge::io::context io;

#if defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
auto readable = io.readable(fd);
auto writable = io.writable(fd);
#endif

std::array<std::byte, 4096> input;
auto read = io.async_read_some(fd, std::span{input});
```

Linux `readable(fd)` / `writable(fd)` 返回 sender，完成形状为：

```cpp
std::execution::set_value_t()
std::execution::set_error_t(std::exception_ptr)
std::execution::set_stopped_t()
```

`set_value()` 只表示 fd 已经 ready；真正的 `read(2)` / `write(2)` 仍由用户代码执行。
这避免 readiness API 过早承诺 buffer lifetime、partial IO、EOF 和 retry 策略。

Linux `async_read_some(fd, std::span<std::byte>)` 和
`async_write_some(fd, std::span<const std::byte>)` 会先等待相应 readiness，再执行一次
`read(2)` / `write(2)`，完成形状为：

```cpp
std::execution::set_value_t(std::size_t)
std::execution::set_error_t(std::exception_ptr)
std::execution::set_stopped_t()
```

返回值是该次 syscall 的 byte count。这些 convenience sender 要求 fd 处于
nonblocking 模式；如果传入 blocking fd，poller thread 可能在后续 syscall 中被阻塞。
epoll backend 的实际 `read(2)` / `write(2)` syscall 在单个 poller
线程上执行，所有 fd 的数据拷贝互相串行化；高吞吐或大 buffer 场景应换用
io_uring backend 或自行分片。
epoll operation 可安全弃置，析构返回后不会再访问其状态或借用 buffer；机制见[IO 设计笔记](roadmap/forge-io-design-notes.md)。
空 span 是特殊情况：Linux backend 不等待 readiness，直接完成 `set_value(0)`。
`0` 对 read 表示 EOF 或零长度 buffer；write 可能因非阻塞 fd 状态只完成部分 bytes。
span 是 borrowed，调用方必须保证 buffer 活到 operation 完成。`EINTR` 会重试；
其它 syscall error 通过 `std::exception_ptr` 传出。
因为 Linux backend 使用 level-triggered readiness，ready 到实际 syscall 之间如果有其它
consumer 抽干 fd，`EAGAIN` / `EWOULDBLOCK` 会作为普通 syscall error 通过
`set_error(std::exception_ptr)` 传播。

Windows `async_read_some(HANDLE, std::span<std::byte>)` 和
`async_write_some(HANDLE, std::span<const std::byte>)` 直接发起 overlapped IO，并通过
IOCP completion 完成。返回值同样是该次 operation 的 byte count。Read completion
遇到 byte-stream EOF（例如 named pipe peer close）时返回 `0`。传入的
`HANDLE` 必须支持 overlapped IO，且未绑定到其它 completion port；它面向 named pipe /
socket-like byte stream，不提供 random-access file offset 参数。`start()` 在 context 全局锁下
发起 `ReadFile` / `WriteFile`，提交与 completion 处理互相串行化；单次传输长度按
`DWORD` 上限（4GB-1）钳制为 short IO，`*_some` 语义由调用方循环补齐。生命周期
状态通常通过 completion-port packet 唤醒 worker；若该 packet 发布失败，worker 的
有界等待仍会重新观察 `close()` / `request_stop()`，不会永久停在 GQCS。

## Typed-error variants（类型化错误变体）

默认 IO API 使用 `set_error(std::exception_ptr)`，保持与其它 Forge runtime sender
一致。需要在插件边界或 erased sender 边界保留错误分类时，可以使用 opt-in `_typed`
变体：

```cpp
#if defined(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
auto ready = io.readable_typed(fd);
#endif
auto read = io.async_read_some_typed(fd, span);  // Linux or macOS fd, or Windows HANDLE
```

typed 变体的 completion signatures 使用：

```cpp
std::execution::set_error_t(forge::io::error)
```

`forge::io::error` 是小型 closed-set error 值：

- `error_kind::invalid_handle`
- `error_kind::operation_in_progress`
- `error_kind::would_block`
- `error_kind::system`
- `error_kind::unknown`

`error::code` 保留底层 `std::error_code`。typed wrapper 将 `std::system_error` 映射为 `forge::io::error`；其他异常映射为 `error_kind::unknown` 与 `std::errc::io_error`，保留失败分类但丢弃原始异常详情。需要完整异常诊断时使用默认 `std::exception_ptr` API。

Linux 的就绪 sender 可以通过 `forge::erased_sender` 擦除类型，再用 `forge::wait_result` 同步消费。

```cpp
using ready = forge::erased_sender<
    std::execution::completion_signatures<
        std::execution::set_value_t(),
        std::execution::set_error_t(forge::io::error),
        std::execution::set_stopped_t()>>;

ready op{io.readable_typed(fd)};
auto result = forge::wait_result(std::move(op));
if (auto* error = result.error_if<forge::io::error>()) {
    // inspect error->kind and error->code
}
```

## FD / HANDLE lifetime（句柄生命周期）

fd / `HANDLE` 都是 borrowed。`forge::io::context` 不拥有 OS handle。

调用方必须保证 OS handle 在 pending operation 完成、`cancel(...)` 后 drain，或
context `shutdown()` / `wait()` 之后再关闭。否则 OS 可能复用同一个 handle value，
让 pending operation 观察到错误对象。

在创建上下文之前用 RAII 对象持有句柄。所有提交者退出后，在外部线程调用
`shutdown()` 和 `wait()`，最后释放句柄。只想结束一个方向的等待时，使用该操作的停止令牌。
`cancel(fd)` 会同时请求取消这个描述符上的读和写。

### 用写半关闭标记请求结束

[Linux 与 macOS 共用的套接字示例](../example/forge/forge_io_half_close_example.cpp)用本地 `socketpair` 模拟一次请求和响应。
客户端循环等待 `async_write_some` 写完请求，再调用 `shutdown(fd, SHUT_WR)`。
服务端用非空缓冲区反复读取，直到 `async_read_some` 返回零字节，才在同一连接上回复。
客户端仍可读出响应。这个协议每个方向只能发送一条消息，因为半关闭后该方向无法继续写入。
两端的 `forge::unique_resource` 都持有描述符，直到任务结束且 IO 上下文排空。

## Lifecycle（生命周期）

`forge::io::context` 是 owning runtime primitive，析构会 `shutdown()` + `wait()`，
因此可能阻塞。

Linux、macOS 和 Windows 上的接收方都可以在工作线程的完成回调里销毁上下文。
`wait()` 会避免等待自己，工作线程持有上下文状态直至收尾结束。这项保证只覆盖上下文自身。
`context_options::memory` 指向的资源，包括调用方替换的默认资源，必须活过分离的工作线程、
待处理记录和回调的最终释放。推荐由外部所有者先 `shutdown()` / `wait()`，再按逆序销毁上下文和资源。

Context drain 只覆盖 context 已接受的 operation 和 poller worker，不会 join 调用方的
submission thread。开始 teardown 前必须先停止并 join 仍可能并发调用 readiness /
read-write sender `start()` 的线程；shutdown 后被拒绝的 operation 可以在该 submitter
线程内同步完成为 stopped。若 external submission 尚未 quiescent，仅调用
`shutdown()` / `wait()` 不能保护 completion 所访问的 user state。

- `close()` 关闭提交入口。已接纳的操作仍可完成，排空后轮询线程退出。单独调用
  `close()` 之后再等待，可能仍然需要对端有进展。
- `request_stop()`：请求取消 pending operation。若取消先赢，operation 以 `set_stopped()`
  完成；若它和 OS 成功 completion 竞态并输掉，operation 仍会交付 `set_value(...)`。
- `shutdown()`：`close()` + `request_stop()`。
- `wait()`：等待 poller thread 退出。若从 poller completion 内调用，会避免 self-join。
- `cancel(fd)` / `cancel(HANDLE)` 请求取消该句柄上的操作。调用返回时仍可能有未交付的结果。
  需要复用缓冲区或依赖字节进度时，等旧操作交付终态再提交下一项。

Linux readiness operation 会观察 receiver stop token：operation `start()` 前如果 token 已请求，
会直接 `set_stopped()`；如果 operation 已经进入 pending fd table 且 token 后续请求停止，
context 会把该 pending waiter 从 fd table 移除、更新 epoll interest、唤醒 poller，并在
mutex 外完成 `set_stopped()`。不带 stoppable token 的 pending waiter 仍由 readiness、
`cancel(fd)`、context `request_stop()` 或 `shutdown()` 完成。

Windows IOCP operation 也会观察 receiver stop token：`start()` 前如果 token 已请求，
会直接 `set_stopped()`；operation 接受后若 token 请求停止，context 会调用
`CancelIoEx(handle, &overlapped)` 请求取消。IOCP 取消仍是 completion-based：最终
receiver completion 和 pending record 释放发生在 completion packet 被 poller drain 之后。
不带 stoppable token 的 pending operation 仍由 `cancel(HANDLE)`、context
`request_stop()` 或 `shutdown()` 完成。

## Readiness 规则

Linux epoll 对每个 fd 最多允许一个待读操作和一个待写操作。重复提交同一
fd/readiness kind 会让新的 operation 以 `set_error(std::exception_ptr)` 完成，内部错误为
`std::errc::operation_in_progress`。

read/write readiness 使用 level-triggered epoll。`EPOLLERR` / `EPOLLHUP` 也会唤醒
readiness sender，让用户后续 syscall 读取真实错误或 EOF。

Readiness completion 只交付 advisory hint，不保证随后非阻塞 `read(2)` / `write(2)` 成功。
同一 fd 的 waiter 取消后重新注册，新 waiter 可能消费 `epoll_wait` 已取回的旧批次
readiness hint；取消不保证新旧通知的代次隔离。调用方必须处理 `EAGAIN` /
`EWOULDBLOCK`，需要继续等待时应重新注册 readiness waiter。

Completion 不会在 context mutex 下运行。callback 默认在 IO poller thread 上执行；重 CPU
工作应显式切到 `static_thread_pool`、`runtime_context` 或 `strand`：

```cpp
auto work = std::execution::continues_on(
    io.readable(fd),
    runtime.get_scheduler())
  | std::execution::then([fd] {
        // do read(2) here
    });
```

## macOS 本地流

在支持的 macOS 目标上，`forge::io::context` 持有一个 kqueue 和一条轮询线程。
[写半关闭示例](../example/forge/forge_io_half_close_example.cpp)展示了如何用 `socketpair` 建立连接，
循环处理短读写，并在同一连接上收完请求后再发送响应。

### 启用条件

- 目标是原生 arm64 macOS，最低部署版本为 12.0。x86_64、包含它的通用二进制、模拟器和
  Mac Catalyst 都不选择该后端。部署版本留空时，探测以编译器的实际目标为准。
- CMake 使用目标 SDK 编译并链接探测程序。安装包在使用它的项目中重新探测。
  启用后端后，每个包含上下文的翻译单元都要满足同样的目标条件，并能看到
  `MSG_DONTWAIT` 与 `MSG_NOSIGNAL`。改变部署版本后请用相应设置重新配置。
  实机覆盖见[平台验证](testing.md#macos-ssh-验证)。

### 端点与字节进度

提供已连接、设置了 `O_NONBLOCK` 的 `AF_UNIX/SOCK_STREAM` 描述符。TCP 套接字、管道和文件不在支持范围内。
连接双方只传送字节，不附带控制消息。
保持端点和非阻塞模式有效，每个方向由一个操作独占，包括通过其他描述符或另一上下文访问时。
同一个 fd 可同时等待一次读和一次写。同向重复提交会使新操作报告 `operation_in_progress`。
只在该方向的操作结束后执行本端半关闭。`fork` 后子进程不能沿用父进程正在运行的上下文。

`async_read_some(fd, buffer)` 和 `async_write_some(fd, buffer)` 使用与 Linux 一样的字节完成签名。
macOS 上没有单独的 `readable` 或 `writable`。启动时先处理已请求的停止，再处理空缓冲区，
随后才检查上下文是否关闭。空缓冲区成功返回零，不等待就绪。后端不调整套接字水位，
自定义水位时应自行验证唤醒时机。

| 一次非空操作的结果 | 调用方如何继续 |
| --- | --- |
| 短读或短写 | 按实际字节数推进，再提交剩余部分。一次最多请求 `INT_MAX` 字节 |
| 对端关闭写方向 | 先读完尾数据。非空读成功返回零才是 EOF |
| 就绪后返回 `EAGAIN` 或 `EWOULDBLOCK` | 本次操作以错误结束。`_typed` 归为 `would_block`，可按应用期限重新提交 |
| `EINTR` 且没有进展 | 后端在重试前再次检查停止 |
| 对端已关闭且写入返回 `EPIPE` | 接收系统错误。发送使用 `MSG_NOSIGNAL`，不改进程信号处置或套接字选项 |

### 取消与交付

`cancel(fd)` 在返回前撤销仍在等待的读写登记。正常撤销的请求不再占用读写方向，
已开始传输的操作仍可交付实际结果。此时可以用独立存储尝试提交下一项，其他提交者仍可先占用该方向。
复用原缓冲区、依赖流位置或关闭句柄时，遵守[句柄生命周期](#fd--handle-lifetime句柄生命周期)。
单项停止只针对对应请求。接纳前可以内联完成，已接纳的请求由轮询线程在内部锁外交付。
可从终态回调内发起新工作，避免在这个线程上阻塞等待它后续才会交付的结果。

`context_options::max_events` 控制一批最多取回的通知数，默认 64，零按一条处理。
在途请求数可以超过这个值。若设置超过 `INT_MAX`，构造函数抛出 `std::length_error`。
`context_options::memory` 指定的资源须支持并发访问，并活过所有引用它的
sender、操作和线程。若在轮询回调中销毁上下文，尾部工作仍会继续。短寿命资源或可卸载模块应由外部
所有者在排空后回收，避免在回调里同时销毁上下文和它借用的资源。

## Windows IOCP 规则

IOCP 通过完成包报告已提交操作的结果，不提供 `readable()` / `writable()`。
字节流支持单次读写、取消和 EOF 映射。消息模式读取遇到 `ERROR_MORE_DATA` 时，
会通过值通道返回已传输的字节数。消息边界与后续分片由调用方管理。

- handle 必须以 overlapped 模式创建；
- handle 必须保持有效直到 operation completion 或 context drain；
- 一个 handle 不应同时绑定到其它 IOCP；
- `async_read_some` / `async_write_some` 是 one-shot operation。
- span 大于 Windows 单次 `DWORD` byte-count 上限时，one-shot operation 只提交
  `DWORD_MAX` 字节；返回的 byte count 仍表示本次实际进度，剩余部分由调用方继续提交。
- context 首次关联 handle 时会请求 `FILE_SKIP_COMPLETION_PORT_ON_SUCCESS`。请求成功时，
  overlapped 调用同步成功后会立即交付 byte count，且不会再产生 completion packet；
  请求失败时，context 会保留 operation，直到普通 completion packet 被 worker drain。
  两条路径都保证 pending record 在任何可能到达的 packet 处理完之前不会被回收或复用。
- 不接收外部 `OVERLAPPED*` 包，也不允许同一 HANDLE 上混用用户自发的 overlapped
  IO；worker 会丢弃不属于本 context pending record 的 completion packet。
- 读写接口不接收随机访问文件的偏移量参数。不要依赖隐式文件指针。

每次启动 operation 都会尝试把 handle 关联到 context IOCP。如果同一个 live handle
已经关联过，Windows 可能拒绝重复关联，此时 backend 使用内部 associated-handle cache
确认这是已知 handle 并继续。context 会记录每个关联 handle 的 active operation
计数，并在后续启动 operation 时清理已经 idle 且系统确认 invalid 的旧 borrowed handle
记录。这样 OS 关闭并复用相同 HANDLE 数值时，新 handle 仍会先被重新尝试关联。缓存只记录借入的
handle。context 不拥有这些 handle，调用方仍须管理其生命周期。

## io_uring completion backend（coroutine-native proof）

`<forge/io/io_uring_context.hpp>` 提供 `forge::io::io_uring_context`。
这个上下文持有 SQ/CQ 映射和专用的轮询线程。读写操作返回直接实现 `io_awaitable`
协议的非协程操作状态对象。需要 sender 时，用 `io_task` 封装操作并调用
`as_sender(io_task, env)`。这层转换会分配协程帧。
各平台的就绪与完成模型、接口取舍见[后端设计说明](roadmap/forge-io-backend-spi.md)。

```cpp
#include <forge/io/io_uring_context.hpp>

forge::io::io_uring_context ring;

auto echo = [](forge::io::io_uring_context& ring, int write_fd, int read_fd,
               std::span<const std::byte> out, std::span<std::byte> in)
    -> forge::io::io_task<forge::io::io_result<std::size_t>> {
    auto wrote = co_await forge::io::async_write_some(ring, write_fd, out);
    if (!wrote.has_value()) {
        co_return wrote;
    }
    co_return co_await forge::io::async_read_some(ring, read_fd, in);
};
```

语义要点：

- `async_read_some(context, fd, span)` / `async_write_some(context, fd, span)`
  是 one-shot stream IO（SQE offset 固定 `-1`），结果为 `io_result<std::size_t>`。
  提交先进入由 awaitable 自身承载的队列，不等待 poller 确认，也不分配额外的请求节点；
  数据 SQE 与取消/生命周期 SQE 统一由常驻 poller 提交。启动线程退出不会取消已接受的
  I/O，两个 context 的 coroutine 可以互相 await 而不阻塞对方的提交进展。
  short IO 照实交付；CQE 负值以 `std::generic_category()` 的正 errno 映射为
  error（含 `-EINTR`，不模拟 readiness backend 的重试）。
- 对端关闭的 pipe/socket 写以 `EPIPE` error 交付，包括写请求因背压挂起后才关闭的情况。
  写 SQE 使用 `IOSQE_ASYNC`，不让延迟写在提交线程的 task-work 路径重发；每次
  `io_uring_enter` 仍包在与 epoll backend 相同的线程局部 SIGPIPE guard 内。
  进程的 SIGPIPE 处置不被改动；写请求承担强制异步执行的调度开销。
- CQE 由 poller thread drain，并在 backend lock 外直接 resume 等待的 coroutine；
  已接受请求的 continuation 在发布前准备完毕，即使完成早于启动函数返回，
  后续 coroutine body 也运行在 poller thread 上；需要业务 executor affinity 时显式
  await `env.executor.schedule()`。
- env stop 预检失败、context 已 `close()`/`request_stop()` 时 operation 不进入
  ring，`await_resume()` 抛 `sender_stopped`；空 buffer 在 stop 预检之后、任何
  context 咨询之前内联完成 value `0`（对齐 epoll 先例）。
- 非空 READ 的 CQE `res == 0` 映射 EOF；stop 请求触发的 `-ECANCELED` 映射
  stopped，无 stop 请求的 `-ECANCELED` 是普通 `operation_canceled` error；正常
  value/error 先于 cancellation 完成时照实交付，late cancel 不覆盖。
- receiver/env stop token 对已 accepted operation 触发 `IORING_OP_ASYNC_CANCEL`
  best-effort 取消；cancel CQE 是 administrative drain，用户终态只由 target CQE
  决定。一旦为某 operation 发布了 cancel SQE，该 operation 等 target 与 cancel
  两个 CQE 都 drain 后才 resume，防止 user_data 地址被后续 operation 复用。
- `close()` 幂等拒新且不取消；`request_stop()` 拒新并为所有在飞 operation 排队
  cancel；`shutdown()` 等价于两者之和；析构执行 `shutdown()` + `wait()`，可阻塞。
  从 poller thread 上的 completion 内析构 context 走 detach 路径，非拥有的 memory
  resource 必须活过 detached poller 的最终释放尾部。
- awaitable、fd、buffer、context 都是 borrowed：必须活到 `await_resume()`；悬挂中
  的 operation 不得被弃置（例如销毁尚未完成的 `io_task`）。该契约由析构护栏强制：
  已提交、尚未 resume 的 awaitable 在析构时 `std::terminate()`，避免 kernel 向已
  释放的 frame/buffer 写入这类延迟内存破坏。护栏有意不区分 CQE 是否已 drain：
  未 resume 的 operation 可能还挂在 poller 的侵入式 ready 链上（链节点与
  continuation 就在协程帧里），任何"已完成未恢复"窗口的销毁同样不安全。
  `erased_io_awaitable` 有同型护栏：已启动未 resume 的 erased operation 在析构
  时 `std::terminate()`（否则 slot 永久 active、后端完成会 resume 已释放的帧）。
- SQ 满且 flush 后仍无法接纳时，operation 以
  `std::errc::no_buffer_space` error 完成（由 poller 处理排队请求时决定）；poller 遇到非 EINTR/EAGAIN/EBUSY 的
  `io_uring_enter` 硬错误会停机，届时仍悬挂的 awaiter 不会被恢复。构造期的同步 NOP
  往返检查只能排除初始状态下无法使用环的环境。停机后
  新提交一律以 stopped 完成；`context.last_error()` 只返回这类让 poller 停机的
  硬错误（默认零值），用于把后端死亡与 `request_stop()`/`close()` 的优雅排空
  区分开。可恢复的观测（flush 重试错误、瞬态唤醒饱和、异常 administrative CQE
  结果）单独记录，经 `context.last_flush_diagnostic()` 读取，非零只说明环
  繁忙或受压，不代表后端死亡；后续成功的 flush 或一次成功的唤醒往返（唤醒
  NOP 的 CQE 以非负结果返回）证明提交通路已恢复，会把该诊断清零，因此读到
  的非零值不是陈旧历史。硬错后仍悬挂的 operation 的 buffer 保持
  borrowed（其 CQE 不再被 drain），强行销毁这些 frame 会触发上述 terminate
  护栏而不是静默 UAF。
- 所有带 `to_submit > 0` 的 enter 都在 context submission mutex 下串行；poller
  的 GETEVENTS 不顺带消费 SQ。数据 SQE 的 flush 硬失败后，
  只有 shared SQ head 证明尾项尚未被消费时才由 poller 回退并交付 `no_buffer_space`；若 head
  已前进，kernel ownership 已成立，operation 留在 registry 直到 CQE drain。这避免
  并发 poller 消费与 tail 回退造成 ring 失配或悬空 user_data。
- poller 同时等待 CQ readiness 与独立的 control eventfd；operation 取消和生命周期
  转换会唤醒该 eventfd，不依赖 cancel SQE 或唤醒 NOP 的 flush 成功。连续提交失败
  后仍由 poller 重试，不需要额外的 `close()` 或新的 I/O 才能恢复取消进展。
  空闲等待每秒检查一次 CQ 丢失计数；该计数非零时按后端硬错误停机，不会静默等待。
- 生命周期唤醒对 flush 硬失败有自愈路径：`close()`/`request_stop()`/`shutdown()`
  请求的唤醒 NOP 若暂时无法发布或 flush 失败（如瞬态 ENOMEM），由 poller 重试
  发布与提交，直至内核接纳；`wait()`（含析构）只等待排空并 join，不接管 SQ 提交。
- io_uring awaitable 的 operation state 超过异步流类型擦除的 128 字节槽位，
  `owning_any_async_*` 按设计在编译期拒绝它；direct async stream concept
  （`async_read_stream` / `async_write_stream`）适配不受影响。

构造在 ring setup、`IORING_REGISTER_PROBE` 必需 opcode 集合或同步 NOP round-trip
失败时抛 `std::system_error`。受限沙箱（容器默认 seccomp 等）通常在构造期以
`ENOSYS`/`EPERM`/`EACCES` 表现；runtime tests 在 AUTO gate 下以 77 skip，显式 `ON`
时视为失败。自定义 seccomp 验证通道见 `scripts/probe-io-uring-container.sh`。
Portable 验证允许该通道对 runtime-unavailable 返回有界 skip；release evidence 可设置
`FORGE_IO_URING_REQUIRE_RUNTIME=1`，把同一情况升级为失败。该 gate 只验证 Linux，和
Windows/MSVC matrix 无关。

该后端不提供 socket 建连、accept、DNS、TLS、SQPOLL、注册缓冲区、multishot、
链式 SQE 或显式文件偏移量接口。构建不要求安装 liburing。

## Resource policy（资源策略）

`forge::io::context_options{.memory = resource}` 控制 context state、pending fd map、
event buffer 和 receiver record 等 context-owned allocation。Linux backend 从 pending
map 摘下 record 后，通过 record 内嵌的 intrusive action chain 在锁外完成 receiver；
readiness、cancel、shutdown 和 error completion 的 deferred batch 本身不再分配。
resource 非拥有，必须比 context 活得更久。
若 context 在自己的 completion 中析构并 detach worker，resource 还必须活过随后发生的
state/record terminal release tail；仅活到 context destructor 返回并不够。

这不控制用户 fd、用户 buffer，也不承诺标准库内部对象零分配。

## 示例

- `example/forge/forge_line_protocol_example.cpp`：`read_until` + memory streams 上的
  tiny line request/response。
- `example/forge/forge_coro_line_pipeline_example.cpp`：memory stream read -> coroutine
  parse -> strand state update -> response write 的 runtime composition smoke。
- `example/forge/forge_coro_timeout_example.cpp`：scripted memory read 的 task-first 与
  timer-first timeout 路径。
- `example/forge/forge_owned_async_stream_example.cpp`：main/protocol 两个 translation units
  之间的 owning direct-awaitable stream boundary。
- `example/forge/forge_timer_await_example.cpp`：timer worker 上恢复 coroutine，再显式 hop 到
  `io_env.executor`。
- `example/forge/forge_io_readiness_example.cpp`：nonblocking pipe + `readable(fd)`。
- `example/forge/forge_io_pipeline_example.cpp`：IO readiness -> strand continuation ->
  channel message。
- `example/forge/forge_io_read_write_example.cpp`：borrowed span + async read/write convenience。
- [分批读取示例](../example/forge/forge_io_batch_example.cpp)用显式资源分配协程帧，每次从 Linux 管道
  取得最多三个采样值。换到工作线程后只汇总完整的采样值，单独报告 EOF 处的不完整记录。
- [写半关闭示例](../example/forge/forge_io_half_close_example.cpp)用两个协程分别扮演客户端和服务端，双方都用 EOF 标记消息结束。
- `example/forge/forge_context_await_example.cpp`：coroutine facade over context sender；
  Linux 下演示 await readiness 后由用户代码执行 nonblocking `read(2)`。
- `example/forge/forge_io_iocp_example.cpp`：Windows named pipe + IOCP async read/write。
- `example/forge/forge_io_uring_read_write_example.cpp`：io_uring completion backend 上的
  coroutine-native write -> read round trip，echo coroutine 经显式 allocator 参数把
  frame 放进 pool resource；runtime 受限沙箱下打印 skip 信息退出。

## 完成在哪个线程恢复

异步完成时，epoll 与 kqueue 的轮询线程、timer 的定时器线程、IOCP 工作线程和 io_uring 轮询线程通常直接恢复等待的协程。若操作在启动或检查就绪时内联完成，协程可在当前调用线程继续执行，不能一概认为会切换线程。

`with_timeout` 中的 `winner` 只表示哪一方先被接受。即使读取先完成，组合操作也要等定时器
响应停止，后续代码可能在定时器线程上恢复。要访问只归某个线程所有的会话状态，
应在访问前显式切回该线程。在 `forge::task` 中，若 `session` 是负责该会话的
`forge::single_thread_context`，可在等待组合结果后执行
`co_await std::execution::schedule(session.get_scheduler());`。这个调度只决定本次恢复的位置，
再次挂起后还要按新的等待对象判断。

在 `io_task` 内需要业务执行器的线程归属时，使用 `co_await forge::io::await_sender(env.executor.schedule())`；`await_sender` 将 sender 桥接为 IO awaitable。该擦除路径会额外为 operation state 分配一次内存；底层 scheduler 自身的排队、调度和分配成本另计。不要在完成线程中执行长时间阻塞工作。

## EOF 循环

EOF 时 `auto [ec, n]` 中的 `ec` 为空，单独 `if (ec) break;` 会造成空转。读取非空 buffer 的循环可写成：

```cpp
for (;;) {
    auto result = co_await stream.read_some(buffer);
    auto [ec, n] = result;
    if (result.status() == forge::io::io_status::error) break;
    // Consume n bytes here, including partial progress at EOF.
    if (result.eof() || n == 0) break;
}
```

## 放弃在飞操作

| 后端 / 边界 | 销毁在飞 operation |
| --- | --- |
| epoll | 安全注销，不再交付 |
| kqueue | 撤销等待或排队中的交付，同步等待其他线程已认领的传输或交付 |
| timer | 安全注销并同步在途交付 |
| io_uring | 终止程序 |
| IOCP | 终止程序 |
| 擦除后的异步流 | 终止程序 |

## io_uring 配置与装箱

`io_uring_context_options{.memory = resource, .entries = 64}` 设置非拥有资源与 ring 请求深度；64 是默认 entries。资源必须线程安全并活过 detached poller 的最终释放。
原生 awaitable 超过 owning erasure 的 slot；可自行编写只持有堆上 operation 指针的小型 awaitable，转发 await 协议并保证在飞状态存活，以接入 `owning_any_async_*`。每次操作多一次堆分配，仍必须遵守不可弃置契约。

### io_result 参考

| 接口 | 含义 |
| --- | --- |
| `io_status` / `status()` | value、eof、error 三种状态；error code 非空时为 error |
| `success(values...)` | 创建 value 状态 |
| `failure(ec, values...)` | 创建 error 状态，允许 ec 为空 |
| `end_of_file(values...)` | 创建 EOF 状态并保留 partial progress |
| `error()` / `values()` | 按值类别访问 error code 与 payload tuple |
| ADL `get<I>` | tuple element 0 为 error code，其余为 payload |

`status()`、`has_value()`、`eof()` 是分类依据；空 error code 不意味着成功，`failure({}, ...)` 仍是 error。`as_sender` 把整个 `io_result` 作为单个 value 传递，不隐式拆分为 sender 的 value/error 通道。
