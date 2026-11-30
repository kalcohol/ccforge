#pragma once

#include <execution>
#include "native_policy_config.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <thread>
#include <utility>

namespace i2a {

namespace ex = std::execution;
namespace spi = ex::parallel_scheduler_replacement;

enum class slot { ordinary, chunked, unchunked };
enum class channel { value, error, stopped };

struct trace;
struct job {
    trace* log;
    spi::receiver_proxy* receiver;
    spi::bulk_item_receiver_proxy* bulk;
    slot which;
    std::size_t count;
    std::span<std::byte> bytes;

    void run() const noexcept;
};

struct trace {
    bool queue_ordinary = false;
    bool queue_bulk = false;
    bool two_agents = false;
    bool cancel_if_requested = false;
    bool first_interval_only = false;
    channel ordinary_result = channel::value;
    channel result = channel::value;
    std::exception_ptr error;
    std::optional<job> pending;
    slot last = slot::ordinary;
    std::size_t count = 0;
    int ordinary = 0;
    int submissions = 0;
    int destructors = 0;
    int written = 0;
    const spi::parallel_scheduler_backend* last_backend = nullptr;
    std::array<std::pair<std::size_t, std::size_t>, 8> ranges{};
    unsigned range_count = 0;
    std::atomic<unsigned> exits{0};
    std::thread::id terminal_thread;
    std::inplace_stop_token observed_token;
    bool token_stable = false;

    // The job and its bookkeeping are not owned by the operation or backend.
    void release();
};

struct provided {
    std::shared_ptr<spi::parallel_scheduler_backend> owner;
    std::weak_ptr<void> lifetime;
};

provided make_backend(trace&);
void supply_once(std::shared_ptr<spi::parallel_scheduler_backend>);
int query_count() noexcept;
ex::parallel_scheduler other_caller();
bool other_schedule();
const ex::parallel_scheduler& before_main();
int before_main_query_delta() noexcept;
std::pair<std::shared_ptr<spi::parallel_scheduler_backend>,
          std::shared_ptr<spi::parallel_scheduler_backend>> default_aliases();

struct payload { int id; };

inline int payload_id(const std::exception_ptr& error) {
    try {
        if (error) std::rethrow_exception(error);
    } catch (const payload& e) {
        return e.id;
    } catch (...) {}
    return -1;
}

using dispose = void (*)(void*) noexcept;

struct inline_completion { void operator()() const noexcept {} };

template<class Sender, class Receiver, class Parked = inline_completion>
void start_deleting(Sender&& sender, Receiver receiver, Parked parked = {}) {
    using op = ex::connect_result_t<Sender, Receiver>;
    op* address = nullptr;
    receiver.storage = &address;
    receiver.destroy = +[](void* storage) noexcept {
        auto& pointer = *static_cast<op**>(storage);
        delete std::exchange(pointer, nullptr);
    };
    address = new op(ex::connect(std::forward<Sender>(sender), std::move(receiver)));
    ex::start(*address);
    // Keep the self-deletion pointer alive until queued work has completed.
    parked();
    if (address) std::terminate();
}

} // namespace i2a
