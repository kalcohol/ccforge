# 缓存当前元素

若转换函数解析一条记录，而过滤条件和消费代码都要读取解析结果，可以在转换后插入
`std::views::cache_latest`。该 C++26 适配器在 C++23 下通过 `forge::std` 和
`<ranges>` 使用。

```cpp
#include <ranges>

constexpr bool example() {
    int values[]{3, 5};
    auto squares = values | std::views::transform([](int x) { return x * x; })
                          | std::views::cache_latest;
    auto it = squares.begin();
    int& first = *it;
    ++first;
    if (*it != 10 || values[0] != 3) return false;
    ++it;
    return *it == 25;
}
static_assert(example());
```

[读数示例](../../example/containers/ranges_cache_latest_example.cpp)先把字段转换成
`optional<int>`，再缓存并过滤。过滤条件读取当前元素后，循环体可以直接沿用解析结果。

## 结果的存活期

- 对按值产生的结果，视图拥有当前位置的缓存。推进迭代器会先销毁缓存。
  若下游需要保留该值，请在推进前复制或移出。复制视图不会复制缓存。
- 对按引用产生的结果，视图保存所引用对象的地址。底层对象必须保持有效，
  通过返回的左值修改对象会影响原数据。
- 迭代器依赖父视图。按单遍方式消费，避免同时推进多个迭代器或跨线程共享缓存。
  `ranges::iter_move` 和 `ranges::iter_swap` 委托给底层迭代器，可能再次求值。
- 只需把范围作为单遍输入传递时，可用 [as_input](as-input.md)。
  若下游需要多遍遍历，考虑先把结果存进容器。

## 原生让位

[范围条文](https://eel.is/c++draft/range.cache.latest)规定了适配器及
`std::ranges::cache_latest_view`。[LWG 4235](https://cplusplus.github.io/LWG/issue4235)
补充了 `reserve_hint()`。容量估计与 [as_input](as-input.md#容量估计) 使用相同的规则。

`RANGES_CACHE_LATEST` 独立检测 `__cpp_lib_ranges_cache_latest >= 202411L`、迭代、
按值缓存和容量估计。检测到部分原生支持时，Forge 警告并让位。
只有在没有相关声明和宏且宿主提供 C++23 的 `range_adaptor_closure` 时才注入回移。
