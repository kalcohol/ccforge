# 单遍输入视图

链接 `forge::std` 并包含 `<ranges>` 后，可使用 C++26 的
`std::views::as_input` 和 `std::ranges::as_input_view`。
[工作草案](https://eel.is/c++draft/range.as.input)采用
[P3828R1](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p3828r1.pdf)
的新名称。Forge 不提供早期的 `to_input` 拼写。

```cpp
#include <ranges>

constexpr bool example() {
    int data[]{1, 2, 3};
    auto input = data | std::views::as_input;
    static_assert(std::ranges::input_range<decltype(input)>);
    static_assert(!std::ranges::forward_range<decltype(input)>);
    static_assert(!std::ranges::common_range<decltype(input)>);
    auto it = input.begin();
    ++it;
    return *it == 2 && input.end() - it == 2;
}
static_assert(example());
```

该适配器使后续算法按单遍输入范围处理数据。若输入已经是单遍且迭代器与哨兵类型不同，
它直接返回 `views::all` 的结果。其他输入会包装成 `as_input_view`，保留底层哨兵、
引用、借用属性和可用的大小信息。包装后迭代器只能移动，后置递增返回 `void`。
借用属性只影响迭代器能否脱离视图使用，底层数据仍须存活。

[账户峰值示例](../../example/containers/ranges_as_input_example.cpp)把一组收支金额经 `views::as_input` 传给 `peak_balance`。
这样可以用普通数组检验算法能否处理单遍输入。算法只保存当前余额和迄今的最高余额。

## 容量估计

`reserve_hint()` 对有大小的范围返回大小，否则按
[容量估计规则](https://eel.is/c++draft/range.prim.size.hint)依次尝试成员和 ADL 自由函数。
联合体类型的视图也可以通过友元函数 `reserve_hint(const V&)` 提供估计值。
支持 `__cpp_lib_ranges_reserve_hint` 的标准库直接提供查询。较老的标准库上由私有辅助函数
实现视图成员所需的左值查询，不额外声明公共的 `std::ranges::reserve_hint`、
`std::ranges::approximately_sized_range` 或该宏。

## 工具链接管

`RANGES_AS_INPUT` 在消费方的语言模式下独立探测。

- 宏 `__cpp_lib_ranges_as_input` 至少为 `202502L`，且核心迭代、借用和容量估计探测均通过时，使用完整原生实现。
- 仅有宏、类模板、适配器名称或部分行为时，配置会给出警告并退位。核心迭代能通过时继续运行相应测试。
- 工具链没有这些声明，且提供 C++23 的 `std::ranges::range_adaptor_closure` 时，注入回移并在 `<ranges>` 定义特性宏。
- 缺少该基础设施时，配置报告 `UNAVAILABLE` 并保留标准库原有的 `<ranges>`。
