# 固定容量序列和可选引用

`std::inplace_vector<T, N>` 把最多 N 个连续元素存放在自身内部。它适合有明确容量上限、希望避免容器扩容分配的场合。元素本身仍可能分配内存。需要可增长容量时可以用 `std::vector`。

```cpp
#include <inplace_vector>
#include <optional>

int main() {
    std::inplace_vector<int, 1> values;
    std::optional<int&> slot = values.try_push_back(1);
    if (!slot) return 1;
    *slot = 7;
    return values.front() == 7 && !values.try_push_back(2) ? 0 : 1;
}
```

[采样示例](../../example/containers/inplace_vector_example.cpp)用 `try_push_back` 向容量为 2 的批次追加三次。
前两次通过返回的引用校准读数，第三次得到空值，调用者据此记录一次拒收。

## 插入和失效

- 普通追加超出容量会抛出 `std::bad_alloc`。可以先用 `capacity()` 和 `size()` 计算余量。
- 按[工作草案的修改操作](https://eel.is/c++draft/inplace.vector.modifiers)，`try_push_back` 与 `try_emplace_back` 返回 `std::optional<T&>`。容量已满时它们返回空值，元素构造本身仍可能抛出异常。调用 `unchecked_*` 前，调用方应保证有剩余容量。
- 末尾追加保留先前元素的引用。中间插入或擦除会使操作位置及其后的迭代器和引用失效。不要通过先前保存的可选引用访问已经失效的元素。
- 容量为零的特化为空类型。回移在 C++23 上为简单平凡元素提供常量求值路径。编译器对联合体成员生命期的支持各异，非平凡元素宜使用运行期路径。

## 元素比较

容器的 `<=>` 按字典序比较。仅为元素定义 `operator<` 也可以得到
`std::weak_ordering`，前提是比较结果满足[布尔测试要求](https://eel.is/c++draft/concept.booleantestable)。
若原来的 `operator<` 通过 `return compare(a, b);` 返回禁用了逻辑取反的代理，
可将返回类型改为 `bool`，并写成 `return static_cast<bool>(compare(a, b));`。

## 从范围构造

若工具链的 `<ranges>` 提供 C++23 [`std::ranges::to`](https://eel.is/c++draft/range.utility.conv.to)，可以将单遍输入通过管道直接收集到固定容量容器中。

```cpp
#include <inplace_vector>
#include <ranges>
#include <sstream>

int main() {
    std::istringstream input("1 2 3 4 5 6 7");
    auto odds = std::ranges::istream_view<int>(input)
              | std::views::filter([](int n) { return n % 2 != 0; })
              | std::ranges::to<std::inplace_vector<int, 4>>();
    return odds.size() == 4 && odds.back() == 7 ? 0 : 1;
}
```

按 [`from_range` 构造要求](https://eel.is/c++draft/inplace.vector.cons)，若范围大小是常量表达式，则不能超过容量。运行期才发现超出容量时会抛出 `std::bad_alloc`。工具链仅支持 `std::from_range` 时，可直接调用 `std::inplace_vector<int, 4>(std::from_range, input_range)`。

## 可选引用

`<optional>` 保留工具链的主模板。回移提供[左值引用特化](https://eel.is/c++draft/optional.optional.ref)。它不拥有对象，赋值和 `emplace` 改变引用目标，写入 `*slot` 才会修改目标。可迭代的特化是含零或一个元素的借用范围。销毁包装对象不影响目标对象的生命期。

[库存查询示例](../../example/utilities/optional_ref_example.cpp)按品名查找库存，找不到时返回 `std::nullopt`。
给 `stock` 赋值会切换到另一件商品，给 `*stock` 赋值则直接更新当前商品的库存。访问引用期间，库存表中的对应元素须保持有效。

[`value_or`](https://eel.is/c++draft/optional.ref.observe) 按 [LWG 4406](https://cplusplus.github.io/LWG/issue4406) 返回去除顶层 cv 限定的值。`T&` 和后备参数都必须能隐式转换为该类型，即使当前引用为空也适用。需要保留引用时可用 `or_else`，已有值时它保留原有绑定。

构造检查优先使用标准的 `reference_constructs_from_temporary` 或编译器内建。两者均缺失时，某些用户自定义的常量引用转换会被保守拒绝。返回值对象的 `transform` 使用工具链的 C++23 单子操作。

若要把 `optional<T&>` 的值用作常量模板实参，请用目标编译器直接验证。
[标准草案对引用特化的结构化类型要求](https://github.com/cplusplus/draft/blob/n5070/source/utilities.tex#L4903-L4912)
涉及模板实参的等价性。回移支持常量求值的操作，但不保证该特化能作为结构化类型使用。

此回移不替换普通 `optional<T>`、工厂函数和格式化设施。它保留厂商的 `__cpp_lib_optional` 数值，不能据此判断回移是否可用。使用时可通过 CMake 编译检查目标表达式。引入 `<inplace_vector>` 后，容器回移定义 `__cpp_lib_inplace_vector` 为 `202603L`。项目不覆盖 `<version>`。

## 工具链交接

两个组件各自探测。声明不完整的原生实现也会接管对应头文件，并在配置时报告警告。没有原生容器时，回移要求工具链提供 `std::from_range`，并且原生或回移的可选引用能构造容器的返回值。缺少任一条件时，配置报告 `INPLACE_VECTOR=UNAVAILABLE`。具体规则见[原生交接](../native-handoff.md)。
