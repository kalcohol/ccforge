#if defined(FORGE_TEST_ACCESSOR)
#include <mdspan>
struct alignas(16) item {};
int main() {
    std::aligned_accessor<item, FORGE_TEST_ALIGNMENT> accessor;
    (void)accessor;
}
#else
#include <memory>
int main() {
    int n{};
    return !std::is_sufficiently_aligned<FORGE_TEST_ALIGNMENT>(&n);
}
#endif
