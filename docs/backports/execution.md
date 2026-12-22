# `std::execution` backport 说明

当前为 P2300 senders/receivers 的实用 current-draft subset；精确覆盖与偏差见下文及
[`execution-conformance-ledger.md`](../roadmap/execution-conformance-ledger.md)。

下文执行库段号遵循[台账的引用约定](../roadmap/execution-conformance-ledger.md#引用约定)。
一般以 N5054 定位，已吸收决议新增或重排的子条款按 N5070 定位，另注版本的引用除外。

## 如何使用

包含 `<execution>` 并链接 `forge::std`（需要扩展时使用 `forge::forge`），采用 C++23 或更新模式。

```cpp
#include <execution>
auto work = std::execution::just(21)
    | std::execution::then([](int n) { return n * 2; });
auto result = std::this_thread::sync_wait(std::move(work));
// result holds tuple<int> on value completion.
```

### Pipe 与 sender adaptor closure

公开 `std::execution::sender_adaptor_closure<D>` 按
[`[execution.syn]`](https://eel.is/c++draft/execution.syn) 与
[`[exec.adapt.obj]`](https://eel.is/c++draft/exec.adapt.obj) 提供 CRTP opt-in。
`D` 必须是无 cv/ref 修饰的 class type，实例化 base 时可以尚未完整定义。
在参与 `operator|` 时，`D` 必须完整且公开、无歧义地派生自
`sender_adaptor_closure<D>`；不得同时具有其他 `sender_adaptor_closure<U>`
base，也不得满足 `sender`。仅提供 `operator()` 不构成 opt-in。
按 `[exec.adapt.obj]`，这类操作数的 `operator|` 若选择程序自行定义的重载，行为未定义。

```cpp
struct twice : std::execution::sender_adaptor_closure<twice> {
    template<std::execution::sender S>
    auto operator()(S&& source) const {
        return std::execution::then(std::forward<S>(source),
            [](int value) noexcept { return value * 2; });
    }
};

const twice multiply{};
auto pipeline = multiply | std::execution::then([](int value) { return value + 1; });
auto work = std::execution::just(20) | pipeline;
// sync_wait(std::move(work)) yields 41.
```

`sender | closure` 与 `closure(sender)` 保留相同的参数转发、返回引用类别及条件
`noexcept`，调用可常量求值时也保留 `constexpr`。`c1 | c2` 按原操作数的类别分别
直接初始化两个按值保存的 closure，调用顺序为 `c2(c1(sender))`；创建组合时只检查
保存对象所需的初始化，实际调用时再检查调用表达式。组合对象的 `&`、`const&`、
`&&`、`const&&` 调用分别以相同类别转发保存的对象，遵循
[`[func.require]`](https://eel.is/c++draft/func.require) 的 perfect forwarding call wrapper
规则。组合对象不提供 volatile 调用；自定义 closure 自身若支持 volatile 调用，
仍可按其调用约束直接 pipe。

所有库内 pipeable closures 均使用该公开机制，包括 `on(scheduler, closure)`、
`associate(token)` 和各 bulk closure。`into_variant`、`stopped_as_optional` 和
`affine` 可直接作为 pipe 右操作数。Native `<execution>` 路径使用原生公开类型。

采用公开识别规则后，库 closure 的派生类及 `std::reference_wrapper` 不再仅凭到库
closure 的隐式转换参与 pipe。按 [`[exec.adapt.obj]/2`](https://eel.is/c++draft/exec.adapt.obj#2)，
识别依据是操作数自身去除 cv/ref 后的类型，而非其可转换到的类型；因此
`sender | std::ref(closure)` 和 `sender | std::cref(closure)` 不再有效。
可直接使用 `sender | closure`，或通过 `wrapper.get()` 显式取出被引用的 closure；
`std::ref(closure)(sender)` 与 `std::cref(closure)(sender)` 仍按直接调用的约束工作。
自定义 closure 应直接派生自自身的 `sender_adaptor_closure<D>` specialization，
并满足上述唯一 specialization 要求。

## 特性宏

包含 `<execution>` 后 backport 不定义 `__cpp_lib_senders`，不能据此宣称完整标准实现。
`__cpp_lib_task` 与 `__cpp_lib_parallel_scheduler` 同样不由 Forge 定义。特性宏须保持单调：
`task` 的一切用法都要组合 sender，所以 `__cpp_lib_task` 将来只会与 `__cpp_lib_senders` 一同发布，
不会单独发布；并行调度前端使用独立的 Forge 能力宏。工具链自己定义的这些宏
保持原值，Forge 不改写也不取消定义。

只有 Forge 注入 task backport 且 `__cpp_impl_coroutine >= 201902L` 时，包含 `<execution>` 才会
得到值为 `1` 的能力宏 `FORGE_HAS_STD_TASK`。没有 coroutine 支持，或 Forge 对完整、部分原生实现
让位时，Forge 都不定义它。普通 libc++ 也提供这个宏，但没有原生 execution policy 对象时，
`task_scheduler` 的 as-if-`par` bulk 走串行路径，不调用被包装 scheduler 的 bulk domain 定制。
这个能力宏不代表完整的标准 senders 实现，也不会通过 `<version>` 提供。Forge 不遮蔽 `<version>`。

同时支持原生 task 和 Forge backport 的代码可在包含 `<execution>` 后使用：

```cpp
#include <execution>

#if __cpp_lib_task >= 202506L || FORGE_HAS_STD_TASK
// 可以使用 std::execution::task。
#endif
```

## Native 让位

统一策略见 [native handoff](../native-handoff.md)。`FORGE_FORCE_SENDERS_BACKPORT` 只用于诊断，具有 ODR 风险。
`task`、`task_scheduler`、`with_error`、`parallel_scheduler` 及其 replacement 接口与 sender core
属于同一个注入单元，按保守策略一起让位：工具链只要暴露其中任何一个名字或特性宏，Forge 就不
注入 `<execution>`；原生 core 完整而缺少 task 时，Forge 不在原生 core 上补 task。各种情形的
选择见 [task cohort 的让位](../native-handoff.md#execution-的-task-cohort)。

完整探针在常量求值中检查固定签名和依赖环境的签名。若原生实现只声明
`get_completion_signatures`、`dependent_sender` 或 `dependent_sender_error` 中的一个，
也按部分原生让位。

## 覆盖范围

### 已实现

- Sender 工厂：`just`、`just_error`、`just_stopped`、`read_env`
- 适配器：`then`、`upon_error`、`upon_stopped`、`let_value`、`let_error`、
  `let_stopped`、`write_env`、`unstoppable`
- 调度器适配器：`starts_on`、`continues_on`、`on`、`affine`、`bulk` /
  `bulk_chunked` / `bulk_unchunked`（串行 subset）
- Forge 扩展：`forge::transfer_just` 及串行 `forge::bulk*`（后者需要原生 execution policy 对象）
- 组合器：`into_variant`、`when_all`（至少一个 child sender；每个 child 至多一个 value completion signature、外层取消传播）、
  `when_all_with_variant`、`associate`、`spawn`、`spawn_future`。
  `when_all_with_variant` 直接组合 `when_all` 与 `into_variant`，没有独立的外层定制入口。
  子项仅支持右值连接时，使用 `connect(std::move(group), receiver)` 消费具名组合。
- 消费者：`sync_wait`（Mandate 要求在其 run_loop 环境中恰好有一个 value completion
  signature。结果类型按该环境推导，该 env 暴露
  `get_scheduler` / `get_start_scheduler` / `get_delegation_scheduler`）、
  `sync_wait_with_variant`（适配一个或多个 value completion signatures，均通过 `std::this_thread`）
- Stopped 工具：`stopped_as_optional`、`stopped_as_error`
  `stopped_as_optional` 要求恰好一个非 `void` value completion signature；单一签名
  的多个参数形成 `optional<tuple<...>>`。无 value、零参数 value 或多个 value 候选
  不满足该约束。当前实现将 shape 验证延迟到实际环境下的 completion-signature
  查询或 `connect`；创建 adaptor 时不猜测 `empty_env`。这是一项已接受的 creation
  Mandate 延迟偏差。创建该 adaptor 时尚未使用通用 `make-sender` 的分类规则。
  例如 `auto s = stopped_as_optional(child);`，对 `s`、`std::as_const(s)` 和
  `std::move(s)` 分别按 `Child&`、`const Child&` 和 `Child` 的签名选取值类型 `V`。
  连接时从对应类别复制或移动 child，再以右值连接副本。因此选出的 `V`
  必须能用副本实际发送的参数构造。构造可能抛出时，签名包含
  `set_error_t(std::exception_ptr)`。停止则交付空的 `optional<V>`。
  `stopped_as_error` 从外层相应类别构造 child 和错误值，仍按右值连接 child 副本。
  两种适配器都要求能从相应类别隐式复制成员。若成员只能用 `T(T&)` 复制，
  可变左值路径仍然可用，前提是外层本身也能复制。省略 `T(const T&)`
  和显式将其声明为删除会影响外层隐式复制构造函数的签名。若成员删除了
  `T(T&)`，但可从 const 左值隐式复制，可用 `std::as_const(s)` 明确选择该路径。
- 调度器：`inline_scheduler`、`run_loop`（mutex+cv，跨工具链可移植）
- Stop tokens：`inplace_stop_source/token/callback`、`never_stop_token`、stoppable concepts
- Allocator 查询：`std::get_allocator`、`std::get_scheduler_allocator`
- 普通 awaitable 可满足 `sender`：优先 sender marker，保留 `enable_sender` specialization；
  签名查询在静态成员均不可用时从 await-result 合成完成签名，
  始终包含 `set_error_t(exception_ptr)` 与 `set_stopped_t()`。无环境查询不使用 promise
  的 `await_transform`；有环境时使用只用于类型计算的 promise。
- Coroutine 桥：`as_awaitable`、`with_awaitable_senders`（需要 C++20 coroutines；
  按 current WD 形状，单一 value completion 的零/一/多值分别产生
  `void` / `T` / `tuple<...>`，多组 value completion alternatives 不满足
  awaitable 约束）；mixin 会保留普通 awaitable，并按 current WD
  提供 continuation / stopped 传播接口。`as_awaitable` 按 direct/transformed
  `as_awaitable` member、普通 awaiter（含 member/free `operator co_await`）、
  sender bridge 和 identity fallback 的顺序分派
- 基础设施包括 `get_completion_signatures`、`completion_signatures_of_t`、`sender_in`、
  `dependent_sender`、`dependent_sender_error`、`value_types_of_t`、`error_types_of_t`、
  `sends_stopped`、`enable_sender`、`std::forwarding_query`、
  `get_start_scheduler`、`get_delegation_scheduler`、`get_forward_progress_guarantee`、
  `get_completion_scheduler`、`get_completion_domain`、`get_await_completion_adaptor`、
  CPO 分发基础设施。各 adaptor 内部有私有 completion-signature transform helper，
  但当前不暴露 public `transform_completion_signatures` 名字
- 域调度：`default_domain`、`get_domain` CPO、receiver-env start-domain 选取、
  sender-env completion-domain 选取、public recursive `transform_sender`、
  domain-first/tag-fallback `apply_sender`
- Async scope subset：`simple_counting_scope`、`counting_scope`（独立 stop-aware scope）

### 按类型查询完成签名

`std::execution::get_completion_signatures<S, Env...>()` 是 `consteval` 函数模板。
查询只需要类型，无须构造 sender 或环境。要判断某个组合能否在常量求值中给出签名，
先检查 `sender_in`。只看函数的返回类型无法验证这一点。

```cpp
#include <execution>
namespace ex = std::execution;

using S = decltype(ex::just(42));
static_assert(ex::sender_in<S>);
constexpr auto signatures = ex::get_completion_signatures<S>();
using in_empty_env = ex::completion_signatures_of_t<S, ex::env<>>;

using Read = decltype(ex::read_env(ex::get_scheduler));
static_assert(ex::dependent_sender<Read>);
static_assert(!ex::sender_in<Read>);
using Context = decltype(ex::env{ex::prop{ex::get_scheduler, ex::inline_scheduler{}}});
static_assert(ex::sender_in<Read, Context>);
```

省略环境时，`Self` 是原样的 `S`，保留 `S&`、`S&&` 等区别，不做 domain 变换。
部分适配器（如 `let_value`）仍在成员模板内部把缺省的环境参数设为 `env<>`。
显式提供一个 `Env` 时，包括 `env<>`，`Self` 取
`decltype(transform_sender(std::declval<S>(), std::declval<Env>()))`。
环境模板实参始终保持原样。`value_types_of_t`、`error_types_of_t` 和
`sends_stopped` 的默认环境仍是 `env<>`。

自定义 sender 在 `std::remove_reference_t<Self>` 上提供静态成员模板。
环境无关时可写 `template<class Self> static consteval auto get_completion_signatures()`，
依赖环境时可写 `template<class Self, class Env> static constexpr auto get_completion_signatures()`，
并用约束限定支持的环境。有环境时先找 `<Self, Env>`，找不到再找 `<Self>`。
没有匹配的静态成员时才尝试从 awaitable 合成签名。选中的成员必须能在常量求值中
返回有效的 `completion_signatures`，其结果无效时不会再试下一种形式。

对满足 `sender<S>` 的类型，无环境查询既找不到成员又不能合成签名时，`dependent_sender<S>` 为真。
支持常量求值异常的工具链还能识别自定义成员主动抛出的 `dependent_sender_error`，
包括 `auto` 返回类型的无环境分支只抛出该异常、因而推导为 `void` 的情形。
查询会先调用成员，即使结果类型无效，成员抛出的异常也会原样传播。
缺少常量求值异常支持时，回移只能识别前一种缺少无环境查询的情形。
`dependent_sender<S>` 不保证在任意环境都能得到签名。
[迁移表](#已移除扩展与迁移)给出了旧调用和旧成员的替换方式。

## 限制与偏差

### 当前限制

- 支持的 public include 是 `<execution>`，并应通过 `forge::std` / `forge::forge`
  target 消费。`backport/cpp26/execution/*.hpp` 是实现 fragment，不是独立公共入口；
  直接 include fragment（尤其先于平台 `<execution>`）不受支持，可能绕过 wrapper
  prelude / feature decisions，并在 libc++ inline namespace 或
  `FORGE_NATIVE_EXECUTION_POLICY_OBJECTS` 等配置上形成跨 TU 不一致。
- 工作草案 MANDATE-NOTHROW 与 [exec.recv.concepts] 要求完成函数
  `set_value`、`set_error`、`set_stopped` 不抛异常，receiver 可不抛异常地移动。
  这些是标准要求；配置期负面编译探测固定这些规则。
- `inplace_stop_callback` 的 intrusive registration 零分配，constructor 遵循条件
  `noexcept(is_nothrow_constructible_v<CallbackFn, Initializer>)`，只有 callback 初始化
  可以抛出异常。callback 可自毁或注销 pending sibling；另一线程注销执行中的 callback
  会等待 invocation 返回。source 必须活过全部注册和 `request_stop()`，包括 callback
  返回后的 source 访问。协议见
  [`inplace-stop-callback-design.md`](../roadmap/inplace-stop-callback-design.md)。
- 回移的 `std::stoppable_token<Token>` 先检查 `callback_type` 模板是否存在，随后检查
  `stop_requested()` 和 `stop_possible()` 均不抛异常且返回 `bool`，以及拷贝和移动构造均不抛异常。
  最后检查 `std::copyable<Token>` 和 `std::equality_comparable<Token>`。
  概念检查不会用假定的回调类型实例化 `callback_type`。
- `std::unstoppable_token` 保留对静态 `constexpr stop_possible()` 返回 `false` 的判断，
  并在 GCC ≥ 16、AppleClang ≥ 21 和 MSVC ≥ 19.52（不含 clang-cl）上启用实测通过的
  [`[stoptoken.concepts]`](https://eel.is/c++draft/stoptoken.concepts#4) 草案判断。它在未知的
  const token 上测试 `stop_possible()`，也接受不读取对象状态、恒为 `false` 的非静态
  `constexpr` observer。Clang 19 会在定义处报错，因此它和未经验证的编译器只使用静态判断；同样宣称 GNU 或 MSVC 宏的其他前端（NVCC、EDG 系、Intel classic、NVHPC）也按未验证处理。
  不会用默认构造的 token 推断类型是否可停止。标准库提供
  `__cpp_lib_inplace_stop_token >= 202400L` 时，使用其原生 concept。proxy 内部的分类仍只使用静态判断。
- Library-provided sender 的 `connect_t` 提供 rvalue 移动路径和要求 sender 可复制的 lvalue 路径。
  `then`、`upon_*`、`bulk_chunked`、`bulk_unchunked`、`into_variant`、`write_env` 与 `schedule_from` 的 const-lvalue
  连接直接将 child 作为 const lvalue 连接，不预先复制整个 child；data 按对应类别构造，
  有 allocator 时在 child 自身的 get-state 内重建。普通 `bulk` 的默认 lowering 例外：
  左值或 const 右值先复制 child，再将副本作为右值连接。non-copyable lvalue sender 需要显式
  `std::move(sndr)`，以保持 native C++26 handoff 时的源码形态一致；const non-copyable lvalue 不可连接。
  `connect` 对自定义 source 也检查原表达式类别是否满足 `sender`。即使自定义成员能借用
  对象，immovable source 和不可复制的左值也不能经 CPO 连接。
- Execution domain 支持仍是 draft 子集：`connect_t` 已按 receiver env 选取 start
  domain，并按 sender env 选取 completion domain。`transform_sender(sender, env)`、
  `connect` 和带环境的完成签名查询都先递归应用 completion domain，再应用 start domain。`default_domain` 优先调用 sender tag
  的 tagged transform，`apply_sender` 优先调用显式 domain customization，再回退到
  algorithm tag customization。自定义 domain 在 completion 与 start 两阶段均使用
  `transform_sender(tag, sndr, env)`。Scheduler-derived start domain 由
  `get_completion_domain<set_value_t>` 选择，缺失时使用相应的默认规则。
  `get_domain` 与 `get_completion_domain` 按成员查询及各自的默认规则选择 domain 类型，
  结果由该类型的默认构造产生。FWD-ENV 先遵守 forwarding member 的结果，无此成员时
  `forwarding_query_t` 派生类型直接分类为可转发。所有 FWD-ENV 视图（adaptor 的 child
  receiver environment、signature 输入与 sender attributes）按 query 表达式的 cv/ref
  检查分类结果，并以相同的 cv/ref 把 query 转交给环境，环境本身以 const 左值查询；读取恒定对象状态的
  constexpr 分类成员在带相同 cv/ref 的值初始化实例上求值。
  详细边界见[环境查询分类](../roadmap/execution-conformance-ledger.md#实际-query-分类)。
- `connect(sndr, rcvr)` 以原 receiver 表达式的类别取得环境，`env_of_t<R>` 是
  `decltype(get_env(std::declval<R>()))`。即使使用默认 domain，连接也要查询环境并变换
  sender。默认变换在没有标签定制时借用左值，每一阶段均可物化右值，`noexcept` 计入实际变换和所选连接。
  返回 `volatile E&&` 的环境无法绑定变换所需的 `const Env&`。另一种情形是 receiver
  本身为 volatile 右值，此时 `get_env` 直接给出 `env<>`，同一对象作为左值时仍可调用
  `const volatile` 成员。定制变换终止于 xvalue 时，回移会在释放中间对象前按值保存结果。
  这可能改变 `Self` 和移动次数，见[签名与连接偏差](../roadmap/execution-conformance-ledger.md#cc1-residuals)。
- 变换后的 sender 优先使用成员 `connect`，否则尝试协程连接。成员结果保留精确类型，
  求值时要求它满足 `operation_state`，包括拒绝引用结果。两条路径都按原 sender 与
  `env_of_t<R>` 检查 `sender_in`，并要求 receiver 接收声明的每一种完成。
  `connect_result_t`、`noexcept(connect(...))` 或 `requires` 只查询表达式，
  不会触发连接函数体中的这些断言。成员自身的约束仍会参与检查。
  协程路径还要能按值传入变换后的 sender 与 receiver。检测这条路径时，按顺序检查
  receiver 能否接收值、`std::exception_ptr` 和停止信号，遇到第一个不匹配的签名即停止。
- `bulk` / `bulk_unchunked` / `bulk_chunked` 只在原生 `<execution>` 提供 policy 对象时
  声明 current-WD 的 policy 重载。仅有头文件或 policy trait 不足以开启重载。
  Backport wrapper 按翻译单元读取 libc++ 的 PSTL 配置或 libstdc++ / MSVC STL 的
  `__cpp_lib_execution`，并单独检测 C++20 的 `unseq`。Forge 不定义 policy 或标准 feature-test macro。
  普通 libc++ 未提供这些对象时，传入 policy 的 bulk 调用不可用。实验模式需要在编译和链接
  时使用 `-fexperimental-library`，共享 policy 相关 inline 代码的翻译单元必须使用一致配置。
  libc++ 16 及更早一律视为没有 policy 对象（下限）。libc++ 17、18 与 20 及以上的判定取自
  各版本头文件的条件，尚未经验证 lane 运行（derived, not exercised）；libc++ 19、Zig 自带的
  libc++ 和 Apple 的 libc++ 经过运行。
  当前实现为串行 subset。默认 value transform 将普通 `bulk` 降级为 `bulk_chunked`；
  wrapper 以非 const 左值调用原 callable，传入 prvalue `Shape` index 与左值 datums。
  `noexcept` 也按实际的 prvalue index 判定。若自定义 domain 保留 `bulk_t` 不变，
  未降级的 sender 只转发 child 的 completion，不执行循环。
  省略环境查询普通 `bulk` 的完成签名时，保留子项的签名。如果某种值能传给逐项回调且
  调用可能抛出，还会包含 `set_error_t(std::exception_ptr)`。此时尚未检查回调能否接受
  每种输入。要判断实际接收环境中选中的路径，请用 `sender_in<S, Env>`。
  `bulk` 与 `bulk_unchunked` 在完成线程逐 index 调用；`bulk_chunked` 对正数 shape 调用一个
  `[0, shape)` chunk。零或负数 shape 不调用 callback。串行路径使用 `Shape` 算术，
  不转换为 `size_t`，policy 不引入并行执行。`bool` 满足 integral 约束且可供 chunked 使用，
  但默认逐 index 路径递增 `bool` 时不成立，不保证在某一阶段诊断。
- Policy 类型是否可复制未规定。libc++ 实验模式中的 policy 对象不可复制，因而
  `bulk(sndr, std::execution::par, 4, f)` 可以使用，但
  `sndr | bulk(std::execution::par, 4, f)` 无法按 [exec.adapt.obj](https://eel.is/c++draft/exec.adapt.obj)
  decay-copy 绑定的 policy。`bulk_chunked` 和 `bulk_unchunked` 同理。需要可移植的
  policy 调用时使用直接形式。
- `on` 当前是 current-WD 的实用 subset：`on(scheduler, sender)` 通过 receiver env 中的
  `get_start_scheduler` 返回原调度器；`on(sender, scheduler, closure)` 在 signatures 与
  connect 中均以 `get_completion_scheduler<set_value_t>(get_env(child), get_env(rcvr))`
  选择原调度器，传入 receiver environment 本身，再通过
  `continues_on(closure(continues_on(child, sch)), orig_sch)` 返回原
  value-completion scheduler。
- `continues_on` 保留 predecessor 的全部 value completion shapes，并将 value / error
  datums decay-copy 到去重的 tagged tuple `variant`。只有某个 datum 的 decay-copy
  可能抛出时才额外声明 `set_error_t(std::exception_ptr)`；scheduler sender 声明的 error
  和 stopped completions 也会加入结果 signatures。scheduler operation 在 `connect`
  阶段构造，连接失败直接从 `connect` 抛出；decay-copy 失败则缓存 `exception_ptr`，
  仍经过 scheduler hop 后交付，scheduler 的 error / stopped 优先于缓存结果。
  `affine(sender)` / `sender | affine` 从 receiver environment 的 `get_start_scheduler`
  取得目标 scheduler，通过 unstoppable schedule sender 复用同一 transfer 路径，
  因而也保留多种 value shapes，并采用相同的条件 `exception_ptr` 规则。
  `affine` 要求 receiver 的 start scheduler 在该环境满足 infallible-scheduler；即使 child
  提供 `.affine()` 也执行此检查。有效时优先调用按 child 值类别选择的 `.affine()`，否则
  才插入 hop；unstoppable scheduler wrapper 原样转发 scheduler 的所有 query。
  [`continues_on`](https://eel.is/c++draft/exec.continues.on) 先保存源结果，再提交交付操作。
  保存失败产生的 `exception_ptr` 同样经过这次调度。调度本身也可能报错或停止。
  同一通道可从两处完成时合并域，只有能确认实际资源时才给出调度器。
  无环境的公开查询需要不依赖特定环境的依据，例如 `run_loop` 始终在队列上交付值。
  有环境的目标域查询、内部接收者和签名推导使用
  [`FWD-ENV`](https://eel.is/c++draft/exec.snd.expos) 的过滤视图。视图是指针，不持有环境：
  receiver 的按值环境在 adaptor 的 operation state 中物化一次，视图及其副本在该 operation
  存活期间有效，指向环境内部的查询结果同样有效；借用环境保留引用。
  所有转发视图都以 const 左值查询环境。转发原始成员时不保留 receiver environment 自身的
  值类别，与 `[exec.let]/8.2`、`[exec.snd.expos]/4` 有差异。
  过滤视图的具体类型无需等于原环境类型，forwarding query 的引用返回类型与对象身份保持不变。
- 查询完成位置时，先区分值、错误和停止，再传入实际接收环境。
  `just` 系列和 `read_env` 在当前执行点完成。`then`、`upon_*` 和批量操作按实际重载计算
  可能抛出的路径，`into_variant` 和 `stopped_as_optional` 还计入结果构造。
  `write_env` 先应用覆盖环境。多个来源即使使用同型调度器，也可能对应两个队列。
  域按来源去重后取 `COMMON-DOMAIN`。有环境时，来源缺少域的可达通道采用
  `indeterminate_domain<>`。省略环境和传入 `env<>{}` 有不同含义。
  例如，设 `namespace ex = std::execution`，原来对闭包形式的 `on` 使用
  `ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(s))`，
  现在使用 `ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(s), env)`。
  应先用 `requires` 检查该表达式。若无法确定唯一调度器，可以单独查询相应的完成域。
  [台账](../roadmap/execution-conformance-ledger.md#完成位置的实现边界)列出各类查询的限制。
- `associate` 在 `connect` 阶段构造 child operation，失败由 `connect` 抛出。
  `starts_on` 则在目标 scheduler hop 成功后才移动、连接并启动 child；child 的移动或
  late-connect 失败在目标 agent 上报告 `set_error(std::exception_ptr)`。scheduler 自身的
  连接失败仍可从 outer `connect` 抛出。只有 lowering 中的参数保存、函数调用或 child
  连接可能抛出时才声明 `exception_ptr`；移动函数的 `noexcept` 按整个 starts_on sender
  （包括 scheduler）计算，遵循 `[exec.starts.on]/4`。
  `starts_on` 采用 `let_value(continues_on(just(), sch), ...)` 的 child environment。
  从 predecessor attributes 和 receiver 的 FWD-ENV 选出的 completion scheduler 提供
  值类型的 `get_start_scheduler` 和直接 `get_domain`。其余 query（含 `get_scheduler`）
  遵循下面的 `let_*` 规则。
- [`let_value`、`let_error`、`let_stopped`](https://eel.is/c++draft/exec.let) 的 child
  environment 按对应 completion tag 依次选择：从 predecessor attributes 与 receiver 的
  `FWD-ENV` 查询 completion scheduler，并构造 `SCHED-ENV`；若该查询不可用，则以相同的
  attributes 和 `FWD-ENV` 查询 completion domain；两者均不可用时使用空环境。
  带环境参数的 scheduler 查询优先，只有 unary 查询的 attributes 仍通过 CPO 的
  `TRY-QUERY` 回退提供 scheduler。选中的 scheduler 按值保存，并作为 child 的
  `get_start_scheduler` 纯右值答案（无条件 `noexcept`，scheduler 复制按 `[exec.sched]/3`
  不以异常退出）；直接 `get_domain` 在保存的 scheduler 的 const 左值上查询，指向
  scheduler 内部的答案在该环境存活期间有效；因此 inline schedule predecessor 使用 receiver 环境中的
  scheduler，run-loop predecessor 则保留其所属 loop 的 scheduler。receiver env 缺少
  `get_scheduler` 时，inline predecessor 选择 inline scheduler。Child 查询优先访问选中的
  环境。按 `[exec.let]/9.4` 检查 successor 是否满足 `sender_in` 时，通过 `FWD-ENV`
  按 query 表达式的 cv/ref 分类，operand 是 `declval<Env>()`。`let` 和 `starts_on` 声明的 completion signatures
  则取自 `/8.2` 的连接环境。该环境对 query 类型应用 `forwarding-query` concept
  （`forwarding_query(Q{})` 良构但非常量时为 ill-formed），随后以 const 左值查询
  `get_env(rcvr)` 的结果。
  两个环境的类型只取决于所选环境和去除引用与 const 的 receiver environment 类型，与 receiver
  类型及环境是否被借用无关。转发视图保留 volatile 左值环境的限定，
  静态签名使用传入的确切环境类型。
  `get_scheduler` 由 receiver environment 提供，选中的 completion scheduler 通过
  `get_start_scheduler` 提供。
- `on(scheduler, sender)` 回到外层的 `get_start_scheduler`，闭包形式回到子发送者的值完成调度器。
  两种形式均按最后一次调度报告完成位置。转发视图的类型只取决于去除引用与 const 的环境类型，
  对非 volatile 的环境，签名推导与连接因此看到同一个环境视图类型。
  `on(sndr, sch, closure)` 和绑定形式的 closure 实参须满足 pipeable closure 约束。
- `schedule_from` 是 current-WD 的单参数 departure marker sender，普通 child attributes 与 child
  receiver environment 均经 FWD-ENV；借用查询的引用身份不变。`continues_on`
  通过它让 source completion domain 定制离开当前 execution resource 的方式。
  `transform_env` 已不在当前 working draft surface，因此本 backport 不暴露该旧拼写。
- `std::execution::task`、`task_scheduler` 和 `with_error` 可用于普通调度、组合等待和跨线程恢复。
  回移层未定义 `__cpp_lib_task`。帧分配、启动调度器、停止令牌及等待路径的支持范围见
  [conformance ledger](../roadmap/execution-conformance-ledger.md#f-task-frame-and-terminal-notes)。
  `forge::task` 与 `forge::io::io_task` 是不同契约的 Forge extensions，与这组标准类型
  相互独立。标准 `task` 有四条设计约束，它们来自草案本身（[P4007R3](https://wg21.link/P4007R3)
  §3），不是 Forge 偏差：
  - coroutine 调用在 receiver 连接之前选定 frame allocator；
  - receiver 环境的 allocator 可以传到子任务的环境，但每次嵌套的 coroutine 调用各自选定
    frame allocator；
  - 成功用 `co_return`，带类型的错误用 `co_yield with_error{e}`，该 yield 之后的代码不执行；
  - `start` 与完成函数返回 `void`，一般的 sender 组合没有栈深度上界。
  `co_yield with_error{e}` 的 payload 在 frame 销毁前多移动一次（Forge 记录的选择），因此
  payload 必须可移动构造；到目标错误类型的转换在 frame 销毁之后进行，转换抛出时走
  `exception_ptr` 通道，`error_types` 未列出该通道则调用 `terminate`。
  start scheduler 的选中表达式按草案原样求值：prvalue 查询结果直接初始化构造函数参数，没有
  额外的拷贝或移动。精确匹配、`S(s, a)`、`S(s)`、`S(a)` 都把 `get_env(rcvr)` 保留到
  operation 析构，因此引用到环境内部的查询结果在整个异步生命周期内有效；SCHED 构造在已连接的
  operation 内而不是 coroutine frame 内，先于环境析构、晚于 frame 销毁后的错误转换。
  引用类型的 `start_scheduler_type` 被 `static_assert` 拒绝（比草案更严格的偏差）：按字面
  理解，SCHED 会是由选中表达式初始化的引用，prvalue 结果时即悬垂，而何时可以安全地保留引用
  没有通用判据；因此 SCHED 始终是 `start_scheduler_type` 类型的对象，该类型必须是对象类型。
  保留对 prvalue 构造实参的引用的 scheduler 不在契约之内。
  stop token 按草案字面比较 `get_stop_token(get_env(rcvr))` 的表达式类型（含引用）：类型完全
  相同时直接返回 receiver 的 token，不创建任何对象。`prop` 以引用返回 token，因此即使 token
  类型相同也算不匹配。不匹配时，上游类型满足 `unstoppable_token`（receiver 没有 stop token
  查询即属此类）就静态判定为不可能 stop；否则在第一次查询时读取一次 receiver 的 token 并调用
  一次 `stop_possible()`。结果为 true 时惰性创建一个 operation 持有的 source、签发一个 token
  并注册一个转发 `request_stop` 的上游回调；之后每次查询返回同一个已提交答案的拷贝，用户
  自定义 token 的拷贝由 L0 mutex 串行化。转发回调与 operation 共享的 source 单元在
  `connect` 时用 `std::allocator` 分配，不论 token 是否被查询，`connect` 可能因此抛出
  `bad_alloc`；source 本身在 `noexcept` 的查询内构造，source 构造函数、`get_token()` 或回调
  构造函数在那里抛出会调用 `terminate`。转换要求 `stop_source_type()` 得到一个全新的可请求
  状态：查询检查新 source 的两个 observer，不满足时调用 `terminate`；状态与其他 source 相互
  独立是对自定义 source 的语义前提，observer 无法验证。尚未被上游选中的转发回调在任务完成
  时被移除，不再调用。
  上游不可能 stop 时依次取：receiver 自己的 token（类型恰为 task 的 token 类型时）、
  `inplace_stop_token()`（task 的 token 类型为该类型时），然后依次检查候选并以 token 的两个
  observer 实际验证：token 类型的默认值、`Src(nostopstate)`、`Src()`。第一个既不 possible
  也未 requested 的候选即为答案；都没有时，使用 operation 自己构造的第一个 possible 且未
  requested 的 source（已记录的偏差 ST-07.2）；没有任何可用候选时调用 `terminate`。从不伪造
  请求。未被选中的候选先释放 token 再释放 source。
  `stop_token_type` 必须是对象类型：右值 `get_token()` 返回引用的 source 被 `static_assert`
  拒绝（比草案更严格的偏差）；以引用返回上游 token（如 `prop`）不受影响。
  以下五项限制不影响标准 source/token 组合。
  - source 的左值与右值 `get_token()` 必须返回同一 token 类型，否则不匹配路径以
    `static_assert` 拒绝（ST-07.3）；
  - 需要应用自定义实参才能构造的 disengaged 表示不可达，不计入“可表示”（ST-07.4）；
  - 类型派生自或可转换为 task token 类型的上游 token 不做转换（ST-07.4）；
  - 作为 ST-07.2 答案的 engaged source 必须在其整个可观察生命周期内独立于其他 owner
    （ST-07.5）；
  - token 类型的默认值仅在其默认构造函数为 `noexcept` 时才是候选（ST-07.6）。
- `connect` 的 awaitable fallback 保存 sender 与 receiver 到全局分配的 coroutine frame，
  operation 的 noexcept move 转移 handle 并清空源对象，析构仅销毁非空 frame，
  `start` 恢复 frame。此连接路径可能抛出分配或参数构造异常，
  不使用 receiver allocator；各完成函数都在 frame 已挂起后的 `await_suspend` 内调用，
  receiver 可以在 value、error 或 stopped completion 内销毁 operation。Awaitable 即使
  `await_resume` 不抛异常也声明 `exception_ptr`，因此标准 `spawn` 拒绝它；可用
  `spawn_future` 或 Forge scope 消费。
  内部 completion awaiter 是函数局部类；receiver / value / error 类型的 namespace
  不参与该 await expression 的 ADL，用户 `operator co_await` 不会接管完成路径。
- `as_awaitable` 的 direct member 结果须满足该 promise 的 awaitable Mandate；transformed /
  adapted member 的 `noexcept` 来自实际 transform、adaptor 和 member 表达式。
  Sender bridge 在 awaitable receiver 的实际环境检查 completion signatures：没有
  `unhandled_stopped` 的 promise 仅能等待不会发送 stopped 的 prepared sender，
  不再以私有异常恢复 coroutine。`with_awaitable_senders` 限制为无 cv/ref 的 class type，
  continuation 只要存在 `unhandled_stopped()` 就安装 forwarding handler，错误返回类型
  不会静默退回 terminate handler。
- GET-AWAITER 使用受约束的 member / ADL call probes；member 与 ADL 的候选都可调用时，
  模拟一律按歧义处理，即使语言的 overload resolution 能选出一个最佳候选。
  `as_awaitable` 的普通 awaiter 分支使用同一探测且不执行 promise 的 `await_transform`；
  若该类型也满足 sender bridge 的条件，就会进入 sender bridge。
  final promise 的不可调用 overloaded / template `await_transform` 也无法完整反射。
  deleted、inaccessible 或 ambiguous 的 `operator co_await` call probe 失败时视作缺失：
  若该类型另有有效 awaiter 方法，它仍可满足 `sender`，但实际 await 或 connect 时
  program 为 ill-formed。无法在形成 await expression 前将这些情况与仅值类别不匹配
  区分；保留这个 emulation 边界，避免拒绝 WD-valid awaiters。
- Sender bridge 的 receiver 暴露 promise environment 本身；WD 只规定 forwarding queries
  的行为，没有禁止其他查询，这项 latitude 保留。桥接继续在 `await_suspend` 中 connect，
  用同线程 deferral 与 symmetric transfer 保持 stack safety。
  Transformed/adapted member 与 sender bridge 都按原 sender 表达式类别检查 value
  signatures。即使参数经 decay 后得到同一类型，两种 value signatures 仍是两个 alternatives。
  sender bridge 根据原表达式选择，并按变换和适配后的 sender 的实际值类别
  计算结果类型：无 value 或唯一零参数 value 返回 `void`，唯一单参数 value 返回
  decayed 类型，唯一多参数 value 返回 decayed `tuple<...>`。
  LWG 4547 后，桥接借用符合条件的 prepared 左值，不复制或移动 sender，并以左值连接。
  桥接保留准备链的临时对象，模拟 WD 完整表达式的生命周期。借用外部对象时，调用方须保证
  它活到 awaitable 及其 operation 销毁为止，按值返回的 prepared sender 借用外部对象时也一样。
  若 prepared sender 按其表达式类别声明多种 value signatures，则回退到原表达式；
  若原表达式符合桥接条件而 prepared 左值不能连接（例如 move-only sender 的左值），
  则拒绝桥接，不回退到原表达式。
- Forge `async_scope::spawn`、`resource_context::spawn`、`start_detached`、`any_sender_of`、
  `forge::split`、`sync_wait` 与 `io::await_sender` 接受满足各自环境和 value-shape 契约的 awaitable。
  Scope / IO 入口按实际 stop-token 环境检查；`any_sender_of` 仍要求相同 wait 结果，
  copyable source 仍按 lvalue 借用，只有 rvalue `operator co_await` 的 copyable 类型因此被约束拒绝。
  `erased_sender` 也要求 source signatures 是声明 closed set 的子集；`wait_result` /
  `wait_result_of` 保留其实际带 inplace stop token 的 wait 环境约束。
- `ensure_started` / `start_detached` 不再由 `<execution>` backport 暴露；这两个名字不是
  当前 working draft `[exec]` surface。需要 fire-and-forget 时，standard-shaped code 应
  使用 scope-token based `spawn(sender, token[, env])`；Forge runtime extension 侧保留
  `forge::start_detached(sender)`。
- `sync_wait` 会把 `set_error(std::exception_ptr)` 原样 rethrow，把
  `set_error(std::error_code)` 映射为保留原 code 的 `std::system_error`；其他 typed error
  会先包装进 `std::exception_ptr` 再 rethrow，因此调用方需要按原 error 类型捕获。若需要同步消费
  value / stopped / closed-set typed error 而不抛异常，使用 Forge 扩展层的
  `forge::wait_result(sender)`。
- 两种 wait 的分派取决于原 sender 的值完成域。无域 sender 和标准 task 的兼容性见
  [Wait portability](#wait-portability)。
- `spawn_future` 当前返回 move-only single-consumer future sender；其 shared-state 和
  consumer record 分配会使用 `env` 中的 `get_allocator`。下游 stop-token callback
  直接按 receiver env 返回的具体 token 类型注册，不要求 native execution 提供额外的
  erased-token vocabulary。Forge runtime 自己的类型擦除取舍见
  [`execution-stop-token-allocator-design.md`](../roadmap/execution-stop-token-allocator-design.md)。
  丢弃未消费的 future sender，或销毁尚未 `start()` 的 connected consumer operation，
  都会请求停止 eager producer 并最终释放 scope association。Child 的 value/error
  completion 会先存为 decay-copy，再以 rvalue 交给 future receiver；future 公开的
  completion signatures 也使用这些 decayed types，不保留 child 的引用类别。
  Consumer record 在 future sender 的 `connect()` 中分配，因此 `connect()` 可以因
  allocator 或 receiver construction 失败而抛出；不要把该 backport 路径放进假设
  `connect()` 无条件 `noexcept` 的代码。Connected consumer 与 shared state 在 active
  期间有短暂的双向 strong ownership，terminal completion、未启动 operation 析构和
  abandon 路径负责切断该关系；不要绕过这些公开 ownership 路径手工拆状态。
  [spawn_future 协议模型](../../formal/spawn_future/README.md) 在有限边界内检验完成、取消、共享所有权及 association 释放顺序。
- Scope-token surface 已改为 current-WD-shaped：
  `simple_counting_scope::token::wrap(sender)` 是 identity forwarding，
  `counting_scope::token::wrap(sender)` 会给 child env 暴露一个 fused stop token：
  scope stop 和下游 receiver/env stop 任一请求都会让 child 观察到 stop。scope
  association 由 top-level `associate(sender, token)`、`spawn(sender, token[, env])`
  和 `spawn_future(sender, token[, env])` 持有。`spawn` 只接受 completion signatures
  为 `set_value()` / `set_stopped()` 的 sender；会产生 value 或 error completion 的
  sender 需要先转换成无 error、无 value 的形态。fused token 只保存两个输入 token 的副本，
  `read_env(get_stop_token)` 返回的 token 不依赖 wrapper operation 的 lifetime；输入 source
  仍须存活。每个 child callback 直接向两个输入注册，至多调用一次；注册和注销由 child
  的 callback lifetime 决定，注册失败由 child 自己处理。
- `simple_counting_scope::join()` / `counting_scope::join()` 返回异步 sender，可用
  `sync_wait(scope.join())` 等 sender 消费方式等待 drain；`start()` 只注册 join
  operation。若 scope 已空，join 在 `start()` 调用线程内联完成；否则最后一个
  association 释放后，completion 会调度到 receiver env 的
  `get_start_scheduler`，并在 scope mutex 外执行。join completion 会建立 terminal
  `joined` state；此后 `try_associate()` 返回 disengaged
  association，`spawn()` 不再接受新 work。两个 scope 的 destructor 遵循
  [working draft](https://eel.is/c++draft/exec.simple.counting.ctor)：仅允许
  `joined`、`unused` 或 `unused-and-closed` state，否则调用 `terminate`，包括
  count 已自然 drain 到零但未消费 `join()` 的情况。Destructor 在 mutex 下检查
  state，与最后一次 association decrement 的 critical section 同步。
  [counting_scope 协议模型](../../formal/counting_scope/README.md) 在有限边界内检验 join、scope stop 和 fused callback 的生命周期及同步。
- `forge::task` 的完成与取消契约见[工具参考](../forge-utilities.md#两种协程任务)。

Sender、receiver 和 scheduler 通过成员定制 `connect`、`get_env`、`set_value` 和
`schedule` 等 CPO。Environment 和 scheduler 查询在 const 对象上以 const 左值 query
调用成员 `query`。`prop.query(q, args...)` 以 `const Value&` 返回属性且为 `noexcept`。
`env.query(q, args...)` 用 `e.query(QueryTag(), args...)` 检查参与条件，并按声明顺序
选择首个能回答具名左值 `q` 的子环境成员。借用子环境保持 referent 的 cv/ref 限定，
结果保留引用类型，条件 `noexcept` 取自选中的调用。[工作草案](https://eel.is/c++draft/exec.env)
`sync_wait` env 与 `let` / `when_all` helper env 提供 const member
`query`；`when_all` 只转发一参数 forwarding query。
[sync_wait 协议模型](../../formal/sync_wait/README.md) 检查 result 经 finish/run 的 HB 发布与 op、state、loop 的逆序析构。
[`write_env`](https://eel.is/c++draft/exec.write.env) 的 child env 提供一参数 const member
`query`：先以 const 左值查询 overlay，未命中时经 FWD-ENV 视图转发 receiver env 的查询：
按实参的 cv/ref 对 query 对象分类（不要求默认实例），receiver environment 以 const 左值查询。
因此 base 的本地查询不可见，overlay 提供的本地查询仍可见；结果引用与条件 `noexcept` 保留。
[`inline_scheduler`](https://eel.is/c++draft/exec.inline.scheduler) 与 schedule sender attrs
提供相同成员查询：带一个环境参数的 value completion scheduler / domain 分别按
`get_scheduler(env)` / `get_domain(env)` 的规则选择。Inline schedule attributes 在传入环境
没有 scheduler 时，带环境的 value 查询返回 `inline_scheduler{}`；scheduler 自身通过
completion-scheduler CPO 的 scheduler 默认分支取得同一答案。两者均无 unary value 答案，
也不为 inline schedule sender 添加 error / stopped 答案。`let` 因此采用 inline start scheduler。
[`run_loop`](https://eel.is/c++draft/exec.run.loop.types) scheduler 与 schedule attrs 均通过
成员提供 value / stopped completion scheduler，并返回同一 loop 的 scheduler；不提供
unary completion-domain 成员。带环境参数时，attrs 的 completion-domain 成员转发到
scheduler CPO。环境不可停止时，`run_loop` 两端的停止查询都不可用。
Forge 调度器的值查询保留资源身份，拒绝和停止的查询见[扩展说明](../forge-utilities.md#调度器的完成位置)。
Forge pool/strand 的 schedule signatures 在所有环境都包含 value 和 stopped，关闭、拒绝或资源
失败仍以 stopped 完成。它们仅在提供 stoppable token 的环境满足 affine 的 infallible-scheduler
要求；在无 stop token 或 never_stop_token 环境，affine 的 sender_in 为 false。
[run_loop 协议模型](../../formal/run_loop/README.md) 检查 queue/wait 与最后 unlock 后的 teardown；调用者须在最终空队列观察前关闭提交，finish 本身不拒绝后续 push。
Completion-scheduler CPO 限制 completion tag 为 value / error / stopped，先执行
`TRY-QUERY`，再递归解析 scheduler 的 value completion scheduler，直到查询不可用或
同型 scheduler 比较相等。环境参数只求值一次。无查询且输入本身满足 scheduler 时，
非空环境参数使 CPO 返回输入 scheduler 的副本，见 `[exec.get.compl.sched]/5.2`。
此时 `noexcept` 取决于副本构造。递归遇到 volatile 右值答案时直接返回该答案。
同一 scheduler 类型的混合 cv 或引用与值混合答案仍有按值返回的限制，见
[台账 R6](../roadmap/execution-conformance-ledger.md#cc1-residuals)。
Completion-domain 的 scheduler 回退经过这条完整 CPO；domain 查询仍只选择类型，
不求值查询返回对象，结果通过不抛异常的默认构造产生。
`get_scheduler(env)` 也经 completion-scheduler CPO 解析环境直接提供的 scheduler，
并传入 `HIDE-SCHED(env)`。`get_domain` 的 scheduler 派生分支采用同一隐藏视图，
屏蔽 `get_scheduler` / `get_domain`，使 inline 及转发其查询的 scheduler 终止递归。
需要在此分支定制 completion domain 时，应使用接受通用环境的 overload。
精确原环境类型的 overload 仍可用于直接查询，不再控制隐藏视图上的派生选择。
`counting_scope` / `spawn_future` 的 stop-when environment 现已提供成员查询，
只转发 `FWD-ENV` queries，并保持融合 stop token 的覆盖优先级。
`continues_on` attributes 与两条内部 receiver environment 均支持成员 `query`；
目标调度产生的完成和经目标转送的结果分别计算位置。
探针检查目标查询缺失时的
[`get_completion_domain`](https://eel.is/c++draft/exec.get.compl.domain) 回退，避免 child domain 泄漏。
`prop` / `env` 均不可赋值，仍支持各自所需的拷贝和移动构造；借用子环境的赋值不会再写入 referent。
`env` 的参数必须满足 queryable；`prop` 的 callable Mandate 暂缓：在 schedule attributes
自身用 prop 描述 scheduler 时，类体检查会递归触发同一 scheduler concept。
实际 query CPO 仍检查结果 Mandates。`prop(tag, value)` 与 `prop{tag, value}` 均保留
两参数 deduction guide，包括函数模板内的非依赖 CTAD、stop-token 属性、move-only value
与 reference_wrapper 解包。`prop` 仅有 tag holder 和 value 两个 aggregate 元素；
holder 删除拷贝与移动赋值，即使 tag 自身支持 const 赋值也保持不可赋值，空 tag 不增加大小。
新代码建议优先使用成员式定制。原生 P2300 senders 被检测到时让位，详见 [native handoff](../native-handoff.md)。

### Wait portability

`std::this_thread::sync_wait` 和 `std::this_thread::sync_wait_with_variant` 都按原 sender
在等待环境中的值完成域选择等待定制。查不到值完成域时，Forge 会使用默认等待实现。
[这项兼容性例外](../roadmap/execution-conformance-ledger.md#两个-wait-的完成域)适用至 WG21 作出相关决议。
公开查询的规则和两种等待对完成签名的要求不变。

按[普通等待 /4](https://eel.is/c++draft/exec.sync.wait#4)和
[变体等待 /1](https://eel.is/c++draft/exec.sync.wait.var#1)字面实现的库会拒绝这类直接等待。
标准 `std::execution::task`、无域 awaitable、`forge::task`、`forge::bounded_channel` 的收发 sender
和 `forge::split` 返回的 sender 都依赖回退。自定义 sender 若没有属性、只答无标签域，
或只答值完成调度器且该调度器没有域查询成员，也依赖回退。
标准 task 的用户需等待标准修正。原生库的接受情况见[原生交接探测](../native-handoff.md)。

如果你能控制 sender，可以让它的属性如实回答 `get_completion_domain<set_value_t>`，
或让值完成调度器提供相应的域查询成员。只有值完成确实发生在域 D 的执行资源上时才能声明 D。
为通过编译而声明与实际完成位置不符的域，会导致[未定义行为](https://eel.is/c++draft/exec.get.compl.domain#4)。

下表假设 D 和 E 都提供变换和等待定制，且没有其他域来源。Forge 在 `connect` 时
按无标签域变换原 sender，在两个 wait 中按值完成域分派。

| sender 属性的 `query` 所答标签与域 | 变换原 sender | 普通等待 | 变体等待 |
| --- | --- | --- | --- |
| 只答 `get_completion_domain_t<>` 为 D | D | 默认 | 默认 |
| 改为如实答 `get_completion_domain_t<set_value_t>` 为 D | D | D | D |
| 答 `get_completion_domain_t<>` 为 D，另答 `get_completion_domain_t<set_value_t>` 为 E | D | E | E |

只答无标签域 D 时，[对照版本](../testing.md#execution-多实现对照)中 stdexec 的 `into_variant` 会把 D 当作值完成域。
因此 `sync_wait_with_variant` 经内层的 `sync_wait(into_variant(sndr))` 仍可能调用 D 的定制。
直接等待 `into_variant` 的结果也有这一差异。按源码推断，`then` 等适配器也可能如此。
要让各实现按同一个值完成域等待，应如实回答 `get_completion_domain<set_value_t>`。

### 标准 task 的使用限制

本节汇总使用 `std::execution::task` 前需要知道的约束、偏差和范围。逐行依据见
[conformance ledger](../roadmap/execution-conformance-ledger.md#f-task-frame-and-terminal-notes)，
实现细节见上文“当前限制”中的对应条目。

**来自草案的四条设计约束**（[P4007R3](https://wg21.link/P4007R3) §3，不是 Forge 偏差）：

1. coroutine 调用在 receiver 连接之前就选定 frame allocator，因此 frame 不使用 receiver 环境的
   allocator；需要指定时在参数表开头传 `allocator_arg, alloc`。
2. receiver 环境的 allocator 可以传到子任务的环境，但每次嵌套的 coroutine 调用各自选定 frame
   allocator，不会自动沿用父任务的。
3. 成功用 `co_return`，带类型的错误用 `co_yield with_error{e}`；该 yield 之后的代码不执行。
4. `start` 与完成函数返回 `void`，一般的 sender 组合没有栈深度上界。

**带类型错误的三项 Forge 偏差**

1. `co_yield with_error{e}` 的 payload 在 frame 销毁前比草案多移动一次；
2. 因此 payload 必须可移动构造，不可移动的 payload 被拒绝，即使它的右值恰好能隐式转换到某个
   已列出的错误类型；
3. 到目标错误类型的转换在 frame 销毁之后进行。转换抛出异常时，`error_types` 列有
   `set_error_t(exception_ptr)` 就走该通道，否则调用 `terminate`。

**Stop token**

- 默认配置符合草案：receiver 的 token 类型与 task 的 token 类型完全相同时直接返回它；默认 task
  在没有 stop 查询的环境（例如普通 `sync_wait`）里得到未关联的 `inplace_stop_token`，两个
  observer 都为 false。
- 类型不匹配且上游可能 stop 时，第一次查询惰性创建一个 operation 持有的 source 并转发请求；并发
  的首次查询是安全的。
- 有界偏差（ST-07.2）：自定义 source/token 组合没有任何可达的“不可能 stop”表示时，上游不可能
  stop 的 task 使用 operation 自己构造的第一个合格的、possible 且未 requested 的 source，其
  token 报告 `stop_possible() == true`；已签发的转换 token 在上游失去最后一个 source 之后也保持
  possible。两种情形都不会伪造 stop 请求。没有任何候选合格时（例如每个候选 source 一构造出来就
  已经是 requested），查询不返回 token，而是调用 `terminate`；各种失败结果见上文“当前限制”里
  stop token 的条目和 conformance ledger 的 ST-07 各行。
- 五项限制不影响标准 source/token 组合。它们只在类型不匹配的路径上起作用，
  receiver 的 token 表达式类型与 task 的完全相同时不经过其中任何一项：不匹配时，source 的左值与
  右值 `get_token()` 去掉 cv 和引用后须是同一 token 类型（ST-07.3）；需要应用自定义实参才能构造的 disengaged 表示不计入“可表示”
  （ST-07.4）；类型派生自或可转换为 task token 类型的上游 token 不做转换（ST-07.4）；作为
  ST-07.2 答案的 engaged source 必须在可观察生命周期内独立于其他 owner（ST-07.5）；token
  类型的默认值仅在其默认构造函数为 `noexcept` 时才是候选（ST-07.6）。

**引用结果**

- `task<U&>` 的 `co_return` 操作数须满足 `optional<U&>::emplace` 的约束：能构造 `U&`，且不会把
  引用绑定到临时对象。`task<const int&>` 里 `co_return 42;` 不合法，返回外部的 `int` 左值合法。
- `task<U&&>` 只要求 `is_constructible_v<U&&, V>`。草案允许这种结果类型，却没有可以约束它的
  `optional<U&&>::emplace`，这是已记录的措辞不一致（PR-11-RREF）；调用方须保证被引用对象存活
  到交付完成。
- 引用身份：`co_return` 的操作数先绑定为所声明的结果引用，两种引用结果都不拷贝被引用对象，
  receiver 收到的是同一个对象。cv 限定和值类别由声明的结果类型决定，而不是由操作数决定：例如在
  `task<const int&>` 里返回一个外部的可变 `int`，交付的是同一个对象，类型为 `const int&`。
  被引用对象不能位于 coroutine frame 内，因为交付时 frame 已销毁。

**比草案更严格的两项拒绝** 引用类型的 `start_scheduler_type` 和非对象类型的
`stop_token_type`（右值 `get_token()` 返回引用或 `void` 的 source）都以 `static_assert` 拒绝。

**等待、调度与验证范围**

- `co_await` 路径的测试覆盖十种单层操作数，包括 `just()`、`just(v)`、`then(just(v), f)`、
  `just_error(ep)`、`just_stopped()`、`read_env(get_start_scheduler)`、子 task、带成员
  `affine()` 的 sender（以上在 inline 和非 inline 的 start scheduler 下）、
  `continues_on(just(v), w)`（非 inline start scheduler）以及具名的可拷贝左值 sender（inline
  start scheduler）。
- [组合测试](../../test/execution/runtime/test_execution_task_integration.cpp)覆盖三个场景。使用
  `inline_scheduler` 启动时，任务在交付 `then(schedule(worker), f)` 的执行代理上恢复。
  使用排队调度器时，两个子任务逆序完成，`when_all` 仍按传参顺序交付。嵌套任务再等待
  `starts_on`，分别验证成功、错误和停止。默认 `task` 还在独立线程的 `run_loop` 和
  `sync_wait` 之间验证工作线程与恢复线程的身份。其他组合仍需单独验证。
- [task.class]/4 对 scheduler、allocator 和 stop source 的完整要求在 `connect` 时检查；类实例化时
  只检查前两者是类类型。Environment 可以是类或 union。
- cv 限定的 `start_scheduler_type` 可用，但 `volatile` 别名下不支持
  `co_await read_env(get_start_scheduler)`。
- 同步等待的栈深度取决于编译器和优化选项。以 inline task 连续 64 次 `co_await just()` 为例，
  GCC 16 在 `-O0` 以及 `-O1` 加 TSan 下测得 64 层（每次 await 加深一层），`-O2` 下为 1；Clang 19
  在 `-O0`、`-O2` 和 TSan 下均为 1；ASan 下两种编译器都无法测量。在未优化的
  GCC 构建里，同步完成的 await 序列可能按长度消耗栈。其他配置下也没有固定的栈深度保证。
- `task_scheduler` 支持普通调度和 `bulk` 路由，具体条件见
  [一致性台账](../roadmap/execution-conformance-ledger.md)中 `task_scheduler` bulk customization 一行。
- `get_parallel_scheduler()` 所需的查询函数由最终程序选定，见[选择并行调度后端](#选择并行调度后端)。

**默认 task 的 start scheduler**：默认 `task<T>` 的 `start_scheduler_type` 是 `task_scheduler`，
它要求被擦除的 scheduler 在 `env<>` 下只以 value 完成。`forge::static_thread_pool` 和
`forge::strand` 的 schedule sender 在 `env<>` 下还声明 stopped，因此不能用作默认 task 的 start
scheduler：用它们构造 `task_scheduler` 不能通过编译。

**`parallel_scheduler` 的 schedule signatures** `schedule(parallel_scheduler)`
在可 stop 和不可 stop 的环境里都声明同一组三个通道：`set_value_t()`、
`set_error_t(exception_ptr)` 和 `set_stopped_t()`，因为 replacement 后端可以独立于 receiver 的
token 失败或取消。`schedule(task_scheduler)` 则是另一组：不可 stop 的环境里只有 value，可 stop
的环境里是 value 和 stopped。由此 `parallel_scheduler` 不满足 `task_scheduler` 构造函数的
infallible 要求，不能被默认 task 擦除，即使某个 replacement 实际上从不失败。这是对签名的推断
（依据 [P3941R4](https://wg21.link/p3941r4) §3.3：replaceable `parallel_scheduler` 接口允许
exception_ptr 与 stopped 两种完成，因此两种环境都声明它们），不是措辞偏差。

### 选择并行调度后端

使用 Forge 回移的 `std::execution::get_parallel_scheduler()` 时，每个最终链接的可执行文件或共享库选一个后端。只使用其他 sender 或 task 时，继续链接纯头文件目标 `forge::std` 即可。

```cmake
set(CMAKE_CXX_STANDARD 23)
find_package(CCForge CONFIG REQUIRED)
get_target_property(has_default forge::std_parallel_scheduler
    FORGE_HAS_STD_PARALLEL_SCHEDULER_DEFAULT)
if(has_default)
    add_executable(worker main.cpp)
    target_link_libraries(worker PRIVATE forge::std_parallel_scheduler)
endif()
```

这个属性表示当前配置可以构建 Forge 的默认后端。只要注入了并行调度前端，`<execution>` 就会定义
`FORGE_HAS_STD_PARALLEL_SCHEDULER=1`。使用原生实现时按[原生探测结果](../native-handoff.md)选择工具链的入口和链接参数。
默认目标此时只传递 `forge::std` 的使用要求。

[批次求和示例](../../example/execution/execution_parallel_scheduler_example.cpp)用 `get_parallel_scheduler()` 取得调度器，
通过 `schedule` 提交两个独立批次，再用 `when_all` 和 `sync_wait` 等待两个结果。示例按输入顺序核对结果，
不依赖线程数量或完成顺序。源码树启用 `FORGE_BUILD_EXAMPLES` 后，若上面的属性为真，
可用 `cmake --build build/local --target execution_parallel_scheduler` 构建示例（假设配置目录是 `build/local`）。
该可执行文件以 `PRIVATE` 方式直接链接 `forge::std_parallel_scheduler`。

**选用默认后端**时，直接把 `forge::std_parallel_scheduler` 以 `PRIVATE` 方式链接到最终的可执行文件或常驻共享库。
默认后端编译为一个独立的、支持位置无关代码的对象，开启 unity build 时也单独编译。安装包只分发源码。

**静态库**不能决定最终程序使用哪个后端。将默认对象放入归档后，链接器是否取出它取决于其他输入和链接顺序。
Forge 对直接链接默认对象的 `STATIC_LIBRARY` 给出警告，允许已有项目继续配置。导出这样的目标时，
CMake 还可能因 `forge_std_parallel_scheduler` 不在 export set 中而拒绝生成安装规则。
例如，已有项目将默认对象放入静态库时，链接关系如下。

```cmake
target_link_libraries(intermediate PRIVATE forge::std_parallel_scheduler)
target_link_libraries(worker PRIVATE intermediate)
```

迁移时，让静态库只取得头文件和编译选项，由最终程序选用默认后端。

```cmake
target_link_libraries(intermediate PRIVATE forge::std)
target_link_libraries(worker PRIVATE intermediate forge::std_parallel_scheduler)
```

**可卸载插件**的代码可能先于后端工作线程消失。即使插件提交的任务已完成，线程仍可能回到插件中的等待代码。
因此 Forge 拒绝将默认对象直接链接到 `MODULE_LIBRARY`。将插件的依赖改为 `forge::std`，
把调用 getter、提交和等待任务的代码移到宿主程序或常驻共享库，由它按上例链接默认对象。
插件通过宿主提供的接口请求工作，卸载前须等使用插件代码或数据的任务结束。
仅将插件的 CMake 类型改为 `SHARED` 不能保证它常驻。

源码子目录与安装包均在顶层目录配置结束时检查直接链接项。检查只在默认对象可用时执行，
识别目标名、别名和常见的无条件生成器表达式。CMake 按源码目录列出子项目，同一源码目录对应多个构建目录时，
检查只能看到其中一份。项目还须自行核对条件表达式、在检查之后执行的 `DEFER` 链接、手工加入的对象文件和运行时是否卸载共享库。

**程序提供后端**时，链接 `forge::std`，并定义一次
`std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend()`。
该函数返回 `std::shared_ptr<parallel_scheduler_backend>`，getter 每次调用它一次，收到空指针会调用
`std::terminate`。支持的链接顺序如下，调用方可包含静态初始化代码。

| 选择 | 最终链接输入 |
|---|---|
| 默认 | 调用方和一个 `parallel_scheduler_default.cpp` 对象 |
| 程序对象 | `caller.o provider.o` 或 `provider.o caller.o` |
| 程序静态库 | `caller.o libuser.a libprovider.a`，所有引用查询函数的输入都放在提供者之前 |

想试用自定义后端，可以对照[内联实现](../../test/execution/parallel_scheduler_smoke/replacement.cpp)和
[调用方](../../test/execution/parallel_scheduler_smoke/main.cpp)。
这个实现让普通调度在调用线程上完成，两个批量入口也在该线程处理工作。
[构建文件](../../test/execution/parallel_scheduler_smoke/CMakeLists.txt)中的 `test_execution_parallel_replacement`
将提供者源码编入可执行文件，链接 `forge::std`，省去默认后端对象。

最终程序若调用 getter 却没有提供者，会在链接时缺少 `query_parallel_scheduler_backend`。
Forge 默认提供者是一个普通的强定义。这是与标准可替换定义机制的差异。把两种提供者放进同一程序可能造成重复定义，
也可能使静态库中的自定义提供者未被选中。链接顺序无法可靠地切换二者。不要在多个动态库或主程序之间依赖后端共享、相等性或替换关系。

未提供查询函数时，链接器诊断中可见以下原文片段。MSVC 的消息会本地化，可用错误号和符号名定位。

```text
undefined reference to `std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend()'
ld.lld: error: undefined symbol: std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend()
Undefined symbols for architecture arm64:
  "std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend()", referenced from:
main.cpp.obj : error LNK2019
?query_parallel_scheduler_backend@parallel_scheduler_replacement@execution@std@@YA?AV?$shared_ptr@Uparallel_scheduler_backend@parallel_scheduler_replacement@execution@std@@@3@XZ
```

`std::execution::__forge_parallel_default` 下的工厂名由实现保留。程序不可定义该名字，也不能依赖它从共享库导出。

**手动编译**时，在确定需要回移的工具链上，使用相同的方言、标准库、线程和运行时选项一次编译程序和安装的入口文件。
以下命令采用默认安装布局，`prefix` 是安装前缀。源码树对应的两个目录为 `backport` 和 `src`。

```sh
base="$prefix/share/ccforge"
c++ -std=c++23 -pthread -I"$base/backport" main.cpp \
    "$base/src/std/parallel_scheduler/parallel_scheduler_default.cpp" -o worker
```

macOS 使用 `xcrun clang++` 和所选 SDK。MSVC 在开发者命令行使用 `cl /std:c++latest /EHsc /MD /Zc:__cplusplus`，
用 `/I` 指向回移目录，并为每个被遮蔽的原生头提供带引号的真实路径。可参照
[直接编译测试](../../test/execution/parallel_scheduler_link/CMakeLists.txt)中的 `FORGE_MSVC_*_HEADER` 列表。
同目录下的 `default_workers.cpp`、`default_pool.cpp` 和 `default_query.cpp` 都由入口文件引入。
使用入口文件时请勿再把它们分别编译后链接进来。若工具链已有部分或完整原生实现，
手动编译也须沿用 `forge::std` 的让位定义。只加搜索路径不足以复现探测决策。

**配置与生命周期**。CMake 在首次引入 Forge 的目录中创建 `forge_std_parallel_scheduler`。
在此之前设置工具链、目录选项、`CMAKE_MSVC_RUNTIME_LIBRARY` 和 LTO，或在该目标上显式设置。
最终程序的私有编译选项不会反向作用于它。
请为默认对象和调用方使用匹配的配置。MSVC 的 `/MD` 与 `/MDd` 不能混用，Zig 的 Debug 对象也不能混入 Release 程序。
需要不同运行时或不同插桩的两个使用者应放在独立的构建目录中。

**线程数**。查询默认后端不会启动线程。首次提交时，负责启动线程池的线程只采样一次。
Linux 上的[线程数策略](../../src/std/parallel_scheduler/default_workers.cpp)先读取该线程的 CPU 亲和性，
按需扩大掩码，再沿当前进程可见的 cgroup 层级向上查找 CPU 时间配额。v2 读取 `cpu.max`，
v1 读取 CPU 控制器的 CFS 配额和周期。每层有限配额除以周期后向上取整，与亲和性允许的 CPU 数一起
取最小值，最后保留至少两个工作线程。例如允许使用 8 个 CPU、父组限额为 2.5 个 CPU 时，目标为 3。
一个 CPU 的环境仍会尝试启动两个线程。

未启用 CPU 控制器、无法定位层级或无法完整读取和解析配额时，仅按亲和性计算，仍保留下限 2。
只有亲和性也不可用时才回退到 `max(2u, std::thread::hardware_concurrency())`。其他系统始终使用该公式。
采样后更改亲和性或配额不会调整已有线程池。部分启动成功时沿用已启动的线程，全部失败时后续提交沿用原目标重试。
需要固定数量或动态调整时，请提供自己的后端。任务需在有限时间内返回，所有工作线程都阻塞等待同一池中的子任务会阻止进展。

默认后端存在到进程结束。最后一次释放不会等待线程，退出时也不会排空队列。程序须在销毁任务依赖的状态前等待完成。
在退出处理函数或静态析构中提交任务时，接收者应在最后一次访问应用状态时发出完成信号，处理函数取得该信号后才能返回。
这只保证应用状态的访问顺序。处理函数返回后，分离的工作线程仍可能进入等待，提交方也可能继续通知线程。
这依赖平台在进程终止前保持同步原语可用。若要求仅凭 ISO C++ 保证退出顺序，请提供自己的后端。

含有默认对象的共享库即使从未启动线程，也要保持加载到进程结束。不要调用 `dlclose` 或 `FreeLibrary` 卸载它。
ELF 使用者可在链接共享库时加 `-Wl,-z,nodelete`，Forge 不自动添加。Windows DLL 的静态初始化、析构、
`DllMain` 和其他持有加载器锁的阶段都不支持使用该后端。子进程在 `fork()` 后使用该后端也不受支持。

### 分配与可移植性边界

`let_value` / `let_error` / `let_stopped` 以去重的 `variant` 保存 decayed 参数 tuples，
另一个去重 `variant` 保存 predecessor 与所有可能的 successor operation state 的 typed holders。
参数 variant 初始为 `monostate`，operation variant 初始为 predecessor。holder 以普通数据成员保存 operation state，
由 factory prvalue 直接初始化，避免空且不可移动的类型作为潜在重叠子对象时失去 guaranteed copy elision。
参数与 successor 在对应 completion 到达后原位构造；
先 decay-copy 参数，再销毁 predecessor，然后调用 successor 函数并连接新 operation。
`[exec.async.ops]/7–8` 对所有 sender 都允许 receiver completion 内销毁 operation state；
完成函数调用后的返回路径不能再访问该 operation 或已随之销毁的存储。successor 只可依赖保存后的参数，
不可再依赖 predecessor operation 的存储。
参数 decay-copy、函数调用和 successor `connect` 的潜在异常通过
`set_error(std::exception_ptr)` 报告；签名与运行时使用同一 nothrow 公式，仅在可能抛出时保留该通道。

默认 get-state 的算法在 receiver environment 提供 `get_allocator` 时以 uses-allocator
构造重新创建 sender data：`just` 的各值、`just_error` 的 error、`read_env` 的 query、
`then` / `upon_*` 的 callable、bulk 的 data 及 `write_env` 的 overlay。
`bulk_chunked` 和 `bulk_unchunked` 重建原 callable。默认 lowering 后的 `bulk`
只重建 wrapper，原 callable 不观察 receiver allocator。
无 allocator 时按 sender 的值类别直接复制或移动 data。自有 get-state 的 `let`、`continues_on`、
`into_variant`、`when_all` 和 scope/future 算法不直接重建其 data；它们所包裹的默认算法
仍可观察到传入的 allocator。重建发生在草案 /37 的 noexcept get-state 内，失败会 terminate。
按 /28，allocator 路径的 get-state 返回同类型 prvalue，因此不额外计入 data 的复制或移动异常；
无 allocator 时返回引用，计入对应 data 构造异常。两条路径均计入 receiver 移动及 child connect；有效 receiver 按 `[exec.recv.concepts]` 总是 nothrow-movable，
故 receiver-move 项恒为 true。allocator 的存在本身不会给 let 或 starts_on 增加 exception_ptr。分配与 noexcept 的措辞问题列入台账。

`just*`、`read_env`、`then`、`upon_*`、`bulk_chunked`、`bulk_unchunked` 和 `into_variant`
的成员 `connect` 根据 receiver/data 构造及 child 连接条件声明 `noexcept`。发生 tag lowering 的
`bulk`、`let_*`、`starts_on`、`on` 等保持 potentially throwing。
`then`、`upon_*`、bulk、`into_variant` 和 `stopped_as_optional` 的 child 与签名均使用
FWD-ENV；`let` predecessor 与 `stopped_as_error` child 按 `[exec.let]/10` 使用未过滤环境。
无效 callable、无法保存的结果或缺少查询在 signature / connect 的约束中拒绝，
使 `sender_in` 可得到 false，而非实例化函数体时产生硬错误。锁定的组合算法尚未全面采用该形状。

`when_all` 在静态类型的 `tuple` 中保存各 child 的 typed holder，
child operation state 在 holder 的构造函数中直接初始化为普通数据成员，
values 按 `[exec.when.all]/13` 保存在由各 child 的 `optional<decayed-tuple<...>>`
组成的 tuple 中，无法形成该类型时使用 `tuple<>`。
errors、stop source 和具体类型的 `optional` stop callback 均在 operation state 内存储。
stop callback 在启动任何 child 前注册，并在向下游发送 completion 前注销；
child `connect` 抛出时，已构造的 children 随 tuple 构造展开而析构。
[when_all 协议模型](../../formal/when_all/README.md) 检查结果仲裁、completion credit 与生命周期；外层 stop callback 成功取得非零 credit 时向内部 source 转发，最后 child 先归零时允许不再转发。
上述 `let_*` / `when_all` 的 operation-state storage 本身不再分配，
不依赖固定容量或 `std::max_align_t` 对齐上限，也不会因 operation state 或 callback
对象的大小、对齐要求而回退到全局分配；所需空间计入具体 operation state 的大小与对齐要求。
在 senders、schedulers、receivers、environment queries、结果类型及用户函数均不分配的前提下，
这些组合的 `connect`、`start` 和 completion 路径无需全局分配。
`when_all` 仅在 receiver token 的 `stop_possible()` 为 `true` 时注册；
嵌套 `when_all` 会在 parent 的 stop source 上注册，这些 inplace registration 也零分配。
自定义 stop token 的 callback 构造若自行分配，须单独计入。intrusive 协议见
[`inplace_stop_callback` 设计记录](../roadmap/inplace-stop-callback-design.md)。

直接把 const `task_scheduler` 传给 `starts_on` 或 `continues_on` 不成立。
若以可变的 `task_scheduler sch` 构造 sender，当前回移实现允许再通过 const
左值连接该 sender。这两条路径在草案中有更严格的要求，详见
[执行台账](../roadmap/execution-conformance-ledger.md)的 Const hop connections。
为便于切换原生库，可将 `const auto s = starts_on(sch, just(41));` 改成
`auto s = starts_on(sch, just(41));` 再使用 `std::this_thread::sync_wait(s)`。
`continues_on(just(41), sch)` 同理。可变的 `then(s, f)` 组合仍可按左值重复连接。

`starts_on` 与 `continues_on` 的调度签名、连接约束、operation 类型及实际调用统一采用
保存的非 const scheduler 左值。ref-qualified `schedule` 可返回不同 sender；affine 的
infallible 检查仍按草案调度 prvalue，实际 hop 则调度 wrapper 的非 const 左值。措辞冲突见台账。

`continues_on` 将 scheduler operation 和 predecessor operation 作为普通成员直接构造，
结果用 tagged decayed tuples 的 `variant` 原位保存；`schedule_from` 只转发 departure
marker 的 child，不增加独立缓冲。`starts_on` 使用 typed holder variant 在 hop 后以 child
operation 替换 scheduler operation；连接时机与 working draft 的 lowering 一致，保留上述 child
environment 偏差。
`on` 的两种形式将其组合 sender 的 operation 作为普通成员从 factory prvalue
直接初始化。这些路径不再使用大小或对齐不足时分配的缓冲，支持大于固定缓冲容量、
over-aligned 以及空的 immovable operation states；空间与对齐需求计入外层 operation。
在组成对象及其查询、结果构造和自定义 token callback 不自行分配时，组合无需全局分配；
`inplace_stop_callback` 的 registration 使用内联 node。

所有 adaptor 均使用 concrete operation type 的原位存储，已移除 `__op_storage`
小缓冲及其按大小、对齐触发的全局 `new` 回退。`associate` 只在 association 成功时
构造 union 中的 typed holder；holder 内的 operation 是普通成员，不依赖向
potentially-overlapping subobject 的 copy elision。`associate` 在 operation 析构时先销毁 inner operation，
再销毁 receiver，最后释放 association；完成本身不释放 association。
[associate 协议模型](../../formal/associate/README.md) 在有限边界内检验这些生命周期与 sender association 转移。`join()` 的 schedule operation、
`spawn` / `spawn_future` state 的 spawned
operation 均为普通成员，支持 immovable、超过 4 KiB 及 over-aligned operation。

`spawn` 和 `spawn_future` 的 allocator 均按以下顺序选择：显式 environment 的
`get_allocator(env)`、`token.wrap(sndr)` 的 sender attributes 中的 allocator、
`std::allocator<void>`。第二种情况还向 spawned environment 注入所选 allocator；
缺省情况不额外添加 allocator query。`spawn` 用 rebound allocator 分配一个 state，
其 operation 无独立分配。
[spawn 协议模型](../../formal/spawn/README.md) 在有限边界内检验双 reference、stop registration 与 deallocate 后释放 association 的顺序。`spawn_future` 用同一所选 allocator 分别分配生命周期 resource、
state 和 state 的 `shared_ptr` control block；连接 consumer 时用 `allocate_shared`
分配合并的 consumer record/control block。resource 持有 association，所有内部 allocator
副本共同保持其存活；consumer 在完成前解除与外层 operation 的存储所有权。
以上存储均不回退至另一 allocator；connect 或分配抛出时销毁已构造对象并回收内存。
state、consumer、全部 control block 以及 resource 自身均销毁并 deallocate 后，才释放
association；已完成的 consumer operation 可以继续存活，不保留上述分配。

`counting_scope::token::wrap` 使用内部 stop-when：operation 内持有 receiver 和 child
operation，不持有融合 source 或输入 callback。不可停止的 receiver token 直接使用 scope
token；其他情况的融合 token 只保存 scope token 和 receiver token 的副本。
融合 token 的 `stop_requested()` 和 `stop_possible()` 分别返回
两个输入查询结果的逻辑或；child 在 connect 时注册的 callback 也可在 start 前收到通知，
且最多调用一次。注册时输入已请求停止，则在注册线程立即调用该 callback，即使输入的
其他 callback 仍在阻塞停止传播。每个 `callback_type<Fn>` 先构造 `Fn` 和 atomic flag，
再查询逻辑 token 并通过两个输入各自的 `stop_callback_for_t` 注册 trampoline；已停止时
在发布 registration 前于构造线程调用，exchange 保证两个输入并发
停止时也只调用一次。调用 `Fn` 后不再访问 callback storage，允许同线程 self-deregistration。
析构先注销两个输入 registration，再销毁 `Fn`；注销等待另一线程正在执行的 invocation，
输掉 exchange 的 trampoline 直接返回；两个输入并发请求停止时，输掉 exchange 的输入请求
可在赢家线程进入 `Fn` 前返回，`Fn` 的 effects 与该返回之间没有 happens-before。
不能在此等待赢家：赢家的 `Fn` 可能析构 callback，而析构又等待输家的 invocation 返回，
从而形成等待环。请求方若需要完成保证，须与 child completion 同步。
child 负责其 callback 的注册、注销和注册失败处理；stop-when 按原 channel 和原参数引用
直接转发，不保存参数、不增加分配，也不合成 stopped completion 或额外 signature。
receiver 可在同线程 stop completion 中销毁 operation，输入 source 的 owner 仍须覆盖
stop 调用。一个 child callback 对应两个输入 registration；输入为 inplace token 时，
二者均零分配，stop-when 本身也不分配。
scope 本身须活过其全部 stop 调用，包括使 join receiver 同步完成的调用。详见
[`inplace_stop_callback` lifetime 设计](../roadmap/inplace-stop-callback-design.md)。
`spawn_future` 的 producer environment 按
`write_env(stop-when(sndr, ssource.get_token()), env)` 组成；stop-when 边界仅转发
`FWD-ENV` queries，融合 token 覆盖原 stop token。consumer stop callback 仍直接使用
receiver environment 的具体 token 类型。producer 完成后，child operation 仍随 future state
保存到结果消费或 future 放弃；child 若保留 callback，用户 environment token 上的注册也可
保留至该 operation 析构，不能将 producer completion 当作注销时点。输入 source 必须覆盖
这些注册的 lifetime；完成后收到 stop 的 callback 不得访问已失效的 operation。
pending producer 若忽略取消，future 放弃或 consumer 收到 stopped 后仍须等 producer
实际完成，才能销毁其 operation 并释放注册。state 构造失败时，已构造的注册随成员展开注销。
consumer 取消路径与工作草案不完全相同：草案在停止已登记的 consumer 时调用 `destroy()`，
本实现保留 producer keepalive，operation 的销毁和注册释放要等 producer 实际完成；
其余时点遵循 [`[exec.spawn.future]`](https://eel.is/c++draft/exec.spawn.future) 的状态生命周期。
对于自身不分配的 sender、scheduler、receiver、所选 allocator、environment queries、
decayed 结果构造及自定义 stop-token callbacks，这些路径除上述 allocator 管理的存储外
没有额外全局分配；inplace registration 不分配。上述用户代码自行分配的内存另计。使用缺省
allocator 时，`spawn` / `spawn_future` 的上述共享或 detached 存储仍会分配。
只有 `schedule_from` 提供结构化访问；其他库 sender 的 `tag_of_t` 无法成立，自定义 domain 不能按工作草案方式匹配它们。
两种 counting scope 均无公共诊断快照接口。使用 `close()` 拒绝新的关联，使用 `join()` 等待已有关联全部释放。


### 查询、scheduler 与类型工具

默认 `get_env` 与无 attributes 的 sender 使用 `env<>`。
`std::forwarding_query`、`std::get_allocator`、`std::get_scheduler_allocator`、
`std::get_stop_token` 及其 `_t` 类型和 `std::stop_token_of_t` 均从 `std` 使用。
P4453R1 的 `get_scheduler_allocator(env)` 优先选择 const 环境上的
`query(std::get_scheduler_allocator)`，仅在该表达式不良构时回退到
`query(std::get_allocator)`；两者均不良构时不可调用，没有默认分配器。
该查询是 forwarding query，并保留所选成员结果的值类别。
`std::get_allocator`、`std::get_stop_token`、`get_scheduler`、`get_start_scheduler`、
`get_delegation_scheduler`、`get_forward_progress_guarantee` 和 `get_await_completion_adaptor`
的成员表达式直接使用全局 query object，即使从 CPO 副本调用也是如此。
`get_completion_scheduler<T>` 的初次查询使用全局 `<T>` 对象，之后每次递归使用全局
`<set_value_t>` 对象。终端纯右值直接返回，不增加复制或移动，跨不同 scheduler 类型的链接
也一样。同型按值循环直接构造当前值，返回允许 NRVO。此规则不改变返回的 scheduler 或其
类型，也不替换通用转发收到的 tag。
选中的成员查询遵守 MANDATE-NOTHROW，并检查相应 allocator、
stop token、scheduler、queryable 或 progress 结果要求。类型 Mandates 按结果的
`remove_cvref_t` 检查，以支持 `prop` 的借用答案；草案措辞问题见台账。
两种 allocator 查询均按草案字面检查 `simple-allocator`：`*alloc.allocate(n)` 须为
`value_type&`，`alloc.deallocate(alloc.allocate(n), n)` 须良构，并要求可复制构造、可比较相等。
不再要求 `allocate` 返回裸指针或 `deallocate` 返回 `void`。
查询 CPO、`read_env` 与 `write_env` 支持底层表达式允许的常量求值。
`read_env` 按 `Q()(env)` 的左值环境规则检查参与条件，缺失查询、void
结果、不可默认构造的 query 均使 `sender_in` 不成立。实际 value 类型与条件 error channel
取自保存的 `Q&` 对 `get_env(rcvr)` 的调用，保留 receiver environment 的值类别。
`read_env` 的静态签名成员需要环境，省略环境时归入 `dependent_sender`。

`scheduler<Sch>` 先检查去除 cv/ref 后的类型有 `scheduler_concept` 且该标记
派生自 `scheduler_tag`，再检查 queryable。按 `Sch` 的原表达式类别调用
`schedule` 必须得到 sender，`schedule_result_t<Sch>` 给出该结果类型。
随后对具名左值 `sch` 调用 `get_forward_progress_guarantee(sch)`，结果必须
恰为 `forward_progress_guarantee`。最后检查去除 cv/ref 后的类型依次满足
`equality_comparable` 和 `copyable`。
在重载决议中，`scheduler<Sch>` 已包含 `std::copyable<std::remove_cvref_t<Sch>>`
和标记的 `std::derived_from` 约束。重复添加这些约束不会使重载更受约束。

调度器应提供 `query(get_forward_progress_guarantee) const noexcept`。
进度 CPO 在自己的进度检查处只要求 const 成员查询良构，随后检查相等与复制。
结果类型与 `noexcept` 由调用时的断言检查。详见[进度查询的读法](../roadmap/execution-conformance-ledger.md#scheduler-progress)。

`start` 只接受左值且要求 void 结果；completion 函数只接受非 const 右值 receiver。
`inlinable_receiver<R, ChildOp>` 仅提供 concept，不承诺库 operation 实际省略 receiver 存储。

`transform_sender` / `apply_sender` 是受约束的函数模板；`default_domain` 的标准成员
同样限制 sender / queryable。默认 transform 的左值结果保留引用；内部 connect 分派仍支持
自定义 source 的借用连接扩展，不要求为 domain identity transform 复制该 source。
`indeterminate_domain<Ds...>` 默认使用 default domain
的 transform，并检查各候选 domain 的返回类型一致性；`common_type` 按首次出现顺序
合并去重后的候选类型。交换两个 indeterminate operands 保持候选集合与 transform 行为，
不保证 specialization 类型相同；与通用 common_type 对称要求的措辞冲突见台账。
COMMON-DOMAIN 检查完整的 common type 默认构造表达式，不可构造时选择 indeterminate。
算法提供对应的公开 `_t` 类型名，包含 `spawn_t` 与 `associate_t`。
`completion_signatures` 限制为有效完成签名，查询结果必须为该模板的 specialization；
`completion_signatures_of_t` 要求 `sender_in`，value/error 收集保留引用并接受固定参数个数的模板。

## 示例

示例门控与所有文件见[示例索引](../examples.md)。只在注入或完整原生时构建；明确依赖扩展者另列限制。验证流程见[测试说明](../testing.md)，测试组为 `FORGE_TEST_ENABLE_EXECUTION`。

- [execution_affine_example.cpp](../../example/execution/execution_affine_example.cpp)：execution affine 的接口组合与完成结果。

- [execution_combinators_example.cpp](../../example/execution/execution_combinators_example.cpp)：用标准接口 when_all 合并结果，并在计数 scope 中 spawn。
- [forge_execution_combinators_example.cpp](../../example/forge/forge_execution_combinators_example.cpp)：用 Forge 扩展 split 复用结果。有原生 execution policy 对象时也演示串行 bulk。

- [execution_coro_example.cpp](../../example/execution/execution_coro_example.cpp)：execution coro 的接口组合与完成结果。

- [execution_example.cpp](../../example/execution/execution_example.cpp)：execution 的接口组合与完成结果。

- [execution_let_example.cpp](../../example/execution/execution_let_example.cpp)：execution let 的接口组合与完成结果。
- [execution_lookup_example.cpp](../../example/execution/execution_lookup_example.cpp) 用 `when_all_with_variant`
  汇合两个查询。每个查询命中缓存时返回借用的视图，回源时返回字符串和版本号。
  结果按输入顺序排列，每个位置各有一个 `variant`。示例用元组类型取值，不依赖候选的排列顺序。
  使用缓存视图期间，调用方需保留相应的缓存条目。

- [execution_on_example.cpp](../../example/execution/execution_on_example.cpp)：execution on 的接口组合与完成结果。

- [execution_parallel_scheduler_example.cpp](../../example/execution/execution_parallel_scheduler_example.cpp) 使用[默认后端](#选择并行调度后端)调度两批求和任务并等待全部完成。

- [execution_schedulers_example.cpp](../../example/execution/execution_schedulers_example.cpp)：execution schedulers 的接口组合与完成结果。

- [execution_scope_example.cpp](../../example/execution/execution_scope_example.cpp)：scope spawn 与异步 join。

- [execution_spawn_future_example.cpp](../../example/execution/execution_spawn_future_example.cpp)：execution spawn future 的接口组合与完成结果。

- [execution_stop_token_example.cpp](../../example/execution/execution_stop_token_example.cpp)：execution stop token 的接口组合与完成结果。

- [execution_task_example.cpp](../../example/execution/execution_task_example.cpp) 在 `std::execution::task<int>` 中用 `co_await` 取得商品小计，加入运费后用 `co_return` 返回订单总额。配置需要 `FORGE_HAS_STD_TASK` 或 `FORGE_HAS_NATIVE_TASK`。

- [execution_unstoppable_example.cpp](../../example/execution/execution_unstoppable_example.cpp)：execution unstoppable 的接口组合与完成结果。

标记类型使用 `sender_tag`、`receiver_tag`、`operation_state_tag`、`scheduler_tag`。`forge::any_stop_token` 是非标准擦除，分配不遵从 env allocator，不能用作标准 stop-token API 的替代承诺。

## 验证

`scripts/verify-native.sh tsan` 与 `scripts/verify-native.sh asan` 分别覆盖 execution
子集的 ThreadSanitizer 与 ASan+UBSan 路径。`gcc-exec23` 和 `gcc-exec` 分别在
libstdc++ 上以 C++23 和 C++26 验证执行库和 Forge 扩展。前者启用 `-O2` 并保留断言。

## 已移除扩展与迁移

仓库尚未发布。Backport 跟随工作草案与已采纳提案，超出草案范围的接口直接移除，未设弃用期。
Forge 扩展在 `forge::` 命名空间提供。
若明显的起草错误改变返回类型或语义，以至于按字面措辞编写的代码无法在遵循参考实现的原生库上编译，
backport 采用参考实现及草案的明确意图，在符合性台账与 DEVIATIONS 中记录该例外，直至 LWG 解决。
仅使 backport 更严格的措辞问题仍按字面实现。

P3682 将 `split` 从工作草案移除；该接口现由 Forge 头文件提供，execution backport
已完全移除其实现。

表中六个 bulk 迁移形式都需要原生 execution policy 对象。没有这些对象时，
`<forge/bulk.hpp>` 不声明 `forge::bulk`、`forge::bulk_chunked` 或 `forge::bulk_unchunked`。

| 旧用法 | 迁移后的用法 |
| --- | --- |
| `std::execution::sync_wait(s)` | `std::this_thread::sync_wait(s)` |
| `std::this_thread::sync_wait(s)` 或 `forge::sync_wait(s)`（`s` 有多种 value completion） | `std::this_thread::sync_wait_with_variant(s)` 返回 `optional<V>`，其中 `V` 是以各 decayed tuple 为备选项的 variant |
| `std::this_thread::sync_wait(s)` 或 `forge::sync_wait(s)`（`s` 无 value completion） | 用 `auto op = connect(s, receiver)` 和 `start(op)`，由 receiver 处理 stopped 或 error |
| `std::execution::when_all(a, b)`（child 有多种 value completion，结果为笛卡尔积） | `std::execution::when_all_with_variant(a, b)`；每个 child 的 value 以一个 variant 参数交付 |
| `std::execution::connect(s, r)` 借用 immovable source 或不可复制的自定义左值 sender | 可移动的 source 用 `std::execution::connect(std::move(s), r)`。若 source 不能移动，用保存其指针或引用的可移动 sender 连接，并让被借用对象活到 operation 结束 |
| `co_await std::move(s)`，依赖 `set_value_t(int)`、`set_value_t(int&)` 在 decay 后合并 | `co_await std::execution::into_variant(std::move(s))`，按 variant 结果消费。若两种完成本来就应交付同一类型，可令 sender 只声明并交付一种 value signature |
| `co_await s`，依赖 sender bridge 隐式复制左值 | LWG 4547 后可直接等待符合条件的左值，sender bridge 借用该对象并以左值连接。自定义左值 `connect` 可以观察并修改原对象。若要与这些修改隔离，先显式复制再等待副本：`auto copy = s; co_await std::move(copy);`。不可复制但可移动的 sender 仍须用 `co_await std::move(s)` 消费 |
| `as_awaitable(s, p)` 依赖可同时调用的 member 与 ADL `operator co_await` 优先选中 member 分支 | 为该值类别只提供一个可调用的 `operator co_await`，或明确调用所需的成员，例如 `co_await std::move(s).operator co_await()` |
| `std::execution::split(s)` | 包含 `<forge/split.hpp>` 后调用 `forge::split(s)` |
| 两种 counting scope 的 `scope.count()` / `scope.is_closed()`，以及已移除的 `forge::scope_count(scope)` / `forge::scope_is_closed(scope)` | 协调工作时用 `scope.close()` 拒绝新的关联，再用 `std::this_thread::sync_wait(scope.join())` 等待已有关联释放。若应用需要快照，由调用方维护计数和关闭状态，并在并发访问时自行同步。 |
| `std::execution::receiver_t`、`sender_t`、`operation_state_t`、`scheduler_t` | 使用 `std::execution::receiver_tag`、`sender_tag`、`operation_state_tag`、`scheduler_tag` |
| `std::execution::forwarding_query`、`get_stop_token`、`get_allocator` 及各自的 `_t` 类型、`stop_token_of_t` | 使用 `std::forwarding_query`、`std::get_stop_token`、`std::get_allocator`、`std::forwarding_query_t`、`std::get_stop_token_t`、`std::get_allocator_t`、`std::stop_token_of_t` |
| `std::execution::make_env(envs...)` | `std::execution::env{envs...}`；需要保留转发的值类别时显式传入相应的左值或右值引用表达式 |
| `std::execution::queryable<E>` | `std::destructible<E>` |
| `std::execution::sender_to<S, R>` | 用 `receiver<R>`、`sender_in<S, env_of_t<R>>`、各 completion signature 的接收要求与 `connect(s, r)` 的有效性表达所需约束 |
| 带 sender 标记的类型提供可能抛出的 `Env get_env() const`，依赖 `sender<Immovable>` 或 `sender<MoveOnly&>` 先因构造要求而得到 `false` | 改用 `Env get_env() const noexcept` 并返回可查询的环境。无属性时可省略该成员。现在先检查 `get_env`，满足要求后这两个概念判断仍为 `false` |
| 自定义 stop token 声明 `Token& operator=(const Token&) = delete` | 提供拷贝赋值，例如成员均可赋值时用 `Token& operator=(const Token&) = default`，使类型满足 `std::copyable` |
| `std::stoppable_token_for<Token, Callback>` | 用 `std::stoppable_token<Token>`、`std::invocable<Callback>` 与 `std::stop_callback_for_t<Token, Callback>` 的所需构造约束表达兼容性 |
| `std::execution::sync_wait_with_variant(s)` | `std::this_thread::sync_wait_with_variant(s)` |
| `std::execution::empty_env` | `std::execution::env<>` 或 `forge::empty_env`（同一类型） |
| `std::execution::transfer_just(sch, values...)` | `forge::transfer_just(sch, values...)` 或 `std::execution::continues_on(std::execution::just(values...), sch)` |
| `std::execution::make_prop(q, value)` | `std::execution::prop(q, value)` |
| `write_env(env)` | `write_env(sndr, env)` |
| `unstoppable()` | `unstoppable(sndr)` |
| `sndr \| unstoppable` | `unstoppable(sndr)` |
| 用 `unstoppable` 组合 closures | 在自定义 `sender_adaptor_closure` 内调用 `unstoppable(sndr)` |
| `into_variant()` | `into_variant(sndr)` 或 `sndr \| into_variant` |
| `stopped_as_optional()` | `stopped_as_optional(sndr)` 或 `sndr \| stopped_as_optional` |
| `s = stopped_as_optional(child)` 后用 `sync_wait(s)` 取得仅右值类别支持的值类型 | 若只使用一次，改用 `sync_wait(std::move(s))`。需要复用时让左值签名给出可从右值交付参数构造的值类型 |
| 对缺少 const 签名的 child 使用 `sync_wait(std::as_const(s))` | 若可变签名有效且可从可变左值复制，使用 `sync_wait(s)` |
| `on(sch, closure)` 的非 pipeable closure 实参 | 使用 `then(f)` 等库 closure，或派生自 `sender_adaptor_closure` 的用户 closure |
| `on(sndr, sch, closure)` 的非 pipeable closure 实参 | 使用 `then(f)` 等库 closure，或派生自 `sender_adaptor_closure` 的用户 closure |
| `std::execution::bulk(sndr, shape, f)` | `forge::bulk(sndr, shape, f)` 或传入执行策略 |
| `std::execution::bulk(shape, f)` | `forge::bulk(shape, f)` 或传入执行策略 |
| `std::execution::bulk_chunked(sndr, shape, f)` | `forge::bulk_chunked(sndr, shape, f)` 或传入执行策略 |
| `std::execution::bulk_chunked(shape, f)` | `forge::bulk_chunked(shape, f)` 或传入执行策略 |
| `std::execution::bulk_unchunked(sndr, shape, f)` | `forge::bulk_unchunked(sndr, shape, f)` 或传入执行策略 |
| `std::execution::bulk_unchunked(shape, f)` | `forge::bulk_unchunked(shape, f)` 或传入执行策略 |
| `default_domain::transform_sender(sndr, env)` | `default_domain::transform_sender(tag, sndr, env)` |
| 自定义 domain 的两参数 `transform_sender(sndr, env)` 分支 | 提供 `transform_sender(tag, sndr, env)`。 |
| `env_domain_t<Env>` | `decltype(get_domain(env))` |
| `receiver_domain_t<R>` | `decltype(get_domain(get_env(rcvr)))` |
| `sender_domain_t<S, Env>` | `decltype(get_domain(get_env(sndr)))`。旧别名未使用 `Env`。 |
| `read_env_t` | `std::remove_cvref_t<decltype(read_env)>` |
| `value_types_of<S, Env>::type` | `value_types_of_t<S, Env>` |
| `error_types_of<S, Env>::type` | `error_types_of_t<S, Env>` |
| `sends_stopped_v<S, Env>` | `sends_stopped<S, Env>` |
| `receiver_of` | 用 `receiver` 和各 completion signature 的调用要求表达约束。 |
| `get_forward_progress_guarantee(sch)` 的 `weakly_parallel` 默认分支 | 提供 `sch.query(get_forward_progress_guarantee) const noexcept`。 |
| 两个形参相同、返回类型不同的重载分别要求 `scheduler<S>` 和 `scheduler<S> && std::copyable<std::remove_cvref_t<S>>`，依赖后者优先 | 两者现在会产生歧义。若第二个重载需要默认构造调度器，改用 `scheduler<S> && std::default_initializable<std::remove_cvref_t<S>>`。若没有额外要求，合并两个重载 |
| `sndr \| continues_on(sch)` | `continues_on(sndr, sch)` |
| `tag_invoke(get_env_t, const R&)` | `R::get_env() const noexcept` |
| `tag_invoke(std::get_stop_token_t, const E&)`（其他环境查询同样迁移） | `E::query(std::get_stop_token_t) const noexcept` |
| `tag_invoke(std::forwarding_query_t, Q)` | `Q::query(std::forwarding_query_t) const noexcept -> bool`，常量实参须产生常量结果 |
| `tag_invoke(set_value_t, R&&, V)`（`set_error` / `set_stopped` 同理） | `R::set_value(V) && noexcept` |
| `tag_invoke(start_t, O&)` | `O::start() & noexcept` |
| `tag_invoke(connect_t, S, R)` | 按 sender 的调用类别提供 `S::connect(R)` |
| `tag_invoke(schedule_t, const Sch&)` | `Sch::schedule() const` |
| `tag_invoke(get_completion_signatures_t, S, E)` | `S::get_completion_signatures<Self, Env>()` 静态成员模板 |
| `get_completion_signatures_t` 或保存原查询对象 | 对具体类型使用 `get_completion_signatures<S, E>()`，只需结果类型时用 `completion_signatures_of_t<S, E>` |
| `get_completion_signatures(s)` | `get_completion_signatures<decltype((s))>()`。若原来依赖隐含的空环境，显式传 `get_completion_signatures<decltype((s)), env<>>()` |
| `get_completion_signatures(s, e)` | `get_completion_signatures<decltype((s)), decltype((e))>()`。查询某个 receiver 的环境时用 `env_of_t<R>` |
| `s.get_completion_signatures(e)` 实例定制 | 将类型计算移到 `template<class Self, class Env> static constexpr auto get_completion_signatures()` |
| 静态成员只接受 `remove_cvref_t<Env>` 或只能在运行期调用 | 接受确切的 `Env`，需要时在函数内去掉限定。使用 `constexpr` 或 `consteval` 返回签名列表 |
| 无环境查询依赖双模板实参成员自动收到 `env<>` | 独立签名提供 `<Self>` 形式，环境相关签名由调用方显式传入环境类型 |
| 依赖 `get_env(std::move(r))` 调用 volatile receiver 的成员 | 若要使用该对象的环境，以可连接的左值 `r` 查询并连接，或提供非 volatile 的 receiver |
| `get_env` 返回 `volatile E&&` | 借用稳定存活的对象时返回 `volatile E&`，或按值返回非 volatile 的环境 |
| 成员 `connect` 返回 `Op&`，或依赖 `connect_result_t` 丢弃 `const` | 按值返回 `Op`。若成员返回 `const Op`，调用方按 `connect_result_t<S, R>` 保留 `const`，提供可在该对象上调用的 `start()` |
| 协程连接依赖显式复制构造函数传入左值 | 若类型可隐式移动且调用方移交所有权，使用 `connect(std::move(s), std::move(r))`，或提供可隐式调用的复制构造函数 |
| `connect(bulk_sender, r)` 的回调可能抛出，`r` 只接收值 | 让 `r` 同时提供 `void set_error(std::exception_ptr) && noexcept`，并处理其余声明的完成 |

当前 `continues_on` 是二参数 CPO。P3826R3 把原 `schedule_from` 的措辞移入
`[exec.continues.on]` 后只规定了该形式。如后续 LWG 问题或提案恢复 pipeability，
backport 将随工作草案更新。`starts_on(sch, sndr)` 与 `schedule_from(sndr)`
也按各自的 CPO 调用形式提供。[工作草案](https://eel.is/c++draft/exec.continues.on)

`<forge/bulk.hpp>` 的三个入口调用相应标准 adaptor 并传入 `std::execution::seq`。
它们需要原生 execution policy 对象，并要求已注入 execution backport 或有完整原生
senders。Forge 的 pipe closure 只绑定 shape 和 callback，应用时才把 `seq` 传给直接调用，
因此不要求 policy 可复制。Backport 实现按索引顺序执行，`bulk_chunked` 对正数 shape 执行一个 chunk。
`forge::transfer_just` 组合 `just` 与 `continues_on`，可用于完整原生实现。

`forge::sync_wait` 与 `std::this_thread::sync_wait` 是同一个对象，原生与 backport
均要求恰好一个 value completion signature。`set_value_t()` 是一个签名，结果值为
`tuple<>`。`sync_wait_with_variant` 通过 `into_variant` 在 decay 后按 tuple 类型去重。
无 value completion 的 sender 经 `into_variant` 后仍无 value completion，因此
无法形成 `sync_wait_with_variant` 所需的结果类型，调用违反其结果类型的 Mandate。

`forge::empty_env` 在两种模式下均为 `std::execution::env<>`。
签名查询的选择顺序与环境区别见[按类型查询完成签名](#按类型查询完成签名)。

### when_all 的 WD 存储环境

`[exec.when.all]/9` 与 /10 用带内部 stop token 的环境检查并连接 child，
/13 则用外层 receiver 环境的 FWD-ENV 计算所有 value slots。若任何 child 在
FWD-ENV 下无法形成单一 value tuple，整个存储类型为 `tuple<>`。
依赖 stop-token 类型或 forwarding query 分类的 child 可能在两个环境中声明不同
value 类型。实现采用 /13 的存储类型与 /15.1 的交付形式。即使某个 child 没有
value completion，空存储下的 started 分支仍包含 `set_value(rcvr)`，因此签名包括 `set_value_t()`。

### sync_wait_with_variant 的 WD 返回类型

`[exec.sync.wait.var]/1` 将 `Sndr` 定义为 `decltype(into_variant(sndr))`。
/2 与 /3 使用 `[exec.sync.wait]/3` 定义的结果类型。若适配后的 sender 在
`sync-wait-env` 中唯一的 value 是 `V`，按字面计算得到 `optional<variant<tuple<V>>>`。
Backport 采用参考实现 stdexec 的扁平类型 `optional<V>`，符合 /4.2.1
直接交付 tuple 的 variant 的意图，也让调用代码在切换到遵循参考实现的原生库时保持源码兼容。
该起草错误例外记录在符合性台账中，并随 LWG 的解决方案更新。
[工作草案](https://eel.is/c++draft/exec.sync.wait.var)
[stdexec 源码](https://github.com/NVIDIA/stdexec/blob/main/include/stdexec/__detail/__sync_wait.hpp)

### Coroutine 桥的 WD 措辞问题

`[exec.awaitable]/5` 的 `has-as-awaitable` 将 promise 写成 `Promise&`，但
`coroutine_handle` 需要 promise 类型；实现使用无引用的 Promise。
`[exec.as.awaitable]/1` 的 `awaitable-sender` 要求 `unhandled_stopped`，/7.4 却不再使用
该 concept；停止的 ill-formedness 因此由 connect 的 receiver-of Mandate 决定。
[LWG 4547](https://cplusplus.github.io/LWG/issue4547) 在 /2 增加 deduction guide，
使 /7.4 按适配后表达式的 cv/ref 类别推导 `Sndr`；符合条件的左值按引用保存和连接。
由于 backport 的 `as_awaitable` 是函数，sender bridge 在构造时依次求值并保留准备链中的
prvalue：promise environment、变换结果、变换后 sender 的 environment、completion adaptor。
引用中间结果不复制；若不适配，变换结果直接作为 prepared sender 保存。即使 prepared sender
按值返回，它也可能借用这些中间对象。桥先销毁 operation，再销毁其保存的 prepared sender，
最后按构造的逆序销毁保留的中间对象，以模拟 WD 完整表达式的生命周期。存储不把这些中间类型
引入 `operator co_await` 的 ADL。外部借用对象仍须由调用方保留到 awaitable 及其 operation 销毁。
与 WD 仅供说明的 `sender-awaitable<Sndr, Promise>` 不同，backport 的 bridge 类型还取决于
内联保留存储的大小和对齐。即使 prepared sender 和 promise 类型相同，若两条准备链的存储布局
不同，在同一个推导返回类型的函数中分别返回两个 bridge 也会因类型不一致而失败。同理，
只接受某个具体 bridge 类型的 `operator co_await` 重载可能对其中一条准备链被选中，而另一条
仍使用 bridge 自身的 awaiter；bridge 自身的连接、完成和销毁路径不依赖存储布局。
[LWG 4357](https://cplusplus.github.io/LWG/issue4357) 要求 `[exec.connect]/5` 用
`is_void_v` 判断结果类型，因此 cv-qualified `void` 也触发零参数 `set_value`。
协程连接不会把已变换的 awaitable 作为新的原始 sender 再做一轮签名查询。
原 sender 公布的额外完成在实际连接时仍须由 receiver 处理。
