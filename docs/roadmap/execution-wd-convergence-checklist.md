# `std::execution` 迁移与验证清单

> 状态：done；最后核对：2026-12-13，基线 `f6683ab9`；取代关系：无。状态分类不代表正文已全部重新审计。

清单列出从早期 Forge 或 stdexec 风格的代码迁移到 C++26 工作草案接口时需要检查的行为。
[一致性台账](execution-conformance-ledger.md)说明所用草案版本、实现差异和原生库接管条件。
[执行库迁移表](../backports/execution.md#已移除扩展与迁移)给出旧调用与替代写法。

## 接口与行为

下列链接指向在线工作草案。早期接口的对照基线是 2026-08-22 的草案快照
`2f5924ff8ee5`。条款变动以[台账的引用约定](execution-conformance-ledger.md#引用约定)为准。

- [`as_awaitable`](https://eel.is/c++draft/exec.as.awaitable)
- [`schedule_from`](https://eel.is/c++draft/exec.schedule.from)
- [`transform_sender`](https://eel.is/c++draft/exec.snd.transform)
- [`apply_sender`](https://eel.is/c++draft/exec.snd.apply)
- [`execution::spawn`](https://eel.is/c++draft/exec.spawn)
- [`execution::spawn_future`](https://eel.is/c++draft/exec.spawn.future)
- [Counting scopes](https://eel.is/c++draft/exec.counting.scopes)
- [`simple_counting_scope::token`](https://eel.is/c++draft/exec.simple.counting.token)
- [`counting_scope`](https://eel.is/c++draft/exec.scope.counting)
- [Task family](https://eel.is/c++draft/exec.task)

| 接口 | 迁移与验证要点 |
| --- | --- |
| `as_awaitable` | 分派依次尝试原对象的成员、变换和适配后的成员、普通 awaiter、变换和适配后的 sender 桥，最后返回原对象。桥接覆盖零参数、单参数及单一多参数值签名。需验证同步完成时的生命周期。 |
| `schedule_from` | 单参数形式标记离开原执行资源的位置。`continues_on` 借此接入源 sender 的完成域。检查结构化分解、属性、签名和操作转发。 |
| `transform_sender` / `apply_sender` | 使用公开函数模板。前者依次递归应用完成域和起始域，后者优先显式域定制，缺失时回退到算法标签。域变换定制采用带标签的三参数形式。 |
| `connect` 与完成签名 | 连接和带环境的签名查询都要考虑变换结果。原 sender 没有直接连接能力时，域变换仍可产生可连接的 sender。 |
| `spawn` | 使用返回 `void` 的顶层 `spawn(sndr, token[, env])`。它通过 `token.try_associate()` 建立关联并立即启动，只接受以 `set_value()` 或 `set_stopped()` 完成的 sender。 |
| `spawn_future` | 先用 `token.wrap(sndr)` 包装，再从显式环境或包装后 sender 的环境取得分配器。共享状态和消费者记录使用该分配器。关联成功后立即启动生产者。放弃未消费的 sender 或销毁尚未启动的已连接操作都会请求生产者停止。回调使用接收者环境中具体的停止令牌类型。 |
| `simple_counting_scope::token::wrap` | 原样转发 sender，不建立关联。需要关联时使用顶层 `associate(sender, token)` 或 `spawn`。 |
| `counting_scope::token::wrap` | 合并作用域和下游的停止令牌。关联仍由顶层算法持有。分别验证两个来源的回调生存期。 |
| 两种作用域的 `join()` | 返回 sender。空作用域内联完成。非空时，`start()` 登记等待者后立即返回，排空后在接收者环境的起始调度器上完成。检查单线程组合和完成回调内销毁操作的情形。 |
| `ensure_started` 和 `start_detached` | 均已从 `<execution>` 回移中移除。使用 `spawn` 将分离操作关联到作用域。无需作用域的分离操作可选用扩展 `forge::start_detached`。 |
| 不可复制的左值 sender | 通过标准接口移交所有权时显式写 `std::move(sndr)`。`forge::async_scope` 的便利形式只在扩展层提供。 |
| `task`、`task_scheduler`、`with_error` | 分别检查帧所有权和分配、环境、起始调度器、停止令牌、终止交付及嵌套等待。已覆盖的组合和编译器差异见[标准 task 的实现边界](execution-conformance-ledger.md#f-task-frame-and-terminal-notes)，原生实现的选择见[探针说明](../native-handoff.md)。回移未发布 `__cpp_lib_task`。 |
| `inplace_stop_callback` | 原位保存回调，构造函数带条件 `noexcept`。注册、注销、重入销毁与来源生存期见[停止回调设计](inplace-stop-callback-design.md)和[协议模型](../../formal/stop_token/README.md)。 |

## 聚焦验证映射

表中 `execution_*` 和 `forge_*` 为 CTest 注册名，单独的 `forge_` 表示测试族前缀。
`gcc-exec`、`tsan`、`asan` 是 `scripts/verify-native.sh` 的验证通道。
COMPLETE/PARTIAL 指[原生库探测夹具](../native-handoff.md)。

| 改动 | 聚焦检查 |
| --- | --- |
| `as_awaitable` 分派 | `execution_wave3`, `execution_fragment_includes_compile`, `execution_api_core_compile`, COMPLETE/PARTIAL 夹具, `gcc-exec`, `asan` |
| `schedule_from` 标记 | `execution_schedule_from`, `execution_wave1`, `execution_adaptors`, `execution_fragment_includes_compile`, COMPLETE/PARTIAL 夹具 |
| `transform_sender` / `apply_sender` | `execution_domain`, `execution_adaptors`, `execution_wave1`, COMPLETE/PARTIAL 夹具, `gcc-exec`, `asan` |
| `spawn` / scope / join | `execution_counting_scope`, `execution_spawn_future`, `execution_api_core_compile`, `gcc-exec`, `tsan`, `asan` |
| 非草案接口迁移 | `execution_wave1`, `execution_wave2`, `execution_api_core_compile`, 受影响的 `forge_` 测试 |
| 移动左值 sender | `execution_adaptors`, `execution_wave1`, `execution_spawn_future`, `forge_async_scope`, `forge_task` |
| 域变换递归 | `execution_domain`, `execution_adaptors`, `execution_wave1`, `gcc-exec` |
| `spawn_future` 的分配器 | `execution_spawn_future`, `gcc-exec`, `tsan`, `asan` |

常规矩阵使用模拟头文件检查原生实现的识别。COMPLETE 夹具必须满足整套探针。
每个 PARTIAL 夹具只提供部分接口，此时回移应整体让位。
以上检查只覆盖探测边界，不能验证真实原生实现中的运行行为。
