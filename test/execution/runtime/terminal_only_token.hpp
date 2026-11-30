#pragma once

#include <execution>

namespace scheduler_bulk_test {

// A valid stoppable_token, but its callback definition is unavailable.
// Terminal-only child connections must not instantiate stop translation.
struct terminal_only_token {
    template<class F>
    struct callback_type;

    bool stop_requested() const noexcept { return false; }
    bool stop_possible() const noexcept { return true; }
    bool operator==(const terminal_only_token&) const noexcept = default;
};

static_assert(std::stoppable_token<terminal_only_token>);

} // namespace scheduler_bulk_test
