#include "test_execution_parallel_backend_fixture.hpp"

namespace {

using namespace parallel_backend_test;
constinit backend* seen = nullptr;

void check(const char* event) noexcept {
    auto handle = query();
    require(handle && handle.get() == seen && handle.use_count() == 0, "static-lifetime identity differs");
    require(inspect().identities == 1 && inspect().current_phase == phase::idle,
            "static-lifetime query started or changed the pool");
    std::fprintf(stderr, "I1a identity evidence: %s\n", event);
}

struct observer {
    observer() noexcept {
        require(inspect().identities == 0, "static cold query was not first");
        seen = query().get();
        check("static initializer in caller TU");
    }

    ~observer() { check("static destructor in caller TU"); }
};

const observer from_other_tu;

} // namespace

int main() {
    require_sanitizer_controls();
    check("main");
    require(std::atexit(+[] { check("atexit"); }) == 0, "static lifetime atexit registration");
}
