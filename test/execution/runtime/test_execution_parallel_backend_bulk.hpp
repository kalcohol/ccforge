#ifndef TEST_EXECUTION_PARALLEL_BACKEND_BULK_HPP
#define TEST_EXECUTION_PARALLEL_BACKEND_BULK_HPP

#include "test_execution_parallel_backend_fixture.hpp"

#include <algorithm>
#include <functional>
#include <vector>

namespace parallel_backend_test::bulk {

using item_proxy = spi::bulk_item_receiver_proxy;
constexpr auto relaxed = std::memory_order_relaxed;
constexpr std::size_t large = 65537;

template<unsigned N>
unsigned workers() noexcept { return N; }

// The pool targets at least two workers. A partial launch failure retains
// one and reports an error to the initial caller.
inline void one_worker(backend* frontend = nullptr) {
    configure({.hc = workers<2>, .launch = [](std::size_t slot, std::size_t) {
        if (slot == 1) throw allocation_fault{1};
    }, .frontend = frontend});
    result failure;
    job initial{failure};
    submit(initial);
    require(failure.get() == channel::error && inspect().workers == 1 && inspect().publications == 0,
            "partial start did not retain exactly one worker");
}

// Independent of the proxy and its scratch. In particular, all checks after
// terminal entry use only these observations, even on a synchronous error.
struct sample {
    const std::size_t n;
    const bool chunked;
    const std::size_t chunk;
    const std::size_t records;
    std::vector<std::atomic<unsigned>> visits;
    std::atomic<unsigned> active{0};
    std::atomic<unsigned> exits{0};
    unsigned exits_at_entry = 0;
    unsigned polls_at_entry = 0;
    result out;
    std::inplace_stop_source* stop = nullptr;
    bool present = false;
    std::function<void(std::size_t)> after_item;
    std::function<void(unsigned)> on_poll;

    sample(std::size_t count, bool ranges, std::size_t width)
        : n(count), chunked(ranges),
          chunk(ranges ? (std::max)(std::size_t{1}, (n / width) / 4) : 1),
          records(n ? (std::min)(width, n / chunk + (n % chunk != 0)) : 1), visits(n) {}

    void check(channel expected, std::size_t prefix) const {
        out.wait_for(expected);
        require(prefix <= n && (expected != channel::value || prefix == n), "invalid expected prefix");
        for (std::size_t i = 0; i != n; ++i) {
            require(visits[i].load(relaxed) == unsigned(i < prefix), "wrong bulk index coverage");
        }
        require(exits_at_entry == exits.load(relaxed) &&
                exits_at_entry == prefix / chunk + (prefix % chunk != 0), "terminal did not join all items");
        require(polls_at_entry == out.polls.load(relaxed), "late poll");
        if (expected == channel::error) {
            require(out.error && polls_at_entry == 0 && prefix == 0, "invalid prepublication failure");
        } else {
            // Each activation polls once to retire, once per claim, and
            // once more for each failed claim. A lone record cannot contend.
            const auto minimum = records + exits_at_entry;
            require(polls_at_entry >= minimum && (records > 1 || polls_at_entry == minimum),
                    "wrong number of bulk polls");
            require(out.worker, "bulk completed off pool");
        }
    }
};

// Direct SPI receiver, or a transparent tap in front of the frontend's proxy.
// The last handle and scratch owned by this submission die in its terminal.
struct operation final : item_proxy {
    sample& seen;
    item_proxy* target;
    std::shared_ptr<backend> owner = query();
    alignas(std::max_align_t) std::array<std::byte, 512> storage{};

    explicit operation(sample& s, item_proxy* forward = nullptr) : seen(s), target(forward) {}

    void start(std::span<std::byte> scratch) noexcept {
        if (seen.chunked) owner->schedule_bulk_chunked(seen.n, *this, scratch);
        else owner->schedule_bulk_unchunked(seen.n, *this, scratch);
    }

    void execute(std::size_t b, std::size_t e) noexcept override {
        seen.active.fetch_add(1, relaxed);
        require(on_worker(), "execute off pool");
        require(b < e && e <= seen.n && b % seen.chunk == 0 &&
                e - b == (std::min)(seen.chunk, seen.n - b), "wrong bulk interval");
        for (auto i = b; i != e; ++i) {
            require(seen.visits[i].fetch_add(1, relaxed) == 0, "duplicate bulk item");
        }
        if (target) target->execute(b, e);
        if (seen.after_item) seen.after_item(b);
        seen.exits.fetch_add(1, relaxed);
        seen.active.fetch_sub(1, relaxed);
    }

    void set_value() noexcept override { finish(channel::value); }
    void set_error(std::exception_ptr e) noexcept override { finish(channel::error, std::move(e)); }
    void set_stopped() noexcept override { finish(channel::stopped); }

private:
    bool __query_env(std::inplace_stop_token& token) const noexcept override {
        seen.active.fetch_add(1, relaxed);
        require(on_worker(), "bulk poll off pool");
        const auto poll = seen.out.polls.fetch_add(1, relaxed);
        if (seen.on_poll) seen.on_poll(poll);
        bool present = seen.present;
        if (target) {
            const auto value = target->try_query<std::inplace_stop_token>(std::get_stop_token);
            present = value.has_value();
            if (present) token = *value;
        } else if (seen.stop) {
            token = seen.stop->get_token();
            present = true;
        }
        seen.active.fetch_sub(1, relaxed);
        return present;
    }

    void finish(channel which, std::exception_ptr error = {}) noexcept {
        auto& out = seen.out;
        require(!out.completing.test_and_set(relaxed), "duplicate bulk terminal");
        out.freed_at_entry = allocation::aligned_frees.load(relaxed);
        require(seen.active.load(relaxed) == 0, "bulk terminal during execute or poll");
        seen.exits_at_entry = seen.exits.load(relaxed);
        seen.polls_at_entry = out.polls.load(relaxed);
        out.agent = std::this_thread::get_id();
        out.worker = on_worker();
        out.error = error;
        auto* next = target;
        delete this;
        const auto phase_now = inspect().current_phase;
        require(phase_now != phase::attempting, "terminal inside start attempt");
        if (phase_now == phase::ready) (void)queued_records(); // Takes the queue mutex.
        out.terminal.store(which, std::memory_order_release);
        if (next) {
            if (which == channel::value) next->set_value();
            else if (which == channel::stopped) next->set_stopped();
            else next->set_error(std::move(error));
        }
    }
};

int frontend_case(std::string_view row);

} // namespace parallel_backend_test::bulk

#endif
