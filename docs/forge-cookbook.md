# Forge 实践手册

从一个可运行的例子入手。先看谁持有工作、数据和句柄，再看工作在哪个线程完成。
每个示例的构建条件和测试名称都在[示例索引](examples.md)。接入工程时链接 `forge::forge`，
按需包含对应头文件。各组件的[维护状态](forge-utilities.md#组件维护状态)和[生命周期契约](forge-runtime.md)单独列出。

如果已经选好流程，可以直接使用[配方](../recipes/README.md)。每份配方都把一个策略写进可复制的头文件。

- [异步排空](../example/recipes/forge_recipe_async_drain_example.cpp)适合能阻塞等待的调用线程。生产者结束后，仍要等它派发的工作完成。
- [有界流水线](../example/recipes/forge_recipe_bounded_pipeline_example.cpp)在同一条 `strand` 上按顺序处理数据。下游跟不上时，生产者会挂起。
- [有界乱序任务](../example/recipes/forge_recipe_bounded_unordered_example.cpp)按完成顺序交付结果，消费完一项再补入下一项。
- [借用行缓冲区](../example/recipes/forge_recipe_borrowed_rows_example.cpp)在读取下一行前把当前行按值交给任务，允许下一行先完成。
- [分批导入](../example/recipes/forge_recipe_batch_import_example.cpp)只在流水线成功后提交，退出前清空暂存区。
- [二进制消息](../example/recipes/forge_recipe_frame16_example.cpp)用调用方给出的缓冲区限制正文长度，分别报告前缀和正文的传输进度。
- [按行读写](../example/recipes/forge_recipe_line_protocol_example.cpp)在同步流上用 LF 分隔消息。需要异步读写或其他帧格式时，可参考下表中的协议示例。

| 想解决的问题 | 先看哪个例子 | 本页说明 |
| --- | --- | --- |
| 修改失败时如何回滚 | [解析整数](../example/forge/forge_scope_exit_example.cpp) | [同步清理](#同步清理和共享状态) |
| 在后台执行一次计算 | [线程池](../example/forge/forge_thread_pool_example.cpp) | [选择调度器](#选择调度器) |
| 持续处理请求并有序关停 | [服务关闭](../example/forge/forge_graceful_shutdown_example.cpp) | [管理请求和会话](#管理请求和会话) |
| 让单个工作线程处理队列和状态更新 | [有界管线](../example/forge/forge_bounded_pipeline_example.cpp) | [消费循环与线程预算](#消费循环与线程预算) |
| 限制任务和结果占用的内存 | [按字节申请额度](../example/forge/forge_async_semaphore_example.cpp) | [准入和排空](#限制在途任务并等待异步清理) · [内存资源](#给队列指定内存资源) |
| 测试分段到达的协议数据 | [按行读取请求](../example/forge/forge_line_protocol_example.cpp) | [协议与协程](#用内存流测试协议) · [预读](#用预读窗口处理分段输入) |
| 从系统 IO 转到 CPU 处理 | [可读通知与串行处理](../example/forge/forge_io_pipeline_example.cpp) | [平台和句柄](#从系统-io-转到协议处理) |
| 隐藏调度器或操作的具体类型 | [插件接口](../example/forge/forge_type_erased_boundary_example.cpp) | [类型擦除](#在接口处擦除类型) |

## 同步清理和共享状态

- 暂时向容器追加一个元素时，用 [`scope_exit`](forge-utilities.md#scope-exit) 登记回滚。
  验证成功后调用 `release()`，提前返回或异常退出时由守卫回滚。清理函数必须不抛异常。
- 如果资源有明确的无效值，可用 [`make_unique_resource_checked`](../example/forge/forge_unique_resource_example.cpp)
  把资源和清理函数放在一起。跨异步操作借用资源时，所有者要活到最后一次使用结束。
- 多线程更新成组字段时，用 [`synchronized`](../example/forge/forge_synchronized_example.cpp)
  在一次 `with_lock` 中取得独立快照，解锁后再做 IO。不要让指向受保护数据的视图逃出回调。

## 选择调度器

只需要一组工作线程时，创建 `forge::static_thread_pool`，调用
`std::execution::schedule(pool.get_scheduler())`，再用 `then` 接上计算。
可在调用线程用 `std::this_thread::sync_wait` 等待。给池设置 `queue_capacity` 后，
队列已满时新启动的调度操作会以 stopped 完成。调用方要检查结果是否有值。

- 需要固定线程时用[单线程上下文](../example/forge/forge_single_thread_context_example.cpp)。
  轻量工具也可以借用[进程共享的线程池](../example/forge/forge_system_context_example.cpp)。
- 只需延迟执行时用[定时器](../example/forge/forge_timer_context_example.cpp)。
  需要一起管理线程池和定时器时用 [`runtime_context`](../example/forge/forge_runtime_context_example.cpp)。
- 接收者需要在指定线程接收结果时，参见 [`on` 的两种形式](../example/execution/execution_on_example.cpp)
  和 [`affine` 的起始调度器查询](../example/execution/execution_affine_example.cpp)。
  需要在多处复用同一次计算时，可用 [`split`](../example/forge/forge_execution_combinators_example.cpp)。

关闭线程池前，先让外部提交者停下并等它们退出。`pool.shutdown()` 拒绝新任务，已接受的任务继续运行。
由外层所有者调用 `pool.wait()` 等待队列和运行中的任务清空。

## 限制缓存页读取的重试次数

[固定偏移读取](../example/forge/forge_read_at_example.cpp)对同一份不可变数据重试。
只有遇到 `resource_unavailable_try_again` 且尚未读到字节时才重试。
已有部分进度就把字节数和错误一起交还调用方。这一规则不能直接套到移动游标的流或有副作用的写入上。

- 尝试次数包含首次读取。次数先耗尽时保留最后一次读取结果。
- 每次等待取退避结束与截止时间中较早的一刻，醒来后重新核对时间。到达截止时间就不再发起读取。
  这个预算无法中断正在执行的同步调用，所以示例只用非阻塞读取。
- 计时器停止时走停止通道。示例用 `timer_context` 执行真实等待，另用可控时钟检查截止时刻。
  缓存页、目标缓冲区和计时器都要保留到任务结束。

对于已经挂起的系统读取，参考[管道读取超时](../example/forge/forge_io_timeout_example.cpp)。
用 `with_timeout` 请求取消尚未完成的读取，等待两个操作结束。即使计时器先完成，
读取也可能已经取走字节。先核对[读取结果](forge-io.md#组合器)再决定如何继续。

## 管理请求和会话

用 [`bounded_channel<T>`](../example/forge/forge_channel_example.cpp) 传递消息。
容量为 0 时，发送者和接收者必须会合。需要缓冲时显式设置正容量。
`async_send(value)` 在值交给接收者或进入缓冲区时完成。队列满时发送可以挂起，
所以还要限制未完成的发送数。等待中的收发可以通过接收者的停止令牌取消，完成回调在通道锁外执行。

把消费循环交给 [`async_scope`](../example/forge/forge_async_scope_example.cpp) 持有。
需要在一个会话里同时拥有线程池、定时器和作用域时，可用
[`resource_context`](../example/forge/forge_resource_context_example.cpp)。
`spawn(sender)` 立即尝试启动工作，先检查返回值。通道由调用方另外持有。

| 目的 | 通道 | 会话 |
| --- | --- | --- |
| 处理完已接收的消息 | `close()` 拒绝新发送，取完缓冲区后接收以 stopped 完成 | `close()` 拒绝新任务，外层用 `wait()` 等待已接纳的任务 |
| 取消剩余工作 | `request_stop()` 取消等待的收发并丢弃缓冲区 | `request_stop()` 请求作用域协作停止并关闭定时器入口，`shutdown()` 还会关闭作用域和运行时 |

停机时先处理通道，让正在等消息的消费者能退出，再等待会话和串行队列。
会话析构会调用 `shutdown()` 和 `wait()`，可能阻塞。由会话外的所有者完成这些步骤，
避免任务等待自己。需要检查工作错误时可用 `async_scope::first_error()`。
[`start_detached`](forge-utilities.md#同步结果与分离启动) 适用于外部已保证资源寿命的工作，错误完成会终止程序。

### 从应用线程转发停止请求

若宿主标准库提供 `std::jthread` 和 `std::stop_callback`，可以在应用线程里
把 `std::stop_token` 上的停止请求转发给作用域。例如，`work` 可以是从通道等待一条消息的
`requests.async_recv() | std::execution::then(handle)`。下面的函数由工作组外的线程调用，
需要 `<forge/async_scope.hpp>`、`<stop_token>` 和 `<utility>`。

```cpp
bool run_request(std::stop_token token, auto work) {
    forge::async_scope scope;
    std::stop_callback forward{token, [&scope]() noexcept { scope.request_stop(); }};
    const bool accepted = !scope.stop_requested() && scope.spawn(std::move(work));
    scope.close();
    scope.wait();
    scope.rethrow_if_error();
    return accepted;
}
```

注册时若已经请求停止，回调会立即执行。请求也可能在检查后才到达，
此时已接纳的工作要响应作用域的停止令牌。返回值只表示是否接纳，
停止完成也可能返回 `true`。在线程入口捕获异常并交给应用处理。

回调只请求停止。由调用线程关闭入口并等工作排空，回调对象比作用域先析构。
需要让工作自然完成时显式调用线程的 `join()`，仍可连接的 `jthread` 在析构时会先请求停止。

## 消费循环与线程预算

服务关闭示例在工作线程里用 `sync_wait` 等待收取请求和切换调度器，为此预留了第二个线程。
若所有线程都阻塞等待同一池里的后续工作，队列就无法前进。
只有一个线程时，可以像有界管线那样写成 [`forge::task`](../example/forge/forge_task_example.cpp)。
用 `co_await commands.async_recv()` 挂起消费循环，拿到命令后再
`co_await std::execution::schedule(serial.get_scheduler())`，让同一个线程有机会处理下一步。

部署在有 CPU 限制的环境时，先给同一进程内的各个池分配工作线程预算。
`forge::system_context` 和[标准调度器的可选默认后端](backports/execution.md)各有自己的线程。
前者首次访问时按硬件并行度提示创建池，提示为零时使用一个线程。
后者首次提交工作时才建池，在 Linux 上会考虑 CPU 亲和性和可见配额。
两者不会自动分摊预算。`runtime_context` 和 `resource_context` 的 `thread_count()`
只统计工作线程，各自另有一个定时器线程。

- 计算密集的任务尽量共用一个池。Linux 上同组的工作线程和事件循环共享 CPU 配额。
  计算线程提前用完本周期的配额时，事件循环也可能延迟。按响应时间调整并发量，
  需要固定人数时可显式构造 `forge::static_thread_pool pool{2};`，把调度器传给各段工作。
- 若任务必须阻塞等待，优先把等待移到池外。若在自建的 `static_thread_pool` 中等待，
  还要按同时阻塞的任务数预留工作线程。CPU 配额无法说明有多少个任务可能同时阻塞。

Linux 新线程会继承创建线程的 CPU 亲和性。若初始化线程只绑定了一个 CPU，
从它创建的多个工作线程也只会在这个 CPU 上运行。请在具有预期亲和性的线程上首次使用共享池。

### 串行更新会话状态

用 [`forge::strand`](../example/forge/forge_strand_example.cpp) 排队处理共享状态。
可用 `std::execution::continues_on(sender, serial.get_scheduler())` 把后续工作移到同一条队列。
已接纳的任务按 FIFO 执行，每次只运行一个用户完成回调。回调在锁外运行，可以再次提交。

直接传入 `static_thread_pool::scheduler` 时，池的队列暂时满了会保留待处理工作，
有容量时自动重试。若容量为 0，需关闭池或 strand 才能结束等待。
池关闭会唤醒等待容量的 strand。经 `any_scheduler` 擦除后无法使用这个通知机制，
调度被拒绝会永久关闭 strand。`strand.shutdown()` 使待处理和新提交的工作以 stopped 完成。

## 给队列指定内存资源

[固定缓冲区示例](../example/forge/forge_resource_policy_example.cpp)先在一块存储上建立
`std::pmr::monotonic_buffer_resource`，用 `null_memory_resource()` 限制上游。
外层再用 `std::pmr::synchronized_pool_resource` 提供线程安全的分配接口。
不要让多个线程直接共享未同步的上游。

把资源指针写入线程池、通道、strand 或定时器选项的 `.memory` 字段。
`runtime_context` 会将它传给池和定时器，`resource_context` 还会传给作用域。
保持资源有效，直到所有使用它的对象、任务记录和回调释放完毕。

资源能控制池的队列与任务记录、通道缓冲、定时器记录和 strand 的队列。
调度器和停止令牌的部分擦除路径仍使用全局堆。给请求本身分配的内存也需单独核算。
完整范围见[分配审计](forge-utilities.md#分配审计)。

如果分配开销主要来自协程帧，先区分创建帧、恢复任务和销毁帧的线程。
[`io_task` 的帧分配](forge-io.md#组合器)在调用协程函数时显式选择内存资源。
给调度器指定资源不会自动改变 `forge::task<T>` 的帧分配。跨线程复用资源时，
同时比较完成延迟、峰值内存以及所有任务结束后资源仍保留的内存。

## 大批输入该按什么单位派发

对已经到齐的一批数据，先用普通循环处理，再比较按行和按连续区间派发。
例如解析一组记录时，可以让[有界流水线](../recipes/include/forge/recipes/execution/bounded_pipeline.hpp)
的 `next` 返回 `std::optional<std::span<const Row>>`。每次交付一段非空区间，末批可以较短，读完后返回 `std::nullopt`。
原始行及其引用的数据都要保留到整条流水线结束。不能在发出下一批时覆盖上一批借用的缓冲区。

- 每批最多 `B` 行、队列容量为 `Q` 时，队列最多持有 `Q` 批。还需为生产者正发送的一批和消费者正在处理的一批留出空间。
  流水线返回的计数是完成的批数。需要精确行数时，在消费端累计各批长度。
- 分批可以减少调度和传递次数，但一批中的某行出错时，前面的行可能已经处理完。
  需要逐行确认、重试或取消的应用应保留每行的进度。输入稀疏时也要计入凑齐一批的等待时间。
- 对互不依赖的区间，可按[并行求和示例](../example/execution/execution_parallel_scheduler_example.cpp)
  在各块内循环，最后汇总。选择批大小时同时比较吞吐量和单条记录的完成延迟。

如果任务可以乱序完成，最终结果却要按输入顺序发布，
可选[固定批次或滑动窗口](../recipes/README.md#并发计算按输入顺序交付)。
前者等整批检查完再发布，后者每交付一项就能补入一项。两者都把已完成但尚未发布的结果算入预算。

### 扫描一次就要投递一次吗

[像素筛选示例](../example/numerics/simd_scanline_example.cpp)一次最多交付两个位置。
如果下游通过通道接收结果，可以连续拉取多次，写入同一个输出缓冲区，
在缓冲区满或本行结束时再投递。这样可以减少跨线程交接次数。
若下游需要逐行确认，整行没有命中时也要通知它这一行已结束。

把输出缓冲区的编号随批次交给消费者。消费者用完后归还编号，生产者再复用该缓冲区。
没有空闲编号时暂停扫描。若批次只保存逻辑位置，扫描结束后即可归还输入行；
若消费者还要通过这些位置访问原始像素，就得保留对应的输入，直到最后一个读者用完。
比较不同批量时，固定缓冲区数量和总字节数，同时测量行交付延迟和输入归还时间。

### 收到一条就要重新排队吗

先看能否把多次小输出合成一条消息。合并消息可以减少收发次数。
如果每条消息必须独立交付，但允许连续处理几条，可以试试
[有上限的消费循环](../test/forge/benchmark/measure_channel.cpp)中的 `drain` 策略。

1. 以每组最多 8 条为例。首条用 `co_await queue.async_recv()` 接收。
   发送方可能在自己的线程上完成接收。若处理工作属于专用消费线程，
   取得值后先用 `co_await std::execution::schedule(worker)` 切回该线程。
2. 本组剩下的每条先用 `queue.try_recv()` 尝试接收。取到值时可以就地处理，
   前提是上一次处理后仍在消费线程。若中途还会挂起，需要重新确认执行位置。
3. 没取到值时回到异步接收，取得值后仍需调度。空读只说明当时没有可取的值。
   处理到组末后，下一条重新走首条的路径，让同一队列上的其他任务有机会执行。

通道容量限制缓存量。生产者可以随消费不断补入消息，所以还要单独限制连续处理的条数。
`try_recv()` 不检查消费任务的停止令牌。若每条消息都需要独立的停止检查或排队机会，
请保留逐条处理。若消息通常要等一段时间才到，先试收还会多一次访问通道的开销。
比较时同时观察[实际命中和调度次数](../test/forge/benchmark/CHANNEL_MEASUREMENT.txt)
以及应用的交付延迟。

### 给稀疏输入设置交付期限

[按数量或时间分批](../example/forge/forge_timed_batch_example.cpp)使用一个外部消费线程。
收下本批第一条样本时设定五毫秒的期限，后续样本不延长期限。凑满三条就立即交付。
若一直没有新输入，定时器会打断本次接收，通道保持开放。消费线程恰好在截止时刻观察到新样本时，
先交付原批，再用新样本开启下一批。时间按消费线程取到样本时计算，唤醒和调度也会带来延迟。

生产者发出结束标记时，消费者交付最后一批。若观察到停止，消费者把尚未交付的样本交还调用方。
示例的交付函数很快且不会抛异常。若交付本身也会阻塞，需要单独计算积压和等待时间。

## 限制在途任务并等待异步清理

单个提交者可以直接使用[乱序任务配方](../recipes/include/forge/recipes/execution/bounded_unordered.hpp)，
它在外部线程协调准入并预留结果槽。多个独立提交者需要共享额度。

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

[异步刷写示例](../example/recipes/forge_recipe_async_flush_example.cpp)为每次请求留一条发送记录。
应用选择在收到回复、请求被拒和回复通道提前关闭时都保存这条记录。
调用方用 `run_with_async_drain` 等子任务填好缓冲，再用 `schedule` 和 `then`
让同一个工作线程调用一次同步算法 `write_all`。两次等待都在池外进行，线程池要保持运行到刷写结束。
示例让内存流分别容纳整条和半条记录，展示如何同时保留请求结果、刷写错误和已写字节数。

结果已经取完时，子工作仍可能在执行收尾动作。下面沿用
[单线程排空示例](../example/forge/forge_async_drain_example.cpp) 的 `scope` 和 `result`。
这里使用标准库的 `simple_counting_scope`，通过 [`spawn_future`](../example/execution/execution_spawn_future_example.cpp)
拿到生产者的结果。让持有资源的调用方在 `join()` 完成后发起异步关闭，并单独保存关闭错误。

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
连接并启动 `finished`。它的值只表示主体成功。`upon_error` 已把关闭错误保存在
`close_error` 中，调用方在值、错误和停止三条路径上都要等最终完成后再检查它。
若关闭承担提交职责，只有 `finished` 交付值且 `close_error` 为空才能向下游确认提交。
对外报告写入结果时，可把提交失败作为错误返回，并附上已写字节数。
主体和关闭同时失败时，保留两份错误。主体停止时也要根据关闭结果判断能否复用资源。

应用还需明确哪些数据应该保留。上面的发送记录在三种结果下都需要写出。
如果缓冲区存放的是待提交的业务数据，可以先保存主体结果，排空后根据结果选择提交或放弃，
再释放资源。这里的 `close_async()` 没有接收主体结果，适用于关闭策略固定的场景。

[`unstoppable`](../example/execution/execution_unstoppable_example.cpp) 只屏蔽排空与关闭分支的外部停止请求，
生产者仍然可以停止。把关闭放到生产者的
`then` 中会漏掉错误和停止路径。

资源持有者还需要处理三处交接。

- `join()` 若需等待子任务，会通过接收环境的起始调度器交付完成信号。
  调度器必须能接纳并执行这次调度，`join()` 成功后 `let_value` 才会发起关闭。
  若调度被拒绝，即使 `close_error` 为空也不能确认提交。持有者要另行处理尚未发起的关闭。
- 若生产者已经启动而最终组合连接失败，先让未连上的组合及其持有的 future 离开作用域，
  再像示例那样等待排空并发起关闭。改用 `forge::wait_result` 等待时，
  连接异常会进入返回的结果，调用方还要在返回路径上保证排空，不能只在 `catch` 中处理。
- 资源、结果存储和操作状态要活到使用它们的工作结束。若调用方收到最终完成信号就可以复用缓冲区，
  应在发出信号前结束借用并完成必要的释放。

相关测试见[乱序消费](../test/forge/runtime/test_forge_async_semaphore.cpp)和
[等待异步清理](../test/forge/runtime/test_forge_async_drain.cpp)。

## 用内存流测试协议

1. 用 [`scripted_read_stream`](../example/forge/forge_memory_stream_example.cpp) 把一条消息拆成几段输入。
   先检查实际读到的字节数，再处理错误和 EOF。EOF 可以带数据，错误码为空时也要检查 `eof()`。
2. 固定长度数据用 `read_exactly`，按行读取用带长度上限的 `read_until`，输出用 `write_all`。
   [借用式接口](../example/forge/forge_stream_erasure_example.cpp)只保存对具体流的引用。
   [拥有式异步接口](../example/forge/forge_owned_async_stream_example.cpp)接管流对象，底层借用的字节仍由调用方持有。
3. 需要切换线程时，用 `forge::io::io_task<T>` 组织流程。
   [协程环境](../example/forge/forge_coro_io_example.cpp)传入执行器、停止令牌和内存资源。
   [协程与 sender 互通](../example/forge/forge_coro_interop_example.cpp)在任务内用 `await_sender` 等待 sender，
   再用一次性的 `as_sender` 把整个任务交给调用方。
4. [按行处理的协程](../example/forge/forge_coro_line_pipeline_example.cpp)在内存流读到 `PING` 后，
   调度到 CPU 线程解析，再到 strand 更新共享状态并写出 `PONG`。
   需要超时时，先看 [`with_timeout`](../example/forge/forge_coro_timeout_example.cpp)
   如何交付结果。超时会请求另一方停止，仍要等两方都完成才能释放借用的存储。

## 用预读窗口处理分段输入

[`io::read_until`](forge-io.md#内存流) 每次只向输入流要一个字节。若输入流直接对应
系统读取，短记录也可能需要多次系统调用。可以用[预读配方](../recipes/include/forge/recipes/io/read_ahead.hpp)包装源流和调用方提供的窗口。
将包装后的流传给 `read_until`，继续用它读取后续记录。参见[读取命令和正文](../example/recipes/forge_recipe_read_ahead_example.cpp)。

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

### 成批解析定长记录

如果每条记录恰好 8 字节，可以直接用 `read_some` 填充一个 64 字节的窗口。
每次把窗口中的完整记录一起交给 `consume`，只将不足一条的尾段移到开头。
即便最后一次读取同时报告 EOF 或错误，也先处理这次带回的字节。

```cpp
#include <forge/io/memory_stream.hpp>
#include <array>
#include <cstring>
#include <string_view>

template<class Stream, class Consume, class Finish>
void read_records(Stream& input, Consume consume, Finish finish) {
    constexpr std::size_t width = 8;
    std::array<char, 64> window{};
    std::size_t used = 0;
    for (;;) {
        auto r = input.read_some(forge::io::mutable_buffer{
            window.data() + used, window.size() - used});
        const auto n = forge::io::get<1>(r);
        used += n;
        const auto full = used / width * width;
        if (full) consume(std::string_view{window.data(), full});
        used -= full;
        if (!r || n == 0) {
            finish(r, std::string_view{window.data() + full, used});
            return;
        }
        if (full && used) std::memmove(window.data(), window.data() + full, used);
    }
}
```

两个回调都只在调用期间借用窗口。需要留给其他线程的字节应在返回前复制。
`finish` 收到最后一次读取结果和没有凑满一条的尾段。遇到 EOF 时可据此区分正常结束
和记录截断。这里约定非空读取成功但返回零字节时也把控制权交还调用方，
由它决定是否重试，避免循环空转。

### 共享切片还是复制

同一条消息要解析、转发，还要留存一个字段。先看**谁最后用完全文**。
若转发仍需读取原文，复制字段也不能提前释放正文。若只有留存方慢，复制短字段就能让
整块内存早些归还。用 [`const_buffer`](forge-io.md#缓冲区) 描述各段时，每个消费者
独立记录传输偏移，并在使用视图期间持有底层存储。视图本身不延长存储的生命期。

假设每条正文占一个独立的 4096 字节块，留存其中 32 字节。每次接纳 4 条，
上批的解析和转发都已结束，留存方最多同时持有 8 批（含本批）。在接纳新的一批前
先释放过期的留存。峰值时有 4 条新消息和 28 条只剩留存方使用的旧消息。

| 保存方式 | 每条新消息 | 每条旧消息 | 正文峰值 |
| --- | ---: | ---: | ---: |
| 解析使用原文，转发复制全文，留存复制字段 | 8224 B | 32 B | 33 KiB |
| 三方共享只读原文 | 4096 B | 4096 B | 128 KiB |
| 解析和转发共享只读原文，留存复制字段 | 4128 B | 32 B | 17 KiB |

最后一行只需 `4 × 4096 + 32 × 32` 字节。若留存也需要全文，共享一份就能省去额外副本。
统计占用时，同一块只算一次。多条消息共用大块时，保留一个小片段的视图也可能留住整块。
表中只计正文，收发暂存、队列和分配器等开销另计。

三方都必须收到时，由同一个分发者协调接纳和关闭。分发前统一预留正文空间和各方名额，
已接纳的消息都分发完再关闭通道。连续调用三个通道的 `try_send` 无法保证三次都成功
或都不发送。

名额要计入已出队但仍在处理的消息。即使有 64 KiB 正文空间，若留存方限 8 条，
前两批未归还时就得暂停接纳第三批，或按协议拒绝整条消息。停止接纳后，仍要
[等待在途任务结束](#限制在途任务并等待异步清理)，最后一个使用者释放后才可复用对应的存储。

[分发采样消息](../example/recipes/forge_recipe_dispatch_example.cpp)展示了短消息的一种选择。
已知消息上限和并发数时，可以为每个在途任务预留一个缓冲区。
读取方按实际完成的任务编号归还缓冲区。若下游要长期保留少量消息，可在归还之前只复制选中的正文。

[套接字分帧示例](../example/recipes/forge_recipe_socket_frames_example.cpp)让每个任务持有一份正文。
设置预算时应区分正在处理和处理后仍需保留的消息。假设应用每条最多接收 32 KiB，最多并发
8 条，固定槽共需 256 KiB。按长度分档可让小消息少占空间，但连续到达 8 条大消息时仍要备足
256 KiB。若完成后还要保存结果，另设留存字节上限，达到上限时暂停接纳或转存。
预读窗口、解析暂存、分配器和任务自身的开销都要另计。

### 最新状态和必须确认的命令

同一份输入可以同时更新仪表盘和触发命令。仪表盘允许合并尚未读取的旧值，
已接纳的命令要逐条结算。先定义仪表盘显示的“最新”对应哪个时刻。

假设已观察到第 8 条输入，命令队列最后接纳了第 5 条，只有第 1 条收到执行成功的确认。

| 显示内容 | 显示的编号 | 更新时机 |
| --- | ---: | --- |
| 最近一次观测 | 8 | 每次收到输入，即使命令队列已满 |
| 最近一次接纳 | 5 | 命令成功入队 |
| 最近一次确认 | 1 | 收到对应命令的成功确认 |

若命令允许并发执行，应另外定义如何处理乱序确认。最大的已确认编号无法说明之前的命令都已完成。

可以让一个分发者串行管理待取的最新值，给命令单独保留有界队列。队满时让生产者等待，
或把未接纳的结果交回上游。状态端只需编号和时间戳时，复制这两个字段，避免慢读者占住整块正文。
已经交给读者的存储仍要等它用完。并发访问时，先 `try_recv()` 再 `try_send()`
不能保证原子替换。若只需保存一个最新值，可让所有读写者用同一把锁保护单独的状态槽，
取走值后再释放锁并开始处理。详见[消息通道](forge-utilities.md#消息通道)。

### 少数分支才需要大缓冲区

若只有部分请求需要跨一次 `co_await` 保留大块临时数据，可以等到选定处理分支后再申请。
用同步函数处理无需挂起的解析步骤。确实需要挂起时，也可把临时区放到只在该分支调用的子任务中。
保持临时区有效，直到最后一次借用结束。

评估时分别统计等待分类、处理分支内和任务销毁后的在用字节与分配次数。让少数请求和全部请求
分别走该分支。前者能反映空闲连接的保留成本，后者能看出额外分配的代价。
编译器可能合并协程帧，拆分函数后仍需在实际发布选项下复测。

## 从系统 IO 转到协议处理

按[平台支持](forge-io.md)选择后端。调用方持有文件描述符或 `HANDLE` 和缓冲区。
发出取消请求后，要等相关操作完成或按后端契约排空，再关闭句柄和释放缓冲区。

- Linux 上的 [`readable(fd)`](../example/forge/forge_io_readiness_example.cpp) 和 `writable(fd)`
  通知描述符就绪，调用方执行实际读写。也可以交给
  [`async_read_some` 和 `async_write_some`](../example/forge/forge_io_read_write_example.cpp)，
  按返回的实际字节数推进位置。用 `continues_on` 把后续协议处理移交给线程池或 strand。
- [分批读取](../example/forge/forge_io_batch_example.cpp)把固定数量的样本放在同一个 `io_task` 里。
  每次短读后继续填充剩余区域，直到装满或到达 EOF。工作线程处理最后一批中的完整样本，
  剩下的单个字节表示最后一条记录不完整。示例在外部线程等待每批完成，适用于连续到达的离线数据。
  稀疏输入可借鉴[按期限交付](#给稀疏输入设置交付期限)的规则，避免一直等待凑满。
- 在协程里，通过 `<forge/io/context_await.hpp>` [等待平台操作](../example/forge/forge_context_await_example.cpp)。
  Linux 上可以通过 [`io_env` 的停止令牌](../example/forge/forge_context_cancel_example.cpp)取消挂起的就绪等待。
  Linux 的 [`io_uring_context`](../example/forge/forge_io_uring_read_write_example.cpp) 需另行选择，直接等待完成结果。
- Linux 和 macOS 上可用[本地套接字的写半关闭](../example/forge/forge_io_half_close_example.cpp)
  标记一个请求的末尾。写完后关闭写方向，保持读方向可用，直到收到完整响应。两端均使用非阻塞模式。
- [Windows 命名管道](../example/forge/forge_io_iocp_example.cpp)使用 IOCP 和重叠读写。
  该后端只提供完成通知。入队后可用 `cancel`、`request_stop` 或 `shutdown` 请求取消。

## 在接口处擦除类型

只需隐藏运行时选择的调度器时，用 [`any_scheduler`](../example/forge/forge_any_scheduler_example.cpp)。
接口要返回能继续连接的 sender 时，用
[`erased_sender<CompletionSignatures>`](forge-erased-sender-design.md) 声明允许的值、错误和停止签名。
可以声明多种值形状。漏掉可能的错误类型时，构造会在编译期被拒绝。

[类型化 IO 错误](../example/forge/forge_io_typed_error_example.cpp)展示了如何保留 `forge::io::error`
并通过 `forge::wait_result` 区分值、错误和停止。只做同步消费或直接交付时，
也可分别参考 [`any_sender_of`](../example/forge/forge_any_sender_example.cpp)
和 [`any_receiver_of`](../example/forge/forge_any_receiver_example.cpp)。

新增原语的评审要求见[贡献指南](contributing-forge-primitives.md)。
