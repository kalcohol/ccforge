# 从零开始的索引范围

链接 `forge::std` 并包含 `<ranges>`，即可在支持回移的 C++23 工具链上使用
C++26 的 `std::views::indices(n)`。它依次提供半开区间 `[0, n)` 中的索引，
适合同时访问多个等长的序列。

```cpp
#include <array>
#include <ranges>

constexpr bool example() {
    std::array<int, 3> values{4, 5, 6};
    for (auto i : std::views::indices(values.size()))
        values[i] += static_cast<int>(i);
    return values[2] == 8;
}
static_assert(example());
```

[比较两组读数](../../example/containers/ranges_indices_example.cpp)使用对应位置的读数
计算总增量。若不需要位置，直接遍历元素即可。

## 索引类型

令 `T` 为去掉引用和顶层 cv 限定后的参数类型。
[范围条文](https://eel.is/c++draft/range.iota.overview)将调用定义为
`std::views::iota(T(0), n)` 的等价表达式。这样起点和终点采用相同的类型，
传入 `size_t` 得到的索引也为 `size_t`。边界须为非负的整数式值，
排除 `bool`、枚举和仅可隐式转换为整数的用户类型。
标准库内部使用的宽整数类还需要支持上述 `iota` 表达式。
某个类型可以表示迭代器的距离，并不保证可以用它生成索引。

## 原生让位

`RANGES_INDICES` 独立探测 `__cpp_lib_ranges_indices >= 202506L`、索引类型和迭代能力。
只有名称或只有宏时，Forge 会给出警告并让位。两者都不存在时由 `<ranges>`
注入回移。该决定与其他范围适配器的原生支持程度无关。
