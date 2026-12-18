# `forge::erased_sender` 设计与限制

`forge::erased_sender<CompletionSignatures>` 在保留完成签名的同时隐藏具体 sender 类型。
可用它给接收多种 sender 的函数提供统一参数类型，再通过 `connect` 连接接收器。

## 头文件与声明

```cpp
#include <forge/erased_sender.hpp>

namespace forge {

template<class CompletionSignatures>
class erased_sender;

} // namespace forge
```

`<forge/execution.hpp>` 也会包含该头。

## 与 `any_sender_of` 的关系

只需等待单一 value 形状的结果时，可选 `forge::any_sender_of<CompletionSignatures>`。
它提供 `sync_wait()`，错误通过异常传出。需要连接自定义接收器、处理多种 value 形状
或保留具体错误类型时，使用 `forge::erased_sender`。

## 支持范围

支持的 completion signatures：

- 任意数量的唯一 `set_value_t(Vs...)` value 形状，保留参数的引用类别；
- 任意数量显式声明的 `set_error_t(E)` error 形状，保留参数的引用类别；
- 可选 `set_stopped_t()`。

不支持：

- allocator-aware erased storage；
- semantic equality；
- SBO；
- 任意自定义 receiver env query 透传。

Error erasure 是闭集模型：source sender 声明的每个 `set_error_t(E)` 都必须出现在
`erased_sender<CompletionSignatures>` 的目标签名里，未声明 error type 会在构造或
connectability 检查时被拒绝。不会提供“任意 error 动态兜底”。

## 所有权模型

`erased_sender` 在堆上存储擦除后的状态。

- erased sender 持有 erased source state；
- `connect(erased_sender, receiver)` 创建 heap-owned erased operation；
- erased operation 拥有 concrete operation state；
- operation 额外持有 source state，避免 concrete operation 引用 source sender 时悬垂；
- `start()` 只转发到 concrete operation state。

`erased_sender` 本身是 move-only。可拷贝 source sender 按 `S&` 查询签名，并以存储后的
lvalue 形式连接到 erased receiver；move-only source 按 `S` 查询签名并以右值连接。
move-only source 只允许一次连接尝试，即使该尝试抛异常，后续连接也抛
`std::runtime_error`。已消费的 source state 仍由 operation 持有，保证 concrete
operation 借用 source 时的清理顺序。

通过标准 `std::execution::connect` 连接时应使用 `std::move(sender)`。右值连接会移空
sender。直接调用左值或 const 左值的成员 `connect` 是 Forge 扩展，多个连接共享
source state。仅当底层 source 可拷贝时才能重复连接。包装器本身不满足 `sender<S&>`。

## Value dispatch（值分发）

实现使用 Forge-local type-list 和 exact tuple dispatch：

- 每个 value shape 按 execution `MATCHING-SIG` 规则归一为 `tuple<Vs&&...>`
  dispatch key；因此声明 `T` 与 `T&&` 都匹配 xvalue completion，而 `T&` /
  `const T&` 保持不同引用类别；
- source sender 实际调用 `set_value` / `set_error` 时，参数类别必须与其声明的
  completion signature 经上述引用折叠后的类别一致；例如声明 `set_value_t(T)`
  却传入 `T` lvalue 不属于该签名；
- reference elements 只在 source completion 的同步调用栈内借用，不存进 operation
  state；
- 多 value shape 通过生成的 erased receiver 分发表按实际 completion 分派；
- 下游按目标 `CompletionSignatures` 声明的 value category 接收参数，因此
  `split` 的共享 `const T&` 不会被 materialize 成副本或改成 `T&&`；
- 分发仅依赖 `<execution>` 的公开接口。

## Error、stopped 与 env

`set_error` 会按目标 `CompletionSignatures` 中声明的 exact error type 和引用类别分派并
原样交给下游 receiver。`std::exception_ptr` 只是其中一种普通 error type，不再是唯一支持
类型。

`set_stopped_t()` 只有在 `CompletionSignatures` 声明时才属于有效契约。

接收器环境只传播 stop token。擦除后的接收器将下游的 stop token 包装为
`forge::any_stop_token`，源 sender 可通过 `get_stop_token` 取得它。

## 测试覆盖

当前测试覆盖：

- 单 value shape；
- 多 value shape 分派；
- 零参数 `set_value_t()`；
- `set_error_t(std::exception_ptr)`；
- 多 typed error 形状；
- `split` 共享 value 的 `const&` 分派；
- reference-qualified typed error 分派；
- `set_stopped_t()`；
- undeclared typed error 编译期拒绝；
- downstream stop token 传播；
- move-only source sender；
- sanitizer gate 下的 erased operation/receiver 生命周期。
