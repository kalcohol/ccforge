# Forge recipes

这里的每个头文件都可以单独使用。它们只依赖标准库和 Forge 的公开接口。
表中“调用示例”包含完整的 `main`，可以先运行，再按自己的数据格式、背压和出错策略改写。

| 要做的事 | 可复制的头文件 | 调用示例 |
| --- | --- | --- |
| 等生产者和它派发的子任务全部结束 | [async_drain.hpp](include/forge/recipes/execution/async_drain.hpp) | [按批次求和](../example/recipes/forge_recipe_async_drain_example.cpp) |
| 用一个工作线程按顺序处理有界队列 | [bounded_pipeline.hpp](include/forge/recipes/execution/bounded_pipeline.hpp) | [容量为 1 的流水线](../example/recipes/forge_recipe_bounded_pipeline_example.cpp) |
| 限制并发并按完成顺序消费 | [bounded_unordered.hpp](include/forge/recipes/execution/bounded_unordered.hpp) | [先处理已完成的任务](../example/recipes/forge_recipe_bounded_unordered_example.cpp) |
| 在同步读取之间保留字节和终态 | [read_ahead.hpp](include/forge/recipes/io/read_ahead.hpp) | [读命令后切换到定长正文](../example/recipes/forge_recipe_read_ahead_example.cpp) |
| 读写两字节长度前缀的二进制消息 | [frame16.hpp](include/forge/recipes/io/frame16.hpp) | [从同一个预读窗口读取两帧](../example/recipes/forge_recipe_frame16_example.cpp) |
| 读写按 LF 分隔的消息，保留部分传输信息 | [line_protocol.hpp](include/forge/recipes/io/line_protocol.hpp) | [分段收到 PING，回复 PONG](../example/recipes/forge_recipe_line_protocol_example.cpp) |

[所有示例](../docs/examples.md) · [Forge 实践手册](../docs/forge-cookbook.md) · [安装选项](../docs/install-options.md)

## 直接使用或复制

在开启 Forge 扩展的源码树中，可直接链接 `forge::recipes`。以下假定 CC Forge
位于项目下的 `ccforge/`。

```cmake
set(CMAKE_CXX_STANDARD 23)
include(ccforge/forge.cmake)
add_executable(myapp main.cpp)
target_link_libraries(myapp PRIVATE forge::recipes)
```

使用安装包时，在配置 **CC Forge 本身** 时加 `-DFORGE_INSTALL_RECIPES=ON`，
在使用方把上面的 `include` 换成 `find_package(CCForge CONFIG REQUIRED)`。
默认安装不含 recipes。运行下方执行类例子需要可用的 `<execution>` sender 支持和
Forge 运行时。预读窗口、二进制帧和行协议只用可移植的同步流，不需要系统 IO 后端。

需要更改策略时，复制所需的单个头文件到自己的项目，保留 MIT 许可声明，
改用项目自己的命名空间和包含路径，链接 `forge::forge` 即可。相应的
[场景测试](../test/forge/runtime/) 可随实现一起迁移。下面的 C++ 片段分别放在函数体中，
所需头文件见表中的调用示例，抛出 `std::system_error` 时再包含 `<system_error>`。

## 只构建和测试配方

从仓库根目录运行。首次配置需要 GoogleTest 子模块。已有开启扩展、测试和示例的构建目录时，
可以从构建这一步开始。`forge_recipe_programs` 只构建当前配置可用的配方测试和示例。

```bash
cmake -S . -B build/recipes -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON -DFORGE_BUILD_EXAMPLES=ON
cmake --build build/recipes --target forge_recipe_programs
ctest --test-dir build/recipes -R '^(example_)?forge_recipe_' --no-tests=error --output-on-failure
```

## 先排空，再读取结果

```cpp
forge::static_thread_pool pool{1};
auto worker = pool.get_scheduler();
int total = 0;
auto result = forge::recipes::run_with_async_drain(
    [&](auto token) -> forge::task<int> {
        co_await std::execution::schedule(worker);
        std::execution::spawn(
            std::execution::schedule(worker)
                | std::execution::then([&total]() noexcept { total += 12; }),
            token);
        co_return 1;
    });
```

