#include <memory_resource>
#include <memory>
#if defined(CCFORGE_USE_SATURATION_ARITHMETIC)
#  include <numeric>
static_assert(std::saturating_cast<unsigned>(-1) == 0u);
#endif
#if defined(CCFORGE_USE_INPLACE_VECTOR)
#  include <inplace_vector>
#  include <optional>
#endif
#if defined(CCFORGE_USE_RANGES_CONCAT)
#  include <ranges>
static_assert([] {
    int a[]{1}, b[]{2};
    return std::views::concat(a, b)[1] == 2;
}());
#endif
#if defined(CCFORGE_USE_RANGES_CACHE_LATEST)
#  include <ranges>
static_assert([] {
    int a[]{3, 5};
    auto r = a | std::views::transform([](int i) { return i * i; }) | std::views::cache_latest;
    auto i = r.begin();
    return *i == 9 && *++i == 25;
}());
#endif
#if defined(CCFORGE_USE_RANGES_INDICES)
#  include <ranges>
static_assert(std::views::indices(3u)[2] == 2u);
#endif
#if defined(CCFORGE_USE_RANGES_AS_INPUT)
#  include <ranges>
static_assert([] {
    int a[]{3, 5};
    return *(a | std::views::as_input).begin() == 3;
}());
#endif
#include <execution>
#include <tuple>
#include <type_traits>
#include <utility>

#if __has_include(<forge/execution.hpp>) || __has_include(<forge/unique_resource.hpp>)
#error "forge::std must not expose include/forge extension headers"
#endif

#if defined(FORGE_HAS_FORGE_IO_BACKEND) || defined(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
#error "forge::std must not select an extension IO backend"
#endif

int main() {
    auto result = std::this_thread::sync_wait(std::execution::just(7));
    if (!result || std::get<0>(*result) != 7) {
        return 1;
    }

    static_assert(std::constant_wrapper<5>::value == 5);
#if __cpp_lib_constant_wrapper >= 202606L
    static_assert(std::is_same_v<
                  std::remove_cv_t<decltype(std::cw<5>)>,
                  std::constant_wrapper<5>>);
    static_assert(std::is_same_v<
                  decltype(std::cw<2> + std::cw<3>),
                  std::constant_wrapper<5>>);
#endif

#if defined(CCFORGE_USE_INPLACE_VECTOR)
    std::inplace_vector<int, 1> values;
    std::optional<int&> ref = values.try_push_back(7);
    if (!ref || &*ref != &values.front()) return 2;
#endif
#if defined(CCFORGE_USE_INDIRECT)
    std::pmr::indirect<int> number(9);
    if (*number != 9) return 3;
#endif
#if defined(CCFORGE_USE_POLYMORPHIC)
    struct Base { virtual int get() const = 0; };
    struct Derived final : Base { int get() const override { return 11; } };
    std::pmr::polymorphic<Base> obj(std::in_place_type<Derived>);
    auto copy = obj;
    if (copy->get() != 11 || &*copy == &*obj) return 4;
#endif
    return 0;
}
