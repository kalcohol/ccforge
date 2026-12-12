#include <optional>
#include <type_traits>

struct Value {
  Value(int) {}
#if defined(FORGE_TEST_EXPLICIT_COPY)
  explicit
#endif
  Value(const Value&) = default;
};

static_assert(std::is_constructible_v<Value, Value&>);
static_assert(std::is_convertible_v<int, Value>);

int main() {
  // Test the mandate on T& even though the optional is empty.
  (void)std::optional<Value&>{}.value_or(1);
}
