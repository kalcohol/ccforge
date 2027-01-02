#pragma once

#include <functional>

void relay(std::function_ref<void(int) noexcept> record) noexcept;
