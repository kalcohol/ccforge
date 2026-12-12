#pragma once

// HELDOUT-B part I2a (stage-2 qualification): the program-supplied provider,
// the recording replacement backend RB and its test-driven agents.

#include <execution>
#include "native_policy_config.hpp"

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace q2i {

namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;

enum class vcall { schedule, chunked, unchunked };
enum class term { value, error, stopped };

struct entry {
    std::string text;
    std::thread::id agent;
    const void* object;
};

// One synchronized, ordered log shared by the backend, the callable and the
// receiver of a run. It outlives everything a terminal may destroy.
class journal {
    mutable std::mutex mutex_;
    std::vector<entry> entries_;

public:
    void add(std::string text, const void* object = nullptr);
    std::vector<entry> entries() const;
    std::vector<std::string> texts() const;
    // Position of the first entry with this exact text, or -1.
    long find(const std::string& text) const;
    long count_prefix(const std::string& prefix) const;
    void clear();
};

// A designated agent of RB's execution resource: one test-driven thread.
class agent {
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<std::function<void()>> queue_;
    bool done_ = false;
    std::thread thread_;

public:
    agent();
    ~agent();
    agent(const agent&) = delete;
    agent& operator=(const agent&) = delete;

    std::thread::id id() const noexcept { return thread_.get_id(); }
    // Each submission has its own completion edge. Keep it visible in the
    // instrumented fixture, including when libc++ is a separate binary.
    struct completion {
        std::latch ready{1};
        std::exception_ptr error;
    };
    struct ticket {
        std::shared_ptr<completion> state;
        void get() const {
            state->ready.wait();
            if (state->error) std::rethrow_exception(state->error);
        }
    };
    ticket post(std::function<void()> work);
    void run(std::function<void()> work) { post(std::move(work)).get(); }
};

struct parked {
    spi::receiver_proxy* receiver = nullptr;
    spi::bulk_item_receiver_proxy* bulk = nullptr;
    std::span<std::byte> bytes;
    std::size_t count = 0;
    vcall which = vcall::schedule;
};

// Call execute(b, e) on a parked job and log the entry and the exit.
void run_interval(journal& log, const parked& job, std::size_t begin, std::size_t end);
// Call the stated terminal of a job. Nothing is touched after the call.
void run_terminal(journal& log, parked job, term result, std::exception_ptr error = {});

class RB final : public spi::parallel_scheduler_backend {
    journal* log_;
    std::string name_;

    void submit(parked job) noexcept;

public:
    bool park_schedule = false;
    bool park_bulk = false;
    term inline_result = term::value;
    std::exception_ptr inline_error;
    // Runs inside every virtual, before the inline work or the parking.
    std::function<void(const parked&)> inside;
    std::optional<parked> job;

    explicit RB(journal* log = nullptr, std::string name = "rb");
    ~RB() override;

    void schedule(spi::receiver_proxy&, std::span<std::byte>) noexcept override;
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy&,
                               std::span<std::byte>) noexcept override;
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&,
                                 std::span<std::byte>) noexcept override;

    // Parked mode, driven by the test on the calling agent.
    void run(std::size_t begin, std::size_t end);
    void finish(term result, std::exception_ptr error = {});
    parked take();
};

// Two backend objects under one owner, for aliasing pointers.
struct Pair {
    journal* log;
    RB first;
    RB second;
    explicit Pair(journal* out) : log(out), first(out, "first"), second(out, "second") {}
    ~Pair() { if (log) log->add("~Pair"); }
};

// The provider's slot. The provider returns the installed pointer, or a
// function-local default backend when nothing is installed (safe before main).
void install(std::shared_ptr<spi::parallel_scheduler_backend> backend);
void clear_slot();
void return_null_from_provider();
int provider_calls() noexcept;

// The second translation unit.
ex::parallel_scheduler other_unit_scheduler();
const ex::parallel_scheduler& before_main_scheduler();
int before_main_provider_delta() noexcept;

} // namespace q2i
