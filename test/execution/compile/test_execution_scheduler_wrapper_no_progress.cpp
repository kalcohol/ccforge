#include "scheduler_erasure.hpp"

namespace ex = std::execution;
using wrapped = user::wrapper<user::implicit_eraser, false>;

static_assert(!ex::scheduler<wrapped>);
static_assert(!ex::scheduler<wrapped&>);
static_assert(!ex::scheduler<const wrapped&>);

int main() {}
