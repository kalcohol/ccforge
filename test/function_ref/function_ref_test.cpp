#include <functional>
#include <utility>

#include <concepts>
#include <memory>
#include <type_traits>

#include <gtest/gtest.h>

namespace function_ref_test {
void apply_pair(std::function_ref<void(int) noexcept> apply) noexcept;
}

namespace {

struct accumulator {
    int n;
    int add(int delta) & noexcept { return n += delta; }
    int read() const & noexcept { return n; }
};

struct qualified {
    int n = 0;
    qualified() = default;
    qualified(const qualified&) = delete;
    void operator&() = delete;

    int operator()(int x) & noexcept { return n += x; }
    int operator()(int x) const & noexcept { return n - x; }
};

struct mutable_only { void operator()() & {} };
struct rvalue_only { void operator()() && {} };

int twice(int n) noexcept { return 2 * n; }
int negate(int n) noexcept { return -n; }
int increment(accumulator& value, int delta) noexcept { return value.add(delta); }
int read_or_zero(const accumulator* value) noexcept { return value ? value->n : 0; }

using view = std::function_ref<int(int)>;
using readonly_view = std::function_ref<int(int) const>;
using safe_view = std::function_ref<int(int) noexcept>;
using readonly_safe_view = std::function_ref<int(int) const noexcept>;

static_assert(std::is_trivially_copyable_v<view> && std::copyable<view>);
static_assert(!std::default_initializable<view>);
static_assert(!std::constructible_from<view, std::nullptr_t>);
static_assert(std::is_nothrow_constructible_v<safe_view, qualified&>);
static_assert(std::is_nothrow_invocable_v<const readonly_safe_view&, int>);
static_assert(!std::is_nothrow_invocable_v<const view&, int>);
static_assert(std::constructible_from<std::function_ref<void()>, mutable_only&>);
static_assert(!std::constructible_from<std::function_ref<void() const>, mutable_only&>);
static_assert(!std::constructible_from<std::function_ref<void() noexcept>, mutable_only&>);
static_assert(!std::constructible_from<std::function_ref<void()>, rvalue_only>);
static_assert(!std::constructible_from<std::function_ref<int&(accumulator&)>,
                                      decltype(&accumulator::n)>);
static_assert(!std::constructible_from<view, decltype(std::cw<&accumulator::add>), accumulator>);
static_assert(!std::is_assignable_v<view&, qualified&>);

TEST(FunctionRef, BorrowsLvalueAndAppliesSignatureQualifiers) {
    qualified fn;
    const safe_view write(fn);
    readonly_view read(fn);
    EXPECT_EQ(write(6), 6);
    EXPECT_EQ(read(2), 4);
    auto copied = write;
    EXPECT_EQ(copied(4), 10);
    EXPECT_EQ(fn.n, 10);
}

TEST(FunctionRef, FunctionPointersAreStoredByValue) {
    auto ptr = &twice;
    std::function_ref direct(ptr);
    std::function_ref constant(std::cw<&twice>);
    static_assert(std::same_as<decltype(direct), safe_view>);
    static_assert(std::same_as<decltype(constant), safe_view>);
    ptr = &negate;
    EXPECT_EQ(direct(4), 8);
    direct = ptr;
    EXPECT_EQ(direct(4), -4);
    direct = std::cw<&twice>;
    EXPECT_EQ(direct(4), constant(4));
}

TEST(FunctionRef, DeducesMemberAndBoundFreeFunctionSignatures) {
    accumulator value{2};
    auto ptr = &value;
    std::function_ref add(std::cw<&accumulator::add>, value);
    std::function_ref read(std::cw<&accumulator::read>, ptr);
    std::function_ref data(std::cw<&accumulator::n>, &value);
    std::function_ref change(std::cw<&increment>, value);
    static_assert(std::same_as<decltype(add), safe_view>);
    static_assert(std::same_as<decltype(read), std::function_ref<int() noexcept>>);
    static_assert(std::same_as<decltype(data), std::function_ref<int&() noexcept>>);
    static_assert(std::same_as<decltype(change), safe_view>);
    accumulator other{42};
    ptr = &other;
    EXPECT_EQ(add(5), 7);
    EXPECT_EQ(read(), 7);
    data() = 10;
    EXPECT_EQ(change(2), 12);
    EXPECT_EQ(value.n, 12);

    std::function_ref<int() const noexcept> read_const(std::cw<&accumulator::read>, &value);
    EXPECT_EQ(read_const(), 12);
    std::function_ref null_ok(std::cw<&read_or_zero>, static_cast<const accumulator*>(nullptr));
    EXPECT_EQ(null_ok(), 0);
}

TEST(FunctionRef, PassesBoundMemberAcrossTranslationUnits) {
    struct recorder {
        int digits = 0;
        void append(int digit) noexcept { digits = digits * 10 + digit; }
    };
    recorder target;
    function_ref_test::apply_pair({std::cw<&recorder::append>, target});
    EXPECT_EQ(target.digits, 34);
}

TEST(FunctionRef, ForwardsMoveOnlyArgumentsAndDiscardsResults) {
    int result = 0;
    auto take = [&](std::unique_ptr<int> p) { return result = *p; };
    std::function_ref<void(std::unique_ptr<int>)> consume(take);
    auto owned = std::make_unique<int>(17);
    consume(std::move(owned));
    EXPECT_FALSE(owned);
    EXPECT_EQ(result, 17);
}

#if defined(FORGE_TEST_FUNCTION_REF_ASSIGNMENT)
static_assert(std::is_assignable_v<view&, readonly_safe_view>);
static_assert(std::is_assignable_v<readonly_view&, readonly_safe_view>);
static_assert(std::is_assignable_v<safe_view&, readonly_safe_view>);
static_assert(!std::is_assignable_v<readonly_view&, view>);
static_assert(!std::is_assignable_v<view&, std::function_ref<short(int)>>);
static_assert(!std::is_assignable_v<safe_view&, view>);

TEST(FunctionRef, CompatibleConversionsKeepTheOriginalTarget) {
    qualified fn;
    fn.n = 19;
    readonly_safe_view source(fn);
    view copy(source);
    view assigned(&twice);
    assigned = source;
    source = &negate;
    EXPECT_EQ(source(3), -3);
    EXPECT_EQ(copy(3), 16);
    EXPECT_EQ(assigned(3), 16);
    fn.n = 27;
    EXPECT_EQ(copy(3), 24);
}

TEST(FunctionRef, SupportsConstantInitializationAndUnboundMemberPointers) {
    static constexpr accumulator value{11};
    constexpr std::function_ref get(std::cw<&accumulator::read>, value);
    constexpr std::function_ref<int&(accumulator&)> access(std::cw<&accumulator::n>);
    EXPECT_EQ(get(), 11);
    accumulator other{0};
    access(other) = get();
    EXPECT_EQ(other.n, 11);
}
#endif

} // namespace
