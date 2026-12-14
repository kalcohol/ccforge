# 整数饱和运算

链接 `forge::std` 并包含 `<numeric>`，即可使用工具链或回移提供的五个 C++26 函数。
当结果超出目标类型的可表示范围时，它们返回最近的边界值。
这些函数均为 `constexpr` 和 `noexcept`。

```cpp
#include <limits>
#include <numeric>

using Byte = unsigned char;
constexpr Byte peak = (std::numeric_limits<Byte>::max)();
static_assert(std::saturating_add(peak, Byte{1}) == peak);
static_assert(std::saturating_sub(0u, 3u) == 0u);
static_assert(std::saturating_mul(peak, Byte{2}) == peak);
static_assert(std::saturating_div((std::numeric_limits<int>::min)(), -1)
              == (std::numeric_limits<int>::max)());
static_assert(std::saturating_cast<unsigned>(-1) == 0u);
```

四个二元函数从两个参数推导相同的有符号或无符号整数类型。
`signed char` 和 `unsigned char` 可用，普通 `char`、其他独立字符类型和 `bool` 不参与。
`saturating_div` 的除数须非零。

按[算法通用要求](https://eel.is/c++draft/algorithms.requirements)，
四个二元函数应由参数推导类型，显式指定模板实参时能否编译和调用行为均未指定。
[LWG 4593](https://cplusplus.github.io/LWG/issue4593) 明确允许为
`saturating_cast<R>(x)` 指定目标类型 `R`。例如要把整数 `n` 限制到
`Byte` 的范围再加一，可写 `std::saturating_add(std::saturating_cast<Byte>(n), Byte{1})`。

[亮度调节示例](../../example/numerics/saturation_arithmetic_example.cpp)先用 `saturating_cast` 把负值限制到零。
调暗和调亮时，两边的操作数都用 `unsigned char`，使 `saturating_sub` 和 `saturating_add` 在通道自身的上下界截断。

## 工具链接管

[P4052R0](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/p4052r0.html)
将五个函数改为[工作草案中的现名](https://eel.is/c++draft/numeric.sat)。
CMake 在消费方选定的语言模式中探测 `SATURATION_ARITHMETIC`。

- 原生宏达到 `202603L` 且代表性常量表达式、类型和异常说明通过时，使用原生实现。
- 只要任一新名称已经声明，或发现当前或未知版本的宏，完整探测未通过时就警告并退位。
- 缺少所有新名称，且宏缺失或仅为旧值 `202311L` 时，注入回移。
  引入 `<numeric>` 后 `__cpp_lib_saturation_arithmetic` 为 `202603L`。
  单独包含 `<version>` 仍反映工具链的原生能力。

旧版标准库可能仍提供 `add_sat` 等旧名。Forge 保留厂商声明，只提供新名称。
