# 拼接视图

链接 `forge::std` 并包含 `<ranges>`。C++26 的
[`std::views::concat`](https://eel.is/c++draft/range.concat) 按顺序遍历各段，
无需把元素先复制到同一容器中。单个输入范围沿用 `views::all` 的类型和所有权。

```cpp
#include <ranges>

constexpr bool example() {
    int first[]{1, 2};
    int last[]{3, 4};
    auto items = std::views::concat(first, std::views::empty<int>, last);
    items[2] = 9;
    return items.size() == 4 && last[0] == 9;
}
static_assert(example());
```

[分段采样示例](../../example/containers/ranges_concat_example.cpp)把早晚两组读数和中间的空段拼成一个视图。
写入 `samples[2]` 会改动晚间数组的第一个元素，随后用 `std::ranges::equal` 核对整段数据。

- 视图会引用示例中的数组。使用迭代器时还需保持拼接视图本身存活。
  多个范围的引用类型须兼容，混合类型有时会按值返回元素。
- 仅提供单遍迭代的输入也可以参与拼接。即使所有输入都是随机访问范围，
  除末段外的范围也必须同时满足 `common_range` 和 `sized_range` 才能随机访问。
- `FORGE_RANGES_CONCAT_FULL` 探针要求 `__cpp_lib_ranges_concat >= 202403L`、
  基本遍历、按值解引用时的迭代器类别和 `reserve_hint()`。只提供部分接口时保留原生实现，测试仅覆盖可用子集。
  确认原生名字与宏均缺失才注入回移，并由 `<ranges>` 定义特性宏。
- 各段都有容量估计时，`reserve_hint()` 返回各段估计值之和。每段优先使用确切大小，
  其次尝试成员和 ADL 提示，联合体类型的视图也可以提供 ADL 提示。
  在没有原生 `ranges::reserve_hint` 的库上，这项适配局限于视图成员。
  `views::as_input` 的退位判定独立。
