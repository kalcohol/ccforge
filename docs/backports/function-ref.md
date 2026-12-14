# 非拥有函数引用

`<functional>` 中的 [`std::function_ref`](https://eel.is/c++draft/func.wrap.ref) 适合在一次调用内借用回调。它保存调用入口和绑定目标，不复制函数对象，也不管理目标的生命期。调用者须保证目标在每次调用时仍然有效。临时 lambda 可以传给同步调用且不保存回调的函数。要把回调排进稍后执行的队列，需另行安排目标的所有权。

```cpp
#include <functional>
#include <utility>

struct counter {
    int value = 0;
    void add(int delta) noexcept { value += delta; }
};

void apply_pair(std::function_ref<void(int) noexcept> apply) noexcept {
    apply(3);
    apply(4);
}

int total() {
    counter c;
    apply_pair({std::cw<&counter::add>, c});
    return c.value;
}
```

`function_ref<R(A...) const>` 通过常量引用调用绑定的函数对象。即使包装对象自身为 `const`，只要签名不带 `const`，仍可调用目标的非常量重载。`noexcept` 签名要求调用和返回值转换均不抛异常。

可从函数指针、`std::cw<&function>` 或带绑定对象的 `std::cw<&T::member>` 推导签名。普通函数指针必须非空，按值保存。使用成员指针时，将成员包装为编译期常量，绑定对象可传左值或非空指针。直接从 lambda 构造需明确写出签名。要改绑到另一个函数对象，先为它构造新的 `function_ref` 再赋值。相同参数和返回类型下，去除 `const` 或 `noexcept` 限定的兼容转换复制原目标，之后重绑源包装不会改变副本。

[读数报警示例](../../example/utilities/function_ref_example.cpp)把捕获局部变量的 lambda 传给 `report_high`。
函数逐项检查读数，只在超过阈值时调用回调。函数返回后，调用者可以直接检查报警次数和最后一次的读数。

## 原生交接

链接 `forge::std`。回移通过 `<functional>` 定义 `__cpp_lib_function_ref` 为 `202604L`，不修改 `<version>`。配置中的 `FUNCTION_REF` 探测会检查常量绑定、推导和兼容赋值。已有声明或宏时使用原生实现，`202603L` 的旧接口只运行通过探测的公共子集。未提供原生接口时，回移使用工具链的 C++23 `std::invoke_r` 和原生或回移的 [`std::constant_wrapper`](mdspan.md)。依赖不满足时报告 `UNAVAILABLE`，其他回移启用的共享头目录也不会引入这个组件。
