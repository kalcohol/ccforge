#include <cstdio>
#include <exception>
#include <memory>
#include <utility>

#if defined(REFERENCE_STDEXEC)
#include <stdexec/execution.hpp>
namespace ex = stdexec;
#elif defined(REFERENCE_BEMAN)
#include <beman/execution.hpp>
namespace ex = beman::execution;
#elif defined(REFERENCE_FORGE)
#include <execution>
#if defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
namespace ex = std::execution;
#endif
#else
#error "Select one implementation"
#endif

#if !defined(REFERENCE_FORGE) && defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
#error "A reference must not see the Forge backport"
#endif

#if defined(REFERENCE_FORGE) && !defined(FORGE_EXECUTION_BACKPORT_ACTIVE)
int main() { return 77; }
#else
#include "observations.hpp"

namespace {

struct error_code {
    int value;
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    const char* name;
    auto get_env() const noexcept { return ex::env<>{}; }

    void set_value(int n) && noexcept { std::printf("%s value %d\n", name, n); }
    void set_value(int x, int y) && noexcept { std::printf("%s values %d %d\n", name, x, y); }
    void set_stopped() && noexcept { std::printf("%s stopped\n", name); }
    void set_error(error_code e) && noexcept { std::printf("%s error %d\n", name, e.value); }
    void set_error(std::exception_ptr e) && noexcept {
        if (!e) {
            std::printf("%s empty exception\n", name);
            return;
        }
        try {
            std::rethrow_exception(e);
        } catch (error_code code) {
            std::printf("%s exception %d\n", name, code.value);
        } catch (...) {
            std::printf("%s unexpected exception\n", name);
        }
    }
};

// The selected senders all complete inline. Observe each terminal call directly.
template<class Sender>
void observe(const char* name, Sender sender) {
    auto op = ex::connect(std::move(sender), receiver{name});
    ex::start(op);
}

} // namespace

int main() {
    observe("move", ex::just(std::make_unique<int>(21)) |
        ex::then([](std::unique_ptr<int> n) { return n ? 2 * *n : -1; }));
    observe("join", ex::when_all(ex::just(11), ex::just(5)));
    observe("typed", ex::just_error(error_code{13}));
    observe("throw", ex::just(7) | ex::then([](int n) -> int { throw error_code{n}; }));
    observe("stop", ex::just_stopped());
    comparison::observe();
}
#endif
