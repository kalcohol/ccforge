# 值语义的间接存储

`<memory>` 提供两个可独立探测的 C++26 类型。它们适合希望对象拷贝时复制所持值、又需要间接存储的代码。

| 需求 | 选择 | 拷贝后 |
| --- | --- | --- |
| 把实现细节移出对象布局，或让递归结构拥有子节点 | [`std::indirect<T>`](https://eel.is/c++draft/indirect) | 新对象拥有独立的 T |
| 经由基类保存不同派生对象，复制时保留实际类型 | [`std::polymorphic<T>`](https://eel.is/c++draft/polymorphic) | 新对象拥有独立的同类型派生对象 |

```cpp
#include <memory>

struct Shape {
    virtual int sides() const = 0;
};

struct Triangle final : Shape {
    int sides() const override { return 3; }
};

int main() {
    std::indirect<int> a(7);
    auto b = a;
    *b = 9;
    std::polymorphic<Shape> shape(std::in_place_type<Triangle>);
    auto copy = shape;
    return *a == 7 && copy->sides() == 3 && &*shape != &*copy ? 0 : 1;
}
```

两个示例可以分别构建。[文档排版示例](../../example/utilities/indirect_example.cpp)复制含有 `std::indirect<layout>` 的文档，
再把草稿改成双栏，原稿仍为单栏。[订阅报价示例](../../example/utilities/polymorphic_example.cpp)通过 `std::polymorphic<plan>`
复制团队套餐。两份套餐沿用同一个派生类的计价规则，可以分别调整席位数。

## 对象和分配器

- 两个类型的默认构造都尝试创建值。对移动后的对象，在解引用之前应检查 `valueless_after_move()`。不要假定 `polymorphic` 每次移动都会让源对象变空。
- [`std::hash<std::indirect<T, Allocator>>`](https://eel.is/c++draft/indirect.hash) 随 `std::hash<T>` 启用。有值时对所持值求哈希。无值时结果由实现定义，回移返回 `0`，原生库可以选择其他值。
- 引用与指针的有效期由所持对象决定。需要稳定共享所有权时应单独选择相应的所有权模型。
- 回移的 `polymorphic` 用一次分配保存具体类型和管理信息，按具体类型调用析构函数。它没有内联缓冲区。标准不要求实现提供固定大小的小对象优化。
- `std::pmr::indirect<T>` 与 `std::pmr::polymorphic<T>` 使用多态分配器。资源必须活到相关分配释放之后。跨不同资源的移动可能重新分配并调用元素的移动构造。元素移动抛出时，调用者不能依赖元素自行改动的源状态被还原。
- 允许在类成员声明中使用不完整类型。应把需要完整类型的操作放到定义可见之处，例如在实现文件中定义外围对象的析构函数。

## 原生交接

`INDIRECT` 与 `POLYMORPHIC` 分别判定。部分原生实现保留厂商声明并给出警告。探测会检查公开类型、PMR 别名、特性宏和代表性操作。`indirect` 还在常量求值中检查不同分配器之间移动的草案后置条件。完整的 API 即使只通过前一组检查，也会运行可移植的运行期测试。

注入回移后，`<memory>` 提供对应的 `__cpp_lib_indirect` 或 `__cpp_lib_polymorphic`，数值为 `202502L`。单独包含 `<version>` 看到的是工具链的原生状态。
