#include "fixture.hpp"

#ifdef _WIN32
__declspec(dllexport)
#endif
int within_library(const char* expected) {
    // No scheduling during module initialization or unload.
    return fixture::check(fixture::from_library(), fixture::from_library(), expected);
}

#ifdef _WIN32
__declspec(dllexport)
#endif
const void* resident_identity() {
    return fixture::spi::query_parallel_scheduler_backend().get();
}
