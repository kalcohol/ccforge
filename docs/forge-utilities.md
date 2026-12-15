# `forge::` 扩展工具

`include/forge/` 下的头文件是 Forge 自带的实用扩展，不是标准 backport，也不向
`namespace std` 注入名字。它们的目标是补齐使用 `std::execution` 时常见的运行时设施，
让下游不必为基本线程池、单线程执行上下文、定时器和窄类型擦除再写一套本地胶水。

头文件命名也按这两层区分：标准 backport 模仿标准库入口，使用 `<execution>`、
`<utility>` 这类无扩展名头；非标准 `forge::` 扩展保持 `<forge/*.hpp>` 形式。

## 组件维护状态

所有 Forge 扩展和配方仍处于实验阶段。维护中的组件可继续改进，保留既有测试、消毒器和平台覆盖。
共享实现与聚合头沿用所服务组件的维护要求。两档均不承诺 API 或 ABI 稳定。
公开接口发生不兼容改动时，须提供迁移说明，并在批次报告中列出改动。
新增公开能力需要明确的调用场景、测试和文档，决策规则见[贡献指南](contributing-forge-primitives.md)。

| 状态 | 组件 |
| --- | --- |
| **Experimental** | [`scope_exit`](#scope-exit)、[`synchronized`](#synchronized)、[`async_semaphore`](#async-semaphore)（独立试用） |
| **Experimental · maintained** | 任务与作用域，包括 `task`、`async_scope`、`start_detached`、`split` |
| **Experimental · maintained** | 调度与通信，包括 `static_thread_pool`、`strand`、`system_context`、`single_thread_context`、`timer_context`、`runtime_context` 和消息通道（含 `bounded_channel`） |
| **Experimental · maintained** | 资源与结果，包括 `unique_resource`、`resource_context`、`resource_policy`、`wait_result` |
| **Experimental · maintained** | 类型擦除，包括 `any_sender`、`erased_sender`、`any_receiver`、`any_scheduler`、`any_stop_token` |
| **Experimental · maintained** | 整个 IO 层，包括字节流、协程适配、IO 类型擦除和系统后端 |
| **Experimental · maintained** | SIMD 别名（`simd_abi`、`simd_native_abi`）、`empty_env`、`sync_wait`、`transfer_just`、`bulk*` |
| **Experimental · maintained** | 可选[配方](../recipes/README.md)（`forge::recipes`），包括 `run_with_async_drain`、`bounded_pipeline`、`read_line` 和 `write_line` |

运行时对象的 `close()` / `request_stop()` / `shutdown()` / `wait()` 语义见
[forge runtime lifecycle contract](forge-runtime.md)。新增 `forge::` 运行时设施应先
对齐这份契约，再扩展具体行为。

## 与标准执行设施如何取舍

新代码先检查所需的完成通道、任务由谁持有，以及等待后能否继续提交。下表中的标准名称属于
`std::execution`，可用范围见[执行库回移说明](backports/execution.md)。四项扩展都保留现有实现。

| 扩展 | 何时选标准设施 | 保留扩展的依据 |
|---|---|---|
| `forge::system_context` | 只需提交并行工作且已选定提供者时，可用 `get_parallel_scheduler()` 取得 `parallel_scheduler`。[回移默认后端](backports/execution.md#选择并行调度后端)在 Linux 上按 CPU 亲和性和可见的 cgroup 配额确定目标线程数，其他系统用 `std::thread::hardware_concurrency()`，目标下限为 2。 | [扩展的共享池](../example/forge/forge_system_context_example.cpp)取 `std::thread::hardware_concurrency()` 个线程，返回 0 时用 1 个。扩展提供具体线程池的调度器，允许查询线程数、关闭池和[等待排空](../test/forge/runtime/test_forge_thread_pool.cpp)。同时向共享池和回移默认后端提交工作会启动两个独立的进程级线程池。切换入口还需核对链接要求和调度错误通道。 |
| `forge::async_scope` | 需要显式结束一组工作时，可用 `counting_scope` 和 `spawn`，或用 `associate` 绑定关联并自行管理操作。 | [资源上下文](../include/forge/resource_context.hpp)向作用域传递内存资源，并用布尔值报告是否接收工作。[作用域测试](../test/forge/runtime/test_forge_async_scope.cpp)覆盖重复等待、收集首个异常和回收节点。`wait()` 后可继续提交，标准 `join` 完成后作用域结束。 |
| `forge::start_detached` | 已有作用域令牌，工作只会无值成功或停止时，优先用 `spawn`。 | [串行调度示例](../example/forge/forge_strand_example.cpp)无需令牌。扩展在空环境中连接，丢弃成功值，[收到错误时终止程序](../test/forge/runtime/test_forge_start_detached.cpp)。用 `spawn` 实现同一接口时，等待临时作用域会推迟返回。即使共享进程级作用域以省去等待，仍须管理关联、适配值和错误通道，而且 `spawn` 会采用 sender 提供的分配器并传入子操作的环境。 |
| `forge::task<T>` | 工具链提供标准 `task` 且恢复调度和环境要求相符时，优先选标准任务。 | [协程示例](../example/forge/forge_task_example.cpp)使用扩展任务。[桥接测试](../test/forge/runtime/test_forge_task_bridge.cpp)覆盖它与 sender 的组合。标准任务默认采用 `affine`，可能把协程调回启动调度器。原生 sender 核心可用时也未必提供标准任务。 |

[有界流水线](../recipes/include/forge/recipes/execution/bounded_pipeline.hpp)保留 `forge::task`，
让消费者在 `co_await schedule(serial.get_scheduler())` 完成时直接恢复。
用 `static_thread_pool` 驱动 `serial` 时，[流水线测试](../test/forge/runtime/test_forge_recipe_bounded_pipeline.cpp)
验证每次 `sink` 调用都在这个 strand 内执行。同步完成调度时有[额外限制](../recipes/README.md#有界流水线)。

[按行读写](../recipes/include/forge/recipes/io/line_protocol.hpp)调用 `io/stream.hpp`
的同步读写函数，返回 `io_result`，不依赖任务类型。

## 按用途选择头文件

链接 `forge::forge` 后，按需选择当前平台和工具链支持的公开头文件。路径相对 `include/forge/`，
例如 `channel.hpp` 写作 `<forge/channel.hpp>`。表中按用途分组，维护状态仍以上表为准。

| 用途 | 头文件 |
| --- | --- |
| 管理资源、退出作用域时清理、保护共享值 | `unique_resource.hpp`、`scope_exit.hpp`、`synchronized.hpp` |
| 指定内存资源 | `resource_policy.hpp` |
| 取得 SIMD ABI 类型别名 | `simd.hpp` |
| 调度工作、串行执行、设置定时器 | `static_thread_pool.hpp`、`strand.hpp`、`timer_context.hpp` |
| 选用单线程、进程共享或组合式运行时上下文 | `single_thread_context.hpp`、`system_context.hpp`、`runtime_context.hpp`、`resource_context.hpp` |
| 传递消息、限制在途工作量 | `channel.hpp`、`async_semaphore.hpp` |
| 编写协程任务、管理子任务、共享一次执行的结果 | `task.hpp`、`async_scope.hpp`、`split.hpp` |
| 分离启动、同步取得带类型的结果 | `start_detached.hpp`、`wait_result.hpp` |
| 擦除 sender、receiver、调度器和停止令牌的具体类型 | `any_sender.hpp`、`erased_sender.hpp`、`any_receiver.hpp`、`any_scheduler.hpp`、`any_stop_token.hpp` |
| 组合标准执行算法、简化调用 | `execution_extensions.hpp`、`bulk.hpp` |
| 表示 IO 缓冲区、结果、错误和环境 | `io/buffer.hpp`、`io/result.hpp`、`io/error.hpp`、`io/env.hpp` |
| 读写同步流、内存流和异步流 | `io/stream.hpp`、`io/memory_stream.hpp`、`io/async_stream.hpp` |
| 桥接 IO 协程和 sender、组合操作、等待定时器或系统 IO | `io/coro.hpp`、`io/combinators.hpp`、`io/timer_await.hpp`、`io/context_await.hpp` |
| 使用平台 IO 上下文或独立的 Linux io_uring 后端 | `io/context.hpp`、`io/io_uring_context.hpp` |
| 聚合常用执行设施、按平台选择 IO 后端 | `execution.hpp`、`io.hpp` |

[`<forge/execution.hpp>`](../include/forge/execution.hpp) 包含常用运行时和类型擦除设施，以及
`execution_extensions.hpp`。使用 `bulk` 系列或 `async_semaphore` 时请直接包含对应头文件。

`forge::any_stop_token` 是 Forge extension 的 copyable stop-token type erasure，直接入口是
`<forge/any_stop_token.hpp>`。当前标准 execution vocabulary 不定义
`std::any_stop_token`；Forge 不向 `namespace std` 注入这个非标准名字。分别擦除但引用
同一个逻辑 stop state 的 token 比较相等。已支持的标准 stop-token 的 disengaged 表示统一为空，
但不能仅凭 `stop_possible()==false` 判空：失去 source 的 `std::stop_token` 仍保留原状态身份。
自定义 token 按其类型和自身相等运算保存身份；擦除层不推断未知类型的跨类型空状态。

使用 `<forge/io.hpp>` 时，只有配置选出 epoll 或 IOCP 后端才会暴露 `forge::io::context`。
字节缓冲区、内存流、协程桥和组合器可直接包含各自的头文件，独立于系统后端开关。
各后端的可用条件见 [Forge IO](forge-io.md)。

### 现有组合与可选配方

以下便利接口随 `forge::forge` 提供，保留原有头文件、名字和可用条件。

- [执行工具](#execution-工具)中，`transfer_just` 将 `just` 与 `continues_on` 组合，
  `sync_wait` 直接引入 `std::this_thread::sync_wait`，`empty_env` 是空环境的别名。
  [串行 bulk](#串行-bulk) 系列为相应标准算法传入 `seq`，需要可用的 sender 和原生执行策略对象。
- [运行时上下文](#调度与上下文)中，`single_thread_context` 和 `system_context`
  分别封装单线程池和进程共享线程池。`runtime_context` 组合线程池与定时器，
  `resource_context` 再加上 `async_scope`，统一管理所派发的任务。

需要按应用调整流程时，可链接 `forge::recipes`，或复制一个[配方头文件](../recipes/README.md)。
`run_with_async_drain` 在返回前等待生产者和子任务完成，
`bounded_pipeline` 通过有界通道向串行消费者送值，`read_line` 与 `write_line`
按 LF 分隔消息。安装配方时需显式设置 `FORGE_INSTALL_RECIPES=ON`。

仅适用于单个程序的选择留在示例中，例如[停机示例](../example/forge/forge_graceful_shutdown_example.cpp)
的线程数和请求格式。新增代码的归属见[贡献指南](contributing-forge-primitives.md#新增代码放在哪里)。

## Scope exit

直接包含 `<forge/scope_exit.hpp>`。在修改数据后立即登记同步回滚动作，成功时再调用
`release()`。提前返回和异常展开都会执行仍生效的动作。

```cpp
values.emplace_back();
forge::scope_exit rollback{[&]() noexcept { values.pop_back(); }};
if (!parse_into(values.back())) return false;
rollback.release();
return true;
```

类型推导按值保存动作。构造、调用和析构都必须不抛异常，引用捕获的对象须活到动作执行完毕。
守卫不能复制或赋值。动作可无异常移动构造时，可以移动守卫，清理职责随之转移。
`release()` 可重复调用。需要异步等待的收尾应在执行流程中显式完成。
完整示例见[整数解析和回滚](../example/forge/forge_scope_exit_example.cpp)。

## Synchronized

`forge::synchronized<T, Mutex = std::mutex>` 把一个值和保护它的互斥量放在一起。
链接 `forge::forge`，直接包含 `<forge/synchronized.hpp>`。下面的代码在同一次加锁中
更新两个字段，随后在另一次加锁中取出一致的快照。

```cpp
#include <forge/synchronized.hpp>
#include <utility>

struct totals { int batches = 0, items = 0; };
forge::synchronized<totals> progress;

void record(int items) {
    progress.with_lock([items] (totals& state) {
        ++state.batches;
        state.items += items;
    });
}

totals snapshot() {
    return std::as_const(progress).with_lock([](const totals& state) { return state; });
}
```

包装对象不可复制或移动。可以对 `T` 做值初始化，传入已有的值，或用
`std::in_place, args...` 原地构造不可移动的对象。自定义互斥量必须可默认构造且满足
`BasicLockable`。在非 `volatile` 的左值上调用 `with_lock` 时，回调接收 `T&`，
对 `const` 包装对象则接收 `const T&`。两者都同步获取独占锁，可能阻塞调用线程。

回调可返回 `void` 或独立的值，返回值构造完毕后才解锁。异常会向外传播，锁会释放，
已写入的更改会保留。接口拒绝直接返回引用，调用方还须避免通过指针、视图、迭代器
或捕获引用的闭包把受保护对象的别名带出回调。

使用默认互斥量时，回调不可重入同一对象。把等待、异步挂起和 IO 放在回调外，
只在持锁时处理共享数据。完整示例见[两个线程更新进度](../example/forge/forge_synchronized_example.cpp)。

## Unique resource

`forge::unique_resource<R, D>` 将资源与清理函数一起保存在 RAII 对象中。
`forge::make_unique_resource_checked` 接受一个表示无效资源的值，遇到该值时
禁用自动清理。当资源的存储类型和清理函数都可无异常交换时，可以通过 ADL 调用
`swap(a, b)`。链接 `forge::forge` 并包含 `<forge/unique_resource.hpp>` 即可使用，
无需探测标准库或启用 backport。

```cpp
#include <cstdio>
#include <forge/unique_resource.hpp>

auto file = forge::make_unique_resource_checked(
    std::fopen("data.txt", "r"),
    nullptr,
    &std::fclose);
```

### 迁移

该接口源于 Library Fundamentals TS v3，尚未进入 C++ 工作草案。将
`std::experimental::unique_resource` 或旧版 Forge 的 `std::unique_resource`
改为 `forge::unique_resource`，并改用 `forge::make_unique_resource_checked`。
将原来的 `<memory>` 或 `<experimental/memory>` 入口换成
`<forge/unique_resource.hpp>`。
跨越本次变更升级时，请先清理现有安装前缀，或使用新的安装前缀。覆盖安装会留下
旧版 Forge 的 `memory` 和 `experimental/` 头文件。

## Resource policy（资源策略）

- `forge::resource_policy`：V1 资源策略词汇，当前只包含非拥有的
  `std::pmr::memory_resource*`。`default_memory_resource()` 返回
  `std::pmr::get_default_resource()`，`normalize_memory_resource(ptr)` 会把
  `nullptr` 归一为默认 resource。

资源策略不拥有 `memory_resource`；调用方必须保证传入的 resource 活得比使用它的
runtime primitive 更久。如果同一个 resource 会被多个 runtime primitive 或多个
worker 线程共享，resource 本身也必须是线程安全的，例如使用
`std::pmr::synchronized_pool_resource`；不要把裸
`std::pmr::monotonic_buffer_resource` 同时交给多线程 runtime 路径。V1 只控制明确接入
的路径，不承诺全局零分配：

`async_scope::wait()` 会等到 spawned op-state node 已析构并归还给 resource；resource
仍然是 non-owning，必须继续活过 scope 对象本身。`strand` 的 runner node 则可能在
terminal completion 尾部释放；容量通知回调也持有共享 state，因此 resource 必须活到
这些释放路径结束。直接使用 pool scheduler 的 strand 会保留 pool state；应先结束 strand
及其 scheduler handle 的使用，再销毁底层 pool 和 resource。

- `static_thread_pool` 使用 resource 控制共享 pool state 块、队列 `pmr::deque` 节点
  和内部 queued task callable record；这是 pool 的私有实现细节，不是公开的
  `move_only_function` API。worker 在 detach 路径下持有 state 直到退出，因此
  resource 必须活过 detached drain 尾部（见下文调度小节）。
- `bounded_channel` 使用 resource 控制 state、buffer 和 send/recv record control
  block；pending send/recv 使用 record 内嵌链，不另行分配。
- `strand` 使用 resource 控制 state、pending queue、stop 批次、receiver record 和
  runner keepalive node；容量 waiter 内嵌在 state 中，注册和通知不额外分配。
- `timer_context` 使用 resource 控制 state、timer op data、timer item control block、
  timer queue 和 timer callback callable record。
- `runtime_context` 会把 resource 传给内部 `static_thread_pool` 和
  `timer_context`。`resource_context` 还会把同一 resource 传给内部 `async_scope`
  spawned op-state。

## 分配审计

| 组件 | resource 控制的路径 | 未控制的路径 | 参考示例 |
| --- | --- | --- | --- |
| static_thread_pool | state、队列节点、task callable record | worker 对象与 OS 线程 | `forge_thread_pool` |
| timer_context | state、op data、timer item、队列、callback record | OS 线程；stop-token 擦除与 callback 注册走全局堆 | `forge_timer_context` |
| runtime_context | 转发给 pool 和 timer | 无独立分配策略 | `forge_runtime_context` |
| resource_context | 转发给 runtime 和 scope | 无独立分配策略 | `forge_resource_context` |
| bounded_channel | state、buffer、send/recv record | 用户 T 的内部存储；stop-token 擦除与 callback 注册走全局堆，pending 链内嵌 | `forge_channel` |
| strand | state、队列、stop 批次、receiver record、runner node、内嵌容量 waiter | 底层 scheduler；any_scheduler 构造走全局堆，非直接 pool 路径的 runner 还有 erased operation 分配 | `forge_strand` |
| async_scope | state、spawned op-state node | source sender 内部路径 | `forge_async_scope` |
| Linux IO context | state、fd map、event buffer、readiness record | fd、借用 buffer、内核对象；deferred 链内嵌不分配 | `forge_io_readiness` |
| Windows IO context | state、pending map、handle cache、IO record | HANDLE、借用 buffer、内核对象 | `forge_io_iocp` |
| 类型擦除 | 无 | any_sender/receiver 64B SBO 溢出走堆；any_scheduler state 与每次 connect 走 shared_ptr 堆；erased_sender 使用堆，无 allocator 支持 | `forge_type_erased_boundary` |

容量满或关闭后的路径在可于 `start()` 内不抛异常地判定时以 stopped 完成。分配失败通常遵循异常路径；typed-error 仅暴露稳定分类。`bounded_channel::async_send` 的 buffer 节点分配失败以 `set_error(std::exception_ptr)` 完成；strand 入队分配失败会关闭并以 stopped 完成。stop-token 擦除和 callback 注册也可能分配失败。资源策略不承诺全局零分配。

## 调度与上下文

`static_thread_pool` 和 `strand` 的 schedule sender 在所有 receiver environment 中都声明
`set_value_t()` 与 `set_stopped_t()`，关闭、拒绝和资源失败的 stopped 契约不受 token 类型影响。
`std::execution::affine` 要求 start scheduler 在该环境满足 infallible-scheduler，因此只有提供
stoppable token（例如 `inplace_stop_token`）时才能使用这两种 scheduler。无 stop token 或显式
`never_stop_token` 的环境会使该 affine sender 不满足 `sender_in`；`env<>` 还缺少 start scheduler。
普通 `sync_wait(schedule(sch))` 关闭后仍能取得 stopped，不需要额外注入 stop token。


- `forge::static_thread_pool`：固定大小线程池，提供 `scheduler`，可通过
  `std::execution::schedule(pool.get_scheduler())` 产生 sender。默认构造路径保持无界队列；
  需要有界 ingress 时可传入 `static_thread_pool_options{.queue_capacity = N}`，需要控制
  队列节点和 queued task callable record 分配时可传入 `.memory = resource`。队列满、
  shutdown 后新启动、task record 分配失败或 receiver 已停止的 schedule operation 会以
  `set_stopped` 完成。pool 和 scheduler 的 `closed()` 在 shutdown 后返回 `true`，
  单纯满队仍返回 `false`。已接受的任务会在 `shutdown()` 后继续 drain；`wait()` 会等待队列
  和正在运行的任务清空；如果从 pool 自己的 worker 线程调用，`wait()` 会立即返回以避免
  自锁。在 pool 自己的 worker 线程上析构 pool（例如 pool 内任务拥有 pool 或其外层
  `runtime_context`）不会 terminate：析构走 detach 路径，worker 持有共享 state 在
  后台排空队列后退出，与 `timer_context` 的同线程析构契约一致。代价是析构返回时
  不保证 drain 已结束，pool 使用的 memory resource 必须活过该 detached drain
  尾部，且 detach 后排空的 backlog 任务不得再触碰 pool 对象本身（pool 对象已不
  存在，只有共享 state 活着）；确定性 teardown 仍应由外层 owner 在非 worker
  线程上 `shutdown()` / `wait()` / 析构。注意 `resource_context` 不在此例外内：
  它的析构先阻塞在 scope wait 上，从自己 scope 的任务里销毁会死锁（见
  forge-runtime.md）。其 schedule sender env 会通过 Forge backport 的
  `get_completion_scheduler<set_value_t>` CPO 返回原 scheduler。
- `forge::single_thread_context`：单工作线程上下文，复用 `static_thread_pool{1}`，适合需要串行化执行或测试调度切换的场景。
- `forge::system_context` / `forge::get_system_scheduler()`：进程内共享线程池单例，适合示例
  和轻量工具。该 singleton 是 process-lifetime 对象，不在 C++ static teardown 期间析构，
  以避免静态析构顺序中的悬垂访问。`shutdown()` 只请求停止；如果需要等待已接受的
  work 完成，调用 `wait()`。长期服务建议显式持有自己的 pool/context，以便控制
  shutdown / wait 时机。
- `forge::timer_context`：单线程定时上下文，提供 `schedule_after(duration)` 与
  `schedule_at(time_point)`。到期完成 `set_value()`；shutdown、已停止 receiver、
  shutdown 后入队或入队后 receiver stop token 请求停止，都会完成 `set_stopped()`。
  `schedule_after` 的延迟锚定在操作 `start()` 的时刻而非 sender 组合时刻：sender 在
  队列里滞留多久都不吞噬延迟（`with_timeout`/`async_sleep_for` 因此对延迟启动同样
  成立）。`schedule_at` 是绝对时限，组合时即换算为 steady deadline。
  `timer_context_options{.memory = resource}` 可控制 state、timer op data、timer item
  control block、timer queue 和 timer callback callable record 分配；`wait()` 会等待已
  接受 timer 操作完成。timer sender 只有 value/stopped completion；item 或 callback
  storage 分配失败也完成为 stopped，不保留 allocation exception。
  - 入队后取消使用 per-item stop callback 唤醒 worker。callback 只标记 item 并通知
    condition variable；真正的 value/stopped completion 仍由 timer worker 在线程外部锁
    之外执行，且 completion 前会先销毁 callback registration，避免 stop callback 与
    receiver completion 同时触碰同一 op data。
  - 销毁 started 且尚未完成的 timer operation state（弃置）是安全的：析构会先声明
    completion（此后 worker 永不触碰 receiver），再把仍在队列中的 item 注销并平衡
    pending 计数。若 worker 先赢得 completion 声明，析构按交付线程区分：completion
    正发生在本调用栈上（正常 continuation 销毁自身 state）时直接放行以免自锁，另一
    线程的在途交付则等 receiver completion 与 stop registration 拆除都结束后才返回。
    被弃置的 timer 不产生任何 completion，析构返回后结果不再变化。
- `forge::runtime_context`：显式拥有的运行时上下文，组合一个 `static_thread_pool` 和一个
  `timer_context`。`runtime_context_options` 可配置线程数、pool 队列容量和共享
  resource。`get_scheduler()` 返回 CPU scheduler，`schedule_after` / `schedule_at` 转发
  到内部 timer；`shutdown()` 同时停止 timer 和 pool，`wait()` 执行实用的
  pool -> timer -> pool drain，覆盖常见 CPU/timer 单跳交接。析构会先 `shutdown()`，再用
  同一 drain 顺序等待已接受 work，之后才销毁内部 timer 和 pool。
- `forge::strand`：scheduler 串行化 wrapper。`strand{scheduler}.get_scheduler()` 返回
  一个 scheduler，接受的 schedule work 按 FIFO 运行，并保证同一 strand 上最多一个任务
  处于用户 completion 中。`strand_options{.memory = resource}` 可控制 pending queue 和
  receiver record 分配。`shutdown()` 会把 pending/future work 以 stopped 完成；从该
  strand 正在执行的 completion 内部调用 `wait()` 会立即返回以避免自锁，完整 drain 应由
  外部 owner 调用；其 schedule sender env 同样暴露 Forge backport
  value completion-scheduler roundtrip。直接以 `static_thread_pool::scheduler` 构造时，
  runner 因有界队列满而被拒绝会保留 pending FIFO，并向 pool 注册一次性容量通知。
  worker 取出 queued task、释放容量后，在 pool 锁外通知 strand 重新入队 runner；
  若容量被其他提交占用而再次拒绝，则重新注册，不轮询、不递归执行 strand work，
  也不需要后续提交来驱动恢复。runner 尾部重启被拒绝时使用相同机制。
  pool 的 `shutdown()` 会以关闭通知唤醒停驻的 strand，将 pending work 完成为 stopped；
  strand 自身 `shutdown()` 或析构会注销尚未分发的通知。`wait()` 等待恢复后的工作或
  stopped drain 完成；容量为 0 时无法恢复，须关闭 pool 或 strand。
  其他 scheduler（包括先经 `any_scheduler` 擦除的 pool scheduler）没有此通知能力，
  runner 的 stopped 拒绝仍使 strand 永久关闭；仅提供 `closed()` 查询不足以支持重试。
  真正的 pool 关闭、分配失败、error completion 或 launch 异常也会 fail closed，
  并把 pending/future work 完成为 stopped。用于
  strand 的 resource 还需覆盖 runner keepalive node 和已分发容量通知的释放尾部。
- `forge::async_scope`：拥有一组 eager-start sender work 的结构化并发 scope。
  `spawn(sender)` 在 scope open 时启动并返回 `true`，`close()` 后拒绝新任务，
  `request_stop()` 会让后续和已拥有任务的 receiver env 暴露已请求的 stop token，
  `shutdown()` 等价于 close + request stop。析构会 `shutdown()` 并 `wait()`，因此可能
  阻塞到 scope-owned work 完成或响应停止。scope 对象不得在它自己拥有的 spawned
  work body / completion callback 内调用 `wait()` 或析构；该 work 自身仍计入 active
  count，外层 owner 应负责 drain。scope 捕获第一个 error 为
  `std::exception_ptr`，可通过 `first_error()` / `rethrow_if_error()` 读取。
  `spawn` 返回 `false` 覆盖两种情况：scope 已 close，以及 op-state node 分配 /
  sender 拷贝失败；后者的异常会记录进 `first_error()`，因此两者可由
  `closed()` 与 `first_error()` 区分。

`spawn(sender)` 对 non-copyable non-const lvalue sender 采用 Forge runtime convenience：它会 destructively move 该 lvalue 并启动工作。若代码需要在 native C++26 execution 实现下无感迁移，请显式写 `std::move(sender)`。

`async_scope` 使用 start-detached 风格的 heap op-state keepalive：同步完成时不会在
source `start()` 调用栈内销毁 source operation-state，异步完成时由 terminal completion
释放最后引用。这允许它安全接住 `forge::task` 这类在 `final_suspend` 同步发 completion
的 sender。Node 析构和 deallocate 发生在 active count 归零之前，因此
`async_scope::wait()` 也是 scope-owned operation-state destruction barrier；
`async_scope_options::memory` 仍必须活过 scope 对象本身。

- `forge::resource_context`：资源/会话 owning runtime shell，组合 `runtime_context` 与
  `async_scope`。`resource_context_options` 可配置内部 runtime 的线程数、pool 队列容量
  和共享 resource；同一 resource 会传给 runtime 和 scope op-state。它不是硬件驱动框架，
  也不强制拥有 channel；用户可把设备句柄、`bounded_channel<Command>` 和
  `bounded_channel<Event>` 与它并排存放。`request_stop()` 会请求 scope stop，并把
  pending runtime timer 完成为 stopped；direct pool work 仍按 drain 语义完成。
  `shutdown()` 先 close/request_stop scope，再关闭 runtime；析构会 shutdown + wait，
  因此适合资源会话的安全收尾。

## IO backend（IO 后端）

- `forge::io::context`：平台 IO context。Linux backend 是 `epoll` + `eventfd`
  readiness context，提供 `readable(fd)` / `writable(fd)` sender，以及 borrowed-span
  `async_read_some` / `async_write_some` convenience。Windows backend 是小型 IOCP
  completion proof，提供 overlapped `async_read_some` / `async_write_some`。

fd / `HANDLE` 和 buffer 都是 borrowed，调用方必须保证它们活到 operation 完成、
`cancel(...)` 后 drain，或 context shutdown/wait 之后。Linux readiness sender 完成
`set_value()` 只表示 fd ready，真正的 `read(2)` / `write(2)` 由用户代码执行；Linux
async read/write convenience 和 Windows IOCP operation 完成 `set_value(std::size_t)`。
默认 API 使用 `std::exception_ptr` 错误；`*_typed` opt-in 变体可把稳定错误分类暴露为
`forge::io::error`。

macOS/BSD kqueue 当前不在项目需求内；Linux `io_uring` 已作为独立 gate 的
coroutine-native completion backend proof 落地。详细语义见 [`forge::io`](forge-io.md)。

## 消息通道

- `forge::bounded_channel<T>`：有界 FIFO 消息通道，提供 `async_send(T)`、
  `async_recv()`、`try_send(T&&)` / `try_send(const T&)`、`try_recv()`、`close()`、
  `request_stop()` 和
  `shutdown()`。可用 `bounded_channel_options{.capacity = N, .memory = resource}` 控制
  容量和 channel 内部 state/buffer/record 分配。`T` 必须 nothrow move constructible，
  以保证 asynchronous `start()`、close 和 cancellation 路径不因值移动抛异常。send
  在值被缓冲或直接交给等待中的
  receiver 后完成 `set_value()`；recv 在收到值时完成 `set_value(T)`。`close()` 拒绝新
  send 并允许已缓冲值 drain；`request_stop()` 取消 pending send/recv 并丢弃缓冲值。
  `try_send` 被拒绝（满、closed、stopped）时不消费 rvalue 实参，调用方的对象保持
  原样可重试。

容量按消息条数计。通道不会按容量预先分配整块存储。小消息在积压时可以共享
按需分配的缓冲块，排空后释放。大消息和需要分配器参与构造的消息仍逐项存放。
一个未填满的块可能比相同数量的单独节点占用更多字节。块大小与分配次数属于
实现细节。容量不限制等待发送的操作数，生产者还需单独控制未完成的提交。

`bounded_channel` 会观察 receiver stop token：operation `start()` 前如果 token 已请求，
会直接 `set_stopped()`；如果 send/recv 已经进入 pending 队列且 token 后续请求停止，
channel 会把该 pending operation 从队列移除并在 mutex 外完成 `set_stopped()`。不带
stoppable token 的 pending operation 仍由 value、`close()` 或 channel-level
`request_stop()` 完成。

这些设施的 schedule/timer operation state 应按 sender/receiver 常规约定保持存活直到完成；
它们不是 cancel-on-destroy 句柄。`runtime_context::wait()` 不是无界 quiescence 协议：
如果回调递归地持续提交新 CPU/timer work，调用方仍应自行定义停止条件。

## Coroutine sender（协程 sender）

- `forge::task<T>`：协程返回类型，同时建模 sender。task body 可以 `co_await` 同步或
  异步 sender，外部可以用 `std::this_thread::sync_wait` 或其他 sender 组合器消费。

`forge::task` 的 value / error 在 coroutine `final_suspend` 中同步发出 receiver completion；
stopped 则直接从 promise 的 `unhandled_stopped` 完成。自定义
receiver 在不再需要完成参数后，可以在 `set_value` / `set_error` / `set_stopped`
回调内销毁连接的 task operation-state；销毁也会释放 coroutine frame 和其中的结果，
此后不得访问 receiver 自身或指向该存储的参数引用。
按 `[exec.as.awaitable]/4.3`，stopped 恢复的是 `unhandled_stopped` 返回的 handle，
不会恢复正在等待的 coroutine。Task 完成 stopped 后返回 `noop_coroutine()`，body
不再执行（包括 awaiting expression 后的代码和用户 `catch(...)`），frame 与局部对象
保持在等待点，由拥有它的 operation 析构；该路径不经过 `final_suspend`。

## Async semaphore

直接包含 `<forge/async_semaphore.hpp>`，链接 `forge::forge`。任务的内存需求不同时，
可以用字节数作为额度。下例限制同时处理的缓冲区合计最多 8192 字节。

```cpp
forge::async_semaphore budget{8192};
auto work = std::execution::continues_on(budget.acquire(4096), worker)
          | std::execution::then([](forge::async_semaphore::permit quota) {
                std::vector<std::byte> buffer(quota.weight());
                process(buffer);
            });
```

- 构造时的容量必须大于零。调用 `acquire(n)` 时要求 `1 <= n <= 容量`。两处参数错误
  均同步抛出 `std::invalid_argument`。申请在 sender 启动时入队，按入队顺序发放。
  队首申请较大时，剩余额度可能暂时闲置。
- 成功交付可移动、不可复制的 `permit`。析构或显式 `release()` 一次归还全部额度。
  移动后的源对象和已归还的凭证 `weight()` 为零，重复归还无效。只在真正用完时归还。
- 等待中的停止请求和额度归还由同一把锁决定先后。停止先被处理时以 `set_stopped`
  完成，发放已确定时保留凭证。安装停止回调时的异常通过 `set_error(std::exception_ptr)`
  传递。已启动的操作状态须存活到其完成。
- `close()` 和析构拒绝后续申请，尚未获批的等待者以停止完成。已发放的凭证仍有效，
  持有状态的 sender 可以在原对象析构后启动并收到停止。关闭可重复调用。若另一线程正在
  交付，关闭可在其交付完其余结果前返回。
- 每个对象串行交付结果。启动、归还、取消及关闭均可能在调用线程、锁外直接执行接收器。
  接收器可以发起新的申请或关闭，但不可阻塞等待同一对象继续交付。耗时工作可用
  `continues_on` 转交工作线程。用 `when_all` 等待多项申请时，让每项工作在完成前
  归还凭证，避免把所有凭证保存在最终结果里。持续消费场景见
  [限制在途任务并等待异步清理](forge-cookbook.md#限制在途任务并等待异步清理)。

完整示例见[按字节数限制三个并行任务](../example/forge/forge_async_semaphore_example.cpp)。

## Async drain

[单线程流水线示例](../example/forge/forge_async_drain_example.cpp)把生产者和它派发的子工作
放在同一个 `std::execution::simple_counting_scope` 中。生产者返回已提交的批次数，
子工作稍后才会更新总量。外部调用方可以同时等待这两个条件。

```cpp
namespace ex = std::execution;
auto token = scope.get_token();
auto result = ex::spawn_future(dispatch(input, pool.get_scheduler(), token, total), token);
auto pipeline = ex::when_all(std::move(result), ex::unstoppable(scope.join()));
auto submitted = std::this_thread::sync_wait(std::move(pipeline));
```

`spawn_future` 立即启动生产者并持有作用域关联。只要生产者仍在派发工作，就不要
提前调用 `close()`。外部的 `join()` 可以先开始等待。把它放在同一作用域内的生产者
中等待，会让生产者等到自己结束。示例只在拥有者线程上调用 `sync_wait`，唯一的工作线程
仍可继续处理队列。调用方持有工作线程池、输入通道和结果存储，直到排空结束。

成功、异常或停止都会经过 `when_all` 的汇合点。只对 `join()` 使用 `unstoppable`，
让外部停止请求仍能抵达生产者。生产者停止时，已经提交给这个简单计数作用域的子工作
仍可完成。示例也处理了生产者启动后、连接结果消费者时抛出异常的情况。

这个组合适用于等待已有工作结束。它不会自动调用任意资源的异步关闭操作。子工作需要
各自处理错误，示例中交给 `spawn` 的回调均为 `noexcept`。回归测试 `forge_async_drain`
在最终接收器中核对排空顺序，分别覆盖移动值、异常、关闭输入和等待输入期间的外部取消。

## 类型擦除

- `forge::any_receiver_of<CompletionSignatures>`：窄 receiver 类型擦除，使用 64B SBO +
  堆回退。从底层 receiver 构造时，`CompletionSignatures` 必须是
  `std::execution::completion_signatures<...>` 的特化。构造阶段按工作草案中 receiver
  的 completion 调用规则接受底层 receiver，因此 handler 可以接受声明参数的隐式转换；
  value completion 的调用参数必须与声明的单一
  value tuple 精确匹配，不做缺省补值。声明中的 `T` / `T&` / `const T&` 类别会原样保留，reference payload
  只在同步 completion call stack 内借用，不会在擦除边界物化副本；error completion
  折叠为 `std::exception_ptr`。
- `forge::any_sender_of<CompletionSignatures>`：窄 sender 存储工具，使用 64B SBO + 堆回退，
  并提供 `sync_wait()` 直接运行存储的 sender。底层 sender 的单一 value tuple 必须与
  `CompletionSignatures` 精确一致。构造时以实际连接使用的 Forge receiver 及其
  run_loop scheduler 环境检查底层 sender；同步消费由该 loop 驱动。
  可拷贝的底层 sender 保留左值连接的拷贝路径，
  可以重复 `sync_wait()`；move-only 底层 sender 的签名按 `S` 查询，并以右值连接。
  move-only 的一次同步消费尝试后对象即为空，包括 stopped、error 和连接抛异常的情况。
  `sync_wait()` 要求对象非空；此条件由 `std::runtime_error` 检查，所以消费后的第二次
  调用与默认空对象一样抛异常，不会再次运行已移动的 sender。
- `forge::any_scheduler`：窄 scheduler 类型擦除，面向 `schedule()` 这一种常见形状。它按
  共享 erased state 做 identity equality；拷贝出的 `any_scheduler` 相等，两个分别擦除
  同一个 concrete scheduler 的对象也会因为 state 不同而不相等。内部 erased receiver
  会转发 downstream receiver stop token，因此底层 scheduler operation 仍能观察调用方取消。
- `forge::erased_sender<CompletionSignatures>`：connectable sender 类型擦除。当前实现是
  move-only、heap-first，支持多个唯一 value 形状、closed-set `set_error_t(E)` typed
  errors（包括 `std::exception_ptr`）和 `set_stopped_t()`。Value/error dispatch 保留
  `CompletionSignatures` 声明的引用类别；reference payload 只在同步 completion call
  stack 内借用。构造约束按实际 erased receiver env（含 downstream stop token）推导，
  因而会拒绝在该 env 下新增未声明 completion 的 source sender。allocator-aware storage、
  语义 equality 和任意自定义 receiver env 查询不属于当前范围。可拷贝 source 保留左值
  连接路径；move-only source 按 `S` 查询签名并以右值连接，只允许一次连接尝试，
  后续尝试抛 `std::runtime_error`。source state 仍由 operation 持有至清理结束。
- `forge::wait_result(sender)`：同步运行 sender 并返回一个小 result 对象，保留 value、
  closed-set typed error 和 stopped。它是 Forge 便利设施，不改变
  `std::this_thread::sync_wait`；`set_error(E)` 保留声明的 error 类型，value materialization
  失败、typed error materialization 失败，或 sender/adaptor 显式传出的
  `std::exception_ptr` 会作为 `std::exception_ptr` error 保存。

`any_sender_of` 不是通用 connectable erased sender：它不做多 completion-shape vtable 分发，
也不承诺保留任意 `set_error_t(E)` 类型。需要 connectable erased sender 时使用
`erased_sender`；两者语义边界见
[`forge::erased_sender` 设计与限制](forge-erased-sender-design.md)。

两个擦除类型对“空对象”的处理不对称，使用时需注意：空 `any_scheduler`（默认构造）被
schedule 时以 `set_error` 完成；而空 `erased_sender`（默认构造）在 `connect` 时抛
`std::runtime_error`。请仅在持有有效底层对象后再连接/调度。

`any_scheduler` 建模 Forge 本地 scheduler concept。Forge scheduler 与其
schedule sender 的 attributes 通过成员查询公开 value completion scheduler，
并保留调度资源的 identity。

### 调度器的完成位置

`static_thread_pool`、`strand`、`any_scheduler` 的值完成仍能取回对应的调度器。
池拒绝调度或收到预先停止的请求时，在提交点交付停止。带环境查询可以提供该处的
`get_scheduler(env)` 和 `get_domain(env)`。`strand` 的停止以及 `any_scheduler` 的错误或停止
可能有多个交付位置，带环境查询只提供 `indeterminate_domain<>`。

设 `namespace ex = std::execution`。原来直接调用
`sch.query(ex::get_completion_scheduler<ex::set_stopped_t>)` 的代码，改用
`ex::get_completion_scheduler<ex::set_stopped_t>(ex::get_env(s), env)`，其中
`s = ex::schedule(sch)`。先用 `requires` 检查，缺失时由调用方显式选择后续工作的位置。
错误通道同理。对调度器对象直接调用带环境的标准查询可能回退到该对象自身。
判断具体操作的位置应查询发送者属性。

## 示例与测试

完整示例清单按 backport、execution、runtime/erasure 与 coroutine-native IO 分组维护在
[`docs/examples.md`](examples.md)。

对应测试在 `test/forge/` 下，可通过以下命令单独运行：

```bash
ctest --test-dir build/local -R '^forge_' --output-on-failure
```

## 取消与入口关闭

`timer_context::request_stop()` 永久关闭定时器入口；`runtime_context` 和 `resource_context` 会转发此操作，后续 timer 也以 stopped 完成。它们的 CPU pool 仍按排空语义工作。
`static_thread_pool` 和 `strand` 只在 `start()` 前检查 receiver stop token；入队后请求停止不会撤回工作。strand 的 `shutdown()` 会停止待处理工作。
直接以 `static_thread_pool::scheduler` 构造的 strand 在满队拒绝时保留 FIFO，由容量通知重试，
无需后续提交；pool 关闭会主动通知停驻的 strand，pending work 以 stopped 完成。
其他 scheduler（包括 `any_scheduler`）在 runner 被拒绝后仍使 strand 永久关闭。

## 通道容量

`bounded_channel_options::capacity` 默认 0，表示会合：send 必须交给等待中的 receiver 才完成。需要缓冲时显式指定正容量。
`capacity()` 读取容量，`closed()` 查询关闭状态。析构调用 `shutdown()`，丢弃缓冲并以 stopped 完成待处理操作，不执行阻塞等待。

## 同步结果与分离启动

`wait_result` 是 `wait_result_of` 的便利入口，返回 `wait_result_value<Value, Error>`。
`has_value()`、`has_error()`、`stopped()` 查询三种完成状态，`operator bool` 等同于 `has_value()`；`value()` / `error()` 读取对应内容，状态不符时抛异常；`error_if<E>()` 返回指针或空指针。
多个 value 形状或多个 error 类型使用 `variant`；error 集合始终包含 `std::exception_ptr`。`wait_stopped_t` 表示停止状态。
`forge::start_detached` 遇到 error completion 会在运行时终止程序；需要观察失败时应由 scope 拥有工作。
空 `any_sender_of` 的同步消费抛 `runtime_error`；空或已移动的 `forge::task` 连接时抛 `logic_error`。

## 两种协程任务

`forge::task` 面向 sender 组合，`io_task` 面向 coroutine-native byte IO，两者具有不同的取消与环境契约，这是有意的设计。`io_task` 内用 `await_sender` 消费 sender，用 `as_sender` 将任务交给 sender 消费者；因此 `forge::task` 也可 await 经该桥转换的 IO 任务。
依据 [exec.async.ops](https://eel.is/c++draft/exec.async.ops)，task operation-state 的生命周期可以在 completion operation 内结束；完成参数若仍需使用，应在销毁前转移到独立存储。


### task 环境与结果

- `forge::task` 的 value / error 从 coroutine `final_suspend` 完成，stopped 从
  `unhandled_stopped` 完成并放弃恢复 task body，frame 留待 owner 析构。Custom receiver
  可以在不再需要完成参数后，于 `set_value` / `set_error` / `set_stopped` callback
  内销毁连接的 task operation-state；销毁后不得再访问 receiver 或 frame 内的结果。
  连接时会把 downstream receiver 的 stop token 与
  `get_start_scheduler`（若存在）擦除后放进 task promise env：task 内 `co_await`
  的 sender 能观察调用方取消，需要 start scheduler 的算法（如
  `counting_scope::join`）也能拿到与外层一致的调度器（例如 `sync_wait` 的
  run_loop）。外层 env 没有 start scheduler 时回退到一个 inline 调度器：join 这类
  completion 会停留在触发它的线程上（等价于无重调度的旧行为）。其他 receiver env
  query 不会传播。Moved-from task 不能再次连接，尝试连接会抛
  `std::logic_error`。`task<T>` 支持 throwing-move 的 `T`：completion 把已存储
  的结果按引用交给 receiver（调用表达式中不构造 `T`），物化值的 receiver（如
  `sync_wait`）在自己体内 try/catch 并把抛出路由到 error channel；`co_return`
  时 move 进 promise result variant 的异常落在 `unhandled_exception`。

## Execution 工具

`<forge/execution_extensions.hpp>` 提供 `forge::transfer_just(sch, values...)`，
用 `continues_on(just(values...), sch)` 构造 sender，完整原生实现下也可用。
`forge::empty_env` 是 `std::execution::env<>` 的便捷拼写。

`<forge/split.hpp>` 提供 `forge::split(sndr)`，在启用 execution backport 或标准库
提供完整原生 senders 时可用；`<forge/execution_extensions.hpp>` 也包含该头文件。
第一个启动的订阅者惰性启动 source，source 只执行一次。共享 source 在 `std::execution::env<>`
中通过 `std::execution::connect` 连接，保留调用方传入的 value category。所有订阅者的
completion signatures 均由该类别在空环境下公布的 source signatures 推导。单一 value
completion shape 的值经 decay 后缓存，以 `const&` 重放；error 统一为
`std::exception_ptr`，source 声明 stopped 时保留该 channel。

`forge::split` 要求 source 公布的 completion signatures 与其 `connect` 实际交付的结果一致。
已知不支持的情形是以左值传入 awaitable，其左值和右值 `co_await` 的结果类型不同，且
`connect` 走 coroutine fallback。签名查询得到左值的结果类型，fallback 则等待其持有的
右值并交付右值的结果。

Shared state 内直接构造 child operation。Shared state 与各 subscriber 连同各自的
control block 使用 source attributes 的 allocator，缺省为 `std::allocator<void>`。
Subscriber 在 `connect` 时分配，分配失败向调用者抛出，入链无需分配。
已启动的 operation 在完成前析构时，仅在 active store 在 modification order 中先于
delivery exchange 时抑制调用。Source 继续运行，未完成时由 keepalive 持有。
[Split 协议模型](../formal/split/README.md) 在有限边界内检验广播与共享生命周期。

Backport 与完整原生实现中的 `forge::sync_wait` 都是 `std::this_thread::sync_wait`
的别名，要求恰好一个 value completion signature。具有多个签名的 sender 使用
`std::this_thread::sync_wait_with_variant`。
[执行库迁移表](backports/execution.md#已移除扩展与迁移)

### Execution 能力宏

这些宏描述 `<execution>` 实际提供的能力，由 backport 或配置探测提供，不是用户开关。

| 宏 | 来源 | 值 | Forge 读取方 |
| --- | --- | --- | --- |
| `FORGE_EXECUTION_BACKPORT_ACTIVE` | 注入的 execution 聚合头 | 注入时定义为 `1`，未注入时不定义 | `split.hpp`、`bulk.hpp` |
| `FORGE_NATIVE_SENDERS_COMPLETE` | `forge.cmake` 的标准库 senders 探测 | 完整为 `1`，部分实现为 `0`，无原生实现时不定义 | `split.hpp`、`bulk.hpp` |
| `FORGE_NATIVE_EXECUTION_POLICY_OBJECTS` | 原生 execution wrapper | 原生 `seq`、`par` 和 `par_unseq` 可用时为 `1`，否则为 `0`。libc++ 按翻译单元的 PSTL 配置判定，其他标准库按 `__cpp_lib_execution >= 201603L` 判定。libc++ 16 及更早一律为 `0`，即使该库的外置 PSTL 提供了这些名字（各版本的判定见 [testing.md](testing.md) 的“原生 execution policy 模式”）。未经过 wrapper 时可能未定义 | `bulk.hpp` |
| `FORGE_NATIVE_EXECUTION_POLICY_UNSEQ` | 原生 execution wrapper | 原生 C++20 `unseq` 可用时为 `1`，否则为 `0`，libc++ 16 及更早同样一律为 `0`。未经过 wrapper 时可能未定义 | 标准 backport 的验证测试 |

`split.hpp` 优先检查 backport 是否已注入，即使完整性探测报告 `0` 也不影响注入路径。
未注入时，`FORGE_NATIVE_SENDERS_COMPLETE` 为 `1` 才启用，值为 `0` 时不启用。
只有未定义该宏时，才以 `__cpp_lib_senders >= 202506L` 判断原生实现是否完整。

`bulk.hpp` 使用相同的 senders 判定，并另外要求原生 execution policy 对象。
只有未定义 `FORGE_NATIVE_EXECUTION_POLICY_OBJECTS` 时，才以
`__cpp_lib_execution >= 201603L` 判断 policy 对象是否可用。

## 串行 bulk

`<forge/bulk.hpp>` 提供 `forge::bulk`、`forge::bulk_chunked` 和
`forge::bulk_unchunked`，仅在有原生 execution policy 对象且已注入 execution backport
或有完整原生 senders（同样要求 policy 对象）时可用。没有原生 policy 对象的配置不声明这三个入口。
三者支持 `adaptor(sndr, shape, f)` 与 `sndr | adaptor(shape, f)`，两种形式都以
`std::execution::seq` 调用对应的标准 adaptor。Forge 的 closure 只保存用于绑定的 shape
与 callback，因此不会复制 `seq`。Backport 在完成线程串行执行。
在该路径中，`bulk` 与 `bulk_unchunked` 按顺序为每个索引调用
`f(index, values...)`，`bulk_chunked` 对正整数 shape 调用一次
`f(0, shape, values...)`。前序的 error 与 stopped completion 继续转发，
callback 异常以 `std::exception_ptr` 传递。

## 已移除的线性代数扩展

`forge/linalg.hpp` 已移除。对于可接受浮点或复数转换的代码，改用 `<linalg>` 的标准入口。
精确整数与 SSQ 行为没有直接的标准替代；旧行为保存在归档标签
`history/forge-linalg-integer-extensions-20261125`（`93b97c361f72f90611da6bfc2c20ce14a3d13aff`）。
逐项迁移见 [linalg 说明](backports/linalg.md#已移除的非草案形式)。
