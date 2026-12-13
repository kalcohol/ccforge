// Public consumer shared by the genuine native task and the handoff controls.
#include <execution>
#include <coroutine>

namespace {
namespace ex = std::execution;

struct task_environment {
    using start_scheduler_type = ex::inline_scheduler;
    using error_types = ex::completion_signatures<ex::set_error_t(int)>;
};

ex::task<int, task_environment> compute(bool fail) {
    if (fail) co_yield ex::with_error{7};
    co_return 42;
}

enum class completion { value, error, stopped };

struct result {
    int calls = 0;
    completion channel{};
    int value = 0;

    void record(completion kind, int n) noexcept {
        ++calls;
        channel = kind;
        value = n;
    }
};

struct task_receiver {
    using receiver_concept = ex::receiver_tag;
    result* output;

    struct environment {
        ex::inline_scheduler query(const ex::get_start_scheduler_t&) const noexcept {
            return {};
        }
    };

    environment get_env() const noexcept { return {}; }
    void set_value(int n) && noexcept { output->record(completion::value, n); }
    void set_error(int n) && noexcept { output->record(completion::error, n); }
    void set_stopped() && noexcept { output->record(completion::stopped, 0); }
};

bool completes(bool fail, int expected) {
    result output;
    auto operation = ex::connect(compute(fail), task_receiver{&output});
    ex::start(operation);
    return output.calls == 1 && output.value == expected &&
           output.channel == (fail ? completion::error : completion::value);
}

struct schedule_receiver {
    using receiver_concept = ex::receiver_tag;
    int* calls;

    ex::env<> get_env() const noexcept { return {}; }
    void set_value() && noexcept { ++*calls; }
};
} // namespace

int main() {
    // Choosing inline execution makes the observations after start deterministic.
    ex::task_scheduler scheduler(ex::inline_scheduler{});
    int calls = 0;
    auto operation = ex::connect(ex::schedule(scheduler), schedule_receiver{&calls});
    ex::start(operation);
    return calls == 1 && completes(false, 42) && completes(true, 7) ? 0 : 1;
}
