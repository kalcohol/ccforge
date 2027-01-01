# `std::simd` backport 说明

`std::simd` 以 C++26 的 [`<simd>` 提要（N5050）](https://github.com/cplusplus/draft/blob/n5050/source/numerics.tex#L16789-L17613)
为接口基线。回移实现还提供下文列出的 C++29 功能。

## 如何使用

包含 `<simd>` 并链接 `forge::std`（需要扩展时使用 `forge::forge`），采用 C++23 或更新模式。
使用回移时，[单独包含 `<simd>`](../../test/simd/compile/test_simd_include.cpp) 即可使用向量的迭代器接口。
MSVC 通过 CMake 使用时由 `forge.cmake` 添加 `/Zc:__cplusplus`。
直接包含 backport 的 MSVC 构建必须自行启用 `/Zc:__cplusplus`。

```cpp
#include <simd>
using V = std::simd::vec<float, 4>;
V values(2.0f);
auto doubled = values + values;
// doubled contains four lanes with value 4.
```

## 特性宏

| 包含 `<simd>` 后的特性宏 | [C++26 DIS](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5050.pdf) 原生探测下限 | Forge 回移值 |
| --- | --- | --- |
| `__cpp_lib_simd` | `202603L` | `202606L` |
| `__cpp_lib_simd_complex` | `202502L` | `202502L` |
| `__cpp_lib_simd_permutations` | `202506L` | `202506L` |
| `__cpp_lib_simd_bitops` | 无要求 | `202607L` |

[Brno 通过的 C++29 提案](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5055.html)
中，P3319R6 增加 `iota<T>`，核心宏升至 `202606L`。
P3793R2 的 `shl` / `shr` 对应 `__cpp_lib_simd_bitops >= 202606L`，
P3772R2 的 `bit_reverse`、`bit_repeat`、`bit_compress` 和 `bit_expand`
对应 `__cpp_lib_simd_bitops >= 202607L`。需要这些功能的调用方应分别检查对应宏。

[C++29 工作草案 N5070](https://github.com/cplusplus/draft/blob/n5070/source/numerics.tex#L16924-L16930)
还为 `clmul` 增加了向量重载，有独立的 `__cpp_lib_simd_clmul` 宏。
Forge 回移未提供这项功能，C++26 原生探测也不要求它。

## Native 让位

`ForgeProbeSimd.cmake` 检查三项 C++26 宏和一组代表性调用，包括归约、数学函数、
`popcount`、复数、加载、存储、聚集、散射和排列。通过后使用原生 `<simd>`，
启用 `simd_example` 和 `simd_scanline_example`。这里的“完整原生”只表示通过上述探测。
若只检测到部分原生支持，则警告并让位，跳过依赖 SIMD 的示例。
两种原生路径均由宿主决定其余功能和宏。没有原生支持时注入回移，
同时启用 `simd_complete_example` 及包含后续功能的回移测试。

`native_handoff_cpp26_simd_configure` 使用仅提供探测和示例所需签名的合成头，
检查 C++26 原生交接与示例构建。`native_handoff_partial_simd_configure`
覆盖声明不全的宿主。两项测试只验证交接机制。

统一策略见 [native handoff](../native-handoff.md)。`FORGE_FORCE_SIMD_BACKPORT` 只用于诊断，具有 ODR 风险。

## 覆盖范围

### 公开 API

- **核心 API**：`std::simd::basic_vec<T, Abi>`、`std::simd::vec<T, N>`、`std::simd::mask<T, N>`、构造/转换/下标/算术/比较/位运算
- **内存操作**：`partial_load`/`partial_store`、`unchecked_load`/`unchecked_store`
  （含 flags、mask、range 重载），以及 `partial_gather_from` /
  `unchecked_gather_from` / `partial_scatter_to` / `unchecked_scatter_to`
- **归约与排列**：scalar/vector `reduce`、`reduce_min`/`reduce_max`、
  `reduce_min_index`/`reduce_max_index`、`chunk`/`cat`、`permute`、`select`、`compress`/`expand`
- **创建与可见性**：`iota<T>` variable template、两个 `basic_vec` deduction guides，
  以及 `[simd.syn]` 要求加入顶层 `std` overload set 的 math/bit/complex declarations
- [性能特征与归约顺序](#性能特征与归约顺序)说明默认宽度、显式向量算术和逐元素回退路径。

special-math 向量重载在有效域内逐 lane 遵循对应的标量特殊函数语义。
[simd.math] 对标量域错误所对应的 lane 不规定结果，也不保证通过 `errno` 报告。
因此非法实参不承诺跨标准库统一的返回值或错误报告方式：Forge fallback 返回 NaN，
转发原生标量库的路径保留其可能抛出的异常，不额外捕获或归一化。
标准把 Bessel 的
`nu >= 128`，以及球 Bessel / 球 Neumann / 球谐的阶数 `>= 128` 明确定为
implementation-defined。Forge 的多项式 fallback（Hermite、Laguerre、Legendre、
associated Laguerre / Legendre 和 spherical Legendre）在 degree `>= 1024` 时
直接返回 NaN；associated Laguerre 的 order `>= 1024` 同样返回 NaN，不进入递推。
associated Legendre 的 `m > l` 零值规则仍优先保留。
Hermite、普通/associated Laguerre 和 associated Legendre 的 fallback 使用
缩放递推，保留超出中间标量范围但最终可表示的项；不依赖 `long double` 的扩展指数范围。
球 Bessel / Neumann fallback 同样在 degree `>= 1024` 时返回 NaN，不进入递推。
球 Neumann fallback 的种子与递推项使用缩放表示，避免中间溢出污染可表示的最终值。
这些预算只描述 Forge fallback，不覆盖转发给原生标量库的实现；
超高阶数值质量不计入 portable conformance 承诺。
定义范围内的 fallback 会在 LLVM/libc++ lane 通过
直接调用与 public `std::simd` 调用共同验证；不能用会转发原生标量 special math 的
libstdc++ lane 充当 fallback oracle。
`riemann_zeta` 的极点邻域使用 Laurent 局部展开，并在其余 Hasse 路径用
`expm1` 计算解析延拓分母，避免 `s` 接近 1 时由相近数相减造成无穷或错号。
`ellint_3` / `comp_ellint_3` 在一般模数路径使用 Carlson `RF` / `RJ`，
负 characteristic 通过保留 complement 的解析变换处理；极端完整端点的
退避由相对误差界控制。零模数路径使用闭式表达式并显式区分极点两侧。

### 处理不足一组的输入

`unchecked_load` 和 `unchecked_store` 要求传入的范围至少有一整组元素。
已知长度足够时，可以一次处理完整的一组。对于最后不足一组的数据，改用
`partial_load` 和 `partial_store`。部分加载会把缺少的位置补零。
筛选条件能选中零时，要同时判断位置是否属于输入。

例如，下面的函数从至多 8 个字节中选出不小于阈值的值，按原顺序写回。
调用方提供独立的输出空间，长度至少等于输入长度。返回值是实际写入的字节数。

```cpp
#include <cstddef>
#include <cstdint>
#include <simd>
#include <span>

std::size_t filter_block(std::span<const std::uint8_t> input,
                         std::span<std::uint8_t> output, std::uint32_t threshold) {
    namespace sx = std::simd;
    using V = sx::vec<std::uint32_t, 8>;
    const auto values = sx::partial_load<V>(input);
    const V lane([](auto i) { return static_cast<std::uint32_t>(i); });
    const auto valid = lane < V(static_cast<std::uint32_t>(input.size()));
    const auto keep = valid & (values >= V(threshold));
    const auto count = static_cast<std::size_t>(sx::reduce_count(keep));
    sx::partial_store(sx::compress(values, keep), output.first(count), sx::flag_convert);
    return count;
}
```

两参数 `compress` 只有前 `count` 个位置的值由选择结果确定。若还要使用其余位置，
可用三参数形式显式传入填充值。这里加载时把字节扩宽成 32 位无符号整数，
写回时用 `flag_convert` 允许窄化。该标记不提供饱和运算。

### 输出放不下一组结果时

[按行筛选像素](../../example/numerics/simd_scanline_example.cpp)每次计算 8 个像素，
调用方每次只接收 2 个位置。若第一组选中了 5 个位置，第一次 `pull` 交付前 2 个，
第二次交付接下来的 2 个。第三次先交付剩下的 1 个，再从下一组补足或在行尾返回。
这样只需暂存一组位置。灰度写入可以先于位置交付完成，`done()` 要同时检查行尾和暂存区。

传入空的输出范围会暂停扫描。一次返回 0 也可能表示这一行剩下的像素全部未选中，
所以用 `done()` 判断何时切换到下一行。扫描期间保留该行的输入和输出存储。
示例每行有 11 个像素，行距为 16 字节。第二行的逻辑位置从 11 开始，填充字节不参与计算。

## 限制与偏差

### 性能特征与归约顺序

回移的 `basic_vec` 用数组保存元素。运行时的加、减、乘、除会按编译目标、元素类型和
向量宽度选择[算术实现](../../backport/cpp26/simd/detail/vector_ops.hpp)。
例如，启用 AVX2 的 GCC 和 Clang 可以用 `vector_size` 扩展一次乘 8 个 `float`。
各运算覆盖的类型和宽度不同。常量求值以及未匹配的组合走逐元素循环。

回移的 [`std::simd::vec<float>` 默认宽度](../../backport/cpp26/simd/base.hpp)由编译目标决定，
不在运行时探测 CPU。下表按编译器预定义宏的匹配顺序排列，仅适用于 Forge 提供 `<simd>` 的情况。

| 编译目标 | 默认 `float` 元素数 |
| --- | ---: |
| x86 启用 AVX-512F | 16 |
| x86 启用 AVX 或 AVX2 | 8 |
| x86 启用 SSE2、Arm 启用 NEON、AArch64，或 MSVC 的 x64 和 ARM64 目标 | 4 |
| 其余目标，包括启用 V 扩展的 RISC-V | 1 |

默认宽度与实际执行的指令宽度可以不同。对 `float`、`double`，GCC 和 Clang 的向量扩展在
128 位和 256 位下可处理加减乘除，在 512 位下只处理加减。32 位 Arm 上的 Clang
使用逐元素算术，编译器仍可自动向量化。该选择不改变 NEON 目标上的默认元素数。
AArch64 启用 SVE 时仍沿用固定宽度。RISC-V 上可以显式使用 `vec<float, 8>`，
编译器有机会把逐元素循环向量化。回移没有专门的 SVE 或 RVV 实现。
可用[多种向量长度的数值测试](../testing.md#aarch64-和-risc-v-数值验证)在同一份可执行文件上
改变模拟向量长度，核对结果并比较自动向量化开关对汇编的影响。

向量算术和归约是两步。例如 `reduce(x * y)` 可以并行得到各项乘积，再按元素顺序
相加。编译器也可自行展开循环或将多个标量运算合成向量指令。具体代码生成取决于
目标架构、优化选项和调用上下文，接口不保证使用特定指令。

`basic_mask<Bytes, Abi>` 使用普通无符号整数数组存储；`Bytes` 为 1、2、4、8 时，
每个 lane 分别使用 `uint8_t`、`uint16_t`、`uint32_t`、`uint64_t`，值仅为零或全一。
`Bytes == 16`（例如 `complex<double>` 的 mask）使用 `uint64_t` lane，
使用最宽的标准定宽整数，避免依赖非标准的 128 位整数或分片 lane；
complex 值仍通过条件复制选择，不将 64 位 mask 当作 128 位值。数组不额外对齐，公开下标仍返回 `bool`。
比较直接生成整数 mask。mask 的 `&&`/`||` 在 Clang 下对每个 lane 分别测试两侧后归一化
（`||` 的完整块测试是否为全一），避免内联后各 lane 折叠形式不一致而只能部分向量化；
其他编译器对完整 128-bit 块使用整数位运算、尾部使用布尔条件后归一化，
其中只有一个 2-lane 块加尾部的 8-byte mask（3 lane）对全部 lane 使用按位与。
算术类型的运行期 `select` 按编译期确定的完整 128-bit 块使用同宽 `bit_cast` 与按位混合，
超过 8 lane 时混合写成 `f ^ ((t ^ f) & m)`，不足一块的尾部使用条件选择；单 lane 累积值始终使用条件选择。
Clang 的 4-lane、4-byte 算术选择也使用条件形式；GCC 的 2-lane、8-byte 选择通过生成器原位构造结果。
各形式均保留选中值的全部位，常量求值与 complex 类型使用条件选择。
跨宽度 mask 转换通过有符号扩展或低位截断保留零/全一。
这一布局让同宽 blend 与比较更易向量化，减少消费端从 `bool` 扩宽的开销。mask 的 size/alignment 因此与旧布局不同，
使用方需要重新编译。
当前公开接口用 `select` 表达条件选择，没有 `where` 接口。

当前实现的归约总工作量为 O(N)。`reduce` 从首个选中 lane 开始累积，
masked 形式跳过未选中 lane，不向非空归约注入 identity；空 mask 返回指定的 identity。
整数元素与 `plus<>` 的 masked `reduce` 在 Clang（3 lane 及以上）和 GCC（完整 128-bit 块）上
改用无分支形式：在同宽无符号类型中累加每个 lane 与其 mask lane 的按位与，返回值规则不变。
这一路径上的有符号溢出（标准中为未定义行为）按二进制补码回绕，常量求值也不会因此失败。
其余 masked `reduce`（浮点、complex、其他运算，以及不走上述路径的宽度）在 Clang 下用从 lane 1
开始的循环检查首个选中 lane 之后的各 lane，循环展开后下标在编译期可知，运算及其顺序不变；
若循环从首个选中 lane 之后开始，mask 以运行期下标读取，在 x86-64 上测得 Clang 19 会把
直接消费的比较结果生成的 mask 留在栈上，并把 float ×4 比较标量化。
GCC 与其他编译器保留从首个选中 lane 之后开始的循环。
masked `reduce_min`/`reduce_max` 在空 mask 时分别返回 `numeric_limits<T>::max()` /
`numeric_limits<T>::lowest()`。`all_of`/`any_of` 在 GCC 和 MSVC 上逐个检查整数 lane，
结果确定时立即返回。其他编译器（包括 clang-cl）使用无分支的整数 AND/OR 累积，
便于生成 compare/pack/movemask 或 AND/OR tree。`none_of` 对 `any_of` 取反。
`reduce_count` 在 Clang 且启用 AVX2 与 POPCNT 时，对 4 或 8 个 4-byte lane 与 4 个 8-byte lane
用 movemask 与 popcnt 计数：32 字节的 mask 在 Clang 19 及以上的运行期直接取各 lane 的符号位；
16 字节的 mask 仍先与全一比较。在 Clang 19.1.7 `-O3` 下观察到，比较运算的中间表示把 16 字节 mask
按两个 64 位半边写入，直接消费比较结果时，取符号位的写法会让那条向量比较拆成两条。
其他情形从 2 lane（Clang）或 4 lane（其他编译器）起
在 lane 类型中按模依次减去每个 lane（置位 lane 为全一，相当于 -1，累减结果即计数），
更短的 mask 对每个 lane 的低位求和。
`reduce_min_index`/`reduce_max_index` 分别正序、逆序扫描整数 lane，遇到 true 返回索引；
3 lane 及以上的 `reduce_max_index` 在 lane 2 及以上均未置位时直接返回 lane 1 的最低位（1 或 0），
省去最后一次比较。
除上述 32 字节 mask 的符号位计数只在运行期使用（常量求值仍用与全一比较的循环）外，
运行期与常量求值共用这些循环。

测量使用 GCC 16.2、Clang 19.1.7，x86-64 baseline 与 `-march=native`
（AVX2，无 AVX-512），固定在一个 performance core，覆盖 1 至 16 lane。
基准操作数按 cache line 对齐，计时 lambda 强制内联；不涉及 mask 的对照 kernel
比值几何均值约 1.00，用来确认栈布局与内联决策没有主导比较。
基准还对代码位置敏感：只在代码前插入 32 字节填充，计时循环指令相同的 kernel 就可能相差 10% 以上，
因此另用 `-falign-functions=64 -falign-loops=64` 构建做交叉检查，下列结论在两种构建下一致。
下列比值为相对旧 `bool` 表示的 candidate/base，取 15 组交错配对样本的中位数，越低越快。
Clang native 下 32 字节 mask 改用符号位计数后，按同一协议重测了一次：Clang native 几何均值、
`reduce_count` 的 8/16 lane 区间与 double ×4 取自这次重测，其余数字取自此前的合并测量，
对应 kernel 的代码没有变化。
528 个涉及 mask 的 kernel 几何均值为 GCC 0.83、GCC native 0.75、Clang 0.79、Clang native 0.71。
至少 4 lane 的 `select`、`compare_select_*`、`mask_and_select`、`mask_or_select`
各 kernel 在各配置下的中位比值为 0.17–0.62，最佳组合约 0.08；GCC 的 `compare_reduce_count`
为 0.15–0.61，`convert_mask_select_double` 为 0.29–0.95；
走无分支路径的 int32 masked `reduce`（存储的 mask 或直接消费比较结果）为 0.08–0.98；
Clang 下 3 lane 及以上的 float/double masked `reduce` 直接消费比较结果时为 0.31–0.45，
使用存储的 mask 时为 0.60–1.01。

水平测试对输入分布敏感。原输入让 `all_of` 在 lane 0、`any_of`/`none_of`
在 lane 1 决定，偏向早退出；全真 `all_of` 和全假 `any_of`/`none_of` 则要求完整扫描。
两种分布均已测量，stored 表示预先存储 mask，fused 表示直接消费比较结果（2 至 16 lane）：

| 水平测试 | GCC 提前决定 | GCC 完整扫描 | Clang 提前决定 | Clang 完整扫描 |
|---|---|---|---|---|
| stored `all_of`/`any_of`/`none_of` | 0.69–1.15 | 0.79–1.03 | all 1.24–4.01；any/none 0.82–2.45 | 0.20–1.47 |
| fused `all_of`/`any_of`/`none_of` | 0.90–1.06 | 0.99–1.01 | all 0.72–2.56；any/none 0.27–1.05 | 0.28–1.12 |

GCC 下两种表示生成同一早退出算法，差异只在具体比较指令；单 lane 的 stored 测试为
1.01–2.10，绝对差约一个周期（旧表示约 0.25 ns/次）。GCC stored 提前决定的上限 1.15 来自
double native（2 lane）的 `none_of`：15 组样本中约半数间歇变慢，对齐构建下为 1.04，
与上文的代码位置敏感一致。Clang 对整数 mask 使用无分支归约：
答案由前几个 lane 决定时慢于旧表示的早退出分支链，需要完整扫描时明显更快；单 lane 为 0.99–1.01。
`reduce_min_index`/`reduce_max_index` 在两种表示下都是按 lane 早退出扫描，
2 至 16 lane 的比值在 0.81–1.27 之间；超过 1.15 的集中在 Clang 的 2–4 lane（1.18–1.22，
以完整扫描为主）、Clang native int32 ×8 的 `reduce_max_index`（1.24–1.27）
和 GCC baseline double native（2 lane）的 `reduce_max_index`（1.21–1.23）。
Clang 的 `reduce_count` 在 8 与 16 lane 为 0.33–0.87，GCC 在 2 lane 及以上为 0.28–1.21（见下表）。
更大的 mask 存储仍会增加 cache footprint，真实应用应按输入分布复测。

除上述水平测试、index 归约与单 lane stored 测试外，比值不低于 1.15 的组合如下：

| 编译器与 ISA | kernel、元素类型与 lane 数 | 近似比值 |
|---|---|---|
| Clang baseline | stored `reduce_count`，4 lane | 1.47–1.54 |
| Clang native AVX2 | stored `reduce_count`，float/int32 ×4 | 1.17–1.25 |
| GCC native AVX2 | stored `reduce_count`，double ×4（对齐构建下为 1.01） | 1.21 |
| Clang baseline | 完整扫描 `all_of`，double native（2 lane） | 1.47 |
| Clang baseline 与 native | 单 lane `select`（double）；baseline 另有单 lane `mask_or_select`（double）与 `reduce_min_op`（float，对齐构建下为 1.00） | 1.15–1.20 |

4-lane `reduce_count` 需要对 16 字节（4-byte lane）或 32 字节（8-byte lane）的 mask 做水平归约，
旧表示只需对 4 个字节求和；Clang native 的 double ×4 直接取符号位后为 0.79–0.84，
float/int32 ×4 仍多一次比较。GCC native 的 double ×4 一行只在部分样本中变慢，
同样与代码位置敏感一致。2-lane `all_of`、单 lane `select` 与 int32 ×8 `reduce_max_index`
的诊断观察与基准对寄存器压力和布局的敏感一致：计时循环保留 12 个 barrier 地址，
无分支的 2-lane AND 与以比较结果为下标的单 lane `select` 都比旧表示多用一个寄存器，
每次迭代多一次地址重载；int32 ×8 的热路径指令在两种表示下相同，
额外的 load 发射随栈布局变化。这些行在真实应用中的代价尚未确认。
上述数据不代表所有 kernel 均无回退。

[simd.reductions](https://eel.is/c++draft/simd.reductions) 的 `reduce` 使用
[numerics.defns](https://eel.is/c++draft/numerics.defns) 定义的 `GENERALIZED_SUM`，
不规定固定归约顺序，允许改变分组和排列；
[reduction-binary-operation](https://eel.is/c++draft/simd.expos.defn) 要求运算具有
commutative 的逐元素语义，没有显式的 associative 要求。
当前顺序扫描是实现选择，调用者不能将从左至右的执行顺序视为可移植保证。
浮点 `plus` 的分组变化不仅影响末位舍入，
还可能改变对消以及中间结果的 overflow/underflow，导致明显不同的结果。
分组不变时，多个参与运算的 NaN 返回哪个 payload 也由编译器决定（编译器可以交换加法与乘法的操作数）。
浮点 `multiplies` 也可能因舍入或中间范围而变化；验证浮点和时应采用适合输入范围的容差，
并单独检查对消与范围边界情形。
min/max 对相等候选保留较早的选中元素，保留 signed zero；当前实现也保留首个
选中元素为 NaN 时返回该 NaN、忽略后续 NaN 的既有行为。

### 数学函数与 errno

[simd.math](https://eel.is/c++draft/simd.math) 按函数组规定精度：部分函数组要求
element-wise equal，包含 `sqrt` 的函数组则只要求
[element-wise approximately equal](https://eel.is/c++draft/simd.math#10)。
本实现以有效域内逐 lane 与对应标量函数一致为更强的精度目标。
草案不规定是否访问 `errno`；标量 domain/pole/range error 对应的 lane 结果未指定。
因此不能用 `errno` 检查 SIMD 数学函数的可移植错误状态。
`sqrt` 通过通用逐元素变换调用对应标量函数，常量求值使用既有 constexpr 路径。
标量库调用可能访问 `errno`，这里不保证 errno-free 执行。
`sin`、`exp`、`fma` 等其他函数保留现有标量库路径，不引入近似多项式或全局
`fast-math` 选项，也不改变调用者的浮点异常模式。
草案没有把浮点异常状态与 `errno` 一并豁免；实现不额外清除或屏蔽异常，
实际异常行为受工具链的浮点环境支持和编译选项约束。
NaN、无穷、signed zero 与 subnormal 按既有标量语义处理；不提供 FTZ/DAZ 模式切换。

部分 `constexpr` 向量重载调用宿主的标量 `<cmath>`。例如，在常量表达式中使用向量
`frexp` 或 `modf`，还需要编译器和标准库支持相应标量调用的常量求值。
使用时可用 `static_assert` 检查所需的类型和实参。

### 在新的目标平台验证数学函数

部分特殊函数回移使用 `long double` 计算中间结果，即使输入和返回类型是 `float`
或 `double`。`numeric_limits<long double>::digits` 描述类型的精度，无法说明最终
链接到的 `log`、`exp` 和 `sqrt` 实现能保留多少有效位。交叉编译时，目标运行库和
链接方式也会影响结果。

使用回移时，可以先在目标环境运行
[`test_simd_math_primitives`](../../test/simd/runtime/test_simd_math_primitives.cpp)。
它只检查标量数学函数。再用相同的编译和链接选项检查向量结果。

- [`test_simd_math_values`](../../test/simd/runtime/test_simd_math_values.cpp)
  在二进制 IEC 60559 环境下用已知精确值检查 `frexp` 的两个结果、`ldexp` 还原、
  `modf` 的整数和小数部分，以及 `fma` 避免中间舍入后得到的精确残差。
  样本包括有符号零和最小正非正规数。
  这些检查要求保留有符号零和渐进下溢。请使用默认浮点环境（MSVC 默认 `/fp:precise`），
  避免 `-ffast-math`、`/fp:fast` 和 FTZ/DAZ。
- `test_simd_math_special` 及其他 `simd_math_` 测试覆盖特殊函数和边界值。
  应在目标平台上按前文所述区分宿主标量实现与 Forge 回移路径。

### 基准测量

独立基准及同核配对构建/运行命令见
[SIMD benchmark protocol](../../test/simd/benchmark/MEASUREMENT_PROTOCOL.txt)。
基准不注册到默认 CTest；使用同一源码、工具链与 ISA 构建基线和候选，
通过 `taskset` 绑到同一可用核心并交错采样。结果仅反映记录的环境和负载。
性能优化仅在配对测量证实目标负载受益后采纳；需要同时检查不同类型、
向量宽度与 mask 分布，不能由单个 kernel 的收益推断整体收益。

处理图像或其他按行存放的数据时，可用 `BENCHMARK=pixels` 分别测量扩宽、窄化、
计算灰度和筛选位置，再与一次遍历的结果对照。
[像素基准](../../test/simd/benchmark/measure_pixels.cpp)还在每行命中数相同的条件下
改变命中位置的排列，便于检查筛选成本是否依赖输入分布。

### Native ABI 的类型标识

默认 native ABI 的元素数由各翻译单元的目标选项决定，宽度是 ABI 标签的一部分。
显式指定元素数仍可能得到不同的类型。例如在 x86-64 上，`std::simd::vec<float, 4>`
在仅启用 SSE2 时与 `vec<float>` 是同一类型，启用 AVX2 后则采用固定宽度标签。
对应的 `std::simd::mask<float, 4>` 也会变化。即使对象大小和对齐相同，类型也可能不同。
如果只有返回类型随目标改变，普通非模板函数的链接名可能保持不变，链接成功也无法证明调用兼容。

跨翻译单元传递向量、掩码或包含它们的对象时，请统一工具链、头文件配置和目标选项。
需要单独编译某种指令集的实现时，可以把回移头和相关类型留在该实现单元内，
对外用平台 C ABI 传递普通元素指针、长度和标量结果。调用前确认目标设备支持相应指令，
按固定向量长度编译时还要满足运行长度要求。仅给入口添加 `extern "C"` 无法解决不同
翻译单元内同名定义不一致的 ODR 问题。

### Mask 变换的 ABI

mask 的 `permute`、`chunk`、`cat` 和 SIMD 下标操作不保证保留输入的 ABI
类型，也不保证结果与同宽向量的 `mask_type` 是同一类型。
[simd.traits](https://eel.is/c++draft/simd.traits) 和
[simd.creation](https://eel.is/c++draft/simd.creation) 要求结果满足对应的 lane 数
与元素字节大小约束，但允许实现选择具体 ABI。Forge 使用代表类型推导 mask
变换结果的 ABI；这是符合草案的选择。保留原 ABI identity 属于 QoI，不是可移植保证。

需要把变换后的 mask 传给 `select` 等操作时，在 lane 数匹配的前提下先显式构造
`V::mask_type`；[mask 转换构造](https://eel.is/c++draft/simd.mask.ctor) 逐 lane 保留布尔值：

```cpp
using V = std::simd::vec<float, 4>;
const V values([](auto i) { return static_cast<float>(i) - 1.0f; });
const auto parts = std::simd::chunk<2>(values > V(0.0f));
const auto transformed = std::simd::cat(parts[1], parts[0]);
const V::mask_type selector(transformed);
const V result = std::simd::select(selector, values, V(0.0f));
```


### 限制与偏差

存储对齐不等同于 ISA 向量对齐，调用者应遵守实际 load/store 的对齐要求。

## 已移除的兼容名称

下表列出已移除的名称及其替代写法，依据为
[simd.syn](https://eel.is/c++draft/simd.syn)、[simd.expos](https://eel.is/c++draft/simd.expos)、
[simd.overview](https://eel.is/c++draft/simd.overview) 和 [simd.alg](https://eel.is/c++draft/simd.alg)。

| 旧写法 | 工作草案中的替代写法 |
| --- | --- |
| `std::simd::simd_size_type` | `decltype(std::simd::vec<int>::size())` |
| `std::simd::fixed_size_abi<N>` | 用 `std::simd::vec<T, N>` 指定宽度，或用其 `abi_type` 获取实现选定的 ABI |
| `std::simd::native_abi<T>` | `typename std::simd::vec<T>::abi_type` |
| `std::simd::simd_size<T, Abi>` | 对启用的向量使用 `std::simd::basic_vec<T, Abi>::size()` |
| `std::simd::abi_lane_count<Abi>` | 对应向量或 mask 的 `size()` |
| `std::simd::deduce_abi_t<T, N>` | `typename std::simd::vec<T, N>::abi_type` |
| `std::simd::simd_iterator<V>` | `decltype(std::declval<V&>().begin())` |
| `std::simd::convert_flag` | 传入 `std::simd::flag_convert` |
| `std::simd::aligned_flag` | 传入 `std::simd::flag_aligned` |
| `std::simd::overaligned_flag<N>` | 传入 `std::simd::flag_overaligned<N>` |
| `std::simd::real_simd_type<T, V>` | 对 complex 元素类型 `T` 使用 `std::simd::rebind<typename T::value_type, V>` |
| `std::simd::real_simd_t<T, V>` | 对 complex 元素类型 `T` 使用 `std::simd::rebind_t<typename T::value_type, V>` |
| `std::simd::__detail::native_abi_tag<T, N>`（旧路径 `std::simd::detail::native_abi_tag<T, N>`） | 用 `std::simd::vec<T, N>` 指定宽度，由实现选择 ABI |
| `std::simd::detail` | 使用 `std::simd` 的公开 API，例如 `std::simd::vec<T, N>` |
| ADL 调用 `simd_select_impl(mask, a, b)` | `std::simd::select(mask, a, b)`。裸 `{}` 分支无法推导类型，向量分支写成 `std::simd::select(mask, value, V{})`，mask 分支则使用 `M{}`。条件使用花括号时，`std::simd::select(M{}, a, b)` 保留 mask 分派和 `noexcept` 保证。`std::simd::select({}, a, b)` 会选中以标量 `bool` 为条件的重载。 |
| complex 向量的 `V::real_type` | `std::simd::rebind_t<typename V::value_type::value_type, V>` |
| backport 自行声明的 `std::default_sentinel_t` 和 `std::default_sentinel` | 使用标准库 [`<iterator>`](https://eel.is/c++draft/iterator.synopsis) 提供的同名类型和对象 |
| `forge::simd_fixed_size_abi<N>` | 用 `std::simd::vec<T, N>` 指定宽度，由实现选择 ABI |
| `forge::simd_native_abi_tag<T, N>` | 用 `std::simd::vec<T, N>` 指定宽度。若需要当前目标的默认 native ABI，使用 `typename std::simd::vec<T>::abi_type` |

需要命名完整 flags 类型时，可用 `std::remove_cv_t<decltype(std::simd::flag_convert)>` 等写法。
`<forge/simd.hpp>` 继续提供从标准 `vec` 提取 ABI 的
`forge::simd_native_abi<T>` 和 `forge::simd_abi<T, N>`。

按 [simd.alg](https://eel.is/c++draft/simd.alg)，以 mask 为条件的 `select` 无条件声明为 `noexcept`。
若分支在函数内部隐式转换时抛出异常，现在会调用 `std::terminate`，此前该异常会向调用方传播。

## 示例

示例门控与所有文件见[示例索引](../examples.md)。只在注入或完整原生时构建；明确依赖扩展者另列限制。验证流程见[测试说明](../testing.md)，测试组为 `FORGE_TEST_ENABLE_SIMD`。

- [simd_complete_example.cpp](../../example/numerics/simd_complete_example.cpp)：SIMD 内存、mask 与排列（标准拼写）。

- [simd_example.cpp](../../example/numerics/simd_example.cpp)：simd 的接口组合与完成结果。

- [残差平方和](../../example/numerics/linalg_residual_example.cpp)用向量构造器为尾组补零，归约时只累加有效观测的贡献。还需 `<mdspan>` 和 `<linalg>` 支持。

## 验证

验证入口见[测试说明](../testing.md)。跨架构支持须以对应工具链实际运行结果为准，不承诺所有架构均已验证。

Windows smoke 默认增加两个独立的 C++23 SIMD-only build：MSVC x64 默认 ISA
（SSE2）和 `CMAKE_CXX_FLAGS="/EHsc /arch:AVX2"`，均编译 runtime targets、运行 SIMD
runtime tests 和 CTest compile probes，并执行 configure 阶段的正反向 probes。
MSVC 使用逐 lane 标准 C++ 算术路径；GCC/Clang 继续使用原有 vector extension 后端。
native ABI 对 MSVC x64 默认取 16 bytes，对 `__AVX__` / `__AVX2__` 取 32 bytes，
对 `__AVX512F__` 取 64 bytes，ARM64 NEON 默认取 16 bytes。
`/arch:AVX`、`/arch:AVX512`、ARM64、x86 32-bit 和 clang-cl 尚未验证；默认 smoke 的 AVX2
运行要求主机支持 AVX2。现有 feature guards 跳过无 `__int128` 时的 extended-integer
rejection probe，且 mixed-ISA fixture 仅在使用 `cpuid.h` / `-m` flags 的 GNU/Clang
非 MSVC 平台注册；其余 SIMD tests 不设 MSVC 专属排除。

当前 GCC 16 在 C++26 提供 partial-native `std::simd`，Forge 会严格让位并给出警告；
同一标准库在 C++23 虽可安装 `<simd>` 文件但不暴露声明，此时声明级 probe 会启用
backport。检测到 partial-native 声明时不注入 backport，以避免 ODR 冲突。
