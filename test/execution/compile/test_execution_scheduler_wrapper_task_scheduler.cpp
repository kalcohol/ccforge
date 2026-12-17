#include "scheduler_erasure.hpp"

namespace ex = std::execution;
using wrapped = user::wrapper<std::execution::task_scheduler>;

static_assert(!ex::scheduler<const wrapped&>);

int main() {}
