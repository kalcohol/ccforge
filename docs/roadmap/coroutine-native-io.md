# Coroutine-native byte IO 路线图

> 状态：active；最后核对：2026-11-13，基线 `5e4a9eb`；取代关系：无。状态分类不代表正文已全部重新审计。
> 当前的维护范围和冻结决定见[组件维护状态](../forge-utilities.md#组件维护状态)。

本文记录 Forge 如何跟踪 WG21 Network Endeavor / coroutine-native IO 的 C++29 讨论，
并把其中对本仓库有用的 Stage One 能力吸收到 `forge::` extension layer。它不是 `std::io`、不是
`std::networking` backport，也不是完整网络库计划。

## 当前判断

Forge 可以吸收的是“可替换 backend 的异步字节流支撑层”，而不是 TCP/DNS/UDP/TLS
网络栈本身。优先级从纯 vocabulary 到 backend façade 递进：

1. byte buffer 与 compound IO result vocabulary；
2. memory/scripted streams，用于无 OS handle 的协议测试；
3. read/write stream concepts 和 type-erased stream boundary；
4. coroutine-native awaitable/execution substrate 的小型 Forge extension；
5. sender/coroutine interop bridge；
6. 现有 `forge::io::context` 的 coroutine-facing façade，保持 Linux readiness 和
   Windows IOCP 语义诚实；
7. 小型 IO-aware helper/combinator 和 protocol examples。

这些设施服务 Forge 既有身份：C++ backport 加面向资源型异步系统的组合式支撑层。完整
networking framework、socket option surface、DNS、TLS、Boost.Asio/Capy/Corosio 适配器
和新平台 backend 都需负责人另行决定，并在下一次工作草案快照审计时复查。

## 当前实现状态

截至 Stage 8 收敛，已实现的 public surface 都位于 `forge::io`，并保持 direct-header
使用：

- `<forge/io/result.hpp>`：`io_result<Ts...>` compound result。
- `<forge/io/buffer.hpp>`：borrowed byte buffers 和 buffer sequence helpers。
- `<forge/io/memory_stream.hpp>`：memory/scripted streams。
- `<forge/io/stream.hpp>`：stream concepts、`read_exactly`、`write_all`、`read_until`、
  borrowed `any_read_stream` / `any_write_stream`，以及 PMR-owned
  `owning_any_read_stream` / `owning_any_write_stream`。
- `<forge/io/async_stream.hpp>`：direct-awaitable stream concepts、
  `immediate_async_stream` 和 fixed-slot PMR-owned async stream erasure。
- `<forge/io/env.hpp>`：`executor_ref` 和 `io_env`，不引入 coroutine machinery。
- `<forge/io/coro.hpp>`：兼容性聚合 `io_env`，并提供 `io_task`、`await_sender`、
  `as_sender`。
- `<forge/io/timer_await.hpp>`：backend-free facade over `forge::timer_context` sender，
  提供 `async_sleep_for` / `async_sleep_until`。
- `<forge/io/context_await.hpp>`：bridge over existing `forge::io::context`
  operations when a backend exists.
- `<forge/io/combinators.hpp>`：two-child `when_all_results` /
  `when_any_results` proof helpers and `with_timeout`.

Umbrella policy 保持保守：`<forge/io.hpp>` 继续只暴露 OS backend `context`（在 backend
可用时），不把纯 vocabulary 或 coroutine headers 自动拉入；`<forge/execution.hpp>`
不承载 coroutine-native byte IO track。当前不新增 feature-test-like Forge macro；用户需要
backend 能力时继续使用既有 `FORGE_HAS_FORGE_IO_*` 宏，纯 header 设施以 direct include 和
普通 C++ name detection 为主。

## 提案基线

这些提案仍在移动中。每个实现 stage 开始前必须重新检查官方 WG21 paper index，而不是只依赖
本文或外部文章。

截至 2026-06-26，官方 WG21 2026 paper index 的 2026-05 mailing 显示：

| Paper | Facility | Status in index | Useful Forge capability | Planned stage | Why not `std` in Forge |
| --- | --- | --- | --- | --- | --- |
| P2583R4 | Symmetric transfer and sender composition | Info, All of WG21 | `io_task` 父子 await 采用 symmetric transfer 的设计依据；解释 sender completion 路径为何不承诺 handle 返回 | Stage 4/5 | 提议修改 sender 完成协议，conformant `<execution>` backport 不能吸收 |
| P4003R3 | Minimal coroutine execution model: `IoAwaitable`, `io_env`, executor shape | Ask, LEWG | 实验性 coroutine execution substrate、env propagation、executor adaptation | Stage 4 | 尚非 adopted wording；Forge extension 不向 `namespace std` 加名 |
| P4007R3 | Open issues in `std::execution::task` | Info, All of WG21 | 审计 `io_task`/`as_sender` 的 ownership、completion 和 error/stopped 边界 | Stage 5 | 讨论 `std::execution::task` 的开放问题，不定义 Forge 可注入的标准 surface |
| P4036R0 | Why span is not enough: dedicated buffer vocabulary | Info, All of WG21 | `buffer.hpp` 使用专用 byte-region descriptor 而非裸 `std::span` 的设计依据 | Stage 1 | rationale paper，不定义可 backport 的标准 surface |
| P4088R1 | Coroutine mechanics and rationale | Info, All of WG21 | 设计依据：type erasure、frame state、separate compilation 的取舍 | Stage 0/4 | rationale paper，不定义可 backport 的标准 surface |
| P4089R1 | Diversity of coroutine task types | Info, All of WG21 | `io_task<T>` 保持单模板参数、以协议而非 task 类型作为互操作点的依据 | Stage 4 | survey/rationale，不定义标准 surface |
| P4090R1 | Sender I/O constructed comparison | Info, All of WG21 | `io_result` 不隐式拆 sender 通道、要求显式 adapter 的论据 | Stage 5 | comparison paper，不是 API wording |
| P4091R1 | Error models and the abstraction floor | Info, All of WG21 | compound result 跨 sender 边界的 abstraction-floor 分析，支撑 `as_sender` 单 value 传递策略 | Stage 5 | error-model 分析，不定义标准 surface |
| P4092R1 | Consuming senders from coroutine-native code | Info, All of WG21 | `await_sender` 类 bridge，与现有 `std::execution`/Forge runtime 互通 | Stage 5 | 仍是 bridge sketch；不改变 `<execution>` backport 行为 |
| P4093R1 | Producing senders from coroutine-native code | Info, All of WG21 | `as_sender` 类 bridge，并明确 compound IO result 的通道边界 | Stage 5 | compound result 映射策略未标准化，不能静默进 `std` |
| P4100R1 | Network Endeavor overview | Info, All of WG21 | 分阶段路线：先纯 C++ abstractions，后 platform IO | Stage 0/8 | overview paper；明确 Stage Two 才涉及 platform networking |
| P4123R0 | Cost of senders for coroutine IO | Info, All of WG21 | 性能风险清单，帮助决定哪些 bridge 不应进入 hot path | Stage 5/8 | 证据/rationale，不是 API wording |
| P4124R0 | IO-aware combinators and compound results | Info, All of WG21 | `io_result` 与 domain-aware helper/combinator 设计约束 | Stage 1/7 | helper 语义仍在讨论，先做 `forge::` 实验 |
| P4125R1 | Production field report | Info, All of WG21 | 风险/收益参考，不作为 Forge API 依据 | Stage 0/8 | field report，不定义接口 |
| P4126R1 | Universal continuation model | Info, All of WG21 | 检查 coroutine final continuation、inline completion 和 resume 位置的设计风险 | Stage 5 | continuation model 仍是设计资料，不是稳定 library wording |
| P4127R0 | Coroutine frame allocator timing problem | Info, All of WG21 | 解释为什么 `io_env::memory` 只传播 pointer，不承诺接管 coroutine frame allocation | Stage 4/8 | frame allocation timing 尚无可实现的标准 contract |
| P4166R0 | Frame-visible coroutines for senders | Info, All of WG21 | 长期方向：compound result preservation、frame visibility 与 sender zero-allocation 取舍 | Deferred | 需要语言能力，不是 header-only library 可以 backport 的设施 |
| P4172R1 | IoAwaitable design rationale | Info, All of WG21 | env propagation、executor_ref、frame allocator decision record | Stage 4 | companion rationale，不是稳定标准 header |
| P4178R0 | Async abstraction trade-offs | Info, All of WG21 | 用于 review sender/coroutine 边界是否合理 | Stage 5/8 | trade-off paper，不定义可注入标准名 |

复查 2026-08-19：2026-07 与 2026-08 mailing 没有 Network Endeavor 新论文或修订，上表仍是
最新基线。P4094R1-P4099R1 历史审计块与 P4041R0/P4046R0/P4047R0/P4048R0/P4207R0 等
methodology/process 论文刻意不进入本矩阵：它们不定义可实现的 library surface。

官方索引：

```text
https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/
```

## 与当前 Forge surface 的关系

应复用的既有设施：

- `forge::io::context`：继续作为 Linux `epoll/eventfd` readiness 和 Windows IOCP
  completion proof；后续 façade 只能包装现有语义，不能假装所有平台都是同一种模型。
- `forge::task`：当前是 sender-shaped coroutine task，基于
  `std::execution::with_awaitable_senders`。是否扩展它承载 `io_env` 必须单独审计；默认不要
  破坏现有 final-suspend completion 和 sender awaitability。
- `forge::erased_sender`：已支持 connectable typed-error sender erasure 和 downstream
  stop token forwarding。新 bridge 应优先复用它，而不是扩大 `any_sender_of`。
- `forge::any_sender_of`：保持窄 sync-wait convenience，不作为通用 erased sender 扩展。
- `forge::resource_policy` 与 runtime lifecycle vocabulary：新增 coroutine-native primitive
  必须继续使用 `close()`、`request_stop()`、`shutdown()`、`wait()` 的既有含义。

## 分阶段计划

### Stage 0：recon 与 roadmap

产出本文和 proposal matrix。只做文档和任务拆分，不引入 public library surface。

### Stage 1：纯 byte vocabulary

候选 header：

```text
include/forge/io/result.hpp
include/forge/io/buffer.hpp
```

目标是提供 `io_result<Ts...>`、byte-region descriptors、buffer sequence helpers。它们不依赖
coroutine、sender 或 OS backend。

### Stage 2：memory/scripted streams

目标是让协议代码在没有 socket、pipe、file descriptor 的情况下测试 short read、EOF、错误和
partial progress。它是最直接的工程收益：协议层不必等真实 backend。

### Stage 3：stream concepts 与 type erasure

目标是让 protocol code 写到 `read_some` / `write_some` 概念和 type-erased stream boundary
上。首轮先做 borrowed/ref wrapper；2026-08 后续实验已增加 move-only PMR-owned sync
wrapper，以及每方向 single-flight、128-byte inline awaitable slot 的 direct-awaitable async
wrapper。它们证明同一构建内 owning/separate-TU boundary 与 erasure-layer per-operation
zero-allocation 可行，但仍不承诺跨版本 ABI-stable layout。

### Stage 4：coroutine execution substrate

实验 `io_env`、executor adaptation、stop token propagation 和可选 frame allocator policy。
默认不改 `forge::task`。如确实需要把 `io_task` 扩展成更通用的 public task family，
必须先写设计审计。当前 `io_env` 明确是 borrowed environment：`executor_ref`、
`std::inplace_stop_token` 和 memory resource pointer 不拥有底层对象，调用方必须保证它们
活过父 `io_task` await 链或 `as_sender(io_task<T>, env)` operation。

2026-08 的后续 ergonomics 增量新增 `<forge/io/timer_await.hpp>`：它只把既有
`timer_context` sender 包成 `io_task<io_result<>>`，不新增 timer runtime。正常到期在 timer
worker thread 上恢复；同步 stopped 路径可在启动线程恢复；需要回到业务 executor 时显式
await `io_env.executor.schedule()`。

### Stage 5：sender interop

在不扰动 `<execution>` backport 的前提下验证：

- sender -> coroutine awaitable；
- coroutine awaitable -> sender；
- compound IO result 不被静默折叠到错误通道并丢失 partial progress；EOF 作为
  `io_result` 的独立状态存在，不伪装成 routine error。

`io_task` 的安全 ownership 形态只保留两条：父 `io_task` `co_await` 子 task，或
`as_sender(io_task<T>, env)` 让 sender operation-state 持有 task。裸 fire-and-forget
start 不作为 public API。`await_sender` 当前 inline/source-thread resume；它不自动 hop 回
`io_env.executor`，但 inline completion 会在 `await_suspend` 返回后继续，避免递归 resume。
Task 链的初始、sender-completion 与 Forge backend-direct resume 共享同一链根 lifetime
credit；当前 bridge completion slot 使用链根内 generation-tagged 状态，不借用 awaitable
成员地址。连接失败必须撤销该 slot，operation-state 析构时 task 必须先于 receiver。
需要 hop 时由 coroutine body 显式 await `env.executor.schedule()`。Stage-5 proof bridge
会在 `as_sender(io_task<T>, env)` 的 operation-state 内融合 `io_env.stop_token` 与
receiver/env stop token；任一 stop source 请求都会让 coroutine 内的 `await_sender`
观察到 stopped。

### Stage 6：现有 `forge::io` coroutine façade

只包装已有 backend proof：

- Linux readiness：ready 只表示 fd 看起来 ready，真正 syscall 与 EOF/error 仍由用户或
  convenience operation 观察；
- Windows IOCP：completion packet 是已提交 operation 的完成；
- fd、`HANDLE` 和 buffer 仍是 borrowed；
- cancellation 必须 exactly-once，且 completion 不在 backend lock 下运行。

### Stage 7：IO-aware helper 与 examples

小型 helper 可包括 `read_exactly`、`write_all`、memory-backed protocol parser example。
`when_all` 类 domain-aware combinator 只有在 sibling cancellation 可验证时才实现，否则只保留
设计记录。

Stage 7 当前实现选择保持保守：`read_exactly` / `write_all` 已由 Stage 3 提供，
`read_until` 覆盖小型 line/record 场景；`io_result` 已有 value / EOF / error 三态，
从而能保留 EOF 与 partial progress。P4124 风格 combinator 已实现
`when_all_results` 与 `when_any_results` 两条 two-child
`io_task<io_result<...>>` proof helper，以及由 timer await 组合的 `with_timeout`。
`when_all_results` 保持 error > EOF > stopped > value aggregate priority；
`when_any_results` 以 shared-state mutex 下第一个 terminal callback 为 winner，请求 sibling
stop，但等两个 child drain 后交付，并保留 loser 经 value channel 产生的 late partial slot。
`with_timeout` 把 timer winner 映射为 `std::errc::timed_out`，不把 external stop 伪装成
timeout。Completion 不在 helper mutex 下运行，race cancellation/completion 有 focused
stress + TSAN/ASAN tests。Variadic combinator、任意 sender combinator、policy-based priority
和 owning result storage 都继续 deferred。示例覆盖纯 memory line protocol、scripted read
timeout，以及 memory stream -> coroutine parse -> strand state update -> response write 的
runtime composition smoke。

### Stage 8：收敛与 deferred decisions

审计 public names、umbrella header policy、docs、verification floor，并写明 deferred items：

- TCP/DNS/UDP/TLS；
- Boost.Asio/Capy/Corosio adapter；
- Linux `io_uring`（后续已于 2026-08 按独立 taskbook 落地 proof，见下）；
- true ABI-stable `any_stream`；
- variadic or policy-based IO-aware combinators beyond two-child
  `when_all_results` / `when_any_results`;
- frame allocator propagation（后续已交付显式参数路径，见下）；
- 将来若 WG21 adopted wording 后是否做 standard backport。

当前 deferred decision：

- TCP/DNS/UDP/TLS 仍不是本 track 的目标；需负责人另行决定，并明确 backend owner 和
  security/release policy。
- Boost.Asio、Capy、Corosio 或其它 adapter 暂不引入，避免把 Forge 的小型 substrate 变成
  adapter matrix。
- Linux `io_uring` 的重估条件已于 2026-08 触发（byte-stream fabric 方向确认），并已按
  独立 taskbook 落地为 coroutine-native completion backend proof：原生 operation 直接
  实现本 track 的 `io_awaitable` 协议，sender 侧经 `io_task` + `as_sender` 桥接。它仍
  不是 `epoll` readiness backend 的替代写法；决策与实现记录见
  `forge-io-backend-spi.md`。
- `any_read_stream` / `any_write_stream` 保持最小 borrowed wrapper；新增的
  `owning_any_*` 与 `owning_any_async_*` 是 header-only experimental Forge surface，
  已冻结本轮 PMR ownership、single-flight 和 fixed-slot lifetime 规则，但 true
  ABI-stable/plugin `any_stream` 仍需独立版本化布局与兼容策略。
- coroutine frame allocation 已交付 P4127 的显式参数路径：`io_task` coroutine 参数
  列表以 `(std::allocator_arg_t, std::pmr::memory_resource*)` 开头时帧经由该 resource，
  机制由 counting-resource oracle 测试证明（含 HALO 容忍与异常安全）。`io_env::memory`
  仍只传播 pointer，不自动接管帧分配；ambient TLS 路径与 env 驱动的自动帧分配保持
  拒绝（P4127 时序问题），除非 A/B 数据要求重议。
- 若 WG21 后续 adopted wording，是否做 `<io>` 或 standard-shaped backport 需要重新审计；
  当前不会添加 `backport/io`、`<io>`、`<networking>` 或 `std::io`。

## io_task 帧分配基准记录（2026-08）

这是一份不可复现的 2026-08 历史快照，不作为当前性能结论；硬件健康状态未记录，不能据此认定其与后续更换的主机相同。

当时测量环境为 Fedora 宿主（kernel 7.1.5-201.fc44，x86-64），GCC 15.2.0（conda
toolchain），`-O2 -DNDEBUG`，单线程驱动加 io_uring context poller thread。数字为
3 次运行的范围；allocation 计数由替换的全局 operator new 与 pool 的 counting
upstream 观察。帧尺寸（含 pointer trailer）：io_uring echo coroutine 928 bytes，
frame-only coroutine 104 bytes。注意：以下数字是当时一次性 scratch harness 的
记录性观察，仓库内没有可复现的基准 harness；决策依据的是量级与相对关系，
不是精确值。

| lane | ns/op | 每 op 全局分配 |
| --- | --- | --- |
| io_uring echo（64B write+read，100k 次）global 帧 | 3350-4320（抖动大） | 3 |
| io_uring echo，`unsynchronized_pool_resource` 帧 | 3237-3416 | 2 |
| frame-only 创建/运行/销毁（2M 次）global 帧 | 33.2-33.9 | 1 |
| frame-only，pool 帧 | 37.2-38.1 | 0（pool 稳态 upstream 为 0） |

读数：

- 小帧（约 100B）上 glibc malloc 快于 `unsynchronized_pool_resource`（约 33 对 37
  ns/op）：帧分配默认走全局路径是正确的默认，不应默认改道 pool。
- 真实 io_uring echo 路径由 syscall 往返主导（3.3-3.9 微秒/op）；pool 帧至多带来中
  个位数百分比的改善，且与 global lane 的运行间抖动同量级。分配次数的下降
  （每 op 3 到 2）是确定收益。
- echo 路径上每个 io_uring operation 另有一笔 152B 分配来自 execution backport 的
  `inplace_stop_callback` per-registration control block（既有 conformance
  residual，见 `inplace-stop-callback-design.md`）；native C++26 toolchain 上该笔
  消失。它与帧分配无关，是该路径当前占主导的残余分配。
- P4172 报告的 3.1x 是 MSVC 环境数据，本仓以上述自测为准，不转引。

决策：

- no-go：不引入自制 recycling allocator。标准 pool resource 已覆盖 opt-in 场景，
  测得收益不足以证成自制分配器的维护成本。
- go：显式 allocator 参数路径保留为 opt-in 工具，定位是分配次数控制与确定性
  （例如长寿命服务的碎片治理），不作默认性能建议；文档按此口径描述。
- 若未来 fabric backend 出现高频短寿命 coroutine 且 profiling 指向帧分配本身，再以
  新数据重开 recycling 讨论。

## 验收规则

每个 stage 至少满足：

- 更新 proposal baseline；
- 聚焦测试或文档证据覆盖本 stage；
- 没有 `backport/io`、`<io>`、`<networking>`、`std::io` 或新 `namespace std` 名字；
- 没有引入完整 networking surface；

Stages 3、6、8 结束时应跑本地 baseline：

```sh
cmake -S . -B build/local -DCMAKE_CXX_STANDARD=23 -DFORGE_BUILD_TESTS=ON
cmake --build build/local
ctest --test-dir build/local --output-on-failure
```

如果触碰 runtime lifetime、operation-state ownership、stop callback 或 cancellation path，还应按
`docs/roadmap/forge-stability-baseline.md` 选择 sanitizer/focused lane。

## 明确不做

- 不实现完整 network library。
- 不引入 socket、DNS、UDP、TLS 或 certificate API。
- 不添加 Boost.Asio/Capy/Corosio/OpenSSL/WolfSSL/liburing 依赖。
- 不把 Linux readiness 与 Windows IOCP 包装成同一个虚假的 portable model。
- 不为了这个 extension track 改变标准 backport 的 native handoff 或 `std::execution`
  conformance 行为。

帧分配基准是 2026-08 的不可复现历史快照：当时的主机、构建条件与样本仅见上文原始记录，缺少完整复现环境，不能作为当前性能或方案选择结论。下一次工作草案快照审计时需重新测量。