`run_with_async_drain` 在调用线程上等待。回调收到作用域的 token，返回具有一个值完成签名的
生产者 sender。生产者在同一作用域内派发子任务，先返回已提交的批次数。等子任务
完成后，调用者才能通过 `std::get<0>(*result)` 读到批次数，安全地读取 `total`。
生产者停止时返回空的 `optional`，抛异常时排空后重新抛出。

- 只在能让工作线程独立推进的外部线程上调用。不要在生产者内部等待自己的作用域。
  线程池、结果存储以及回调借用的数据都要活到调用结束。
- `spawn` 的子任务自行处理错误。示例使用 `noexcept` 回调，单线程保证更新串行。
  多线程共享写入要自行同步。调度器拒绝工作时子任务可能停止，提交数不代表成功数。
- 如果调用者本身也要异步等待，可以参考[作用域汇合的写法](../docs/forge-utilities.md#async-drain)，
  让外层操作持有作用域，并覆盖生产者启动后连接失败的清理路径。

## 有界流水线

```cpp
forge::static_thread_pool pool{1};
forge::strand serial{pool.get_scheduler()};
std::vector<int> output;
auto count = std::this_thread::sync_wait(forge::recipes::bounded_pipeline(
    serial, 1,
    [i = 0]() mutable -> std::optional<int> {
        if (i == 3) return std::nullopt;
        return ++i;
    },
    [&](int value) { output.push_back(2 * value); }));
```

`bounded_pipeline` 返回惰性的 `forge::task<std::size_t>`，也可以直接 `co_await`。
`next()` 每次按值返回 `std::optional<T>`，空值作为队列里的结束标记。
`T` 要支持无异常移动。正常完成返回已处理条数，示例中为 3。

- 容量限制排队的元素数。另有最多一个等待发送的元素和一个正在处理的元素。
  容量 0 表示发送方和接收方直接交接。队列满时生产者挂起，工作线程仍能执行消费方。
- 两个回调都同步执行，应尽快返回。像示例一样用 `static_thread_pool` 驱动 strand 时，
  每次 `sink(T)` 都在指定的 strand 上执行。`next()` 可能在启动线程或工作线程上运行。
  不要让两个回调无同步地修改同一对象。
- 如果依赖 strand 串行访问共享状态，避免使用 `inline_scheduler` 等在启动线程上同步完成调度的底层调度器。
  这种情况下，回移的协程桥会等到 `start()` 返回后再恢复消费者，此时 strand 的本次回调已经结束。
- 任务持有队列和两个回调。调用者保持线程池、strand 及回调借用的数据有效，直到操作完成。
  一方异常或停止时，`when_all` 请求另一方停止并等待汇合。已经执行的回调不会回滚。
  调度被拒绝时，`sync_wait` 返回空结果，和正常处理零个元素不同。

[分批导入](../example/recipes/forge_recipe_batch_import_example.cpp)把已到齐的多行数据按相邻区间
送给工作线程。借用的输入要保留到流水线结束。队列容量限制等待的批次，不能限制暂存区的总大小。
只有生产者和消费者都成功，才调度最后的提交。提交可以单独失败。外层 `scope_exit` 在归还控制权前
清空暂存区，下一次导入即可复用。对照[日志刷写](../example/recipes/forge_recipe_async_flush_example.cpp)，
即使请求失败，日志仍要记录那次尝试。两种策略都由调用方选择。

## 限制并发并按完成顺序消费

输入数量未知、后提交的工作可以先交付时，用 `run_bounded_unordered<T>(limit, next, consume)`。
[示例](../example/recipes/forge_recipe_bounded_unordered_example.cpp)中第一个任务等待回复。
第二个任务结束并交付结果后，第三个任务才获准开始，三个结果的提交编号依次为 1、2、0。

[逐行处理](../example/recipes/forge_recipe_borrowed_rows_example.cpp)展示了输入缓冲区会被下一次读取覆盖时的做法。
在 `next()` 里就把借用的 `string_view` 复制成 `string`，再按值传给协程。只复制视图不会延长数据的寿命，
等到协程恢复后再复制可能已经读到了下一行。空行仍是一条记录，只有输入耗尽才返回 `std::nullopt`。
并发上限只约束任务及其结果。如果输入层有预读，提前结束后还想继续读取，请保留原来的预读器和未消费的字节。

- 在可阻塞的外部线程调用。每次 `next()` 返回一个尚未启动的 `std::optional<forge::task<T>>`，
  空值结束输入。任务在调用线程启动，需并行计算时在任务内调度到工作线程。
  `next` 和 `consume` 都由调用线程串行执行，不能阻塞等待后续输入或尚未交付的结果。
- `limit` 必须大于零。调用前预留相应数量的结果槽。已启动的工作、排队中的结果和
  当前回调正在处理的结果共用这个上限。只有回调结束，才允许补入新任务。
- 每个 `task_completion<T>` 携带从 0 开始的提交编号 `index`。成功时取 `*item.value`，
  失败时检查 `item.error`，停止时 `item.stopped()` 为真。`T` 是可移动的非 void 对象，可以只支持移动。
  完成顺序以结果入队为准。若需要在回调之外保存结果，将它移到自己持有的对象中。
- `consume(item)` 返回 `true` 继续，正常耗尽时函数返回空向量。返回 `false` 后不再调用两个回调，
  对在途工作请求协作停止，等待排空并把未交给消费者的报告作为向量返回。已经排队的成功和
  错误也包含在内。若任务忽略停止请求，调用方仍会等它结束。
- 输入、提交、回调或最终收集抛异常时，作用域请求停止并等待子工作退出后传播异常。
  这条路径不返回剩余报告。需要完整收集业务错误时，在回调内记录错误并正常返回。
  工作线程、通道和任务借用的数据需保持有效直到函数返回或抛出。

### 并发计算，按输入顺序交付

若第一项迟迟未完成，把后续结果存到回调外再返回 `true`，配方就会继续接收新任务。
即使 `limit` 很小，暂存的结果也可能随输入增长。

[订单小计示例](../example/recipes/forge_recipe_ordered_example.cpp)把输入分成每批最多三行。
`next` 到达批末就返回空值，回调按批内的 `item.index` 写入三个固定槽位。
等全批通过检查，再从第一个槽位开始发布。下一批要等本批最慢的任务结束才能开始。
如果某行超出限额，回调返回 `false`，调用方检查排空后交回的结果，保留已发布的批次。

这个上限只约束尚未发布的小计。示例把整张账单保存在内存中，大输入也可把已完成的批次写到输出流。

如果每项都能独立发布，可以像[逐页渲染示例](../example/recipes/forge_recipe_window_example.cpp)那样使用滑动窗口。
在 `run_with_async_drain` 内用 `spawn_future` 开始两页工作，只等待页码最小的一项。
第一页交付后即可提交第三页，此时第二页还在等批准。若第一页迟迟不来，第二页即使完成也要占一个位置。
用“已提交数减去已发布数”限制窗口，实际字节预算还要考虑各页的大小。

窗口中的页数与已经输出的整本书分开计算。遇到超长页或渲染异常时，保留已发布的页面，
销毁尚未取值的 future 以请求停止，由作用域等已启动的任务结束。任务必须能自行结束或响应停止。
若一个批次内的所有结果必须一起通过检查，使用前面的固定分批方式。

### 从已有范围逐项取出任务

如果 `jobs` 是已有的 `std::vector<forge::task<int>>`，可以在 `next` 中用
`std::ranges::iter_move` 明确移走每一项。若宿主提供 `<generator>`，
`jobs` 也可以是尚未开始遍历的 `std::generator<forge::task<int>>`。
下面的写法适用于这两种来源，`consume` 是上文的结果回调。
取出任务的代码需要 `<iterator>`、`<optional>` 和 `<ranges>`。

```cpp
std::optional<std::ranges::iterator_t<decltype(jobs)>> cursor;
auto next = [&]() -> std::optional<forge::task<int>> {
    if (cursor) ++*cursor;
    else cursor.emplace(jobs.begin());
    if (*cursor == jobs.end()) return std::nullopt;
    return std::ranges::iter_move(*cursor);
};
auto remaining = forge::recipes::run_bounded_unordered<int>(2, next, consume);
```

拿到额度后才调用 `begin()` 或递增游标，提前停止就不会生成下一项。
配方在首次空值后不再取任务。让 `jobs`、游标和任务借用的资源保持有效直到排空，
避免任务引用下次递增就会失效的数据。对于已有的向量，并发上限只限制启动和结果积压，
已创建的任务仍占用存储。只需按编号创建任务时，直接在 `next` 里调用任务工厂更简单。

## 在多次读取之间保留预读数据

当解析器每次只请求几个字节时，用一块固定存储分批读取。把 `input` 传给
`read_until`、`read_exactly` 或下面的 `read_line`，让同一个窗口贯穿整个会话。

```cpp
forge::io::memory_read_stream source{"PING\nNEXT\n"};
char scratch[64];
forge::recipes::read_ahead input{source, forge::io::mutable_buffer{scratch, sizeof scratch}};
std::string line;
auto first = forge::io::read_until(input, line);  // "PING\n"
auto remaining = input.buffered();                // 5 bytes in this example
```

- 调用方保留源流和窗口存储，输出缓冲区与窗口不能重叠。读取器不可复制或移动。
  交给下一位解析者时传递它的引用。直接改读源流会跳过窗口里尚未消费的字节。
- 窗口为空且请求大小达到窗口容量时，直接读入目标。容量为零可关闭预读。
  零长度请求始终成功且不推进流。底层零进展时原样返回，由上层决定是否继续。
- 底层同时返回字节和 EOF 或错误时，终态随该批最后一个字节交付。
  一次读到多条记录时，前面的完整记录可照常处理。
- 预读会多一次内存复制。适用负载见[分段输入对照](../docs/forge-cookbook.md#用预读窗口处理分段输入)。

## 两字节长度前缀

消息以两个大端序字节表示正文长度，允许空正文和任意字节，最长 65535 字节。
`read_frame16(input, storage)` 和 `write_frame16(output, payload)` 均返回
`io_result<std::size_t, std::size_t>`。两个计数分别表示已传输的前缀字节数和正文字节数。
结果对象保留 EOF 状态，单看错误码无法区分正常完成与 EOF。

```cpp
std::array<std::byte, 4096> bytes;
auto frame = forge::recipes::read_frame16(input, {bytes.data(), bytes.size()});
auto [error, prefix, size] = frame;
if (frame) {
    consume(std::span{bytes}.first(size));
} else if (frame.eof() && prefix == 0) {
    finish();
} else {
    discard_stream(error, prefix, size);
}
```

上例中的 `consume`、`finish` 和 `discard_stream` 由应用提供。完整空帧是成功，前缀读到一半
或缺少正文时遇到 EOF 是截断。读入上限取自调用方提供的缓冲区。超限时返回
`std::errc::message_size`，只消耗前缀，正文仍在当前流中。示例选择放弃该流。
若使用 `read_ahead`，后续读取要沿用同一个窗口，正文存储与窗口不得重叠。
写入超长消息时不会写出前缀。短写后从头重发会重复已写部分。

### 把完整消息交给工作线程

[采样消息示例](../example/recipes/forge_recipe_dispatch_example.cpp)组合预读、二进制帧与有界乱序任务。
调用线程把每条完整消息读入一个空闲缓冲区，记下提交编号，工作线程只借用有效正文。
回调按 `item.index` 归还相应的缓冲区。假设先提交的任务还没结束，后一个任务先完成，
此时只能复用后一个缓冲区。按提交编号轮流覆盖会让工作线程看到另一条消息。

示例预留两个 64 字节的正文缓冲区，另有独立的预读窗口。这个预算不含任务帧和分配器开销。
消息大小相差悬殊时，可改为把实际长度的正文复制到任务拥有的容器。空消息合法。
在前缀或正文中途遇到 EOF 时，生产者报告截断，由配方停止并排空已接纳的工作。
输入来自内存，若改用可能阻塞的流，要确保 `next` 不会阻塞等待消费回调才能取得的数据。

[本地套接字示例](../example/recipes/forge_recipe_socket_frames_example.cpp)在 Linux 的 epoll
或 macOS 的 kqueue 上接收一批消息。发送端连续写完这一批，随后关闭写方向。
接收端在独立于轮询线程和工作线程的调用线程上用 `sync_wait` 等待读取。
每次最多读 7 字节，整个连接共用一个预读窗口。单条正文上限为 16 字节。
每个任务按实际长度复制一份正文，因此读取方可以立即复用窗口和正文缓冲区。

最多同时处理两条消息。名额用完时，调度循环先消费结果，再调用 `next`。
预读窗口和内核接收队列里仍可能有数据。若对端每发一条都要等回复，先填满两个名额
可能让双方互等。这种协议应当逐条应答，或让读写各自独立推进。

### 为每个接收端限制积压

[群聊示例](../example/recipes/forge_recipe_chat_example.cpp)用同一套帧格式向两个本地客户端
广播消息。发送方将每条消息编码一次，向每个客户端的 `bounded_channel` 复制一份。
每个发送任务独立等待客户端确认，最多有一条消息在途、两条排队，单条正文最多 64 字节。
一个客户端的队列满时，广播方只对它跳过新消息。该客户端确认前一条消息并腾出位置后，
仍可收到后续消息。这种策略适用于允许漏掉部分通知的场景。
若每个接收端都要收到消息，分发前须一起核算各端名额和[正文存储预算](../docs/forge-cookbook.md#共享切片还是复制)。

关闭房间时，先停止广播并关闭各个队列。发送任务等已接纳的消息都得到确认后，
关闭对应连接的写方向。两个客户端可以先后读到 EOF。示例假定双方最终都会确认，
由工作线程以外的调用者驱动客户端。

若有客户端可能一直不确认，可以为每条连接单独设置排空期限。关闭发件箱后，
已经发出的消息仍可能在等待确认。例如，慢端读到了第一条，第二、三条还在排队，
第四条因队满被跳过。可以采用以下规则。

- 让确认和到期事件竞争同一条在途消息的结果，只记录一次。确认先被接受，第一条就算已确认。
  到期先被处理，第一条就记为已发出、结果未知。对端可能已经处理了消息，不能据此直接重发。
- 到期后不再向该连接发起新写入。仍在排队的消息记为未发送，与从未接纳的第四条分开统计。
  其他连接继续各自排空。
- 只请求停止这条连接上尚未完成的操作。即使到期在先，[读取仍可能交付字节](../docs/forge-io.md#组合器)。
  等操作结束、借用都归还后再复用缓冲区和关闭句柄。排空期限不能保证资源在同一时刻释放。

## LF 行协议

```cpp
forge::io::memory_read_stream input{"PING\n"};
forge::io::memory_write_stream output;
auto command = forge::recipes::read_line(input, 32);
if (command.has_value()) {
    auto written = forge::recipes::write_line(
        output, forge::io::get<1>(command) == "PING" ? "PONG" : "ERR");
    if (!written) throw std::system_error(written.error());
}
```

两次调用都只在调用期间借用流。输入流借用的底层存储也要保持有效。
使用 `has_value()` 区分完整消息与 EOF，单看错误码无法区分两者。

- 读取上限以字节为单位，包含 LF。只有完整记录会移除结尾的 LF。
  `"\n"` 表示一条空消息。若协议使用 CRLF，可在成功后检查并移除末尾的 CR。
- 出错和 EOF 时，`forge::io::get<1>(command)` 保留已经读到的字节。
  达到上限仍未读到 LF 时返回 `std::errc::message_size`，剩余字节仍在流中。
  应按协议丢弃到下一个分隔符或关闭会话，再处理下一条消息。
- 写入会先检查正文中是否有 LF，有则返回 `std::errc::invalid_argument` 且不写入。
  否则复制正文、追加 LF 并调用 `write_all`。失败时返回已写字节数，
  重试前应检查进度，避免重复发送前缀。
