# `std::execution` 一致性台账

> 状态：active；最后核对：2026-12-17，基线 `2f4ed78e`；取代关系：无。状态分类不代表正文已全部重新审计。


这份台账记录最近几轮 runtime hardening 后，Forge execution backport 的当前状态。它刻意与
用户向的 [`std::execution`](../backports/execution.md) 文档分开：后者说明如何使用，本文是为
future native handoff 和 conformance work 保留的工程审计记录。

早期收敛清单见
[`execution-wd-convergence-checklist.md`](execution-wd-convergence-checklist.md)。
Owner 已接受为了贴近当前 working draft 而做 breaking API change，因此下表的
"native-handoff action" 优先标准收敛，而不是保留旧 extension spelling。

## 引用约定

执行库的 C++26 条文段号以 [N5054](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex)
为定位底本。已吸收决议新增或重排的子条款按 N5070 定位，包括 P4453R1 修改的
[`[task.state]`](https://github.com/cplusplus/draft/blob/n5070/source/exec.tex#L7917-L8066)
和新增的 [`[exec.get.scheduler.allocator]`](https://github.com/cplusplus/draft/blob/n5070/source/exec.tex#L897-L920)。
明确标注版本或决议的地方按所引文本读取。适用范围仍按
[Búzios 决议](#búzios-决议与批次-d3a)区分 re-DIS、缺陷报告和 C++29 论文。
例如 [`[exec.let]/8–10`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L4170-L4322)
在 N5070 已因 P4354R0 重排，`basic-sender` 也从
[N5054 的 `[exec.snd.expos]/43`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L2263)
移到 [N5070 的 /44](https://github.com/cplusplus/draft/blob/n5070/source/exec.tex#L2301)。

## 本次核对范围

2026-12-13 至 14 日对照仓库实现和项目决议，核对了以下几组容易误读的记录。

- M 对照 C++26 与已采纳的 LWG 决议，核对了完成签名、环境类别、`connect` 和
  D1 的 receiver 检查。[CC.1 与 CC.2 对照](#cc1-residuals)区分实现范围和保留差异。
- 标准 `task` 的分阶段实现见 [F 至 H1 的记录](#f-task-frame-and-terminal-notes)。
  `forge::task` 是独立维护的实验性扩展。普通调度和批量路由的覆盖范围也须分开看。
- [程序提供的后端](#i2a-parallel-frontend-with-a-supplied-backend)和[默认后端](#optional-parallel-provider)
  均已验收。每个最终映像选择一个提供者。默认后端的 G1 决策点与标准 `task` 的 G1 帧分配批次无关。
- [D3 整体验收](#d3-整体验收)单独跟踪逐完成通道的属性。
  另行核对了[两个 wait 的完成域](#两个-wait-的完成域)，记录了草案字面结果、
  三方实测及保留回退的起草错误例外。

## 当前实现状态

本快照在 2026-08-23 对照 2026-08-22 live working draft `[exec]`
<https://eel.is/c++draft/exec> 审计。下面的分类以 working draft 为准；论文和参考实现只作为
解释上下文。

Execution backport 当前包含：

- sender factories：`just`、`just_error`、`just_stopped`、`read_env`；
- adaptors：`then`、`upon_error`、`upon_stopped`、`let_value`、`let_error`、
  `let_stopped`、`write_env`、`unstoppable`；
- scheduler adaptors：`starts_on`、`continues_on`、`on`、`affine`、policy-shaped
  serial `bulk`、`bulk_chunked` 和 `bulk_unchunked`；
- Forge extensions：`forge::transfer_just`、`forge::bulk*`；
- composition：`into_variant`、`when_all`、`when_all_with_variant`、
  `associate`、`spawn`、`spawn_future`；
- consumers：`sync_wait`、`sync_wait_with_variant`；
- stop-token support：`inplace_stop_source/token/callback`、`never_stop_token`；
- allocator queries：`std::get_allocator`、`std::get_scheduler_allocator`；
- coroutine bridge：`as_awaitable`、`with_awaitable_senders`；
- scopes：`simple_counting_scope`、stop-aware `counting_scope`；
- domain dispatch：receiver-env start-domain selection，以及 `connect` 和
  带环境的签名查询中的 sender-env completion-domain 递归
  `transform_sender`，并公开 current-shaped `transform_sender` / `apply_sender` entry points。

因此，不应再把若干早期审计记录当成 open work：identity-only domain dispatch、
single-shape `sync_wait`、non-stop-aware `counting_scope`、以及不完整的 `when_all`
cartesian value signatures 都已经关闭。

标为 "Implemented subset" 的行不是自动 backlog。它们记录这个 backport
有意采用的实用内部模型与当前 WD 措辞的差异，例如实际 query 分类。这些 residuals 已接受，
除非出现具体下游需求、native-handoff blocker 或
correctness issue，否则不作为下一轮默认目标。符合标准的原生实现可用时，backport 会整体
让位，而不是混用 native query internals 与 backport query internals。

## Working-draft 覆盖矩阵

下表有 32 个按能力分组的 implemented / subset 行，不是 `[execution.syn]` 声明数的完整
分母；一个表格行可能覆盖多个标准名字。为避免把“未列出”误读成“已实现”，当前 draft
中明确未实现或暂不纳入本 backport 的分组紧随其后列出。

| Surface | 状态 | 证据 / 剩余差异 |
| --- | --- | --- |
| `just`, `just_error`, `just_stopped` | Implemented subset | `just.hpp`；receiver allocator 在 noexcept get-state 内逐元素重建 data；无 allocator 按值类别直接复制/移动；connect 按 /28 条件 noexcept。尚未提供通用 product/tag surface。 |
| `read_env`, `write_env` | Implemented subset | `read_env` 以 `Q()(Env&)` 的有效、非 void 结果约束参与条件。value 类型与条件 error channel 取自保存的 `Q&` 对 receiver environment 的实际调用，保留 cv/ref 与环境值类别。两工厂支持 constexpr。`write_env` 保留 overlay 优先，receiver environment 经 FWD-ENV 视图按实参分类并保留值类别转发，静态 signature 成员可常量求值。const-lvalue 直接连接 child。Query data 使用 receiver allocator 重建，connect 受有效查询约束并条件 noexcept。`read_env` 的静态签名需要环境，缺省时满足 `dependent_sender`。`read_env` 使用对象拼写，`write_env` 只接受两参数调用。 |
| `then`, `upon_error`, `upon_stopped` | Implemented subset | `then.hpp`, `upon.hpp`；binary callable 满足 movable-value，closure 按 bound-argument 初始化约束；每个匹配 completion 的 invocability 参与 signature/connect 约束。Child 与 signatures 使用 FWD-ENV 及一致值类别，const-lvalue 直接连接 child，不预先复制；callable 使用 receiver allocator 重建；connect 条件 noexcept，调用异常条件添加 exception_ptr。尚未提供通用 product/tag surface。 |
| `let_value`, `let_error`, `let_stopped` | Implemented subset | `let.hpp`；completion-tag 对应的 let-env 选择 completion scheduler、domain 或空环境，successor 仅转发 receiver forwarding queries。按值保存 scheduler，通过 `get_start_scheduler` 以纯右值提供该 scheduler；依据 `[exec.sched]/3`（scheduler 复制不以异常退出）该答案无条件 noexcept，满足 `[exec.get.start.scheduler]/2`。直接 `get_domain` 在保存的 scheduler 的 const 左值上查询。`get_scheduler` 转发 receiver 的答案。Successor 环境类型只取决于 let-env 与去除引用和 const 的 receiver environment 类型；`/9.4` 的参与检查与 `/8.2` 的连接环境只在 query 分类规则上不同；receiver environment 一律以 const 左值查询，纯右值环境由 operation state 持有、视图只是指针，见“转发视图的 operand”。Args 与 predecessor/successor typed holders 分别位于去重 variant；先保存参数，再销毁 predecessor，随后调用函数并连接 successor，无类型擦除或存储回退分配。Decay-copy、invoke 与 connect 使用同一 nothrow 公式，条件添加 exception_ptr。无效 successor/参数通过约束拒绝；let_stopped creation 要求 nullary invocable。Predecessor 的连接和签名采用 /10 的未过滤环境，/9 与 /12 冲突见下文。 |
| `starts_on` | Implemented subset | `on.hpp`；二参数 CPO，typed variant 在目标 hop 后连接 child，移动/连接失败在该 agent 报告 exception_ptr，签名采用 lowering 的条件 nothrow 公式；lambda 的异常规格含 scheduler。Scheduler connect 仍在 outer connect；调度 signatures、guards、operation 与 runtime 统一使用 scheduler 非 const 左值。无 heap/type erasure。Child 与 let lowering 共用环境选择，所选 completion scheduler 提供值类型的 get_start_scheduler 和直接 get_domain。FWD-ENV 用于 `sender_in` 参与检查，声明的 signatures 取自满足 `forwarding-query` 类型要求的连接环境。 |
| `continues_on` | Implemented subset | `continues_on.hpp`；typed scheduler/predecessor operations 与 tagged decayed tuple variant，无存储回退分配；result datums 要求 decay-copyable，失败通过 signature/connect 约束拒绝。仅声明可能抛出的 decay-copy exception_ptr，合入实际非 const 左值 schedule 结果的 error/stopped；signature、guard、operation 和 runtime 类别一致。Completion queries 按实际完成通道和目标调度的结果计算。公开的无参查询需要独立于环境的证据。禁止从 child 转发完成查询，其他 forwarding attrs、两条 receiver env 与 signatures 使用 FWD-ENV，借用引用身份保持。Connect 仍 potentially throwing，尚无通用 make-sender surface。 采用 P3826R3 的二参数 CPO 形式，后续若工作草案恢复 pipeability 则跟进。 |
| `on` | Implemented subset | `on.hpp` 暴露两种形式及 scheduler/closure pipe。组合 `continues_on(starts_on(...), orig_sch)` 或 `continues_on(closure(continues_on(...)), orig_sch)` 的 operation 以普通成员直接构造，无类型擦除或缓冲回退。支持多种 value shapes，沿用条件 `exception_ptr` 规则。第一种形式从 receiver env 查询 `get_start_scheduler`。closure form 在 signatures 与 connect 中走同一条未过滤路径 `get_completion_scheduler<set_value_t>(get_env(child), env)`，不经 FWD-ENV，支持环境相关答案及 inline fallback。静态成员使用确切的 `Env`，连接使用 receiver 的 `get_env(rcvr)`。该环境下无法取得原 completion scheduler 时，闭包形式不参与连接。两种形式转发普通 forwarding attributes，按回程位置回答完成查询。其静态 signature 成员与 `continues_on`、`schedule_from` 的同名成员可常量求值。第一形式随 starts_on 采用 hop 后 child connect。closure 形式保持 continues_on 的 eager child connect。完整与绑定 closure 调用均要求 pipeable sender adaptor closure。sender 与 closure 基类兼有时选择 sender 形式。 |
| `bulk` | Implemented, serial execution | `bulk.hpp`；仅在原生 `<execution>` 提供 policy 对象时声明 policy-shaped 重载。D1a：三个 bulk CPO 产生 `[exec.bulk]/3` 的结构化 product `[tag, data, child]` 与 `[policy, shape, fn]`（T1 A/B）。D1b：默认 value transform 降级到 `bulk_chunked`（T1 C/S、R10，T5 S/B）。左值或 const 右值将 child 复制一次，以右值连接副本。每个 child value signature 检查原 callable 的 unchunked arity；child/signatures 使用 FWD-ENV。原 callable 不观察 receiver allocator；默认 lowering 的 connect 保持 potentially throwing。若 domain 保留 `bulk_t`，默认 completion 只转发 child 的结果。无需传入 policy 的串行接口由 `forge::bulk` 提供。 |
| `bulk_chunked`, `bulk_unchunked` | Implemented, serial execution | `bulk.hpp`；与 `bulk` 使用同一原生 policy 对象判定。`bulk_unchunked` 等价 serial `bulk`，`[exec.bulk]/9.1.1.2` 建议每次迭代使用不同的 execution agent。`bulk_chunked` 仅在 shape 为正时使用一个 `[0, shape)` chunk；串行均在 `Shape` 内运算，不做 SPI normalization。每个 value shape 按 complete 的 arity 检查，child/signatures 使用 FWD-ENV 及一致值类别，const-lvalue 不预先复制 child；callable 使用 receiver allocator，connect 条件 noexcept。无需传入 policy 的串行接口由 `forge::bulk_chunked` 与 `forge::bulk_unchunked` 提供。 |
| Native bulk policy availability and binding | Portability limit, not a deviation | Batch PG shares the per-TU native policy-object decision with Forge bulk and linalg. The direct forms accept native objects including non-copyable libc++ policies. The standard pipe forms decay-copy bound arguments under [exec.adapt.obj](https://eel.is/c++draft/exec.adapt.obj). Copyability of policy types is unspecified, so the flagged libc++ configure probes reject the `par` pipe for all three CPOs and compile and link their direct controls. On libraries with copyable policies the runtime tests also exercise the pipe forms. Forge bulk binds only shape and callback, supplying native `seq` at application. libc++ 16 and earlier report no policy objects (floor). The libc++ 17, 18 and 20+ conditions are derived from the vendor headers, not exercised; libc++ 19, Zig's libc++ and Apple's are exercised. |
| `unstoppable` sender adaptor | Implemented subset | `unstoppable.hpp`；结果为 write_env(sndr, prop(get_stop_token, never_stop_token{})) 的类型；仅提供直接调用。 |
| `stopped_as_optional`, `stopped_as_error` | Implemented subset | `stopped_as.hpp` 提供直接调用。`stopped_as_optional` 要求恰好一个非 `void` value signature，单签名多个参数形成 `optional<tuple<...>>`。该 shape 验证延迟到实际环境的 signature 查询 / `connect`，是已接受的 creation Mandate 延迟偏差，创建时未应用 WD `make-sender` 的分类规则。CPO 自身可直接 pipe，`stopped_as_error(error)` 返回标准 pipe closure。 Optional child/signatures 使用 FWD-ENV 并检查 value 保存。error child 保留未过滤环境。stopped_as_error binary 要求 movable-value，closure 要求可初始化 bound error。signature/connect 对无效 child 替换失败。 |
| `into_variant` | Implemented subset | `into_variant.hpp`；CPO 自身支持 direct-call 和 bare pipe；`sync_wait` / `when_all` 复用单参数入口。 Child/signatures 经 FWD-ENV 及一致值类别，const-lvalue 不预先复制 child；全部 result datums 要求 decay-copyable，connect 条件 noexcept。通用 product/tag surface 仍未提供。 |
| `when_all`, `when_all_with_variant` | Implemented subset | `when_all` 按 WD 要求至少一个 child sender；typed tuple 保存各 child 的 typed holder，operation state 在 holder 内作为普通成员从 factory prvalue 直接初始化，支持空、non-final、immovable 类型；values、errors、stop source 和 optional stop callback 静态存储，operation-state storage 本身不再分配，无大小或对齐导致的堆回退。非分配 children / schedulers / receivers / environment queries / 用户函数 / 结果类型的组合无需全局分配；top-level 是否注册取决于 receiver token 的 `stop_possible()`，inner `when_all` 会在 parent 的 stop source 上注册，inplace registration 均零分配。自定义 token callback 的自行分配另计。Child `connect` 抛出时销毁已构造 children。保留 error 优先于 stopped、stop request 行为、child start 前注册 callback 和 completion 前注销 callback；child env 暴露内部 stop token，以 forwarding-query 类型约束转发一参数查询；签名查询和连接共用其环境类型，签名、存储与连接均保留 child 的 cv/ref。两个以上 value signatures 的 child 使组合 sender 不满足 sender_in；多形态使用 when_all_with_variant。按 /13 以 receiver 的 FWD-ENV 生成 optional decayed tuples，类型不成立时用空 tuple，/15.1 此时声明 set_value_t()。分配、异常和 lifecycle tests 覆盖。 兼容 awaitable child 经共享 CPO 连接，另含全局 frame allocation。 |
| `forge::split` | Forge extension | `<forge/split.hpp>` 支持完整原生 senders 与 backport。Shared source 在 `std::execution::env<>` 下按传入的 value category 调用 `std::execution::connect`。订阅者的签名使用同一环境和类别公布的 source signatures，要求它们与连接的实际交付一致。单一 value shape 经 decay 后缓存并以 `const&` 广播，error 转为 `std::exception_ptr`，保留 source 的 stopped channel。Shared state 内直接构造 concrete child operation；state 与各 subscriber/control block 使用 source attributes 的 allocator，缺省为 `std::allocator<void>`；入链无需分配。支持兼容 awaitable，其 child frame 分配另计。已启动后放弃订阅者时 source 继续运行。 |
| `std::this_thread::sync_wait`, `std::this_thread::sync_wait_with_variant` | Implemented subset | env 通过 const member `query` 提供 scheduler、start scheduler 和 delegation scheduler；`sync_wait` 对 sender_in 与恰好一个 value signature 检查 Mandates；`forge::sync_wait` 引用同一个对象。多签名使用 `sync_wait_with_variant`，在原 sender 上 dispatch，默认路径对 `into_variant` 的结果调用 `sync_wait`。零 value sender 无法形成所需的结果类型。同步 typed-error consumption 由 Forge `wait_result` 提供。接受实际 run_loop 环境兼容的 awaitable，包含其全局 frame allocation。扁平返回类型和完成域回退各有一项起草错误例外，见下文。 |
| `associate` | Implemented current-WD subset | association 成功后才在 typed manual-lifetime holder 中 connect wrapped sender；operation 不单独分配，connect failure 直接抛出。先销毁 child operation，再销毁 receiver，最后释放 association；child 使用 counting_scope wrapper 暴露的 token 注册 inplace callback 时不分配；sender、scheduler、receiver、environment queries、decayed 结果构造及自定义 stop-token callbacks 自行分配的内存另计。 接受兼容 awaitable，child frame 全局分配另计。 |
| `spawn` | Implemented current-WD subset | 仅接受 `set_value()` / `set_stopped()`；operation 为 allocator-backed state 的普通成员。allocator 优先取显式 `get_allocator(env)`，其次取 wrapped sender attributes 的 allocator 并注入 spawned environment，否则取 `std::allocator<void>`；一个 rebound state allocation，销毁并 deallocate 后才释放 association。在 sender、scheduler、receiver、所选 allocator、environment queries、decayed 结果构造及自定义 stop-token callbacks 均不自行分配时，inplace callback registration 不分配，也无额外的全局分配；上述用户代码的分配另计。 awaitable 始终声明 exception_ptr，因此不满足 spawn 的 completion 限制。 |
| `spawn_future` | Implemented subset | Eager single-consumer future；operation 是 state 的普通成员，producer 使用 `write_env(stop-when(sndr, ssource token), env)`，stop-when 仅转发 `FWD-ENV` queries 并覆盖 stop token。allocator 优先取显式 env，其次取 wrapped sender attributes 并注入 env，否则为 `std::allocator<void>`；生命周期 resource、state、state control block、consumer 的合并 record/control block 均使用该 allocator；consumer 完成时解除外层 operation 的存储所有权。resource 持有 association，最后一个内部 allocator 副本消失时先销毁并 deallocate resource，再 disassociate，因此全部 state、consumer 和 control block 的回收均先于 join 完成。在 sender、scheduler、receiver、allocator、environment queries、decayed 结果构造及自定义 stop-token callbacks 均不自行分配时，inplace callback registration 不分配，也无额外的全局分配；上述用户代码的分配另计。value/error 按 decayed types 缓存并以 rvalue 交付，consumer stop 保留具体 token 行为；try-cancel 后 producer 未结束时仍保留 state 和 association。 可 eager 消费兼容 awaitable，producer child frame 的全局分配另计。 |
| `inplace_stop_source/token/callback` | Implemented current-WD semantics | intrusive registration 零分配；constructor 为条件 `noexcept`，仅 callback 初始化可抛出。支持立即调用、自毁、pending sibling 注销和跨线程 invocation 等待；source owner 须覆盖注册与 stop 调用。source lock 保护 intrusive list；requester stack 上的 invocation 状态处理同线程自毁并登记跨线程等待，per-node completion 与锁交接保护跨线程回收；没有等待者时不发出 notify。协议见 [stop callback 设计](inplace-stop-callback-design.md)。 |
| `simple_counting_scope`, `counting_scope` | Implemented current-WD-shaped subset | `join()` 的 schedule operation 为 typed 普通成员。counting token wrap 的 operation 只持有 receiver 和 child operation；按 `[exec.stop.when]` 暴露的融合 token 只保存两个输入 token，stop queries 返回逻辑或，仅 `FWD-ENV` queries 可穿过 wrapper。每个 child `callback_type<Fn>` 直接使用两个输入各自的 `stop_callback_for_t`，atomic exchange 保证并发停止时也至多调用一次；发布 registration 前先查询逻辑 token，任一输入已停止时在构造线程立即调用，后续停止由底层 registration 捕获。两个 registration 先于 `Fn` 析构，trampoline 调用 `Fn` 后不访问已可能销毁的 storage，child 管理 callback lifetime 和注册失败；wrapper 原样转发 completion，不合成 stopped 或额外 signature。一个 child callback 对应两个输入 registration；inplace 输入的 registration 均零分配，无其他融合状态分配。输入 source owner 须覆盖全部 stop 调用；completion 前注销 receiver registration，source lifetime 边界详见设计记录。sender、scheduler、receiver、environment queries、decayed 结果构造及自定义 stop-token callbacks 自行分配的内存另计。destructor、join 和 disassociation 顺序保持。 token.wrap 接受 awaitable，停止融合与 association 协议不变；child connect 的全局 frame allocation 另计。 |
| `as_awaitable`, `with_awaitable_senders` | Implemented current-WD-shaped subset | `as_awaitable` 按 direct member、transformed/adapted member、普通 awaiter、transformed/adapted sender bridge、identity fallback 的顺序分派；普通 awaiter 覆盖直接 awaiter、member/free `operator co_await`，completion adaptor 缺失时按 identity 处理。Sender bridge 对零值、单值和单一多参数 value completion 分别返回 `void`、该值类型和 `tuple<...>`；按原 sender 表达式类别检查 value signatures，多个 signatures 即使 decay 后相同也不合并。有多个 alternatives 的 sender 不进入 transformed member 或 sender bridge 分支。`with_awaitable_senders` 提供 current-WD-shaped continuation / stopped 传播。 direct member 结果有 awaitable Mandate，7.2 noexcept 按实际表达式；prepared sender 在 receiver 实际环境要求 receiver-of，无 unhandled_stopped 的 promise 不可接收 stopped。Mixin 有 class-type 约束，handler 按表达式存在性检测。receiver 直接暴露 promise env 属 WD latitude。保留 deferred connect、symmetric transfer 与 prepared 多值 identity fallback。LWG 4547 的 deduction guide 保留 prepared sender 的 cv/ref，符合条件的左值按引用保存和连接；普通 awaiter 分支共用 GET-AWAITER emulation。 |
| Ordinary awaitable as sender | Implemented current-WD-shaped subset | marker-first private enable-sender concept 保留 user specialization；domain transform / member signatures 后按 await-result 合成 value、exception_ptr 与 stopped signatures（无环境时无 await_transform）。connect 的 direct / transformed / noexcept 路径均支持 awaitable fallback，frame 全局分配，operation noexcept move 转移 handle 并清空源；完成在挂起 frame 的 await_suspend 内交付并允许 receiver 自毁。GET-AWAITER 为受约束的 member / ADL emulation，竞争候选保守拒绝；不是编译器内建 await-expression 反射。内部 completion awaiter 为局部类，排除 user receiver/value ADL。若类型兼具有效 awaiter 方法与 deleted/inaccessible/ambiguous 的 co_await operator，probe 将 operator 视作缺失，类型可满足 sender，但实际 await/connect 为 ill-formed（已接受 emulation 边界）。 |
| `schedule_from` | Implemented current-WD-shaped subset | 单参数 CPO 构造 departure marker，product access 暴露 schedule_from_t；普通 attributes、child receiver 与 signatures 采用 FWD-ENV，保留引用身份与值所有权，const-lvalue 直接连接同类别 child；无独立结果缓冲。continues_on 经该 marker 允许 source domain 定制 departure；generic child operation immovability 仍依赖 child connect 契约。 |
| `transform_sender`, `apply_sender` | Implemented current-WD-shaped subset | 公开入口为受约束函数模板，支持显式模板实参与 ADL；default_domain 标准成员限制 sender / queryable，默认左值结果保留引用；`connect` 对原始 source 类别应用相同的 `sender` 约束。transform 仍依次递归应用 completion / start domain；apply 采用 explicit-domain-first、algorithm-tag fallback。两个阶段均只识别带 tag 的 domain transform；缺失时调用默认变换。 |
| `affine` | Implemented subset | `affine.hpp`；签名与 connect 要求环境提供 infallible start scheduler。有效时按 child 值类别优先选择 .affine()，否则以 continues_on 和转发全部 scheduler queries 的 unstoppable wrapper 保留多 value shapes；connect 仍 potentially throwing。未为 library senders 添加可选 .affine() 成员。Forge pool/strand 在所有环境声明 value/stopped；仅 stoppable token 环境满足 infallible-scheduler，env<>（无 start scheduler）及无 stop token / never_stop_token 的 start 环境均不满足 sender_in。Wrapper 按 &、const&、&& 转发 schedule 类别，mutable-only schedule 可用；签名与 connect 对四种 child cv/ref 选择相同定制。[N5054 的 `[exec.affine]/4`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L7318-L7334) 未指定包装类型，Forge 选用嵌套类隔离 ADL。现有包装仅定义同型 `==`，且恒为 `noexcept`。按底层 `sch == other` 转发则可能允许异类比较，也可能抛出。 |
| `env`, `prop` | Implemented query surface subset | `prop` 的 const variadic query、tag holder 与 value 两元素 aggregate 形状及花括号/圆括号两参数 CTAD 保留，含函数模板内非依赖表达式与 reference_wrapper 解包；holder 删除拷贝/移动赋值，对 const 可赋值 tag 也生效，空 tag 不增加大小。callable Mandate 因 schedule attributes 使用 prop 时递归触发 scheduler concept 而暂缓；两模板均不可赋值，保留所需的拷贝/移动构造。`env` 参数使用等价于 `std::destructible` 的内部 queryable 约束；显式 guide 使用 `template<__forge_queryable... Envs>` 以保证 Clang 的 reference_wrapper 解包，WD 的 `template<class... Envs>` 与此写法无可观察差异，非 queryable 类型本就不能形成 env。借用 referent 的 cv/ref、查询返回引用及底层条件 noexcept 保留。子环境按声明顺序选首个能回答具名 query 的成员。 |
| `get_env` | Implemented subset | 通过 AS-CONST 调用 `get_env()` 成员并检查 noexcept 与 queryable Mandates。成员不可用或实参为 volatile 右值时返回 `env<>`。`env_of_t<T>` 取 `decltype(get_env(declval<T>()))`。 |
| `sender` | Implemented concept | 按 [`[exec.snd.concepts]`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L2514-L2521) 依次检查 `enable_sender`、const 左值上的 `get_env`、`move_constructible` 和按原表达式类别的 `constructible_from`。不可移动的类型和只移动类型的左值通过第一步后也须满足 `get_env` 的 Mandates。 |
| `sender_tag`, `receiver_tag`, `operation_state_tag`, `scheduler_tag`, `tag_of_t` | Implemented subset | `schedule_from` 与三个 `bulk` 产品提供结构化访问。缺少该接口的 sender 无法通过 `tag_of_t` 匹配定制 domain。标记类型使用工作草案的 `*_tag` 拼写。 |
| `get_scheduler` | Implemented subset | const 成员查询须 noexcept，再通过 value completion-scheduler CPO 与 HIDE-SCHED(env) 解析 scheduler。结果可能从借用引用变为 scheduler 值；inline_scheduler 的属性注入经 /5.2 的 auto(q) 返回值。 |
| `get_start_scheduler` | Implemented subset | const 成员查询检查 noexcept 及去 cv/ref 后的 scheduler 类型，支持 constexpr。 |
| `get_delegation_scheduler` | Implemented subset | const 成员查询检查 noexcept 及去 cv/ref 后的 scheduler 类型，支持 constexpr。 |
| `get_completion_scheduler` | Implemented subset | 限制三个 completion tags。TRY-QUERY 后递归解析 value scheduler，直至无查询或同型且相等。非空环境且输入满足 scheduler、auto(q) 可构造时按 /5.2 返回输入副本。每个成功分支均检查去 cv/ref 后的 scheduler 结果 Mandate。仅在指定表达式上判断 MANDATE-NOTHROW，存储用的复制/移动无需声明 noexcept。终端纯右值直接返回（包括不同类型链的末尾），终端借用答案保留引用，同型按值循环直接初始化 current。混合 cv 或引用答案的按值循环见 R6。/5.2 按实际构造推导异常规格，volatile 右值答案终止递归。Inline scheduler / attrs 无 unary value 答案。环境缺少 scheduler 时两者均通过各自默认分支取得 inline scheduler，let 选择 SCHED-ENV(inline_scheduler)。Run-loop 与 Forge schedulers 对实际 completion tags 验证 scheduler / attrs parity。未诊断 signature consistency，见措辞问题。 |
| `forwarding_query` | Implemented subset | 位于 `std`；先选成员并断言 noexcept / bool，其次是派生类型，最后是 false。直接调用与常量语境检查 constexpr；无法对所有非恒定实参诊断常量表达式 Mandate。FWD-ENV 的对象分类、`let` 连接环境的 `forwarding-query` 类型约束诊断与 when_all 类型约束边界见下文。 |
| `get_await_completion_adaptor` | Implemented subset | const 成员查询执行 nothrow Mandate，支持 constexpr。 |
| `get_domain`, `get_completion_domain` | Implemented subset | 成员查询及草案默认规则只选择 domain 类型，公开 CPO 按 MANDATE-NOTHROW(D()) 默认构造；D() 不可用时查询不参与；可用但抛出的构造违反硬 Mandate。get_domain 的 scheduler 分支使用 HIDE-SCHED，以 addressof 取得环境地址，删除或重载 operator& 不影响 domain 选择与后续 transformation；精确原环境 overload 不再控制此选择。Completion-domain /2.3 经过完整 completion-scheduler CPO，并保留 continues_on 的过滤环境映射。递归 connect / transformed completion signatures 共用 domain model。 |
| `get_allocator`, `get_scheduler_allocator` | Implemented subset | 标准实体位于 `std`；无 default allocator。两者均为 forwarding query，选中成员查询要求 noexcept 与去 cv/ref 后的 `simple-allocator`，保留结果值类别并支持 constexpr。`get_scheduler_allocator` 优先选专用成员，缺失时回退到普通 allocator 成员。spawn / spawn_future / split 仍使用 `get_allocator`。 |
| `parallel_scheduler_replacement::{receiver_proxy, bulk_item_receiver_proxy, parallel_scheduler_backend}` | Batch C SPI only | [`[exec.parschedrepl.recvproxy]`](https://eel.is/c++draft/exec.parschedrepl.recvproxy) and [`[exec.parschedrepl.psb]`](https://eel.is/c++draft/exec.parschedrepl.psb). The only supported query/result pair is `std::get_stop_token_t` → `std::inplace_stop_token`. The reader owns the token before the environment expires, and exact values preserve identity, including disengaged values. The proxy uses only the portable static form, independently of the [public `unstoppable_token` concept](#unstoppable-token). A static constant `false` gives a disengaged value without instantiating the adapter's callback. A mismatched token with only a non-static observer takes the adapter path even if its observer always returns `false`. There, a `callback_type` not constructible from the proxy forwarder and each of `Token`, `Token&` and `const Token&` is ill-formed. This targeted `static_assert` is batch policy, not a direct requirement of [`[stoptoken.concepts]` /7.3](https://eel.is/c++draft/stoptoken.concepts#7.3), which applies registration semantics to compatible callback combinations. With a compatible callback, a false `stop_possible()` on the actual token at first query gives a disengaged value without registration (C-03(c)). Otherwise one lazy forwarding source keeps a stable token identity, even if upstream possibility later disappears. Unsupported pairs and invalid query calls return `nullopt` for valid `optional<P>` instantiations. Uses the #9385 editorial reading and the [stop-adapter model](../../formal/proxy_stop_adapter/README.md). No provider or feature macro. The frontend and external query are tracked separately under I2a. |
| `task_scheduler` | Stage 1 ordinary scheduling (E1) | [`[exec.task.scheduler]`](https://eel.is/c++draft/exec.task.scheduler) TS-S, TS-01–08, TS-10, TS-13 and subrows. Explicit non-self erasure mandates an infallible scheduler in `env<>`. Copies, including construction from an erased rvalue, share the resource. Equality compares concrete values of the same type across allocator types, and forward progress follows the wrapped scheduler. The sender attributes report the eraser and its distinct domain for value and for stopped in a supplied stoppable environment, never for error. The sender advertises value, plus stopped only in a stoppable environment. Ordinary dispatch calls `schedule(sched_)` on the stored lvalue. The wrapper offers an in-place stop token when that sender can be used infallibly with it, otherwise it connects in `env<>`. For translated stops, the eraser reserves the source cell at connect and prepares it before wrapped dispatch, reusing Batch C's independently pinned forwarder. Exact and statically unstoppable tokens need no cell. The retained allocator owns the backend, the translated cell and any overflow when the wrapped operation cannot fit the aligned span. Overflow allocation failure terminates inside backend `schedule`. TS-04's allocation-free backend is limited to `inline_scheduler` with `std::allocator<void>`. All other independent erasures allocate through their supplied allocator. E1-01–05 cover the ordinary surface. No `__cpp_lib_task` macro is published. |
| `get_stop_token` | Implemented subset | 标准实体位于 `std`；缺失查询返回 never_stop_token，提供 std::stop_token_of_t。选中成员查询要求 noexcept 与去 cv/ref 后的 stoppable_token，支持 constexpr。 |
| `stoppable_token` | Implemented concept | 按 [`[stoptoken.concepts]/4`](https://github.com/cplusplus/draft/blob/n5054/source/threads.tex#L674-L694) 先检查 `callback_type` 模板存在、两个观察函数均为 `noexcept` 且返回 `bool`、从 const 左值构造不抛异常。回移在同一 requires 表达式内按 [`[concepts.equality]/6`](https://github.com/cplusplus/draft/blob/n5054/source/concepts.tex#L95-L103) 保留不抛移动构造的隐式变体检查。随后依次检查 `copyable` 和 `equality_comparable`。这样既检查赋值能力，也避免为没有该模板的包装类型提前查找相等运算符。检查模板存在时不代入探针回调。 |
| <a id="unstoppable-token"></a>`unstoppable_token` | ST17 compiler-dependent fallback | The [public backport concept](../../backport/cpp26/execution/stop_token.hpp) keeps the portable static check and adds the const-object requirement in [`[stoptoken.concepts]` /4](https://eel.is/c++draft/stoptoken.concepts#4) on GCC ≥ 16, AppleClang ≥ 21 and MSVC ≥ 19.52 (not clang-cl), based on measurements with GCC 16.2, AppleClang 21.0.0 and MSVC 19.52. That requirement also accepts a non-static `constexpr stop_possible()` that returns false without reading the token. Clang 19 (including Zig 0.14's Clang) rejects the draft requirement at definition time, so it and all unmeasured compiler families or versions outside the selected ranges use the static check alone. Front ends that also advertise the GNU or MSVC macros (NVCC, EDG-based compilers, Intel classic, NVHPC) count as unmeasured. Neither check constructs a token or assumes its instance state. The native concept stands in when `__cpp_lib_inplace_stop_token` is at least `202400L`. The [locked proxy adapter](../../formal/proxy_stop_adapter/README.md) takes the static classification from its caller. The replacement proxy retains its static-only classifier, and `std::execution::task` passes this public concept. |
| `scheduler` 的约束包含关系 | Implemented | [`[exec.sched]/1`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L1265-L1276) 的合取规范化后已包含 `copyable<remove_cvref_t<S>>` 和标记的 `derived_from`，按相同参数映射重复合取不会加强约束。`schedule` 的返回类型要求位于 requires 表达式内，另加 `sender<schedule_result_t<S>>` 仍会加强约束。 |
| `get_forward_progress_guarantee` | Implemented subset | CPO 依次检查标记、queryable、按原类别调用 schedule 得到 sender、const 成员查询良构、equality_comparable、copyable。结果类型和 noexcept 属于 Mandates。公开 scheduler 在 schedule 后以具名左值调用 CPO，要求结果恰为 forward_progress_guarantee，再检查相等与复制。见[进度查询的读法](#scheduler-progress)。仓库内的调度器均显式提供成员查询。公开 schedule_result_t，schedule CPO 检查 sender 结果，start 检查左值与 void。 |
| `get_completion_signatures`, `completion_signatures`, `completion_signatures_of_t` | Implemented subset | `consteval` 类型查询，传零个或一个环境。`sender_in` 检查常量求值，`completion_signatures_of_t` 以它为约束。`value_types_of_t`、`error_types_of_t` 和 `sends_stopped` 默认使用显式的 `env<>`。引用、固定参数个数的 Tuple / Variant 与 stopped 收集由编译探针固定。 |
| Algorithm `_t` names | Implemented names | then / upon / let / bulk family、on、into_variant、stopped utilities 及 spawn_t / associate_t 暴露 WD 类型别名；未加入 native COMPLETE probe 集合。bulk 家族已提供结构化 product（D1a）；其余算法的结构化 sender tag 匹配仍依赖独立 product surface。 |
| Core CPO customization | Member dispatch | `set_value`、`set_error`、`set_stopped`、`start`、`schedule` 调用相应成员。`connect` 检查原表达式的 `sender` 和 `receiver`，按实际变换结果选择成员或协程。精确的返回类型、求值时的 Mandates 及引用结果的解释见下表。 |
| Completion receiver value categories | Implemented | set_value / set_error / set_stopped 拒绝左值和 const 右值；成员调用执行 void / noexcept Mandates。 |

### CC.1 residuals

M 将早期 CC.1a 留下的签名形式、环境路径与 CC.2 的连接要求放在一起核对。
这里保留原编号，便于对照旧审查记录。以下描述代码路径，平台与协议验收另见
[测试指南](../testing.md#execution-成员定制测试)。

| 编号 | 当前行为与边界 |
| --- | --- |
| R1 | [`[exec.getcomplsigs]`](https://eel.is/c++draft/exec.getcomplsigs) 省略环境时直接用 `S`，不变换也不补 `env<>`。`when_all` 的无环境分支同样按无环境查询子项。`read_env` 等依赖环境的成员仍要求显式环境。 |
| R2 | 已移除值参数 CPO、`get_completion_signatures_t`、实例成员与将 `Env` 去掉 cv/ref 后重试的路径。有环境时先查 `<Self, Env>`，再查 `<Self>`。没有静态候选才合成 awaitable 的签名。 |
| R3、R11 | 有环境时 `Self` 为 `decltype(transform_sender(declval<S>(), declval<Env>()))`。静态成员与 awaitable 的环境 promise 按原样使用 `Env`。`E`、`E&`、`const E&` 和 `E&&` 分开查找。`associate` 在声明中检查子查询，保留确切环境。 |
| R4 | 首个良构调用决定结果。检查去 cv/ref 后是否为 `completion_signatures` 特化，公开函数按值返回。结果类型无效时按 [`[exec.getcomplsigs]/1`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L3004-L3016) 的 `CHECKED-COMPLSIGS` 先求值成员调用，成员自己抛出的异常原样传播，正常返回后才抛出回移提供的异常。无效结果或不能常量求值时 `sender_in` 为假，不改选下一候选。查询函数没有 `noexcept` 说明。 |
| R5 | 默认和定制路径都先变换，再连接。`[exec.domain.default]` 的默认转换在两阶段分别对右值做值构造，左值保留引用。普通 `bulk` 在 value 阶段先降为 `bulk_chunked`。 |
| R6，保留 | `get_completion_scheduler` 对同一 scheduler 类型的混合 cv 答案仍按值循环。草案按不同限定类型递归时可能留下对临时对象的引用。首个答案为 `S&`、下一答案为 `S` 时也按值返回，即使相等时草案会返回首个左值。完全相同的左值引用类型仍保留身份。 |
| R7、R10 | `[exec.get.compl.sched]/5.2` 的 `auto(q)` 回退按实际构造推导 `noexcept`。`volatile S&&` 无法绑定 AS-CONST 时直接返回首个答案，不把它改作具名左值继续查询。 |
| R8 | 协程路径要求变换结果和 receiver 能隐式传给按值参数。按 [`[exec.recv.concepts]`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L1378-L1395) 先检查 `receiver`，再依次检查协程实际发送的 value、`exception_ptr` 和 stopped。用 `std::conjunction` 在 C++23 也实现 [`[temp.constr.fold]/2`](https://github.com/cplusplus/draft/blob/n5054/source/templates.tex#L2033-L2042) 的逐签名短路。不会以变换结果为新起点再次查签名。 |
| R9 | `connect_result_t` 保留成员返回类型，包括不可移动的 `const Op`。`when_all` 的子操作工厂保留这一类型。求值时另按下文的 /6.1 解释检查结果。 |

**环境与变换。** `env_of_t<R>` 取实际 receiver 类别的环境。`connect` 对原 receiver
调用 `get_env` 后再变换，`noexcept` 包含变换和所选连接。成员为保存的 receiver
再次查询环境时，属于独立调用。A5a、A6 涵盖 volatile 左值的环境与 receiver，
包括经 `associate`、`let_value` 的实际交付。A5b 处理可查询的 receiver 返回
`volatile E&&` 的情形，若无法绑定 `transform_sender` 的 `const Env&`，有环境的签名
查询与连接都不参与。Q4 处理 receiver 本身为 volatile 右值的情形，`get_env` 给出
`env<>`。`affine` 的调度器选择显式传入 `env_of_t<R>`，避免推导丢掉 `E&&`。

**变换结果的值类别。** 每个递归阶段终止于稳定的左值时保留引用。若定制返回
xvalue，回移按值物化该结果，以免返回对内部临时 sender 的引用。即使引用指向
外部稳定对象，同样会物化。相比逐字保留 `T&&`，这可能改变 `Self`、构造次数与
`noexcept`，并要求能从该结果构造对象。此项差异只针对变换结果，环境 `E&&` 仍保留。

**常量求值。** [`[exec.snd.concepts]`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L2506-L2532)
用无环境查询抛出的 `dependent_sender_error` 区分环境依赖。只有语言和库分别支持
`__cpp_constexpr_exceptions >= 202411L` 和 `__cpp_lib_constexpr_exceptions >= 202502L` 时，
回移才在常量求值中捕获该异常。这也覆盖无环境分支只抛出该异常、`auto` 返回类型
推导为 `void` 的成员。C++23 等缺少支持的路径只检查无环境静态成员和
awaitable 合成是否都不可用，无法识别自定义成员主动抛出的 `dependent_sender_error`。
不能常量求值和依赖环境是两种判定，`!sender_in<S>` 不能代替 `dependent_sender<S>`。
通用 `make-sender` 的创建阶段诊断仍未覆盖全部适配器。公共查询不会添加环境，
但 `let_*`、`starts_on`、`on(sch, sndr)` 和 `continues_on` 等适配器的成员模板仍将
自身的环境形参默认为 `env<>`。不能据此推断组合内的每个子查询都省略了环境。

**CC.2 的求值边界。** 对照 [`[exec.connect]/6`](https://eel.is/c++draft/exec.connect#6)，
公开连接保留成员优先的选择。/6.1 对选中的成员结果采用负责人指定的较强解释，
按 `operation_state<decltype(call)>` 检查，因此 `Op&` 也会被拒绝。
/6.8 检查原 sender 在 `env_of_t<R>` 下满足 `sender_in`，成立才按 /6.9 检查
receiver 能接收其全部签名。这也涵盖协程路径上额外声明的完成。三项断言位于函数体，
`connect_result_t`、`noexcept` 和 `requires` 不会单独触发它们，用户成员自己的约束
仍可能实例化签名。/6.3–6.7 要求不同 receiver 间的异常规格一致性，属于无需诊断的
程序要求，回移没有跨所有 receiver 做穷举检查。

**D1。** B-D1-23 的三种 `bulk` 与 TH、MIXED 两种可抛回调，在每个有 policy
对象的模式下各有六对配置期正反例。遗漏 `set_error(std::exception_ptr)` 的
receiver 在求值连接时拒绝，原 `WILL_FAIL` 项已移除。D1 J2 的索引类别例外仍保留。

### Pilot D2 bulk routing

D1b's three bulk products use the existing tagged `transform_sender` passes
for both `connect` and contextual completion signatures. Pilot D2 adds routing
evidence without changing the bulk implementation or the generic transform.

| Signed rows | Covered behavior |
| --- | --- |
| D2-01 (D-a to D-c, R1–R8) | The bulk attributes name the recording **value** domain on `schedule(s)`, nonthrowing value-producing `then(schedule(s), f)`, and successful `continues_on(just(v), s)` with the verified scheduler. Each bulk tag uses its own handler when viable. On all three roots, removing only the plain handler changes the public plain `par` route from plain to chunked. The cases cover native direct calls and all four closure cv/ref pipe forms when the native policy is copyable. D-c needed no attribute repair. |
| D2-02 (R1–R12, D-d, D-e) | Missing or nonviable plain handlers fall back to D1b lowering. The value domain is reselected for the resulting chunked sender before the start pass. The tests distinguish handler entry from the terminal sender's own `connect` and pin an extra stopped channel in contextual signatures and delivery. An identity handler leaves the plain tag for start, whereas explicit delegation leaves the chunked tag. The `just(v)` roots in D-d and D-e have no tagless completion-domain answer today, so both route to the serial default. A scheduler domain with a viable start handler is ignored when the environment supplies only `get_start_scheduler`, but records a chunked start when supplied explicitly through `get_domain`. The factory/adaptor attribute work remains under the D3b pause. |
| D2-03 (S1–S4, S6, S8, C2/C3 and PG) | The signature and connected-child paths both see the forwarding query and hide the other query. A delayed completion reads the original datum through the retained view after `start` returns. Final tags connect a const-lvalue child without a copy when applicable. Plain bulk connects the copy from lvalue or const-rvalue lowering as an rvalue. PG's absence and noncopyable-policy rejection controls are unchanged. |

### E1 wording and query notes

- **TS-02 / TS-10, pending owner disposition.** The infallibility mandate in /2 tests `Sch` in the constructor argument's category with `env<>`, while /10 connects the result of `schedule(sched_)` on the stored lvalue. Ref-qualified overloads can agree on schedulability yet disagree on completions or connectability. E1 keeps both spellings and does not substitute the validated overload or add a second constructor mandate. Under /8, the wrapper may use `env<>` when the stored-lvalue sender cannot connect infallibly with an in-place stop token.
- **TS-01 / TS-13, scheduler-query parity.** The eraser and its schedule sender agree on the value scheduler and domain. Error is unavailable. With a stoppable environment the stopped domain is `indeterminate_domain<>`. The erased operation cannot identify a unique scheduler for stop.

- **Scheduler marker and unmarked attributes.** The public concept follows
  [exec.sched](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L1265-L1276)
  in order: marker existence and derivation, queryability, forwarded schedule
  returning a sender, [progress on the named lvalue](#scheduler-progress),
  equality comparison and copyability. Unmarked attributes of adaptors such as
  `starts_on` and `on` fail before equality lookup. The local marker checks in
  `task_scheduler` (`3d3f365d`) and `forge::any_scheduler` (`__scheduler_candidate`)
  remain as redundant guards.

- **TS-07, marked user wrappers (found in batch F).** The first equality
  check occurs inside the [progress CPO prerequisite](#scheduler-progress),
  after the scheduling expression and the member query have been checked.
  For a marked user wrapper, argument-dependent lookup can reach a candidate
  that requires the very scheduler constraint under evaluation.

  1. A mixed comparison takes a fixed left operand and a right operand
     constrained by `scheduler<S>`. GCC 16 diagnoses this cycle when the
     left operand's class is associated with the wrapper. For example,
     `W = wrap<task_scheduler>` with mutable scheduling reaches it for
     `W`, `W&` and `W&&`.
  2. An implicit erasing constructor requires `scheduler<S>`. Both GCC 16
     and Clang 19 can diagnose the cycle if the wrapper supports scheduling
     in the category deduced for `S`. For a const lvalue in an equality
     expression, a forwarding constructor deduces `const W&`. A by-value
     constructor deduces `W`, so even mutable-only scheduling can suffice.

  Default tasks can await ordinary senders because the nested scheduler type
  in `affine` keeps the starting scheduler out of the wrapper's associated
  classes. The exact wrapper check in `task_scheduler` remains a redundant
  guard. The value completion scheduler of the lowered `continues_on` remains
  comparable with the eraser in both orders.

- **TS-07, derived erasers.** The mixed comparison skips the scheduler check
  for `task_scheduler` itself and for a non-volatile, public, unambiguous
  derived eraser. User-defined conversions to `const task_scheduler&` are
  outside this guard. A non-volatile public derived eraser therefore uses
  eraser-to-eraser comparison (the retained deviation). A volatile-qualified derived scheduler remains a concrete operand
  and compares unequal, as in the draft.

  The erasing constructor, with or without an explicit allocator, remains
  viable for `derived_from<remove_cvref_t<Sch>, task_scheduler>` without
  evaluating `scheduler<Sch>` in its constraint. This breaks a GCC 16 cycle
  when checking copyability through the inherited template. The rule in
  `[over.match.funcs]` excludes the inherited constructor from copying the
  derived type itself. Construction from a valid derived scheduler erases the
  concrete type in both allocator forms, as in the draft. For a derived
  argument admitted by the guard that fails `scheduler<Sch>`, the selected
  constructor issues a hard `static_assert` on instantiation. The draft would
  remove it from overload resolution.

- **Const schedulers.** [N5014](https://github.com/cplusplus/draft/blob/n5014/source/exec.tex#L7005) and subsequent drafts declare a non-const `task_scheduler::schedule()`. No adopted paper demonstrates scheduling a const eraser. Forge follows this declaration. A const eraser fails `scheduler<const task_scheduler&>`, so neither hop factory accepts it directly. The reference snapshots stdexec `225947df` and Beman `92752700` allow scheduling a const eraser. They also expose a static `inline_scheduler::schedule`. Forge's current `inline_scheduler::schedule() const` accepts const calls beyond the declaration in [exec.inline.scheduler](https://eel.is/c++draft/exec.inline.scheduler).
- **Const hop connections (accepted beyond the draft).** A separate question arises when a mutable scheduler is stored in a sender and that sender is later connected as a const lvalue. [exec.starts.on/4](https://eel.is/c++draft/exec.starts.on#4) passes a const scheduler lvalue to the nested `continues_on` factory. [exec.continues.on/5–6](https://eel.is/c++draft/exec.continues.on#5) uses the bound scheduler in the connection's `noexcept` operand and checks the signatures of the qualified schedule result. The backport copies the scheduler and connects through the mutable copy without these const checks. Both const connections can therefore succeed with `task_scheduler` when the draft would reject them. A mutable lvalue composition such as `then(hop, f)` currently relies on a const child connection. Tightening the hops alone would reject that reusable composition. See [portable usage](../backports/execution.md).
- **Const outer sender, child category.** In N5054 [`continues_on`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L3697-L3737), the departure is checked as `child-type<Sndr>` and [connected with the outer category](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L2112-L2125). Forge checks the stored type and connects a copy as an rvalue. It can accept a copyable departure that cannot connect as a const lvalue.
- **Signature checks before copying.** [`stopped_as_optional`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L5093-L5132) selects the non-void value type from the qualified child in the forwarded environment. The actual child is a fresh rvalue. Its arguments determine whether the selected value can be constructed and whether construction can throw. An invalid conversion fails the constraints. A shared completion site must agree across viable categories. The existing delay of the creation check remains. [`stopped_as_error`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L5134-L5170) likewise constructs both operands from the outer category and connects the rvalue copy. Both adaptors keep the implicitly generated product copy operations. The selected operands must be copy-initializable. The mutable path alone does not require a const copy. See [migration examples](../backports/execution.md).
- **`let_*` predecessor.** Reading [`[exec.let]/9, /11–12`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L4225-L4352) on the original sender, the checks use its qualified child and `forward_like<Sndr>` preserves const. Forge checks the stored type and connects a copy as an rvalue. This can admit a predecessor lacking the const signatures or connection under that reading. The baseline transformation changes the sender's shape, so this conclusion depends on the interpretation [documented below](#查询与-domain-的-wd-措辞问题).
- **`starts_on` successor.** [The lowering](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L3627-L3644) copies the const child into a mutable capture and moves it out. The wider acceptance here concerns the scheduler described above. Separately, the two `on` forms lack a dedicated mutable lvalue path and can be stricter for schedulers requiring mutable access.

### F task frame and terminal notes

Batch F implements the frame-ownership and terminal-delivery core of `std::execution::task`. Row IDs are those of the pilot's task ledger.

**Standard design constraints.** These four follow from the draft's design ([P4007R3](https://wg21.link/P4007R3) §3). They are constraints of the standard task, and Forge records no deviation for them.

| Constraint | What a user sees |
| --- | --- |
| Frame-allocator timing (PR-13, PR-01, TM-07) | The coroutine call chooses the frame allocator before any receiver connects. A receiver's allocator cannot place the frame afterwards. |
| Propagation into a nested task (PR-S, PR-12, PR-13) | A receiver environment's allocator reaches a child's environment, but each nested coroutine call chooses its own frame allocator. |
| Typed errors use `co_yield` (PR-S, PR-04, PR-05, PR-10, PR-11) | `co_return` reports success and `co_yield with_error{e}` reports a typed error. Code after that yield does not run. |
| Symmetric transfer stops at the sender protocol (PR-06, PR-09) | `start` and the completion functions return `void`, so a general sender composition has no stack-depth bound. |

**Recorded Forge choices (W1).** `[task.promise]` /5 converts `std::move(err.error)` after the frame is destroyed, although the operand can live in that frame.

- **PR-05, extra move.** `yield_value` moves the payload from its by-value parameter into the awaiter in the frame, and `await_suspend` moves it once more to its own stack before the frame is destroyed. The draft has the first move only. Either staging move may throw while the frame is alive. The F-05 fixture yields a named `with_error` as an xvalue and counts from the parameter's initialization, which gives every compiler the same starting point. An earlier fixture that yielded a prvalue observed one more payload move on MSVC 19.5 than on GCC and Clang. That observation is not located: a same-type prvalue operand directly initializes the by-value parameter (`[expr.yield]`, `[dcl.init.general]`). The exception then propagates in the coroutine body like any other and, if uncaught, follows PR-07.
- **PR-05-IMMOVABLE.** A payload that is not move constructible is rejected, even when its rvalue converts to exactly one listed error type.
- **PR-04, reference error types.** A listed error type may be a reference, including a function reference. The converted value reaches the receiver as that reference with its referent unchanged.
- **PR-05-CONVERSION.** The terminal after staging is `noexcept`. If the conversion to the listed error type throws, the promise no longer exists. With an exact `set_error_t(exception_ptr)` in `error_types` the exception is captured in the handler and delivered with `set_error` after the handler is left. Without it, `terminate` is called.

**Result representation (W3).** The exposition's `optional<T> result` cannot hold every admitted `T`.

- **ST-S.** The result uses a private slot in the operation. It also holds `nullopt_t` and `in_place_t`, which `optional` excludes. Storing a result again, which a second `co_return` after a caught scope-exit exception does, follows `optional::emplace`: the old object is destroyed first, and the slot is empty if the new construction throws. A reference result stores the referent's address and is delivered as `T` after the frame is destroyed. The caller owns the referent's lifetime.
- **PR-11.** For `T = U&`, `return_value(V&&)` participates only if `is_constructible_v<U&, V>` and `!reference_constructs_from_temporary_v<U&, V>`, as `optional<U&>::emplace` requires. `co_return 42;` in a `task<const int&>` is ill-formed. The library trait (GCC 16 with libstdc++, MSVC 19.5) and the compiler builtin (Clang 19 and zig with libc++) are both exact, and every supported toolchain takes one of them. A configure probe reports the branch of each lane and fails the configuration on any toolchain that would take the third branch. That branch is a conservative approximation for an unsupported toolchain with neither facility. It accepts only a direct binding to an lvalue of a reference-related type and so rejects valid operands whose conversion function returns a reference. The owner accepted it as a recorded disposition for that case only (2026-11-27).
- **PR-11-RREF, wording inconsistency.** The draft admits `T = U&&` but has no `optional<U&&>::emplace` to constrain it. `return_value` requires `is_constructible_v<U&&, V>` alone.
- **PR-03.1.** The stored exception is moved to a local before `set_error` is called. The draft passes `std::move(st.error)`. The local keeps the argument valid if the receiver destroys the operation first.

**Frame allocation (G1, PR-13–19).** The promise declares the draft's four allocation functions.

- **PR-13.** `operator new(size)` is `operator new(size, allocator_arg, allocator_type())`.
- **PR-14, PR-15.** The allocator named at the call, after a leading `allocator_arg` or after the implicit object and `allocator_arg`, is rebound to a unit whose size and alignment are both `__STDCPP_DEFAULT_NEW_ALIGNMENT__`. Its type may differ from the task's `allocator_type`. A rebound allocator whose `pointer` is not a pointer type fails a `static_assert`. The allocator is taken by value as declared, and the rebound allocator is initialized once from that named parameter as a mutable lvalue (/16), before any request is refused. Nothing default-constructs it.
- **PR-16, PR-17.** One block holds the frame at its first byte, then a header with a release function pointer and the pointer the allocator returned, then the rebound allocator, each at an address aligned for it. A byte array spanning the block is created in the allocated storage first, and every position is computed from that array, so the arithmetic stays within one array object. The unit count is the least that holds those three. Every size step is checked, and a request that cannot be described throws `bad_array_new_length` before the allocator is asked. The unit count is also compared with `allocator_traits<PAlloc>::max_size` before it is converted to the allocator's `size_type`, which may be narrower than `size_t`, and a count beyond it throws `bad_array_new_length` too. An allocator aligned to `A` beyond the unit `U` cannot be placed by offset in a block that is only unit-aligned. It gets `A - U` bytes of slack behind the next unit boundary and is aligned at its absolute address. That is the least count that works for every block address. If storing the allocator throws after the block was acquired, the block is returned through the allocator that produced it.
- **PR-18, PR-19.** `operator delete(pointer, size)` finds the release function from the pointer and the size. That function moves the stored allocator out, destroys the stored copy, and deallocates the stored original pointer and the same unit count with it. A frame released because a parameter copy threw takes the same path.
- **Elision.** A compiler may elide a frame allocation, and a test cannot observe whether it did. The G1 coroutine cases accept zero or one allocation per frame in every build mode and require that whatever was allocated went to the expected identity and was released there. The allocation functions are also called directly for the layout, failure and limit checks.
- **Not in G1.** The promise's ordinary `get_allocator` answer and the scheduler allocator are G2. A frame allocation does not consult the receiver's environment.

**Environment, start scheduler and stop (G2).** Rows QA-01–03, TM-05, ST-01, ST-02, ST-04, ST-06, ST-07 and PR-12 with their subrows.

- **ST-01, ST-02.** `own-env-t` is `Environment::env_type<decltype(get_env(declval<Rcvr>()))>` when that names a type and `env<>` otherwise. `own-env` is built from `get_env(rcvr)`, else `own-env-t()`. `Environment` is built from `own-env`, else from `get_env(rcvr)`, else `Environment()`. Each ladder's last resort is tested as the expression `T()` and its absence is a `static_assert`. A prvalue receiver environment is never copied or moved.
- **ST-04.** `start` associates the operation, the receiver and SCHED, then resumes. SCHED is the first valid of five initializers, with `ev` the object `get_env(rcvr)`: `get_start_scheduler(ev)` when its type without cv and reference is `start_scheduler_type`, then `S(get_start_scheduler(ev), get_scheduler_allocator(ev))`, `S(get_start_scheduler(ev))`, `S(get_scheduler_allocator(ev))` and `S()`. Only the selected initializer's operands are evaluated. A selected construction that throws terminates inside the `noexcept` `start` and does not fall through. None valid is a `static_assert`.
- **ST-06.** The selected expression is evaluated exactly as the draft writes it, with `ev` naming the object `get_env(rcvr)`. A prvalue answer initializes the constructor's parameter directly, so there is no copy or move beyond the draft's and no difference between the expression tested for viability and the one evaluated. The operation keeps `ev` for the exact form and for `S(s, a)`, `S(s)` and `S(a)`: a prvalue environment is materialized once in the operation, without a copy or move, and a reference stays that reference. SCHED is initialized in place by the selected expression, in the connected operation and not in the coroutine frame, and the promise refers to it. It is destroyed with the operation, before `ev`, so it outlives the frame through the terminal's conversion of a yielded error and until the operation is destroyed. Owner decision (G2 round cap, 2026-11-28): prvalue answers are not kept. "Both answers remain valid for the async lifetime" holds for a borrowed answer because the environment it refers into is kept, and for a prvalue handle answer because the scheduler owns its copy of the handle. A scheduler that keeps a reference to a prvalue constructor argument is outside the contract, as for any C++ type. A referent outside the environment must outlive the operation, as the draft requires of the caller. **Deviation, stricter than the draft:** a reference `start_scheduler_type` is rejected with a `static_assert` when the task type is instantiated, although [task.class]/4 admits any type that models `scheduler`. Rationale (owner decision, G2a after the cap): read literally, SCHED would be a reference initialized from the selected expression, which dangles for a prvalue answer; an object held in its place would copy a live lvalue and can be ill-formed for a `volatile` one; and no general test decides when keeping a reference is safe, since `reference_constructs_from_temporary` does not see a conversion function that returns a reference into a temporary, nor a `volatile S&&` bound to a `const S` prvalue. SCHED is therefore always an object of `start_scheduler_type`, which must be an object type and may be cv-qualified. SCHED keeps that qualification, so the promise's query copies from it as a direct copy from an object of the alias type would, through a copy constructor from a volatile object where the alias is volatile. This is a possible wording issue. MSVC limitation, as observed with MSVC 19.52 on the test control `G204_VolatilePrvalueOperandIsPassedDirectly`: for a query that answers with a `volatile` prvalue of a class that has no copy constructor from a volatile object, MSVC does not elide the prvalue returned through the `get_start_scheduler` CPO and reports the missing constructor (C2440). That control is compiled on every compiler except MSVC. A class that supplies such a constructor is not affected. The backport's return path is the draft's expression and is unchanged.
- **TM-05, PR-12.2.** `connect` mandates that `allocator_type(get_allocator(get_env(rcvr)))` or `allocator_type()` is well-formed. The promise's `get_allocator` evaluates the first form at each query when it is valid and the second otherwise.
- **PR-12.1, PR-12.4.** `get_start_scheduler` returns `start_scheduler_type(SCHED)`. The three reserved queries are answered only for exactly their tag types, after removing cv and reference. A type that converts to one of them is not that query. Any other query is answered by `environment.query(q, a...)` when that is well-formed and `forwarding_query(q)` is `true`. The query keeps the type and value category it was supplied with, in the classification, in the viability check, in the exception specification and in the call, and the `Environment` is the operation's non-const object. The viability of the call is checked first and the classification last, and only for a complete query type, so a query the `Environment` does not answer and a query of incomplete type are rejected without any class trait being asked about them. Classification uses the qualified helper of the forwarding views ([exec.fwd.env]): a query type derived from `forwarding_query_t` without a classifier member needs no object, and a classifier member is evaluated in a constant expression on a stand-in with the supplied qualification. The remaining limit is the one recorded for the forwarding views: a classifier whose answer depends on the object's state, or that is not usable in a constant expression, is decided from the stand-in or filtered out.
- **QA-01–03.** `get_scheduler_allocator` was implemented with D3a and is unchanged: the const scheduler-specific member, then the const ordinary member, a simple-allocator result, a nonthrowing selected member and a constant-true forwarding query. A potentially throwing selected member is an error and does not select the fallback.
- **ST-07, PR-12.3, exact tokens.** The comparison is the draft's: `stop_token_type` against the type of the expression `get_stop_token(get_env(rcvr))`, references included (owner decision, G2 round 2). An exact match returns the receiver's token at each query and creates nothing, so a source type that cannot be constructed is still usable, and a receiver without a stop-token query is an exact match for a source whose token type is `never_stop_token`. An environment whose stop-token query returns a reference, as `prop` does, is a mismatch even for the same token type. Possible wording issue: #9416 removed cv and reference from the corresponding start-scheduler comparison only. Follow an adopted resolution if one covers the stop token.
- **ST-07, token type (deviation, stricter than the draft).** `stop_token_type`, which the draft takes from `declval<stop_source_type>().get_token()`, must be an object type (`is_object_v`). A source whose rvalue `get_token()` returns a reference, or `void`, is rejected with a `static_assert` when the task type is instantiated (owner decision, G2b round cap): the promise's query returns its answer by value on every path of a mismatch, and a reference result would need a live referent on each of them, the in-place value and the cached answer included. This matches the rejection of a reference `start_scheduler_type` at ST-06. A reference-valued *upstream* answer, as from `prop`, is unaffected and works with an ordinary by-value task token.
- **ST-07, the rule for a mismatch.** Specified by the W2 decision table accepted for batch G2b. The upstream is classified statically as never stopping when its type models `unstoppable_token`, which is what a receiver without a stop-token query has; otherwise the receiver's token is read once at the first query and `stop_possible()` is called on it once. `stop_requested()` is never called on it. A `true` sample enters the live-source protocol of the next entry. Otherwise the answer is, in this order: the receiver's own token when its type is the task's token type; `inplace_stop_token()` when that is the task's token type; the first candidate of the search below whose token reports neither possible nor requested. One answer is committed, cached and copied by every query.
- **ST-07, ST-07.1, mismatched tokens that can stop.** The first query observes `stop_possible()` once on the receiver's token. If it is `true`, one operation-owned source is default constructed, its token is issued once from the stored source as a non-const lvalue, and one upstream callback is registered that forwards `request_stop`. Every query returns a copy of that one token, made from a const object, so a user-defined `get_token` is never called twice or concurrently. Copies of a user-defined token out of this cache are made one reader at a time under an L0 mutex, because the stoppable-token requirements give no guarantee for two concurrent copies of one object. `inplace_stop_token`, `never_stop_token` and `std::stop_token` are copied without the lock, and an exact token does not pass through the cache at all. No callback, forward or completion runs under the lock. Concurrent first queries are race-free: one caller initializes and publishes, the other waits for the publication. A request made before or during the registration is delivered by the registration. A later request is delivered once if the upstream source selects the forwarding callback before the terminal removes it. The upstream runs its callbacks one at a time, so the task may complete while another callback of the same upstream is running and the forwarder is still pending: the terminal then removes it and it is never invoked, which is ordinary removal of a pending callback. Every terminal, on the value, exception, typed error and stopped paths, removes the registration before the receiver is entered, waiting for a forward that is already running on another thread, and the source outlives a forward that the receiver's destruction of the operation interrupts. The protocol is the one modeled in [`formal/proxy_stop_adapter`](../../formal/proxy_stop_adapter/README.md), which the task shares with the parallel scheduler proxy. The adapter takes the static classification of the upstream token from its caller: the task passes the public `unstoppable_token` concept, and the proxy keeps its own static-only classifier and its behavior.
- **ST-07, requirements on the source.** Translating a token that can stop needs `stop_source_type()`, and that construction must give a fresh state of its own. The draft does not say how the source is initialized. A source type without a default constructor is rejected at compile time for such a token (`static_assert`), and so is a receiver token whose `callback_type` does not accept the forwarder. The query checks the two observers of the new source and calls `terminate` unless it reports `stop_possible()` and not `stop_requested()`, because a source without a stop state would lose every request and one that is already requested would fabricate one. Owner disposition (G2 round 3): these terminations stand and the pairings are unqualified. The check covers the observations only. That the state is independent of every other source is a semantic precondition on a supported custom source that the two observers cannot establish: two sources that share one unrequested state both pass, and stopping one task would then stop the other.
- **ST-07, allocation and failure.** The source cell is shared with the forwarding callback, so that a forward outlives an operation destroyed under it. It is allocated with `std::allocator` when the operation is constructed, for every mismatched token that can stop, whether or not the token is ever queried, and `connect` can throw `bad_alloc` there. A token type that can never stop keeps the cell in the operation and allocates nothing. The source itself is constructed lazily inside the `noexcept` query: a custom source constructor, or a custom callback constructor, that throws there terminates.
- **ST-07, upstream that cannot stop: the candidates.** Examined in order, each observed through its own token: the token type's default value, if its default constructor is `noexcept`; a source constructed from `nostopstate` and its token; a default constructed source and its token. The first that reports neither possible nor requested is the answer, and nothing after it is constructed. A `nostopstate` source that is engaged and unrequested is held in the operation while a default constructed source is examined in a second slot, which exists only for a source type that has both constructors. Whatever is not chosen is released inside the query, its token before its source. Where a candidate's result is known without observing it, nothing after it is instantiated: any candidate when the token type can never stop, and `std::stop_token()`. For the default in-place pair with a statically unstoppable upstream, which is the tokenless `sync_wait` case, the operation holds no stop state at all and constructs `inplace_stop_token()` at each query. Each examined candidate whose result is not known statically has both of its observers called once, also a token default or a default constructed source that turns out to be engaged. A statically unstoppable upstream never instantiates a live source or the forwarder's callback type. When its token is of the task's token type the operation stores only the answer: there is no storage for a source, the source's constructors are not asked about and its destructor is not needed. When its token is of another type the receiver's query is not evaluated and no copy of its result is formed, so an answer given as a `volatile` lvalue is accepted. The availability of a later candidate is asked only where the earlier ones do not settle the answer. If the search has no candidate at all the program is ill-formed (`static_assert`).
- **ST-07.2, bounded deviation (owner-approved, W2).** Only where no candidate above reports neither possible nor requested: the first source the operation constructed whose token is possible and not requested is the answer for an upstream that cannot stop, the `nostopstate` one before the default constructed one. A candidate whose token reports a request is never used. If no candidate is left the query calls `terminate`, and that pairing is unqualified. An issued translated token also stays possible after the upstream loses its last source without a request, for as long as the translated source lives, because a stop callback cannot report that transition. The observation point is the initializer's one `stop_possible()` call: a loss before it gives the impossible answer and a loss after it gives this deviation, whether or not the callback was linked by then. An upstream that was requested and then lost its last source still reports requested and is translated: the registration forwards at once. Neither case fabricates a request or changes the token's identity.
- **ST-07.3, source factories (owner-approved narrowing Q1).** On every mismatch the stored source as an lvalue must give the task's token type, `remove_cvref_t<stop_token_type>`, which the draft takes from an rvalue source. A source whose two `get_token` overloads give different types is rejected by a `static_assert`, also for a tokenless receiver. An exact match is unaffected. Both standard sources have one token type.
- **ST-07.4, reachable representations (Q2, Q3).** "Can only produce an engaged token" in ST-07.2 means that none of the representations the translation can reach is impossible: the receiver's own token of exactly the task's token type, `inplace_stop_token()`, the token default, `Src(nostopstate)` and `Src()`. A disengaged representation that needs application arguments is not reachable. An impossible upstream token of a type derived from or convertible to the task's token type is not converted, because a conversion is not known to preserve the observers or the identity.
- **ST-07.5, independence of a fallback source (Q4).** The independence precondition of the previous entry applies to the engaged source of ST-07.2 for its whole observable lifetime. A source whose constructor attaches it to a state that another owner can request is unqualified as that answer. No observation can establish this.
- **ST-07.6, token default (Q5).** The token type's default value is a candidate only if its default constructor is `noexcept`. A potentially throwing one is never called, so it cannot end a query that another candidate answers. Both standard token types have a `noexcept` default, and `std::stop_token()` equals the token of `stop_source(nostopstate)`.
- **ST-07, exceptions.** An exception from a source constructor, from `get_token()` of a source or from a callback constructor inside the `noexcept` query terminates, also when it comes from the second source candidate while an eligible first one is held. Copying the committed answer out to a reader does not throw for a conforming token.
- **ST-07, lanes.** libstdc++ 16 and libc++ 19 give `std::stop_token` no `callback_type`, so `std::stop_source` cannot be a task's stop source there. The direct `std::stop_source` test is a GoogleTest skip on GCC 16 and is not compiled on libc++ 19, and where it does not run it is no execution evidence for that pair. The `nostopstate` candidate is exercised with custom sources where `__cpp_lib_jthread` is defined.

**Class surface and awaits (H1).** Rows SYN-TS, SYN-T, OV-01, TC-S, TC-01–04, TM-03, TM-04 and PR-06 with their subrows.

- **TC-01, TC-03.** `T` is `void`, a reference or a cv-unqualified non-array object type, the Environment is a class type, which includes a union, and `error_types` is a `completion_signatures` specialization of unary `set_error_t` signatures. Each is a `static_assert` in the class.
- **TC-02.** Each of `allocator_type`, `start_scheduler_type`, `stop_source_type` and `error_types` is the Environment's alias when that names a type, and otherwise `allocator<byte>`, `task_scheduler`, `inplace_stop_source` and `completion_signatures<set_error_t(exception_ptr)>`. `stop_token_type` comes from the source.
- **TC-04.** The requirements on the three configured types are checked by the member `connect`, with a `static_assert` each: `start_scheduler_type` models `scheduler`; `stop_source_type` models the stoppable-source requirements of [stoptoken.concepts], tested on a const lvalue for the token and the two observers and on a non-const lvalue for `request_stop`; `allocator_type` satisfies the simple-allocator check that the allocator queries use, which is what a concept can test of the Allocator requirements. They are not checked when the task type is instantiated, because a configured type may be defined in terms of that task (a scheduler whose schedule sender owns a task that names the scheduler as its start scheduler), and its requirement can then be decided only once the task is complete. The class itself checks only what needs no complete type: `start_scheduler_type` and `allocator_type` are class types, and `stop_source_type` has the `get_token()` that `stop_token_type` is declared with. A task type that is never connected is therefore diagnosed for a non-class scheduler or allocator and for a source without a token, and not for the rest. The draft states these as semantic requirements without a mandated diagnostic. The object-type restrictions of ST-06 and ST-07 are checked in the class as before.
- **TM-03, TM-04.** The completion signatures are the value signature, each configured error signature and `set_stopped_t()`, as a set: tests look for membership and count, not order. `get_completion_signatures` returns an object of that `completion_signatures` type in a constant expression.
- **PR-06.** `await_transform(sndr)` is `as_awaitable(sndr, *this)` when `start_scheduler_type` is exactly `inline_scheduler`, and `as_awaitable(affine(sndr), *this)` otherwise. An operand that is neither a sender nor an awaitable is rejected.
- **Qualified await operands.** Stage 1 covered ten one-level operands, with an inline start scheduler (I) and with a different, infallible queued start scheduler (Q): `just()`, `just(v)`, `then(just(v), f)`, `just_error(ep)`, `just_stopped()`, `read_env(get_start_scheduler)`, a child task and a sender with a member `affine()` under both; `continues_on(just(v), w)` for a second scheduler under Q; and a named, copyable lvalue sender with category-dependent `connect` under I (LWG 4547). Under Q the task continues on Q after the awaited sender completes, also when that sender completed on another resource. The additional composition checks below use these same public interfaces.
- **Composed awaits (P).** In `test_execution_task_integration`, the inline case resumes on the agent delivering `then(schedule(worker), f)`. The queued case completes two children in reverse order, checks the result order of `when_all`, and follows a nested task through a second await using `starts_on`. It checks value, error, stopped, the number of terminal calls and destruction of the frames. A separate `sync_wait` case uses a real worker thread and a `run_loop` to verify that the default task resumes on the waiting thread. These traces do not establish a bound on stack depth or cover arbitrary sender combinations.
- **Native handoff (P).** [The task probes](../native-handoff.md) cover operation construction and starting on an erased scheduler and distinguish the signatures with and without an interruptible stop token. Runtime consumers exercise both task value and error completion. A synthetic native header tests the selection logic. It cannot certify a vendor's implementation.
- **Cv-qualified `start_scheduler_type` on the await path.** A const or volatile object alias is accepted. Senders with ordinary value results are awaited as under any other scheduler. Awaiting `read_env(get_start_scheduler)` under a `volatile` alias is not supported: its value result has the volatile type, which `continues_on` cannot store.
- **Resumption depth.** Observational, not a guarantee. With an inline start scheduler, 64 successive awaits of `just()` in one task give one finite trace on every build. Whether each resumption runs deeper on the machine stack than the one before depends on the compiler and its optimization level: Clang 19 measured a nesting of one at `-O0`, at `-O2` and under TSan; GCC 16 measured one at `-O2` and 64, one level for each await, at `-O0` and at `-O1` under TSan. Under ASan the measure is not usable on either compiler. A long run of awaits that complete synchronously can therefore use stack in proportion to its length in an unoptimized GCC build. The test publishes a number only when its measure tells eight nested calls from eight successive ones in that build, and otherwise reports the measurement as unavailable.

### 分阶段实现和单独跟踪的接口

| Surface | 处置 | 原因 / 后续条件 |
| --- | --- | --- |
| `task`, `with_error` | Stage 1: frame core (F), frame allocation (G1), environment (G2) and public integration (H1) | [`[exec.task]`](https://eel.is/c++draft/exec.task) TM-01, TM-02, TM-06, TM-07, ST-S, ST-03, ST-05, PR-S, PR-01–05, PR-07–11 and subrows. A coroutine call returns the single owner of an initially suspended frame. Move exchanges the handle, and connecting an rvalue moves it into an immovable operation whose base adopts it before the receiver or either environment is constructed, so a throwing connect releases the frame once. `start` associates the operation, the receiver and the start scheduler, then resumes directly. Every terminal exchanges the handle out, destroys the frame and only then enters the receiver, which may destroy the operation inside the call. Results, the stored exception and reference referents live outside the frame. Frames are allocated as `[task.promise]` /13–19 specify (PR-13–19). See [F notes](#f-task-frame-and-terminal-notes) for the recorded Forge choices, frame allocation, the environment, the class surface and the qualified await operands. The [frame model](../../formal/task_frame/README.md) locks the terminal header. No `__cpp_lib_task` macro is published. `forge::task` and `forge::io::io_task` remain separate extensions. |
| `task_scheduler` bulk customization | E2.1 backend slots, E2.2 public routing | TS-09 uses a just-like sender with empty value completion inline and forwards the wrapped scheduler's contextual value-scheduler query. That resolved scheduler determines the domain when available. An explicit value domain on a scheduler that only schedules as an lvalue and has no contextual scheduler answer stays a private request-routing fallback. TS-11/12 dispatch both SPI slots through public `bulk` with native `par`, including at zero count. The wrapped domain can intercept plain `bulk` or its default lowering, with no eraser re-entry for the distinct wrapped domain. Without native policies the slots run serially without consulting the wrapped bulk customization. Both modes require on-resource entry (T3 Q1); direct off-resource entry runs on the caller, with no hop. The wrapped receiver exposes only an in-place stop token. An incompatible wrapped error is ill-formed. An aligned span that fits the connected operation alone needs no allocation. Otherwise the operation and spill owner use the retained allocator. The operation and any spill are released before terminal entry. Formation failures deliver the original exception through the bulk error channel (T6 J-T6-5); ordinary `schedule` is unchanged. E2.1-01–03 cover direct SPI. E2.2-01–03 cover the public route described below. E1-06 still checks the ordered result when the wrapped scheduler uses the serial default. |
| `parallel_scheduler`, `get_parallel_scheduler`, `parallel_scheduler_replacement::query_parallel_scheduler_backend` | Program-supplied or optional source provider | One ordinary provider definition in the final image. Equality compares stored backend pointers, not shared ownership. Progress is `parallel`. Ordinary schedule advertises exactly W4's three channels. Bulk delegates to the contextual value scheduler's backend. [Source provider](#optional-parallel-provider) available separately. No standard scheduler feature macro. |
| `dependent_sender_error`, `dependent_sender` | Compiler-dependent subset | 已提供异常类型和概念。缺少常量求值异常能力时的分类边界见 [CC.1](#cc1-residuals)。 |
| `indeterminate_domain` | Implemented | 提供候选 transform 返回类型 Mandate、默认 transform、按首次出现顺序去重的 common_type 合并；交换 operands 保持候选集合与 transform 行为，不保证精确类型对称。COMMON-DOMAIN 仅在 common type 的完整默认构造表达式有效时选中该类型。 |
| `inlinable_receiver` | Implemented concept | 检查 receiver 与 noexcept make_receiver_for，允许 incomplete ChildOp；不改变 operation-state 存储。 |
| `sender_adaptor_closure` | Implemented | 按 [`[execution.syn]`](https://eel.is/c++draft/execution.syn) / [`[exec.adapt.obj]`](https://eel.is/c++draft/exec.adapt.obj) 暴露 class-type 约束的公开 CRTP base，允许 incomplete `D`。Pipe 识别要求公开且无歧义的自身 specialization、无其他 specialization base，并排除 sender；所有库内 closures 通过同一机制参与。支持用户 closure 与库 closure 双向组合、按原 cv/ref 类别初始化保存对象，以及四种非 volatile 调用类别的 perfect forwarding、条件 `noexcept` 和 `constexpr`；编译探测覆盖错误 / 多重 / 不可访问派生、非 sender 左操作数与 move-only capture。 |

### E2.2 task-domain bulk route

| E2.2 row | Public task-domain behavior | Evidence |
| --- | --- | --- |
| TS-14 | The synopsis's tagged `transform_sender(set_value, bulk-sndr, env)` takes precedence over the detail declaration's omitted tag. Its exception specification follows decay construction from the original category. | E2.2-01, direct lvalue and rvalue calls with a throwing copy and nonthrowing move. |
| TS-14.1 | **D-TS14 (signed R-TS14, E2.2b).** The literal `sender_in<BulkSndr, Env>` is self-referential because the public signature query transforms the product first. In its place, the transform requires a genuine final bulk product satisfying `sender`, a queryable deduced environment, decay construction from the original category, and R4. The serial bulk signature alias checks the category-correct child in `FWD-ENV-T(Env)` and J3 invocation for every value signature (two indices for chunked, one for unchunked). It does not query or connect the outer product, name a domain, or wrap the deduced environment. An independent domain still controls public dispatch. Valid raw signatures with a signatureless replacement admit the direct task call, and invalid raw signatures with a usable replacement reject it, reversing the literal direct answers (rows 7–8). stdexec's transform checks only the tag and `sender`, and the resulting sender queries the child in the unforwarded environment without checking the callable. In row 12, Forge declines the direct task transform and the product has no public signatures or connection because the child needs a non-forwarding query, which stdexec can use to obtain the child's signatures. In row 17, R4 can make a guarded overload lose to a fallback returning `just()`, so public `sender_in` can be true where stdexec's is false. In row 18, a child sending a move-only `M&` can pass R4 with work accepting `M&`, but the selected task sender has no signatures or connection because it cannot decay-copy the datum. Termination is guaranteed only for well-founded child queries, including finite bulk nesting, not arbitrary child customizations that re-enter the same specialization. Keeping `volatile` on the environment referent in the task path is unchanged. The shared signature query preserves the environment type and checks that the transform can bind it (A5b). | E2.2-01, signed rows 1–19 for both final tags, including independent replacements, concrete environments with and without conversion, the exact `snapshot_env` public call, guarded and generic fallbacks, child category and every-value checks. The cv-sensitive forwarding query through public connect/start remains covered. |
| TS-14.2 | Decay-constructs the product from its original expression category. A noncopyable lvalue is rejected; the same rvalue participates. | E2.2-01, paired copy/move probes, and E2.2-03, copy and child-connect failures escape without a terminal. |
| TS-14.3 | Handles the final `bulk_chunked` and `bulk_unchunked` products. Direct plain `bulk` is rejected; D1 lowering reaches the chunked tag through the public route. Hand-built lookalike bulk products are not qualified. | E2.2-01 wrong-tag pair and E2.2-02 policy/shape matrix. |
| TS-15 | Resolves the child's contextual value-completion scheduler with `FWD-ENV(env)`. Only an exact decayed `task_scheduler` selects a backend, even if the child has no value signature. Otherwise the sentinel has `sender_tag` but no signatures or connection. The child sees only forwarding queries from the stored receiver environment, including when that environment was returned as a prvalue or is a volatile referent. Child error and stopped bypass all preparation and keep their channels and payload categories. | E2.2-01 scheduler sentinel pairs, E2.2-02 two distinguishable erasers and delayed datums, E2.2-03 child terminal controls. |
| TS-15.1 | Chunked uses the chunked virtual. Parallel policies pass normalized count and call the callable with named `size_t` endpoint lvalues. Non-parallel policies pass one backend item and test and invoke the exact call with the literal `int` zero and the stored `Shape` lvalue. Forge normalizes a negative shape to zero, so an empty one-item chunk is still invoked (`[exec.bulk]/9`'s nonempty interval wording may need revision). Lowered plain `bulk` still invokes the user's callable with prvalue `Shape` indices and never invokes it for an empty range. | E2.2-02 policy/shape matrix at the execute boundary and `short`/null pointer overload control, and E2.2-03 interval failures. |
| TS-15.2 | Unchunked uses the unchunked virtual. Parallel policies pass normalized count and invoke the callable with a named `size_t` lvalue. Non-parallel policies pass one item and use the literal `Shape` lvalue loop index, with no calls for an empty shape. The literal index forms can reject a prvalue-only callable admitted by the serial path (J-T5-5, possible wording issue). | E2.2-01 paired literal-index probe, E2.2-02 overload observations for narrow and `size_t` shapes, E2.2-03 range and loop failures. |

- **TS-15 datum and terminal qualification (T6).** The frontend checks a wide parallel shape before capture, otherwise submits even at count zero or with a pre-requested token. It checks each decayed datum for completeness before testing construction. After successful capture, value datums, including a leading `allocator_arg_t`, are owned once in inline operation storage, used as lvalues by the callable, and passed as rvalues on success. Equal decayed value signatures merge. A value-capable child adds both `exception_ptr` and stopped in either token environment. This is wider than stdexec, which inherits stopped and prechecks stop before submission. A child with no value signatures needs no bulk proxy or added completions when it has a matching scheduler. The first callable exception wins over backend success or stopped (stdexec instead forwards stopped), but the backend's own error wins over either. After child success, errors carry the original `exception_ptr` as an rvalue, including unlisted exceptions (J-T6-7, possible wording issue with `[exec.bulk]/9`). Terminal entry can destroy the operation after consuming its arguments.

### I2a parallel frontend with a supplied backend

| Acceptance | Implementation and evidence |
| --- | --- |
| I2a-01, [exec.par.scheduler] synopsis, /1–4, /8 and getter, [exec.parschedrepl.general] /1, [exec.parschedrepl.query] /1–3 | The ordinary query declaration is in `std::execution::parallel_scheduler_replacement` alongside the Batch C SPI types, as in the pinned draft. The getter invokes the program definition once and terminates on a null pointer. Two caller translation units use one initialization-safe provider, including before main. Distinct aliased pointers sharing an owner compare unequal. The injected native-handoff fixture compiles a caller of the public getter, links it with the program's definition, and checks that omitting that definition fails to link with the query named in the diagnostic. |
| I2a-02, W4 PS-05, PS-05.1–.3, PS-07, PS-07.1–.2, PB-02, PB-02.1.1–.3, PB-02.2, [exec.par.scheduler] /6 | C's receiver/stop proxy and writable span deliver value, `exception_ptr` error and stopped in both stoppable and unstoppable environments. The parked aliased-owner fixture releases external copies and checks all three channels and callback-side destruction. The task erasure mandate rejects this scheduler, paired with an infallible inline scheduler. |
| I2a-03, K-PS, PS-1v–6, T4 C/U/B and T5 P | Both `set_value_t`-tagged transforms are static and unconditionally `noexcept`, with sender-for and queryable participation and no `sender_in` requirement. Work requires decomposable bulk parts and matching value scheduler in the forwarded environment. A missing or wrong value scheduler yields the sentinel only for a value-capable child, including when a foreign answer is borrowed as `const volatile Other&`. A terminal-only child keeps its original signatures and payload categories without instantiating stop translation. Plain `bulk` lowers through the default domain. Native policies are tested directly and, where the policy is copyable, through pipes. Products of all three public bulk CPOs and their copies are qualified. Decomposition of hand-built tagged lookalikes is review-only and out of scope for I2a, as in K-TS7. |
| I2a-04, T5 P and T6 D/G/F/X | Reuses E2 datum storage, literal SPI index forms and split terminal precedence, with C's stop adapter and span. Queued SPI replay is independent of native policy availability. The shared translated-stop cell uses the default allocator at connect. A child value is normalized/range-checked before capture and submitted even if the receiver's token is already requested. The backend joins its work before terminal entry, where the receiver can destroy the operation. |

- **PS-01, scheduler-query parity (Round 2 owner disposition).** The replacement SPI
  guarantees backend-agent affinity only for success. The scheduler and its schedule
  sender's attributes agree on the value scheduler and domain. Both make the error and
  stopped completion-scheduler and completion-domain queries unavailable, including
  with `env<>{}`, as required for parity by [exec.sched]/6. For the scheduler itself,
  the parallel frontend suppresses the generic contextual CPO fallbacks, which would
  otherwise describe the value backend for these two channels. W4 still advertises all
  three completions, and the shared query rules are unchanged.

**Signed I2a choices and wording issues.** Parallel policies submit the normalized shape,
including zero, after a range check. Other policies submit one item (PS-7 is review-only).
A one-item chunked callable receives literal `0` and the stored `Shape` lvalue, normalized
to zero for a negative shape. The empty call is intentional (T4 J-T4-1–2); lowered
`bulk` makes no user index calls there. The literal named indices can differ from
the serial callable forms (T5 J-T5-5). The frontend owns decay-constructed datums
instead of borrowing child identities (J-T6-3), and advertises those decayed results
plus `exception_ptr` and stopped for value-capable children (J-T6-2). A callable exception
wins over backend success or stopped, but the backend's own error wins over both
(J-T6-4). Unlisted payloads keep their original exception (J-T6-7); the wording
in [exec.bulk]/9 is narrower. Formation/capture and range failures have distinct
phases. The existing D2 transform pipeline and native-policy gates are unchanged.

### Default backend restart

The first I1a implementation was deferred on 2026-12-08 and archived.
I1a′ subsequently stopped at G1 for a separate decision. The approved
continuation qualified the private pool and bulk backend through I1b.
G2 selected source delivery for the optional provider. The integrated candidate
`2c0b75eb` passed the [platform checks](../testing.md#并行调度后端验收)
and independent qualification on 2026-12-14. The scheduling
protocol and the program-supplied interface remain independent of packaging.

### Optional parallel provider

For [exec.parschedrepl.general]/1 and [exec.parschedrepl.query]/1–3, a program
chooses the [default query](../../src/std/parallel_scheduler/default_query.cpp)
or its own definition in each final image. The default forwards the private
factory result. Forge uses one ordinary strong definition. Combining it with
a program definition can produce a duplicate or silently leave a replacement
archive unused. This limitation differs from [dcl.fct.def.replace]/1.
[Selection and supported placements](../backports/execution.md#选择并行调度后端)
describe the source distribution, build flags and lifetime assumptions.
The [public consumer](../../test/execution/parallel_scheduler_smoke/main.cpp)
checks scheduling through both choices and both policy bulk routes when available.
The [link fixtures](../../test/execution/parallel_scheduler_link/run.cmake)
exercise multiple translation units and the installed source.
Native ownership stays with the vendor on any cohort marker.
The Forge frontend signal and the optional target property describe different
capabilities. Neither asserts that a program actually linked a definition.

### I1a default-pool core

I1a introduced start, the FIFO queue and the ordinary backend operation.
At that boundary only a private test provider used the core. Bulk join,
the production class and factory, and the public default provider were deferred.

- **Exit-time synchronization (T9-41).** The pool never destroys its
  identity, core or slot block, and registers no destructor or exit hook.
  Its detached workers may still wait or re-enter a mutex or condition
  variable after static destruction and registered handlers finish. A
  publisher may still owe its notify. [basic.start.term]/7 supplies no
  happens-before edge for those actions. The pool relies on the platform
  runtime keeping its never-destroyed synchronization objects usable until
  the process terminates. The application still has to order its own
  operation and receiver accesses before static destruction and handlers
  finish. In the synchronized fixture the terminal's completion signal is
  its last application access, and the live handler acquires it before
  returning. That orders no later pool work. A clean exit or sanitizer run
  is an observation, not proof of the missing edge. A program that needs the
  ISO-only guarantee supplies a replacement backend. After J, reconsider
  an idle path using native wait primitives outside the C++ standard library
  or a different exit design (T9-43). Neither is part of v1.
- **Ordered reuse of thread identities (T8-38/43/55).** The relaxed atomic
  owner mark detects an attempt's same-thread re-entry without thread-local
  bootstrap storage. ISO C++ allows a terminated thread's identity to be
  reused but does not order that reuse. The runtime must order completion
  of the old thread before every operation of the new thread with its ID.
  Supported runtime designs use synchronized recycling (glibc and Apple
  libpthread thread-control-block caches, or the Windows kernel thread
  table). Without the ordering a foreign caller could read a stale mark
  and be misclassified as the re-entrant owner.
- **Thread progress (I1a-03, T10-65).** A successfully launched worker
  eventually enters, a runnable participant is eventually scheduled, and
  an eligible mutex acquirer is admitted once contention ends. Finite
  submissions, including nested ones, finite foreign calls, and the absence
  of a circular wait are required. There is no starvation guarantee under
  unbounded arrivals. A user callback must not wait on queued work while
  occupying all workers, or wait inside start for a thread that may submit.
  The two-worker check holds two ordinary operations on separate workers
  and releases them from outside in both orders. A separate check drains
  finite work with one or two workers. These are observations on each
  toolchain/OS, not an inference from timeout or the two-worker sizing floor.

| Toolchain / OS | I1a-03 progress qualification |
|---|---|
| GCC 15.2 and libstdc++ / Linux | Both release orders and finite drain exercised on the local plain and TSan builds. |
| GCC 16/libstdc++, Clang/libc++ and zig / Linux | Exercise the corresponding container lanes, including the ungated TSan schedules on the designated TSan lane. Record each observed result before acceptance. |
| MSVC and MSVC STL / Windows | Exercise the Windows matrix, including Debug. No result inferred from Linux. |
| AppleClang and libc++ / macOS | Exercise the macOS lane. No result inferred from Linux. |

A platform without the required progress evidence is not qualified. The
[test instructions](../testing.md#i1a-default-pool-core) list the runner
commands and the [model](../../formal/parallel_backend/README.md) states the
boundary of the source lock.

### I1b bulk join candidate

The [pool implementation](../../src/std/parallel_scheduler/default_pool.cpp)
adds both bulk virtuals and a private factory for the three-operation
backend. I1b tested the I2a interface with a program-defined query before connecting the public default.

- **Publication (T10-02–11).** With `W` workers and positive count `n`, the
  chunk length `c` is `max(1, (n / W) / 4)` for chunked work and one for
  unchunked work. The pool links `min(W, ceil(n / c))` records in one
  FIFO batch under the queue mutex with one credit per record. It wakes
  all waiters after unlocking. The header and record array share the
  adjusted scratch span or one aligned allocation. If startup, sizing or
  allocation fails, the submitting thread reports the original exception
  before publication, even with stop pending.
- **Stop and coverage (T10-15–28).** Zero work uses one record, one poll
  and no item calls. Otherwise workers poll before each claim. Successful
  claims partition a prefix into nonempty intervals. Cancellation can
  stop only unclaimed work. Once the final claim succeeds, the backend
  delivers value even if a later poll sees stop.
- **Retirement (T10-29–35).** Each activation finishes its polls and
  item calls before releasing its credit with an acquire-release decrement.
  Only the worker that observes the old count of one destroys the block,
  releases any spill and enters the terminal. The receiver can destroy the
  operation there. The I2a rules for translated stop and callable exceptions
  determine the downstream channel. The I1a progress and exit-time
  assumptions still apply.

The [I1b tests](../testing.md#i1b-bulk-join-candidate) distinguish backend
and downstream channels and check the T10-07 byte layout separately from
the model.
The two-record case requires a new check of every earlier FORM decision
under S8, including a direct observation of non-final retirement for F5.

### Búzios 决议与批次 D3a

- 批次 D6：[P4354R0](https://wg21.link/P4354R0)（Búzios LWG Motion 6）只纳入 C++29 working draft，
  没有指定为 C++26 的缺陷报告。按负责人 2026-11-26 的版本方针（以 C++26 为基线，已采纳的
  LWG 决议作为缺陷报告跟进，C++29 论文仅在被指定为缺陷报告时纳入）不吸收该论文。Forge 的
  `let_*` 已使用自有 operation：拥有 receiver、急切连接前驱、前驱与后继共享存储，与该论文的
  实现技巧相符；sender 的公开分解、tag 与 `noexcept` 措辞保持 C++26 基线。
- 2026-11-21 Búzios LWG Motion 1 将 [P4453R1](https://wg21.link/P4453R1)
  同时纳入 C++26 re-DIS 与 C++29 working draft。D3a 按
  [编辑 PR #9416](https://github.com/cplusplus/draft/pull/9416) 实现 `std::get_scheduler_allocator_t`
  与查询对象，包含 PR 补入的对象定义。`[task.state]` 的 start scheduler 选择和查询结果生存期在 D3a 时延后，
  后续实现和已验证的边界见[标准 `task` 的 G2 记录](#f-task-frame-and-terminal-notes)。
  论文 §3 说明 `parallel_scheduler` 的 allocator 设计，没有规范性变更。
- D3a 将 allocator 查询的 `simple-allocator` 修正为 `[allocator.requirements.general]`
  的字面要求。分配结果的解引用须为 `value_type&`，deallocate 表达式只须良构，
  并保留 `copy_constructible` 与 `equality_comparable` 两项要求。原先排除 fancy pointer
  和非 `void` deallocate 的限制是 backport 偏差。结果类型仍按下文的去 cv/ref 解释。

### C++26 执行库复核

2026-12-14 对照 [N5050](https://github.com/cplusplus/draft/blob/n5050/source/exec.tex)
与 [Brno 后的文本](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex)，
另查上述 Búzios 分配器变更和[协程桥的缺陷决议](#coroutine-桥的-wd-措辞与实现边界)。
下表记录本次抽查的接口和证据。版本方针不变。

| 决议 | 复核结果 |
| --- | --- |
| [LWG 4359](https://cplusplus.github.io/LWG/issue4359) | [编译对照](../../test/execution/compile/test_execution_awaitable_conformance.cpp)在成员适配、sender 桥和原样返回三条路径分别检查 `as_awaitable` 接受左值 promise、拒绝右值 promise |
| [LWG 4471](https://cplusplus.github.io/LWG/issue4471) | [内联调度器](../../backport/cpp26/execution/inline_scheduler.hpp)的 schedule sender 按值返回属性，`get_env()` 为 `noexcept` |
| [LWG 4568](https://cplusplus.github.io/LWG/issue4568) | [spawn_future](../../backport/cpp26/execution/spawn_future.hpp) 计算上游签名时显式提供 `env<>` |
| [LWG 4579](https://cplusplus.github.io/LWG/issue4579) | [when_all](../../backport/cpp26/execution/when_all.hpp) 的已连接子操作从外层接收者的 `env_of_t` 构造带停止查询的环境。存储类型另见下文 |

## 兼容性分类

下表区分 current-draft conformance work 和 Forge convenience extensions。它是 native handoff
risk triage 的事实来源。

| Item | 分类 | 当前状态 | Native-handoff action |
| --- | --- | --- | --- |
| 库 closure 的隐式转换 pipe | 工作草案识别规则 | 按 [`[exec.adapt.obj]/2`](https://eel.is/c++draft/exec.adapt.obj#2)，识别依据是操作数自身去除 cv/ref 后的类型。库 closure 的派生类与 `std::reference_wrapper` 不再仅凭转换参与；`sender \| std::ref(closure)` / `sender \| std::cref(closure)` 不再有效。 | 直接使用原 closure 或 `wrapper.get()`；自定义 closure 使用自身的公开 CRTP specialization，并满足唯一 specialization 要求。 |
| Library adaptor non-copyable lvalue `connect` | 已收敛的 standard-shaped behavior | Standard backport sender 对 move-only lvalue 要求显式 `std::move(sndr)`。 | 保持测试和示例显式 move；不要在标准路径恢复 destructive lvalue connect。 |
| `forge::async_scope::spawn(lvalue)` | Forge extension convenience | 同时接受实际 scope 环境可连接的 awaitable；resource_context 转发相同约束。 对 non-copyable non-const lvalue sender 做 destructive move，作为 Forge runtime convenience。 | 继续文档化为 Forge-only extension；native-friendly 示例写 `scope.spawn(std::move(sndr))`。 |
| `std::execution::ensure_started` | 已移除的 non-WD extension name | `<execution>` backport 不再暴露。 | 保持在 `std::execution` 外；未来如需工具，只能放入 `forge::`。 |
| `std::execution::start_detached` | 已移除的 non-WD extension name | `<execution>` backport 不再暴露；Forge runtime code 使用 `forge::start_detached`。 | 标准路径保持使用 `spawn`；detach utility 保持在 `forge::`。 |
| `std::execution::spawn` | Implemented current-WD subset | Top-level `spawn(sender, token[, env])` 分配 detached state，通过 `token.try_associate()` 关联并 eager start。只接受 `set_value()` / `set_stopped()` senders；awaitable 固定声明 exception_ptr，因此被拒绝。 | 测试继续对齐 current-WD fire-and-forget spelling。 |
| `std::execution::counting_scope::join()` | Implemented current-WD-shaped subset | `simple_counting_scope::join()` 和 `counting_scope::join()` 返回 async senders；空 scope 在 `start()` 调用线程内联完成，非空 scope 的 count drain 在 mutex 外启动 receiver env 的 start-scheduler operation，并在完成前建立 terminal `joined` state。 | 两个 scope 的 destructor 遵循 current-WD：仅允许 joined / unused / unused-and-closed，否则 terminate（包括 naturally-drained-but-unjoined）；在 mutex 下检查 state，与最后一次 decrement critical section 同步。保持 zero-count inline / real-drain 后拒绝 association、start-scheduler handoff、last-decrement vs join-register races 压力测试。 |
| Scope-token `wrap` / `associate` / member `spawn` | 已收敛 surface，语义实现当前目标 | Token-member `associate` / `spawn` 已移除。`simple_counting_scope::token::wrap` 是 identity forwarding；`counting_scope::token::wrap` 给 child env 暴露 fused stop token，scope stop 与下游 receiver/env stop 任一请求都会让 child 观察到 stop。Top-level `associate` / `spawn` / `spawn_future` 拥有 association。 | 继续测试 allocator/env、fused stop-token lifetime 和 async join details；不要在 `std::execution` 恢复 token-member helpers。 |
| Throwing receiver completion callbacks | 工作草案要求 | `set_value`、`set_error`、`set_stopped` 必须不抛异常，receiver 必须不抛异常地移动；negative compile probe 固定这些标准规则。 | 保持拒绝。 |
| Execution domain dispatch | Tested current-WD subset | `transform_sender`、`connect` 和 `get_completion_signatures<S, Env>()` 先递归应用 completion domain，再应用 start domain。`apply_sender` 优先选显式 domain，回退到算法 tag。无环境签名查询跳过变换。 | 保持 recursive transforms、customization order、forwarding/noexcept 和 transformed-signature computation 覆盖，包括 rawless source senders。 |
| `forge::task` stopped completion | Forge local utility | value/error 仍在 final_suspend 完成；stopped 直接从 unhandled_stopped 完成并返回 noop_coroutine，body 不恢复，frame 与等待点局部对象由 owner 析构；两条路径均允许 receiver 在完成内销毁 operation。 | 按 [exec.as.awaitable]/4.3 保持 stopped abandonment；普通测试覆盖 just_stopped、closed channel、nested task，同步及异线程自毁，检查 awaiting expression 后代码不运行。 |
| `forge::any_scheduler` | Forge local utility | 建模 Forge local scheduler concept，使用 shared-state identity equality；scheduler 与 schedule env 的值完成查询保留同一调度器。错误或停止可能有多个来源，保持 shared-state identity；progress 显式报告 weakly_parallel。 | 保持在 `forge::`，不声称标准 type-erasure API。 |
| `forge::wait_result`, `wait_result_of` | Forge local utility | 接受实际带 inplace stop token / run_loop scheduler 的 wait 环境兼容的 awaitable；同步保留 value、stopped 与 closed-set typed error outcome，不通过 throw 表达。 | 保持 sender_in 环境约束与普通 awaitable 消费的独立验证。 |
| `forge::erased_sender` | Forge local utility | 接受兼容 awaitable，source signatures 必须是 closed set 的子集；copyable source 仍按 lvalue 借用。Connectable erased sender，支持保留引用类别的 multiple value shapes、closed-set typed errors 和 bounded env/stop-token forwarding。 | 保持在 `forge::`；reference payload 只在同步 completion stack 内借用；不要当作标准 execution surface。 |
| Receiver env stop-token propagation | Forge utilities 的 required behavior | Member `query` 提供 stop token：`forge::__async_scope_detail::__env`、`any_receiver_of` 的 env、`forge::__erased_sender_detail::__receiver::__env`、`forge::__task_detail::__env`、`forge::io::__coro_detail::await_sender_receiver_env` 与 `forge::io::__io_combinator_detail::child_receiver::env`。IO await env 同时提供 scheduler；`task` 主 env 提供 start scheduler。`static_thread_pool`、`strand`、`any_scheduler` 的 schedule env 与 task inline fallback env 通过 member 提供 value completion scheduler；各 scheduler 均通过 member 显式提供 forward progress。拒绝和停止以实际 sender 属性为准，见下文。 | `forge_member_queries` 直接断言成员，普通 Forge 测试覆盖实际转发。该测试集合不等于完整 native execution 验证。 |

## 已接受 residuals 与未来风险

### 实际 query 分类

WD [`FWD-ENV`](https://eel.is/c++draft/exec.snd.expos#4) 判断实际
`forwarding_query(q)`，而 [`forwarding-query`](https://eel.is/c++draft/execution.syn)
type concept 使用 `forwarding_query(Q{})`。实现分别对应两条规则。

所有 FWD-ENV 视图（adaptor 的 child receiver environment、signature 输入、sender attributes，
`write_env` 的 joined environment，以及 `let`、`starts_on`、`continues_on`、`schedule_from`、
第一形式 `on` 的视图）按实参的
cv/ref 对 query 对象分类（`[exec.snd.expos]/4`、`[exec.fwd.env]/2`），并以相同的 cv/ref
把 query 转交给环境；环境本身一律以 const 左值查询（见“转发视图的 operand”）。没有分类成员时仅由类型决定：`forwarding_query_t` 派生类型
转发，其余不转发，都不需要对象。有分类成员时，在常量求值中对带有相同 cv/ref 的替身实例
调用该成员：空且可平凡复制的类型没有可读取的状态，实例由等大小的字节存储经 `bit_cast`
取得，不经构造函数，也不限制大小或对齐；其余类型使用值初始化实例，其结果适用于分类结果
是类型不变量的所有对象，包括读取恒定成员状态的 constexpr 分类成员。显式 member=false
优先于派生规则。分类不在运行时构造 query。`continues_on` 与第一形式 `on` 的 attributes
保留各自对 completion query 的排除。
已接受 residual：重载参与条件不能取决于传入的是同一类型的哪个运行时对象。分类结果随对象
而变的 query 类型取值初始化实例的结果；有状态且没有常量值初始化实例的 query 类型保守地
不转发；分类成员无法常量求值时同样不转发。

Let successor 按 `[exec.let]/9.4` 检查 `sender_in`，使用
`JOIN-ENV(let-env(declval<child>(), declval<Env>()), FWD-ENV(declval<Env>()))`；
声明的 completion signatures 取自 `[exec.let]/8.2` 的连接环境。两个视图都以 const 左值
查询环境，区别只在 query 的分类规则。`starts_on` 的 lowering 沿用这两条规则。连接后的
receiver2 对 query 类型应用 `forwarding-query` concept：默认构造被删除或结果为常量 false
时不转发；`forwarding_query(Q{})` 良构但不是常量表达式时，按原子约束规则为 ill-formed 并
给出约束诊断。let-env 自身的查询以实参的 cv/ref 调用。`when_all` 按
`[exec.when.all]/6.3` 使用同一个类型约束，并保留 query 实参的 cv/ref。
锁定的 `counting_scope` 仍用替换失败形式的默认实例检查，并把按值取得的 tag 以
具名的非 const 左值交给成员（由 `__query` 重载保留），留待后续环境一致性批次。
未锁定的包装（`__hide_scheduler`、`affine` 的 scheduler 包装、全部转发视图）按实参的
cv/ref 转交 query。
所有 receiver environment 的转发视图（FWD-ENV 视图、let 的两个视图、`write_env` 的 joined
environment、adaptor 的 child receiver environment）的类型只取决于去除引用与 const 的
环境类型（保留 volatile，因为它决定哪些成员可用；`volatile E&` 的环境被借用并以
const volatile 查询）：视图是指向环境的指针，不持有环境，因此引用结果与纯右值结果得到
同一个视图类型，也不含 receiver 类型。视图在 const 左值上查询底层环境。
`let` 的 predecessor、`stopped_as_error` 与闭包形式 `on` 等直接使用未过滤环境的
适配器，签名计算保留确切的环境实参。`read_env` 的静态成员分别检查具名环境和
实际环境类别。`when_all` 在显式环境下使用与 child receiver 相同类型的 stop
overlay，/13 的 FWD-ENV 用于值存储。若二者产生不同结果，遵循 /13 的类型与
/15.1 的交付。无环境查询直接使用各 child 的无环境签名。`forge::split` 的
shared source 仍用显式 `std::execution::env<>` 查询和连接。

`continues_on`、`schedule_from`、`write_env` 与共享 adaptor 的参与检查和声明的
签名使用同一个转发视图。`let` 与 `starts_on` 的参与检查使用 /9.4 的视图，
按对象分类 query。声明的签名取自 /8.2 的连接视图，按类型分类。
`affine` 的 lowering 使用与签名和连接约束相同的环境实参。
`write_env` 的 joined environment 按 `[exec.write.env]/3-4` 先以 const 左值查询 overlay，
再经同一 FWD-ENV 视图查询 receiver environment：按实参分类 query 并保留其 cv/ref，
仍为 unary 查询。
Sender attributes 的转发视图保留 `get_env(sndr)` 的确切类型（引用保持为引用），与
8de815c 相同，以左值引用借用不可复制 attributes 的视图因此仍可复制（右值引用成员会删除
隐式复制构造）；它不参与签名与连接的类型一致性。

### 转发视图的 operand

转发视图从不持有环境：它是指向环境对象的指针，复制和移动只复制指针，与环境类型自身的
复制、移动成员无关。`get_env(rcvr)` 返回引用时视图指向该引用的对象。返回纯右值时，环境在
创建该 receiver 的 adaptor 的 operation state 中物化一次，由纯右值直接初始化（不经过环境
类型的任何构造函数；初始化这份转发存储只调用一次 `get_env`，allocator-aware 的 data 构造等
其他步骤可以另行调用它），视图指向这份对象；`let` successor 与
`write_env` 在 8de815c 即如此，现在所有带转发视图的 adaptor（`then`、`upon_*`、`bulk*`、
`into_variant`、`stopped_as_optional`、`continues_on`、`schedule_from`、`starts_on`）都这样做，
其中 `into_variant` 与 `schedule_from` 为此有了自己的 operation state。operation state 的
生存期覆盖 child 能取得的全部视图，因此 child 保存的视图副本在原视图销毁后仍然有效
（`[exec.get.env]/2`、`[exec.queryable.general]/6`），指向环境内部的查询结果同样有效。仅做签名
推导时不存在视图对象，无需存储。任何可析构类型都可以作为环境，包括 `std::in_place_t`、
`std::nullopt_t`、数组与抽象类。
所有查询都在该环境的 const 左值上进行，与 8de815c 的 AS-CONST 语义一致；constexpr 环境
的视图可以常量求值。
已接受 residual，归入批次 D3：草案的 `[exec.let]/8.2` 与 `[exec.snd.expos]/4` 以
`get_env(rcvr).query(q, args...)`、`env.query(q, as...)` 这样的原始成员表达式定义转发，
保留 receiver environment 自身的值类别。只对非 const 左值或右值可用的成员因此经转发视图
不可见，ref-qualified 重载选中 const 版本。按值接收环境对象的成员（C++23 显式对象形参）
由 const 左值复制初始化：环境不可复制时不可见，可复制时多一次复制，该复制也计入调用的
异常规格，而草案的纯右值表达式不发生复制。满足 `[exec.queryable.general]/2` 的环境在各值类别上
给出相等的答案。
`SCHED-ENV` 保存所选 scheduler 的副本，并同样以 const 左值查询其直接 domain
（8de815c 的行为）：重复查询每次看到完好的 scheduler，按值接收 scheduler 的成员得到副本，
指向 scheduler 内部的答案在该环境存活期间有效。按所选 scheduler 表达式的值类别查询
（`[exec.snd.expos]/10`）与环境的值类别一起归入批次 D3。

### 查询与 domain 的 WD 措辞问题

- **变换标签（参见 TS-14）。** [默认域](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L2852-L2858)
  传入前导标签，[affine /5](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L7335-L7349)
  和 [let /6](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L4145-L4151)
  却省略了它。Forge 直接在各自的 sender 中实现相应操作。`let` 若只补标签，变换后的
  `let-data` 已收纳前驱和函数，/9、/12 却仍按原结构取 `data-type` 和 `child-type`。
  因此上文的类别比较沿用原结构。P4354R0 在 C++29 中删除了这一步变换。
- **affine 的绑定与目标。** [降级和末段](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L7335-L7378)
  用 `auto&` 分解可能为右值的子表达式，又引用了该处未引入的 `sch`。
  [实现](../../backport/cpp26/execution/affine.hpp)按原类别调用 child 的 `affine()`，
  没有该成员时用 `get_start_scheduler(ev)` 构造不可停止的调度器并交给 `continues_on`。
- **let 的前驱操作。** [let-state](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L4316-L4322)
  直接把 sender 和 receiver 传给 `connect_result_t` 的构造函数，操作状态没有这种通用构造要求。
  [实现](../../backport/cpp26/execution/let.hpp)经 `connect` 原位构造前驱操作。
- **task 的返回值。** [return_value](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L8202-L8204)
  直接引用 `result`，该成员属于[操作状态](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L7932)。
  [promise](../../backport/cpp26/execution/task.hpp)经关联状态写入结果。
- **task 的协程状态。** [完成路径](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L8093-L8179)
  规定先销毁协程状态，却没有清空句柄，[析构函数](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L7969-L7978)
  又要销毁非空句柄。[实现](../../backport/cpp26/execution/detail/task_terminal.hpp)
  在值、错误和停止完成前先移出并清空所持句柄，再销毁协程状态。析构只处理仍持有的句柄。

- 结果类型 Mandates 按 `remove_cvref_t` 解释；字面要求 allocator / token 的引用或 const
  类型满足 copyable 等约束会否定草案自身的 prop 示例。
- 批次 D3b.1 已解决：`std::get_allocator`、`std::get_stop_token`、`get_scheduler`、
  `get_start_scheduler`、`get_delegation_scheduler`、`get_forward_progress_guarantee` 与
  `get_await_completion_adaptor` 的成员表达式引用全局 query object，`get_scheduler` 的
  参与检查也使用同一表达式。`get_completion_scheduler<T>` 的初次查找引用全局 `<T>`
  对象，递归统一引用全局 `<set_value_t>` 对象。运行期探针通过成员形参的
  `consteval` 转换检查地址，包括从 CPO 副本调用。D3a 已对齐 `get_scheduler_allocator`；
  两个 domain CPO 仍仅选择类型，通用转发仍传递调用者提供的 tag。
- `[exec.snd.expos]` 的 `basic-sender::get_env` 仍调用 `impls-for<Tag>::get-attrs`
  （`cfc8964` 的 `exec.tex:2273`），但 P3826R5 已删除该 hook 的声明与旧的默认策略。
  这是无法按字面实现的起草错误。Backport 由各 sender 提供自己的 attributes，
  不恢复旧的通用 hook。
  [P3826R5 §5.3](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p3826r5.html)
  的 `starts_on(gpu, just()) | then(fn)` 例子要求 `just` 公布所提供环境的 domain，
  这是工厂属性的意图依据。
- D3b.2 的工厂、D3b.3–4 的适配器和 D3c 的生产者共同决定完成位置。
  2026-11-27 暂停的 D3b.3 在六轮独立复核后归档于 `archive/d3b3-adaptor-attrs`。
  本次按下节的整批方案统一处理。两个 wait 消费者保留 completion-domain fallback。
- <a id="scheduler-progress"></a>**调度器与进度查询。**
  [LWG 4354](https://cplusplus.github.io/LWG/issue4354) 在
  [`[exec.sched]/1`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L1265-L1276)
  加入 `get_forward_progress_guarantee(sch)`，删除了查询的默认值。
  [`[exec.get.fwd.progress]/2`](https://github.com/cplusplus/draft/blob/n5054/source/exec.tex#L1059-L1072)
  仍要求 `Sch` 满足 `scheduler`。从 [N5046](https://github.com/cplusplus/draft/blob/n5046/source/exec.tex#L1256-L1276)
  起两处互相引用。截至 2026-12-14，LWG 列表中未见对应问题。

  **读法。** 只展开进度 CPO 自身对 `Sch = decltype((sch))` 的前提。依次检查
  标记存在并派生自 `scheduler_tag`、queryable、`schedule(std::forward<Sch>(sch))`
  得到 sender、`AS-CONST(sch).query(get_forward_progress_guarantee)` 良构，
  再检查去除 cv/ref 后的类型满足 `equality_comparable` 和 `copyable`。任一步失败即停止。
  成员查询须为 `noexcept`，结果去除 cv/ref 后须为 `forward_progress_guarantee`，
  这两条仍是 Mandates。公开概念在进度一步对具名左值调用 CPO，要求结果恰为
  `forward_progress_guarantee`。所以仅支持右值调度的类型不满足概念，返回
  `const forward_progress_guarantee&` 的查询可调用但也不满足概念。
  `inline_scheduler` 的指定查询列表缺少进度查询，Forge 仍保留显式成员。

  **理由。** 字面递归无法判定任何调度器，因而没有可照搬的字面实现，也没有可据此
  判定为更严的有效结果。只在造成循环的前提里检查成员表达式，保留草案对公开概念的
  要求与顺序。此处没有按参考库改变结果，按措辞问题记在本节。

  **参考实现。** stdexec `225947df` 的
  [概念](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__schedulers.hpp#L238-L242)
  不要求进度，[CPO](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__schedulers.hpp#L533-L549)
  提供 `weakly_parallel` 默认值。Beman `92752700` 的
  [CPO](https://github.com/bemanproject/execution/blob/9275270055b34aa9e319632128d89e8ea401858b/include/beman/execution/detail/get_forward_progress_guarantee.hpp#L26-L36)
  用辅助概念 [`almost_scheduler`](https://github.com/bemanproject/execution/blob/9275270055b34aa9e319632128d89e8ea401858b/include/beman/execution/detail/almost_scheduler.hpp#L35-L44)
  打破循环。

- Schedule sender 的 parity 与 signatures 一致性等措辞问题留待后续调度工作核对。
- [LWG 4635](https://cplusplus.github.io/LWG/issue4635)、[LWG 4551](https://cplusplus.github.io/LWG/issue4551)
  及 [LWG 4570](https://cplusplus.github.io/LWG/issue4570) 在本次对照的草案中均未采纳。
  分别不提前调整 inline / run-loop progress（两者仍为 `weakly_parallel`）、两参数 `on` 的
  void customization domain 和 common-domain 的 `default_domain` 候选。
- `[exec.read.env]` 的无环境 check-types 对缺失查询抛 unspecified-exception，与
  make-sender 的分类有张力。回移的 `read_env` 只提供带环境的静态查询，按
  `dependent_sender` 处理。
- RECURSE-QUERY 的“同型”按去 cv/ref 的 scheduler 类型比较；终端借用结果保留引用。
- `[exec.domain.indeterminate]` 对 common_type 的候选 pack 仅给出去重集合语义，没有规定
  顺序；首次出现顺序使两个不同 indeterminate operands 交换后可得到不同 specialization。
  这与 `[meta.trans.other]` 对 common_type 的对称要求冲突；没有可移植的 canonical 类型
  顺序。本实现保留首次出现顺序，只承诺候选集合相同和 transform 行为相同。

### D3 整体验收

2026-12-13 的整批候选在两轮复核后封存。2026-12-14 获准以独立副本有限续做，
按原表和停止条件完成两轮独立复核与一次集中修订。`ecbf07e1` 已通过整体验收。
两种 wait 保留完成域回退，冻结组件的接口不变。D3b.1 的命名查询沿用现有实现。
D3b.2–D3b.4 和 D3c 的生产者部分共同决定一个组合对外报告的完成位置。
以下各行共用一份验收表和一次合入决定。归档分支只提供对照。

| 范围 | 代表组合 | 必须核对的结果 |
| --- | --- | --- |
| D3b.2 工厂 | `just`、`just_error`、`just_stopped`、`read_env` | 逐个标明哪些完成通道存在，哪些查询适用 |
| D3b.3 单输入适配器 | `then`、`upon_*`、`bulk*`、`into_variant`、`stopped_as_*`、`write_env` | 按每个可调用重载判断是否可能报错，核对消失、新增和保留的通道 |
| D3b.4 调度和嵌套 | `let_*`、`starts_on`、两种 `on`、`continues_on`、`affine`、`schedule_from` | 区分前驱与后继的实际环境，分别覆盖内联完成、调度交接和调度未成功的适用路径 |
| D3c 生产者 | `when_all`、`associate`、`spawn_future`、计数作用域包装、调度器及受影响的 Forge 生产者 | 同时核对直接查询和经上述组合观察到的调度器与域。冻结组件只作兼容对照 |

重启时先选定有限的实际组合。每行记录发送者和值类别、接收环境、值、错误及停止三种
完成签名，对应的查询结果，以及连接后实际交付的位置。分别核对显式传环境和省略环境的
查询。交换域候选的顺序、混合可能抛出与不抛出的重载，并用负向编译对照确认未用通道
不会触发查询。对两种 wait 保持现有回退，另行核对普通值和变体值的消费结果。

从[测试注册表](../../test/execution/CMakeLists.txt)选取查询、属性转发、调度器环境、
域、调度交接、批量路由、CC.1、协程桥和消费者相关测试。重新配置以运行负向探针。
按[测试指南](../testing.md)核对原生接管与各平台。若触及锁定实现，随修改重验相应模型。
协议模型不能代替属性与签名的编译和运行对照。

本轮约定最多两轮独立复核。第一轮核对完整表及复核者独立选择的组合，集中修订一次。
第二轮重跑全表并复核修订。遇到需要扩大范围、缺少必要证据或第二轮仍有阻塞项时，
保留候选和检查结果，交负责人决定。轮数按整批计算。

### 完成位置的实现边界

按 [`exec.snd.general`](https://eel.is/c++draft/exec.snd.general) 逐通道确定可达来源。
有环境时按 [`COMPL-DOMAIN`](https://eel.is/c++draft/exec.snd.expos) 取得每个来源的域。
无环境时只用有依据的答案。仍按首次出现的顺序去重，无法合并的类型用
`indeterminate_domain<Ds...>` 表示。普通查询的转发和显式的
`get_completion_domain<>` 定制各自保留。以下是实现限制和测试所覆盖的边界。

- 批量操作的变换可以先于子发送者的签名检查。若子发送者没有可用的值签名，
  仍可从它的值完成域选择变换。显式的 `get_completion_domain<>` 定制优先。
  这不会为原批量操作增加值通道。见 `test_execution_task_scheduler_transform.cpp`。
- `get_env` 见到的是 const 发送者。单输入链把每个输出签名追溯到链底的输入通道，
  在共享的属性对象上对比可用的移动和借用路径。重载引起的错误按对应输入分别计入。
  值和停止可直接判断时跳过无关的可调用对象。恢复错误所生成的值以及潜在异常
  可能需要实例化相关重载的返回类型及异常规格。查询不会执行用户回调。
  类别相异、覆盖环境需按分配器重建、借用的调度器可能被移动或在外层环境重新解析时，
  部分查询保守地不提供答案。一般的用户自定义变换可在连接时替换发送者，
  这里的属性描述写出的发送者。默认 `bulk` 降级与保留原标签的情况分开计算。
  见 `execution_adaptor_completion_sites` 和 `test_execution_completion_site_demands.cpp`。
- `let_*` 区分前驱保存、调用和连接后继的失败，以及后继自己的完成。
  对尚未调用的闭包可以查询返回类型，无法从类型取得运行时才选定的调度器实例。
  `starts_on`、`continues_on`、`on`、`affine` 根据调度、回程和拒绝路径分别判断。
  `continues_on` 的直接成员仍允许原有的空环境探测。无环境的公开查询另需证明
  该通道不依赖环境。内联调度按调用它的执行点计算。目标拒绝也可能直接发生在
  提交点，需按可能触发本次提交的前驱完成路径判断。同一末次调度交付的多个通道
  可共用已确认的目标实例。见 `execution_nested_completion_sites`。
- `associate` 拒绝时在提交点停止。`join` 无待排空的关联时可以在调用点完成。
  需要等待时，最后的解除关联会启动调度。延迟提交时不能假设原来调用 `join` 的
  资源仍然是提交点。`when_all` 按最后完成的子操作或外层停止回调判断，
  单子操作也不能根据尚未构造的私有停止源猜测调度器。
  例如 `upon_error` 将同一末次调度的值和错误都变为值后，`when_all` 和
  `when_all_with_variant` 按合并后的交付位置检查调度器能否独立于停止令牌确定。
  若查询依赖子环境，两者仍可报告完成域，但不提供该调度器实例。
  当某个子操作只能报错时，汇合的签名仍可能包含值或停止。
  已知无法交付的通道不提供完成位置，单输入转换和后续调度沿用该判断。
  `spawn_future` 的消费可能在启动时同步完成，也可能由生产者
  完成。对未保留的生产端属性只追踪类型。见 `execution_producer_completion_sites`。
- `run_loop` 保留规范明定的两个无参调度器查询，显式环境不可停止时排除停止。
  `task_scheduler` 的停止无法从擦除句柄推知唯一位置，`parallel_scheduler` 沿用提供者契约。
  对 Forge 调度器，标准 CPO 在调度器对象上的末级回退仍可能返回自身。
  这个答案不能代表某个调度请求的拒绝位置。适配器应使用 `get_env(schedule(sch))`
  及实际环境，见[迁移说明](../forge-utilities.md#调度器的完成位置)。
- 范围限于上表的组合。自定义来源的声明须与实际交付相符。任意环境相关的
  调度器递归、跨多层的自定义域替换、以及各生产者按值类别提供不同通道的组合
  均未获得一般性证明。锁定头的复验只覆盖各模型声明的协议。

### Other Residuals

- `spawn_future` 会为 shared state 和 consumer record 使用 `get_allocator`，并直接按
  receiver env 的具体 stop-token 类型注册 callback。Forge runtime 使用独立的
  `forge::any_stop_token`；其 callback/type-erasure control blocks 按已接受设计保持
  allocator-neutral。见
  [`execution-stop-token-allocator-design.md`](execution-stop-token-allocator-design.md)。
- `spawn_future` 的 consumer record 在 future `connect()` 时分配，因此该路径可以抛出；
  这偏离 current-WD inline/noexcept future-operation shape。Connected consumer 与
  shared state 的 transient strong cycle 由 terminal completion、unstarted-op
  destruction 和 abandon paths 切断；当前保留该 ownership model，除非出现可复现
  retention 或 native-handoff blocker。
- `inplace_stop_callback` 已实现无分配与条件 `noexcept`，遵守标准 source lifetime。
  stop-when 直接注册到两个输入；source keepalive 覆盖整个 stop 调用，
  receiver registration 在 completion 前注销，见
  [`inplace-stop-callback-design.md`](inplace-stop-callback-design.md)。
- `affine` 的通用 make-sender surface 差异是已接受的 residual。
  出现具体 user-visible problem 或 native-handoff blocker 时再回看。
- 常规验证矩阵中尚无稳定主流 native `std::execution` 实现，因此 execution 自身的 native
  handoff 仍是未来 integration risk。Synthetic COMPLETE fixture 会检查当前 probe surface；
  `as_awaitable`、`schedule_from`、`transform_sender` 和 `apply_sender` 等独立 PARTIAL roots 会
  分别验证任一已出现的 native surface 都让 Forge 整体 stand aside。这些 fixture 不能替代
  未来真实 native implementation lane。

## stdexec 可行性状态

stdexec 属于可选参考实现探测，不代表 native handoff 完成。流程、命名检查和跳过规则统一见[测试说明](../testing.md)。

## 后续有价值的检查

1. 继续把 `scripts/verify-native.sh gcc-exec` 作为当前 libstdc++ execution backport lane。
2. 只有本地存在 stdexec checkout 时才运行 `scripts/probe-stdexec-feasibility.sh`；审查每个命名检查结果，不只看最终 `result=passed`。
3. 如果 stdexec 对比变得有价值，adapter layer 设计需负责人另行决定，并明确哪些 examples/tests 必须同时在 Forge 和 stdexec 上 portable。

## 快照范围与待复查事项

全量草案对照的基线是 2026-08-23。之后按各批次增补，覆盖范围见各节。
下一次全量草案复审仍需负责人另行决定。

`spawn_future` 的 allocator 只覆盖 shared state 和 consumer record，不覆盖溢出子 op 或 callback 控制块。

## 已移除的 execution 扩展

仓库尚未发布，超出工作草案范围的行为直接移除，未设弃用期。
若明显的起草错误改变返回类型或语义，使按字面措辞编写的代码无法在遵循参考实现的原生库上编译，
则采用参考实现与草案的明确意图，并在台账与 DEVIATIONS 中记录该例外，直至 LWG 解决
（负责人决议，2026-11-19）。仅使 backport 更严格的措辞问题仍按字面实现。
例外只限负责人在此逐条列出并注明日期的情形，实施方和复核方可以提名，不得自行适用。
只有回归才能列入，即同时满足：

- 已采纳论文中只用标准库实体写出的某个用法，在某一版已发布的工作草案下良构，在现行条文下 ill-formed；
- 所跟踪的参考实现都以相同的结果类型接受这个用法；
- 修补只用草案自己的措辞，且不改变现行条文已接受的任何输入的结果。

已列入的情形（2026-12-15，待 WG21 决议，决议通过后以决议取代）：
两个 wait 用 COMPL-DOMAIN(`set_value_t`, sndr, 等待环境) 取分派域，
代替 [exec.sync.wait]/4 与 [exec.sync.wait.var]/1 中的裸查询，
依据是 [P3149R11 §3.1](https://wg21.link/P3149R11) 的 `sync_wait(scope.join())`
在取域步骤上的回归。2026-12-16 核对的解释前提见[保留理由](#两个-wait-的完成域)。
公开查询和 wait 的其余 Mandates 仍按字面。

“所跟踪的参考实现”指[多实现对照](../testing.md#execution-多实现对照)中固定提交的 stdexec 和 Beman。
详见[两个 wait 的完成域](#两个-wait-的完成域)。

成员定制及已移除的名称与调用形式列于
[执行库迁移表](../backports/execution.md#已移除扩展与迁移)。
`get_completion_signatures_t` 与按值调用的签名查询已移除，替换方式见同一迁移表。

2026-11-25 的 P0-1 移除了 `forge::scope_count` 与 `forge::scope_is_closed`。两种 counting scope 都使用 `close()` 与 `join()` 协调，应用若需要诊断快照则由调用方维护计数和关闭状态。内部 observer 仅用于实现与白盒测试，不属于公共 API。标准接口见 [counting scopes](https://eel.is/c++draft/exec.counting.scopes)。`sync_wait` 的恰好一种 value completion 要求见 [sync_wait](https://eel.is/c++draft/exec.sync.wait)。

P0-7 移除了上文快照中 Forge bulk 对私有 backport adaptor 的依赖。`forge::bulk*`
现以 `std::execution::seq` 调用对应的标准 adaptor，没有原生 execution policy 对象时不提供。

## Linalg 与 mdspan 的草案对齐

| 范围 | 当前实现 |
| --- | --- |
| `std::linalg` 调用形式 | 移除旧 Triangle 顺序、额外的 rank-2 / rank-2k alpha 调用及历史 SSQ。逐项迁移见 [linalg 说明](../backports/linalg.md#已移除的非草案形式)。 |
| Norm 与 Givens 类型约束 | 两范数检查元素与 `Scalar` 的浮点或复数类型，Givens 检查浮点 `Real`；policy twin 使用相同约束。整数 `matrix_one_norm`、`matrix_inf_norm` 与 `vector_abs_sum` 保留饱和行为。 |
| Forge 扩展（`93b97c3` 快照，2026-11-25） | 在该快照中，backport 注入时提供整数范数、有符号整数 Givens 及 SSQ；原生 `<linalg>` 定义 `__cpp_lib_linalg` 时提供范数和 Givens 转发包装器。当前可用性与迁移方式见 [linalg 迁移表](../backports/linalg.md#已移除的非草案形式)。 |
| Policy 重载 | 原生 policy 对象可用时提供 78 个重载。调用线程内顺序运行，元素访问异常触发 terminate；`<linalg>` 使用原生检测。 |
| Mapping 与宏 | `layout_transpose::mapping` 从精确 nested mapping 显式构造；submdspan 测试通过 ADL 调用 mapping customization。注入的 `<linalg>` 定义 `__cpp_lib_linalg = 202511L`，原生探测先于注入。 |

### Adaptor 的 WD 措辞问题

- `[exec.continues.on]/5` 用 `schedule_result_t<sched_t>` 命名 operation，对应右值。异常规格中的 `schedule(sch)` 作用于原来绑定的左值，`/6` 的 `data-type<Sndr>` 保留外层限定与类别。实际调度发生在按值传入的副本上，表达式为非 const 左值。本实现按实际调度的类别选择 operation、签名与连接条件，`starts_on` 的直接降级也沿用此选择。引用限定的重载可使这些表达式给出不同结果。const 左值连接放宽的范围见上文 Const hop connections。

- `starts_on` 按 `[exec.starts.on]/4` 与 `[exec.let]/2, /8.2` 构造 child environment。SCHED-ENV 仅转发所选 completion scheduler 的直接 `sch.query(get_domain)`，在保存的 scheduler 的 const 左值上查询。当该 scheduler 只回答 completion-domain 时，目标工作可以继承 receiver 的 domain。这是工作草案当前措辞的结果。
- `[exec.starts.on]/4` 的 lambda nothrow 取自整个 OutSndr（含 scheduler），不是仅 child；实现逐字遵循。
- `[exec.let]/9`、/12 用 FWD-ENV 推导 predecessor，/10 却连接未过滤环境。本实现选择 /10，使签名与实际连接走同一条未过滤路径，stopped_as_error 同样保留未过滤环境。实际连接使用 receiver 的环境表达式，静态签名保留原环境类型，见“实际 query 分类”。
- `[exec.continues.on]/2` 仅规定二参数 CPO 调用。P2300R10 指定为 pipeable sender adaptor object；
  P3826R3 移入原 schedule_from 措辞。本实现采用二参数 CPO 形式；若工作草案恢复 pipeability，本实现随之更新。
- `[exec.bulk]/4` drafting-error exception (D1 J1–J2). The lowered wrapper invokes the stored callable as a non-const lvalue, as /8 checks and the reference wrapper does. Its `noexcept` tests `is_nothrow_invocable_v<Func&, Shape, Vs&...>`, following the reference exception specification. Testing the named lvalue `begin` instead can reject a prvalue-only index or drop the `exception_ptr` completion for a throwing rvalue overload. The invocation itself is the draft's `func(begin++, vs...)`.
- `[exec.task.scheduler]` TS-15 drafting-error exception (E2 J-T2-2, option (b)). Forge submits one backend item for `seq`, `unseq`, and any vendor policy other than `par` or `par_unseq`. The named `[exec.par.scheduler]/11–12` proxy arms then run the work exactly once. TS-15 says to submit the original shape, which repeats non-parallel work. stdexec follows that submitted count, offsets the unchunked loop by `begin` (passing out-of-range indices), and uses `size_t(0)` in the chunked arm. Forge keeps the literal `int` zero and unoffset `Shape` loop. Parallel policies continue to submit the normalized real shape.
- `[exec.bulk]/6` 的 check-types 误用 unchunked arity；按 complete 的 requires-clause 与 /9.1.1.3 使用 chunked 的两个 Shape 参数。
- `[exec.snd.expos]/37` 将默认 get-state 声明 noexcept，/54–55 的 uses-allocator 重建却可能抛出；本实现逐字遵循 noexcept get-state，分配或重建失败会 terminate。/28 中 allocator 路径返回同类型 prvalue，只计 receiver 移动与 child connect（有效 receiver 的移动项恒为 true）；无 allocator 时还计 data 的相应构造。allocator 存在本身不增加 let/starts_on 的 exception_ptr。

默认 get-state 的 allocator-aware construction 已用于 factories、then/upon、bulk 与 write_env；拥有自有 get-state 的算法不直接套用。Locked associate 与 counting_scope 的 signature SFINAE 改造保留待后续处理。

### when_all 与 wait 消费者的 WD 措辞和实现差异

- `[exec.when.all]/9` 与 /10 使用内部 stop overlay，/13 却用 FWD-ENV 计算存储，环境敏感 child 可在两者中声明不同 value 类型。按 /15.1，存储回退为 `tuple<>` 时，started 分支仍调用 `set_value(rcvr)`，因此声明 `set_value_t()`。
- `[exec.sync.wait.var]` 起草错误例外（负责人决议，2026-11-19）。/1 的 `Sndr` 已是
  `decltype(into_variant(sndr))`。/2 与 /3 应用 `[exec.sync.wait]/3` 的
  `sync-wait-with-variant-result-type<Sndr>` 后，若适配 sender 在 `sync-wait-env` 中的唯一
  value 类型为 `V`，字面结果为 `optional<variant<tuple<V>>>`。本实现与参考实现 stdexec
  均返回扁平的 `optional<V>`，符合 /4.2.1 的交付意图并保持切换到此类原生库时的源码兼容性。
  domain 定制也须返回这一确切类型。当前未有已知的 LWG issue，后续跟随 LWG 解决方案。
  [工作草案](https://eel.is/c++draft/exec.sync.wait.var)
  [stdexec 源码](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__sync_wait.hpp)

### 两个 wait 的完成域

**负责人列举的例外（2026-12-15，待 WG21 决议）。** 两个 wait 都对原 sender 使用草案的
[COMPL-DOMAIN](https://eel.is/c++draft/exec.snd.expos#9)。
在等待环境中查不到值完成域时，Forge 允许默认分派，范围比字面草案更宽。
这包括标准 `std::execution::task`、经 awaitable 桥成为 sender 的无域类型和下表中缺少值完成域的自定义 sender。
公开查询不变，仍可不成立。wait 的其余 Mandates 仍按字面。

[普通等待 /4](https://eel.is/c++draft/exec.sync.wait#4)和
[变体等待 /1](https://eel.is/c++draft/exec.sync.wait.var#1)都直接从原 sender 的
`get_env(sndr)` 和一个 `sync-wait-env{}` 求 `set_value_t` 的完成域。变体等待中
`into_variant` 参与结果类型计算，不能代替原 sender 回答这个查询。
[工厂及适配器的属性规则](https://eel.is/c++draft/exec.snd.general#3)限定了算法结果，
[自定义 sender 的概念](https://eel.is/c++draft/exec.snd.concepts#1)没有要求提供域。
没有 `get_env` 成员时，[查询得到空属性](https://eel.is/c++draft/exec.get.env#1.2)。

按[完成域 /2](https://eel.is/c++draft/exec.get.compl.domain#2)，先查属性成员，
再尝试从[完成调度器](https://eel.is/c++draft/exec.get.compl.sched#5)查询值完成域成员。
两次 [TRY-QUERY](https://eel.is/c++draft/exec.queries.expos#2) 都可以退到单参数成员。
/2.4 的默认域要求**属性本身**是调度器，属性返回一个调度器仍可能走到 /2.5。
/2.2 允许无标签查询转用值完成域，反向没有这条规则。

下表的自定义 sender 均内联交付一个 `int`。“普通”指 `sync_wait`，“变体”指
`sync_wait_with_variant`。表中用结果类型表示接受调用。普通等待的 `tuple` 指
`optional<tuple<int>>`，变体等待的“扁平”指 `optional<variant<tuple<int>>>`，
“嵌套”指上一节所述的字面结果 `optional<variant<tuple<variant<tuple<int>>>>>`。
三方实测均只启动一次，取出值为 42。

| 消费者 | 属性 | 草案字面结果及完成域依据 | Forge | stdexec | Beman |
| --- | --- | --- | --- | --- | --- |
| 普通 | 无 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | tuple | tuple | tuple |
| 变体 | 无 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | 扁平 | 扁平 | 扁平 |
| 普通 | 仅完成调度器，调度器没有域成员 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | tuple | tuple | tuple |
| 变体 | 仅完成调度器，调度器没有域成员 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | 扁平 | 扁平 | 扁平 |
| 普通 | 完成调度器有值完成域成员 | [tuple /2.3](https://eel.is/c++draft/exec.get.compl.domain#2.3) | tuple | tuple | tuple |
| 变体 | 完成调度器有值完成域成员 | [嵌套 /2.3](https://eel.is/c++draft/exec.get.compl.domain#2.3) | 扁平 | 扁平 | 扁平 |
| 普通 | 直接提供值完成域 | [tuple /2.1](https://eel.is/c++draft/exec.get.compl.domain#2.1) | tuple | tuple | tuple |
| 变体 | 直接提供值完成域 | [嵌套 /2.1](https://eel.is/c++draft/exec.get.compl.domain#2.1) | 扁平 | 扁平 | 扁平 |
| 普通 | 仅提供无标签域 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | tuple | tuple | tuple |
| 变体 | 仅提供无标签域 | [拒绝 /2.5](https://eel.is/c++draft/exec.get.compl.domain#2.5) | 扁平 | 扁平 | 扁平 |

**分派依据。** 直接求域失败时，传给 `apply_sender` 的域类型无法形成。
但在这几个输入上，[普通等待的默认实现 /10](https://eel.is/c++draft/exec.sync.wait#10)
仍能连接、启动和收取结果，[变体等待 /3](https://eel.is/c++draft/exec.sync.wait.var#3)
也能通过 `into_variant` 完成同样的工作。原有的 sender、签名和结果类型检查均保留。
Forge 在两处都选用 [COMPL-DOMAIN /9](https://eel.is/c++draft/exec.snd.expos#9)。
带环境且查询不成立时取得 [`indeterminate_domain<>`](https://eel.is/c++draft/exec.domain.indeterminate#1)，
它没有 `apply_sender` 成员，因而由[默认分派](https://eel.is/c++draft/exec.snd.apply#1)
调用 wait 自身的实现。已有域仍然优先。这个选择和
[`transform_sender` 的无标签域选择](https://eel.is/c++draft/exec.snd.transform#2)彼此独立。
共享的 `__compl_domain_t` 还用于 `affine`、`let_*`、`continues_on` 和生产者属性计算。
省略环境时它要求查询成立。这些规则和已有属性答案均未改变。

[stdexec 225947df](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__domain.hpp)
的带环境查询在表中三类缺少值完成域的输入上直接给出 `default_domain`。
[Beman 92752700](https://github.com/bemanproject/execution/blob/9275270055b34aa9e319632128d89e8ea401858b/include/beman/execution/detail/compl_domain.hpp)
和 Forge 的公开值完成域查询在这三个输入上都不成立，两者在消费者内部回退。
三方最终都能执行默认等待。

**为什么保留。**

- [N5014](https://github.com/cplusplus/draft/blob/n5014/source/exec.tex#L5638) 和
  [N5032](https://github.com/cplusplus/draft/blob/n5032/source/exec.tex#L5676) 的两个 wait
  都经 `get-domain-early` 取域，无域时回退到 `default_domain()`
  （[N5014](https://github.com/cplusplus/draft/blob/n5014/source/exec.tex#L1503-L1522)、
  [N5032](https://github.com/cplusplus/draft/blob/n5032/source/exec.tex#L1514-L1530)）。
  [P3826R5](https://wg21.link/P3826R5) 后，N5046 起的两个 wait 直接查询完成域。
- [P3149R11 §3.1](https://wg21.link/P3149R11) 中等待 `scope.join()` 的表达式只用标准库实体。
  早两版的 join sender 属性为 `env<>`，可通过取域步骤。N5046 起属性不再有规定，
  没有条文为它提供这一步的答案。stdexec 和 Beman 都接受该调用并返回 `optional<tuple<>>`。
  这里仅判定取域步骤的回归。前后版本的 join sender 说明代码都有两处空白：
  无环境时未说明它是 dependent sender，`get-state` 的 `noexcept` 又只给双参数
  `state` 传了一个模板实参。两处均按意图解读，不能据此证明整个程序前后的字面良构性。
- [P3552R3](https://wg21.link/P3552R3) 的 `sync_wait(task)` 也依赖这项回退。
  N5014 缺少默认模板实参（[LWG 4343](https://cplusplus.github.io/LWG/issue4343)），
  N5014 和 N5032 的 task 都只有完成签名别名，缺少 `sender_in` 所需的成员
  （[LWG 4528](https://cplusplus.github.io/LWG/issue4528)）。修正之前没有已发布草案
  可以等待该 task，故该例只说明预期用法。
- 其他求域处如 [`get_domain`](https://eel.is/c++draft/exec.get.domain) 和
  [`transform_sender` /2](https://eel.is/c++draft/exec.snd.transform#2) 都有回退。
  草案为带环境的查询定义了 COMPL-DOMAIN，却没有条文使用它，亦见 [P4223R1](https://wg21.link/P4223R1)。
  用它替换两处裸查询，已有答案的输入仍按原域分派。
- 已核对的实现都没有按字面拒绝这些输入。
  [stdexec](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/test/stdexec/types/test_task.cpp#L79-L91)
  和 [Beman](https://github.com/bemanproject/execution/blob/9275270055b34aa9e319632128d89e8ea401858b/tests/beman/execution/exec-task.test.cpp#L170-L183)
  的测试都直接等待 task，`task<int>` 的结果均为 `optional<tuple<int>>`。
- 只答完成调度器且调度器没有域成员时，/2.4 能为调度器本身给出默认域，却不能为只返回它的属性给出默认域。
  若 `schedule(sch)` 的属性也只返回这个调度器，就与[调度器 /6](https://eel.is/c++draft/exec.sched#6)
  要求的查询一致性冲突。[LWG 4657](https://cplusplus.github.io/LWG/issue4657) 讨论了同一条款下
  完成调度器查询的类似问题。[对照程序](../../test/execution/comparison/observations.hpp)
  让 `schedule(sch)` 直接用调度器自身作属性，满足该要求。

2026-12-15 撤回以 `wait_or_defer` 为保留理由的论证。
[观察表](../../test/execution/comparison/observations.txt)的 `guarded-` 行只记录公开查询层的差异。

**已知边界。** 2026-12-15 在 GCC 16.2 和 Clang 19.1 上分别记录两个 wait 的分派，
[三方对照](../testing.md#execution-多实现对照)在两套工具链上逐项相同。
本组接受性检查没有出现仅 Forge 接受的表达式。三方记录的是等待定制的调用序列和适配后的域查询，
每次进入 `apply_sender` 都先记录调用，再委托默认实现。

- **只答无标签域 D。** Forge 和 Beman 92752700 的两个 wait 都走默认实现。
  两个 wait 都不调用 D 的 `apply_sender`。
  stdexec 225947df 的 `sync_wait` 也不调用 D。但 `sync_wait_with_variant` 默认执行
  `sync_wait(into_variant(sndr))`，内层分派以 `sync_wait_t` 和 `into_variant(sndr)` 调用 D 一次。
- **无标签域 D 和值完成域 E 同时存在。** 三方都按字面选择 E。普通等待以原 sender 调用 E，
  变体等待先以 `sync_wait_with_variant_t` 和原 sender 调用 E，再以 `sync_wait_t` 和
  `into_variant(sndr)` 调用 E，和只答值完成域 E 的对照相同。不过 `into_variant(sndr)` 的
  无标签查询在 Forge 和 Beman 中转发 D，在 stdexec 中回答 E。

**子 sender 未报告域时的组合观察。** [独立程序](../../test/execution/comparison/composition.cpp)
使用相同的三个实现和两套工具链，结果只作记录。表中线程数为一次运行中进入 bulk 函数的
不同线程 ID 数量。每个编译通过的组合都运行三次，每次 bulk 都调用 `g` 8192 次。
未注明工具链的行在 GCC 16.2 / libstdc++ 和 Clang 19.1 / libc++ 上结果相同。

| 观察 | Forge | stdexec 225947df | Beman 92752700 |
|---|---|---|---|
| `sync_wait(d)` 的对照 | D | D | D |
| `sync_wait(when_all(t, d))` | D | 默认 | D |
| 默认 `task<int>`，管道和直接调用 | 均编译失败 | 均编译失败 | 均编译失败 |
| 指定起始调度器，GCC 16.2，管道 | 1 | 32 | 1 |
| 指定起始调度器，GCC 16.2，直接调用 | 1 | 32 | 1 |
| 指定起始调度器，Clang 19.1，管道 | 管道写法编译失败 | 32 | 1 |
| 指定起始调度器，Clang 19.1，直接调用 | 1 | 32 | 1 |

第一组的 `t` 没有属性，`d` 只回答值完成域 D。两者都同步交付 42。
D 的定制记录调用后委托默认实现。D 获选只说明等待分派使用了 D，不能据此推断
`t` 的完成位置。把未知域与 D 合并时，[exec.domain.indeterminate](https://eel.is/c++draft/exec.domain.indeterminate)
的 `common_type` 备注与 [P3826R5](https://wg21.link/P3826R5) §5.6 的说明给出的结果不同。

第二组用 `starts_on` 在并行调度器上启动 `then(task, f) | bulk(par, n, g)`
或 `bulk(then(task, f), par, n, g)`。每种写法各用一次默认的 `task<int>`，
再用环境参数将 `start_scheduler_type` 指定为 `parallel_scheduler`。每个目标单独编译。

三列的 `par` 取自各实现的命名空间。GCC 16.2 下三家使用同一个 libstdc++ 策略对象。
Clang 19.1 下，libc++ 19 即使启用实验库也没有定义 `__cpp_lib_execution`。
只有 Forge 收到 libc++ 不可复制的 `std::execution::par`。stdexec 225947df 和
Beman 92752700 各用自己的可复制策略类型，因此这两列的管道结果不能说明它们能否接受
不可复制的策略。

Forge 的管道写法需要按
[exec.adapt.obj](https://eel.is/c++draft/exec.adapt.obj) 把 policy 以 decay-copy
绑定到闭包中。在 Clang 19.1 的两种 task 环境中都无法构造这个闭包。直接调用绕过了绑定步骤，
在指定起始调度器时可以运行，默认 task 的组合仍未编译通过。
线程数受可用资源和实现调度影响，单线程结果无法证明采用了哪种变换。这里没有为任一实现
规定预期，也不据此调整适配器的分派规则。

**Forge 单独实测的变换。** [运行时测试](../../test/execution/runtime/test_execution_sync_wait_domain.cpp)
还记录了 `connect` 时的 `transform_sender`。在 Forge 中，只答无标签域 D 或同时答无标签域 D
和值域 E 时，D 都会变换原 sender。变体等待中，D 先变换 `into_variant(sndr)`，再变换原 sender。
三方对照没有跟踪变换定制。

**源码依据与未实测的推断。** 根据
[Beman](https://github.com/bemanproject/execution/blob/9275270055b34aa9e319632128d89e8ea401858b/include/beman/execution/detail/transform_sender.hpp#L101-L107)
和 [stdexec](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__transform_sender.hpp#L247-L254)
的变换规则，若相应的变换定制可用，无标签域 D 与值域 E 并存时，适配后无标签查询的差异会影响
`connect` 对 `into_variant(sndr)` 的变换选择。预计 Beman 选 D，stdexec 选 E。

stdexec 的 `into_variant` 自
[2026-11-24 的 PR #2509](https://github.com/NVIDIA/stdexec/pull/2509) 起使用 sender facade。
子 sender 未声明值通道的域时，样本中的[属性解析](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__facade_resolve.hpp#L397-L408)
用子 sender 的无标签域回答值完成域。
[维护说明](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/MAINTAINERS.md?plain=1#L306-L312)
明确了这项策略，固定版本上游未见对应测试，
[变体等待定制用例](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/test/stdexec/algos/consumers/test_sync_wait.cpp#L277-L291)也未启用。
按源码推断，[then](https://github.com/NVIDIA/stdexec/blob/225947df8188fe48ebf04f5fd5084cf4bf76f7df/include/stdexec/__detail/__then.hpp#L176-L180)
等使用 facade 的适配器也可能这样回答，未实测。
另据 spwn02 的 libc++ 分支 3c0db28d2f 源码，
[两个 wait](https://github.com/spwn02/clang-cxx26/blob/3c0db28d2fe5f1f63759bee4989c43715992a887/libcxx/include/__execution/sync_wait.h#L113-L145)
均对原 sender 作[无标签查询](https://github.com/spwn02/clang-cxx26/blob/3c0db28d2fe5f1f63759bee4989c43715992a887/libcxx/include/__execution/domain.h#L267-L273)，
即使另有值完成域 E 也会选 D。该分支未实测。

这里保留各适配器现有的属性答案。草案中的通用 `get-attrs` 已无定义，
见[查询与 domain 的 WD 措辞问题](#查询与-domain-的-wd-措辞问题)。
在 Forge 中，标准 task、无域 awaitable、[`forge::task`](../../include/forge/task.hpp)、
[`forge::bounded_channel` 的收发 sender](../../include/forge/channel.hpp) 和
[`forge::split` 的结果](../../include/forge/split.hpp)直接等待时都依赖回退。
域要定制两个 wait，属性就应如实回答 `set_value_t` 的域，见[等待的可移植性](../backports/execution.md#wait-portability)。

本问题取得 LWG issue 编号、WG21 作出决议、首个原生实现出现或 DIS 14882.2 相关条文改动时，
任一项都触发重新裁决。WG21 决议通过后以决议取代本例外。

[ISO 项目页](https://www.iso.org/standard/91179.html)记录的 DIS 14882.2 登记日期为 2026-12-09。
据 [N5051](https://github.com/cplusplus/draft/blob/n5050/papers/n5051.md?plain=1#L21-L26)，
第 1 版以 N5050 为底本。[N5071](https://github.com/cplusplus/draft/blob/n5070/papers/n5071.md?plain=1#L26-L60)
说明第 2 版在第 1 版上纳入 CWG Poll 1–3 和 LWG Poll 1–2
（P4453R1、P3861R1），另有编辑性修订。五项投票均未涉及两个 wait。
`[exec.sync.wait]` 和 `[exec.sync.wait.var]` 在 N5050、N5054 和 N5070 中也逐字相同。
据此推断第 2 版未改动相关条文，暂不触发重新裁决，待 DIS 正文可读时再核对。

### Coroutine 桥的 WD 措辞与实现边界

- `[exec.awaitable]/5` 的 `has-as-awaitable` 把 `Promise&` 用作 coroutine promise 类型；实现采用 Promise。
- `[exec.as.awaitable]/1` 的 `awaitable-sender`（要求 unhandled_stopped）未被 /7.4 使用；本实现按 connect 的 receiver-of Mandate，在实际 awaitable receiver env 检查 stopped 能力。
- C1 对照 live WD（2026-11-19）。`[exec.connect]/6.8` 和 `[exec.snd.concepts]` 要求原
  source 类别满足 `sender`。自定义成员能借用的 immovable source 或不可复制的左值已移除。
  `[exec.as.awaitable]/7.2, /7.4` 和 `[execution.syn]/2` 按签名计数，移除了 decay 后去重。
  C1 移除了桥接时隐式复制左值的路径。
  /7.3 共用不含 promise `await_transform` 的 GET-AWAITER，已移除 member-first 路径。
- Búzios Motion 3（[P4485R0](https://wg21.link/P4485R0)）将
  [LWG 4357](https://cplusplus.github.io/LWG/issue4357) 和
  [LWG 4547](https://cplusplus.github.io/LWG/issue4547) 纳入 C++29 working draft，
  不属于 C++26 re-DIS。按 2026-11-26 负责人的版本策略，以 C++26 为基线，
  将已纳入 working draft 的 LWG 决议作为缺陷报告应用。4357 已符合：
  源码检查确认 [`detail/connect_awaitable.hpp`](../../backport/cpp26/execution/detail/connect_awaitable.hpp)
  使用 `is_void_v`。D4 测试覆盖声明为 cv-qualified `void` 的 `await_resume` 触发零参数
  completion 的行为。调用表达式的类型是 `void`，此测试不能区分旧的 `same_as` 写法。
  D4 作为 DR 实施 4547：/2 的 deduction guide 保留 cv/ref，解决 C1 记录的
  `[exec.as.awaitable]/7.4` CTAD 措辞问题。Prepared 左值按引用保存，以实际类别
  计算签名并连接，不复制或移动所借用的 sender。桥接在 `as_awaitable` 中按顺序求值并保留
  promise environment、变换结果、变换后 sender 的 environment 和 completion adaptor 中的
  prvalue（identity 适配直接把变换结果保存为 prepared sender）；引用中间结果不复制。
  无论 prepared sender 按引用还是按值返回，均先销毁 operation，再销毁所保存的 prepared
  sender，最后逆序销毁中间对象，模拟 WD 的完整表达式生命周期。中间类型不影响 awaitable 的
  ADL。若借用外部对象，调用方仍负责使其活到 awaitable 及其 operation 销毁为止。
- D4 已接受的实现偏差：与仅供说明的 `sender-awaitable<Sndr, Promise>` 不同，bridge 类型
  还取决于保留存储的大小和对齐，以保持内联存储而不分配堆内存。即使 prepared sender 和
  promise 类型相同，存储布局不同的两条准备链也会产生不同的 bridge 类型，不能在同一个
  推导返回类型的函数中分别返回这两个 bridge；只接受某个具体 bridge 类型的
  `operator co_await` 重载也可能只对其中一条准备链被选中。bridge 自身的连接、完成和销毁
  路径不依赖存储布局。
- Receiver environment 只规定 forwarding queries 的答案，直接暴露 promise env 在此范围内。
  保留在 `await_suspend` 内连接 sender，以同线程 deferral 和 symmetric transfer 避免同步
  完成重入。若变换或适配后的 sender 按其表达式类别声明多个 value signatures，
  即使原 sender 符合 /7.4 的单签名条件，仍回退到原表达式。
  其余情形按原表达式的 /7.4 条件选择。若选中的 prepared sender 不可连接，CPO 按实际
  类别通过 connectability 约束拒绝，不回退到原表达式。这也有意改进了不可连接右值的
  诊断：此前桥接实例化产生硬错误，现在依赖的 `requires` 检查返回 `false`，直接调用仍
  ill-formed。Mixin 按草案使用依赖返回类型，不添加参与重载排序的关联约束。
- GET-AWAITER 模拟将同时可调用的 member 与 ADL `operator co_await` 按歧义处理，
  即使语言的 overload resolution 能选出一个最佳候选。`as_awaitable` 因而跳过普通 awaiter
  分支，类型若满足 sender bridge 的条件则进入该 bridge。
- WD 与 backport 均有一处 awaitable 值类别不一致。变换保留左值时，`[exec.getcomplsigs]`
  用左值的 `co_await` 结果类型合成签名；`[exec.connect]` 选用 coroutine fallback 时，按值保存
  source 并执行 `co_await std::move(sndr)`。若两个类别的 `co_await` 结果类型不同，公布与交付的
  value 类型便不一致。`forge::split` 要求二者一致，WD 措辞和 backport 行为留待后续批次复查。
- `connect` 的 coroutine operation 可移动，WD 的 operation-state-task 禁止移动。
  Coroutine frame 使用全局分配。when_all、split、associate、counting-scope wrap、spawn_future 与 sync_wait 间接接收 awaitable 时会包含这项 child allocation，原来针对不自行分配 children 的保证保持成立。spawn 仍拒绝 exception_ptr completion。
- Forge start_detached、async_scope / resource_context、any_sender_of、split / sync_wait、io::await_sender 接受实际环境及结果契约兼容的 awaitable；any_sender_of 对 copyable source 的 lvalue 借用契约保持，环境不兼容的 scope / IO 调用由约束拒绝。
- GET-AWAITER 的 deleted、inaccessible 或 ambiguous operator call probe 视为缺失，若另有有效 awaiter 方法则满足 sender，而实际 await/connect 为 ill-formed。无法在形成 await expression 前区分它与仅值类别不匹配的 operator。final promise 上不可调用的 overloaded / template await_transform 无法用继承式 name probe 完整识别。普通 awaiter 探测与 sender 探测共用 member / ADL emulation。常量求值异常的支持范围见上文 CC.1。
