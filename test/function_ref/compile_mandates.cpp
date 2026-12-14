#include <functional>
#include <type_traits>
#include <utility>

constexpr int plus_one(int n) { return n + 1; }
int runtime(int n) { return n + 1; }
using two = std::integral_constant<int, 2>;
struct item {
    int member;
    int read() const { return member; }
};

int main() {
#if defined(FORGE_TEST_NULL_FUNCTION)
    constexpr auto target = static_cast<int (*)(int)>(nullptr);
#else
    constexpr auto target = &plus_one;
#endif
#if defined(FORGE_TEST_NULL_MEMBER)
    constexpr auto member = static_cast<int item::*>(nullptr);
#else
    constexpr auto member = &item::member;
#endif
#if defined(FORGE_TEST_NULL_METHOD)
    constexpr auto method = static_cast<int (item::*)() const>(nullptr);
#else
    constexpr auto method = &item::read;
#endif
#if defined(FORGE_TEST_CONSTANT_CALL)
    constexpr auto invoke = &plus_one;
#else
    constexpr auto invoke = &runtime;
#endif

    item x{7};
    std::function_ref<int(int)> f(std::cw<target>);
    std::function_ref<int&()> g(std::cw<member>, &x);
    std::function_ref<int(two)> h(std::cw<invoke>);
    std::function_ref<int()> read(std::cw<method>, x);
    return f(1) + g() + h(two{}) + read();
}
