# Backport 文档索引

项目使用标准头文件名和标准接口。常用的 C++23 设施由宿主标准库提供。下表列出 Forge 补充的接口及其使用条件。

| 接口 | 文档 |
| --- | --- |
| `indirect`、`polymorphic` | [值语义的间接存储](value-ownership.md) |
| `inplace_vector`、`optional<T&>` | [固定容量序列和可选引用](inplace-vector.md) |
| `saturating_*` | [整数饱和运算](saturation-arithmetic.md) |
| `function_ref` | [非拥有函数引用](function-ref.md) |
| `views::concat` | [拼接视图](concat.md) |
| `views::as_input` | [单遍输入视图](as-input.md) |
| `views::indices` | [从零开始的索引范围](indices.md) |
| `views::cache_latest` | [缓存当前元素](cache-latest.md) |
| `hive` | [hive](hive.md) |
| `execution` | [execution](execution.md) |
| `simd` | [simd](simd.md) |
| `linalg` | [linalg](linalg.md) |
| `dims`、`aligned_accessor`、`is_sufficiently_aligned`、`submdspan`、`padded layouts`、`constant_wrapper` | [mdspan 扩展](mdspan.md) |

集成方式见[安装与选项](../install-options.md)，探测策略见[native handoff](../native-handoff.md)。
