// The binding site includes <functional> first. Exercise the opposite order
// here, including when only one of the two facilities comes from the host.
#include <utility>
#include <functional>

namespace function_ref_test {

void apply_pair(std::function_ref<void(int) noexcept> apply) noexcept {
    apply(3);
    apply(4);
}

} // namespace function_ref_test
