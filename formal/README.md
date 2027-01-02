# 协议模型检验

`formal/` 保存 formal-method artifacts，包括 Python explicit-state models，后续也可容纳 TLA+ specifications 或真实代码 harness。这里的检验独立于 `test/`、CMake test build 和 container lanes；有限模型不能替代 C++ 测试、sanitizer 和平台验证。

## 目录与约定

`engine/` 是标准库实现的小型内部搜索工具，提供 BFS、全图 completion reachability、trace、并行 runner、source lock、通用 memory machinery 及 stop/scope 共享库契约。模型目录保存状态与转移、场景、mutant catalog、tier manifests、逐配置 expected records 和 source lock。搜索器不解释协议字段或 step id；memory client 通过约定的 clocks、histories、observed bounds 和 access records 保存同步状态。

Python 模型要求 Python 3.9+，统一提供以下 CLI：

```bash
python3 -B formal/stop_token/check.py --check-source
python3 -B formal/stop_token/check.py --tier quick
python3 -B formal/stop_token/check.py --tier full
python3 -B formal/stop_token/check.py --steps
```

`--check-source` 不探索状态，检查字节级 source digest（仅将 CRLF 转成 LF）、checker digest、expected-data digest 及函数内唯一 fragment；文档审计运行此项。verification floor 默认运行 quick。结果写入 ignored 输出目录，只有显式维护事务可改写 expected 或 lock。

## 模型索引

| 模型 | 范围 | 最近 full check |
|---|---|---|
| [async_semaphore](async_semaphore/README.md) | `forge::async_semaphore` 的加权排队、额度归还、取消与接收器重入 | 2027-01-02：46 配置 |
| [channel](channel/README.md) | `forge::bounded_channel` 在容量 0、1 和 2 下的 FIFO、等待者取消、关闭与回调交付 | 2027-01-02：48 配置 |
| [split](split/README.md) | `forge::split` 的惰性单次执行、const 引用广播、共享所有权与 abandonment | 2026-11-19：903 配置，八个 worker |
| [when_all](when_all/README.md) | child completion credit、结果仲裁、取消与 HB | 2026-11-19：536 配置，四个 worker |
| [run_loop](run_loop/README.md) | mutex/CV queue、execute/count 与 teardown | 2026-11-16：177 配置 |
| [sync_wait](sync_wait/README.md) | result publication、run_loop 契约与 stack teardown | 2026-11-19：82 配置，四个 worker |
| [spawn](spawn/README.md) | detached state 双 reference、allocator/association 顺序、stop registration 与 HB | 2026-11-19：539 配置，四个 worker |
| [associate](associate/README.md) | sender association 转移、conditional holder、receiver 自毁与 HB | 2026-11-16：601 配置 |
| [spawn_future](spawn_future/README.md) | eager producer、single consumer、取消、shared ownership、allocator/association 顺序与 HB | 2026-11-16：1,666 配置 |
| [counting_scope](counting_scope/README.md) | 两种 scope 的 join、scope stop、fused callback 生命周期、HB 与 committed delivery | 2026-11-16：455 配置 |
| [parallel_backend](parallel_backend/README.md) | 默认并行调度器的启动、队列、单项及批量完成模型 | 2026-12-14：20,166 配置 |
| [proxy_stop_adapter](proxy_stop_adapter/README.md) | SPI 的单次惰性 stop 转发、并发查询、注销与 source pin | 2026-11-28：66 配置，两个 worker |
| [task_frame](task_frame/README.md) | `std::execution::task` 的 frame 单一所有权、connect 失败、终止前销毁 frame、receiver 自毁与返回路径 | 2026-11-27：40 配置，四个 worker |
| [stop_token](stop_token/README.md) | inplace_stop_source 锁、回调生命周期、completion wait/notify | 2026-11-16：7,577 配置 |

