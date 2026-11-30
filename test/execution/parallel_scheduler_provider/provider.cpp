#include "fixture.hpp"

#include <algorithm>
#include <cstdlib>

namespace i2a {

void job::run() const noexcept {
    auto& out = *log;
    if (bytes.empty() || out.pending) std::abort();
    std::ranges::fill(bytes, std::byte{0x3a});
    if (!std::ranges::all_of(bytes, [](auto byte) { return byte == std::byte{0x3a}; })) std::abort();
    ++out.written;
    const auto stop = receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
    out.observed_token = stop.value_or(std::inplace_stop_token{});
    out.token_stable = stop == receiver->try_query<std::inplace_stop_token>(std::get_stop_token);
    auto result = bulk ? out.result : out.ordinary_result;
    if (bulk && out.cancel_if_requested && out.observed_token.stop_requested()) result = channel::stopped;

    if (bulk && count && !(out.cancel_if_requested && out.observed_token.stop_requested())) {
        const auto first_range = out.range_count;
        auto range = [&](std::size_t begin, std::size_t end) {
            if (out.range_count == out.ranges.size()) std::abort();
            out.ranges[out.range_count++] = {begin, end};
        };
        if (which == slot::chunked) {
            if (count == 1) range(0, 1);
            else {
                range(0, 2);
                if (!out.first_interval_only && count != 2) range(2, count);
            }
        } else {
            for (std::size_t i = 0; i != count; ++i) range(i, i + 1);
        }
        const auto last_range = out.range_count;
        auto execute = [&](unsigned i) {
            auto [begin, end] = out.ranges[i];
            bulk->execute(begin, end);
            out.exits.fetch_add(1, std::memory_order_relaxed);
        };
        if (out.two_agents && last_range - first_range == 2) {
            std::thread first(execute, first_range);
            std::thread second(execute, first_range + 1);
            first.join();
            second.join();
        } else {
            for (unsigned i = first_range; i != last_range; ++i) execute(i);
        }
    }

    out.terminal_thread = std::this_thread::get_id();
    // Capture everything before the terminal. It can destroy the backend,
    // proxy, stop source and writable span. Only the independent trace survives.
    auto* target = receiver;
    if (result == channel::value) target->set_value();
    else if (result == channel::stopped) target->set_stopped();
    else target->set_error(out.error);
}

void trace::release() {
    if (!pending) std::abort();
    const auto work = *pending;
    pending.reset();
    std::thread worker([work] { work.run(); });
    worker.join();
}

namespace {

class recording_backend final : public spi::parallel_scheduler_backend {
    trace* log_;

    void submit(slot which, std::size_t count, spi::receiver_proxy& receiver,
                spi::bulk_item_receiver_proxy* bulk, std::span<std::byte> bytes) noexcept {
        auto& out = *log_;
        out.last_backend = this;
        out.last = which;
        out.count = count;
        if (bulk) ++out.submissions;
        else ++out.ordinary;
        job work{&out, &receiver, bulk, which, count, bytes};
        if (bulk ? out.queue_bulk : out.queue_ordinary) {
            if (out.pending) std::abort();
            out.pending = work;
        } else {
            work.run();
        }
    }

public:
    explicit recording_backend(trace& log) noexcept : log_(&log) {}
    ~recording_backend() override { ++log_->destructors; }

    void schedule(spi::receiver_proxy& receiver, std::span<std::byte> bytes) noexcept override {
        submit(slot::ordinary, 0, receiver, nullptr, bytes);
    }
    void schedule_bulk_chunked(std::size_t count, spi::bulk_item_receiver_proxy& receiver,
                               std::span<std::byte> bytes) noexcept override {
        submit(slot::chunked, count, receiver, &receiver, bytes);
    }
    void schedule_bulk_unchunked(std::size_t count, spi::bulk_item_receiver_proxy& receiver,
                                 std::span<std::byte> bytes) noexcept override {
        submit(slot::unchunked, count, receiver, &receiver, bytes);
    }
};

struct bank {
    trace first_log, second_log;
    recording_backend first{first_log}, second{second_log};
};

const auto& default_bank() {
    static const auto owner = std::make_shared<bank>();
    return owner;
}

auto& override_slot() {
    static std::optional<std::shared_ptr<spi::parallel_scheduler_backend>> next;
    return next;
}

constinit int queries = 0;
constinit unsigned bank_queries = 0;

} // namespace

provided make_backend(trace& log) {
    struct holder {
        explicit holder(trace& out) : backend(out) {}
        recording_backend backend;
    };
    const auto owner = std::make_shared<holder>(log);
    return {{owner, &owner->backend}, owner};
}

void supply_once(std::shared_ptr<spi::parallel_scheduler_backend> owner) {
    if (override_slot()) std::abort();
    override_slot().emplace(std::move(owner));
}

int query_count() noexcept { return queries; }

std::pair<std::shared_ptr<spi::parallel_scheduler_backend>,
          std::shared_ptr<spi::parallel_scheduler_backend>> default_aliases() {
    const auto& owner = default_bank();
    return {{owner, &owner->first}, {owner, &owner->second}};
}

std::shared_ptr<spi::parallel_scheduler_backend> next_backend() {
    ++queries;
    auto& next = override_slot();
    if (next) {
        auto owner = std::move(*next);
        next.reset();
        return owner;
    }
    auto pair = default_aliases();
    return bank_queries++ % 2 == 0 ? std::move(pair.first) : std::move(pair.second);
}

} // namespace i2a

std::shared_ptr<i2a::spi::parallel_scheduler_backend>
std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    return i2a::next_backend();
}
