#include <cstdlib>

#ifdef FORGE_I1A_INITIALIZER_CONTROL
extern "C" void i1a_initializer_dependency();
namespace {
struct initializer_only {
    initializer_only() { i1a_initializer_dependency(); }
};
const initializer_only at_start;
}
#else
namespace {
volatile unsigned exits = 0;
void handler() { exits = 1; }
}

#ifdef FORGE_I1A_QUICK_EXIT_CONTROL
extern "C" int i1a_emit_exit_control() { return std::at_quick_exit(handler); }
#else
#ifndef FORGE_I1A_ORDINARY_EXIT_CONTROL
namespace {
struct with_destructor {
    ~with_destructor() { exits = 2; }
};
const with_destructor at_end;
}
#endif
extern "C" int i1a_emit_exit_control() { return std::atexit(handler); }
#endif
#endif