[source.lock](stop_token/source.lock) 同时保存最近资格运行和上次 full 的日期、配置数、结果摘要及指纹。头文件的每次编辑（包括注释和空白）都要求刷新 lock；source digest 是仅将 CRLF 转成 LF 后的头文件字节的 SHA-256，不删除注释或空白。C++ 变化不需要修改模型时可用 quick 重新确认；纯注释或纯空白改动也可用 quick，assessment 必须明确改动类型并说明模型为何不变。任何 checker 文件（包括 CLI）或 expected 数据变化都要求 full；quick 只可沿用上次 full 锁定的 checker 和 expected-data digests。Python 不变时 full 会重现相同结果，因此 C++ 单独变化的真正保障是 assessment 中的对应关系审查，tier 本身不能证明 fidelity。

默认并行调度器有[专门的再鉴定流程](parallel_backend/REQUALIFICATION.md)。只有 `default_pool.cpp` 的纯注释改动可以走快速档。已检出的子模块也须保持干净，包括清理未跟踪文件。先在已鉴定的提交上检查源码锁，保存完整提交号。编辑后运行 `python3 -B scripts/check-parallel-backend-comments.py --base <commit> --sync-variants`，再去掉 `--sync-variants` 复查。脚本核对原版和每个变体的字面量、预处理指令和记号间隔。补丁整段精确匹配时只调整行号，可免十组配置重放。如需手工变基，每次比较都用 `--rebased ID` 逐个列出修订的补丁，并在各配置重放相应变体及 V00。

证明和必要的重放通过后，运行 quick，附书面评估刷新锁，复查 `--check-source` 并更新证据。在最终提交上再次用原基准提交号执行只读比较。脚本从 Git 读取基准源码和锁，并核对刷新后的锁与证据摘要。无法证明等价、改变实现或改动模型时走完整流程。

## 回放并行后端的执行路径

在仓库根目录生成一份快速档日志，再用[回放工具](../scripts/replay_witness.py)
重放其中保存的公平性见证。让 Python 保持断言开启。

```bash
python3 -B formal/parallel_backend/check.py --check-source
python3 -B formal/parallel_backend/check.py --tier quick
python3 -B scripts/replay_witness.py --tier quick build/formal/parallel_backend/quick/results.jsonl
```

程序检查所选档次的记录是否齐全，核对配置、覆盖信息和预期结果。
对于每条见证，它从初始状态执行已保存的步骤，检查循环是否回到起点。
输出依次统计配置总数、带见证的配置数和重放的路径数。
一项配置可能包含多条路径。经过 `--only` 筛选的不完整日志不能用来回放整个档次。

[完整再鉴定](parallel_backend/REQUALIFICATION.md#5-compare-the-model-and-replay-its-witnesses)
使用同一工具。将[辅助脚本路径](parallel_backend/README.md#witness-replay)
设为 `H="$PWD/scripts/replay_witness.py"`。默认档次为 `full`，沿用该次运行的 `Q` 目录。

```bash
H="$PWD/scripts/replay_witness.py"
python3 -B "$H" "$Q/full-refresh/results.jsonl"
```

回放只核对模型中的选择和结果。排空检查、源码变体重放以及签发日志与证据的对应检查仍按再鉴定流程执行。

## 添加模型

创建独立模型目录及 README，声明边界、内存与库假设、性质、mutants 和 negative controls。Python 模型采用相同 CLI，并提供 configure、initial、key/state、successors、state/terminal violations、blocked/aborted、describe、describe_initial、metrics 与 coverage callbacks（initial rendering 未提供时采用中性默认值）。保持 successor 顺序确定，worker 自行初始化配置；一个 expected record 对应一个完整配置。

镜像仓库代码的任何 artifact 均须提供等价的 drift detection 和 fidelity review 记录；其他形式的模型可采用自己的 runner，无需套用 Python 引擎。加入模型后检查 fail-closed discovery、审计和 floor，并给出可复现命令及资源边界。

constraint matcher 另接受严格括号形式的 concept-id unary fold（`&&` 或 `||`）及 `sizeof...(identifier) > 0`；不接受其他比较、keyword operands 或嵌套表达式。扩展带正负 self-tests，五个既有 headers 的完整 analysis structures 与全部 step resolutions 保持一致。共享 inner script 支持一或两个 stop inputs，原有双 input 行为不变。
