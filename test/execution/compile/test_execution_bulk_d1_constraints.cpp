#include "test_bulk.hpp"

#include <concepts>
#include <execution>
#include <memory>
#include <type_traits>
#include <memory>

namespace ex = std::execution;
namespace bulk_detail = ex::__forge_bulk;

struct index_callback {
    void operator()(int, int&) const noexcept {}
};
struct chunk_callback {
    void operator()(int, int, int&) const noexcept {}
};
struct receiver {
    using receiver_concept = ex::receiver_tag;
    void set_value(int) && noexcept {}
    void set_value(int, long) && noexcept {}
};
struct alternatives {
    using sender_concept = ex::sender_tag;
    using signatures = ex::completion_signatures<ex::set_value_t(int),
                                                 ex::set_value_t(int, long)>;

    template<class, class...>
    static constexpr auto get_completion_signatures() noexcept {
        return signatures{};
    }

    template<ex::receiver R>
    struct op {
        using operation_state_concept = ex::operation_state_tag;
        R dest;
        void start() & noexcept { ex::set_value(std::move(dest), 1); }
    };

    template<ex::receiver R>
    auto connect(R r) && noexcept { return op<R>{std::move(r)}; }
};
struct one_or_two_datums {
    void operator()(int, int&) const noexcept {}
    void operator()(int, int&, long&) const noexcept {}
};
struct chunk_one_or_two_datums {
    void operator()(int, int, int&) const noexcept {}
    void operator()(int, int, int&, long&) const noexcept {}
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
#elif FORGE_D1_CASE == 8 // C1: the bulk member must not lower another tag.
#if FORGE_D1_REJECT
    auto sndr = test_bulk::bulk_unchunked(ex::just(1), 1, index_callback{});
#else
    auto sndr = test_bulk::bulk(ex::just(1), 1, index_callback{});
#endif
    (void)ex::bulk.transform_sender(ex::set_value, std::move(sndr), ex::env<>{});
#elif FORGE_D1_CASE == 9 || FORGE_D1_CASE == 10 || FORGE_D1_CASE == 11
    auto child = ex::then(ex::just(1), [p = std::make_unique<int>(1)](int i) noexcept {
        return i + *p;
    });
#if FORGE_D1_CASE == 9 // C3n.
    auto sndr = test_bulk::bulk(std::move(child), 1, index_callback{});
#if FORGE_D1_REJECT
    (void)ex::bulk.transform_sender(ex::set_value, sndr, ex::env<>{});
#else
    (void)ex::bulk.transform_sender(ex::set_value, std::move(sndr), ex::env<>{});
#endif
#else // S2n.
#if FORGE_D1_CASE == 10
    auto sndr = test_bulk::bulk_chunked(std::move(child), 1, chunk_callback{});
#else
    auto sndr = test_bulk::bulk_unchunked(std::move(child), 1, index_callback{});
#endif
#if FORGE_D1_REJECT
    (void)ex::connect(sndr, receiver{});
#else
    (void)ex::connect(std::move(sndr), receiver{});
#endif
#endif
#elif FORGE_D1_CASE >= 12 && FORGE_D1_CASE <= 14 // S5: validate every value alternative.
#if FORGE_D1_CASE == 12 || FORGE_D1_CASE == 14
#if FORGE_D1_REJECT
    auto fn = index_callback{};
#else
    auto fn = one_or_two_datums{};
#endif
#if FORGE_D1_CASE == 12
    auto sndr = test_bulk::bulk(alternatives{}, 1, fn);
#if !FORGE_D1_REJECT
    using Lowered = decltype(ex::bulk.transform_sender(ex::set_value, std::move(sndr), ex::env<>{}));
    using Range = std::remove_cvref_t<decltype(std::declval<Lowered&>().get<1>().get<2>())>;
    static_assert(std::is_nothrow_invocable_v<Range&, int, int, int&>);
    static_assert(std::is_nothrow_invocable_v<Range&, int, int, int&, long&>);
    static_assert(std::same_as<ex::completion_signatures_of_t<Lowered, ex::env<>>,
                               alternatives::signatures>);
#endif
#else
    auto sndr = test_bulk::bulk_unchunked(alternatives{}, 1, fn);
#endif
#else
#if FORGE_D1_REJECT
    auto fn = chunk_callback{};
#else
    auto fn = chunk_one_or_two_datums{};
#endif
    auto sndr = test_bulk::bulk_chunked(alternatives{}, 1, fn);
#endif
    (void)ex::connect(std::move(sndr), receiver{});
#elif FORGE_D1_CASE == 15 || FORGE_D1_CASE == 16 // T5 B1: per-index bool increment.
#if FORGE_D1_REJECT
    bool shape = true;
#else
    int shape = 1;
#endif
#if FORGE_D1_CASE == 15
    auto sndr = test_bulk::bulk(ex::just(1), shape, index_callback{});
#else
    auto sndr = test_bulk::bulk_unchunked(ex::just(1), shape, index_callback{});
#endif
    auto op = ex::connect(std::move(sndr), receiver{});
    ex::start(op);
#elif FORGE_D1_CASE == 17 // S5: wrong index arity even in a single-signature child.
#if FORGE_D1_REJECT
    auto fn = chunk_callback{};
#else
    auto fn = index_callback{};
#endif
    auto sndr = test_bulk::bulk(ex::just(1), 1, fn);
    (void)ex::connect(std::move(sndr), receiver{});
#endif
}
