#include "test_bulk.hpp"

#include <concepts>
#include <execution>
#include <memory>

namespace ex = std::execution;
namespace bulk_detail = ex::__forge_bulk;

struct index_callback {
    void operator()(int, int&) const noexcept {}
};
struct explicit_volatile_callback {
    explicit_volatile_callback() = default;
    explicit_volatile_callback(explicit_volatile_callback&) = default;
    explicit_volatile_callback(const explicit_volatile_callback&) = default;
    explicit explicit_volatile_callback(volatile explicit_volatile_callback&) {}
    void operator()(int, int&) const noexcept {}
};
struct move_only_policy {
    move_only_policy() = default;
    move_only_policy(move_only_policy&&) = default;
    explicit move_only_policy(volatile move_only_policy&) {}
};
struct move_only_callback {
    std::unique_ptr<int> ptr;
    void operator()(int, int&) const noexcept {}
};
enum class not_integral { one };

int main() {
#if FORGE_D1_CASE == 1 // A3: sender constraint.
#if FORGE_D1_REJECT
    (void)ex::bulk(1, ex::seq, 1, index_callback{});
#else
    (void)ex::bulk(ex::just(1), ex::seq, 1, index_callback{});
#endif
#elif FORGE_D1_CASE == 2 // A4: policy trait.
#if FORGE_D1_REJECT
    (void)ex::bulk(ex::just(1), 1, 1, index_callback{});
#else
    (void)ex::bulk(ex::just(1), ex::seq, 1, index_callback{});
#endif
#elif FORGE_D1_CASE == 3 // A5: floating-point shape.
#if FORGE_D1_REJECT
    (void)ex::bulk(ex::just(1), ex::seq, 1.0, index_callback{});
#else
    (void)ex::bulk(ex::just(1), ex::seq, 1, index_callback{});
#endif
#elif FORGE_D1_CASE == 4 // A5: enumeration shape.
#if FORGE_D1_REJECT
    (void)ex::bulk(ex::just(1), ex::seq, not_integral::one, index_callback{});
#else
    (void)ex::bulk(ex::just(1), ex::seq, 1, index_callback{});
#endif
#elif FORGE_D1_CASE == 5 // A6: copy-constructible callable.
#if FORGE_D1_REJECT
    (void)ex::bulk(ex::just(1), ex::seq, 1, move_only_callback{});
#else
    (void)ex::bulk(ex::just(1), ex::seq, 1, index_callback{});
#endif
#elif FORGE_D1_CASE == 6 // A1/A7: implicit direct capture versus explicit bound construction.
    static_assert(std::copy_constructible<explicit_volatile_callback>);
    static_assert(std::constructible_from<explicit_volatile_callback, volatile explicit_volatile_callback&>);
    static_assert(!std::convertible_to<volatile explicit_volatile_callback&, explicit_volatile_callback>);
    volatile explicit_volatile_callback fn;
#if FORGE_D1_REJECT
    (void)ex::bulk(ex::just(1), ex::seq, 1, fn);
#else
    // The control does not depend on whether the native policy is copyable.
    auto pipe = test_bulk::bulk(1, fn);
    (void)pipe(ex::just(1));
#endif
#elif FORGE_D1_CASE == 7 // A2: a borrowed policy cannot bind a volatile object.
    volatile move_only_policy policy;
#if FORGE_D1_REJECT
    (void)bulk_detail::__make_bulk<ex::bulk_t>(ex::just(1), policy, 1, index_callback{});
#else
    auto bound = bulk_detail::__bind_bulk<ex::bulk_t>(policy, 1, index_callback{});
    (void)bound(ex::just(1));
#endif
#endif
}
