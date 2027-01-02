#include "relay.hpp"

void relay(std::function_ref<void(int) noexcept> record) noexcept {
    record(3);
    record(4);
}
