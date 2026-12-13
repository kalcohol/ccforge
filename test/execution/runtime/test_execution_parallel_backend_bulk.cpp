#include "test_execution_parallel_backend_bulk.hpp"

namespace parallel_backend_test {
namespace bulk {
namespace {

void submit_bulk(sample& s) {
    auto* work = new operation{s};
    work->start(work->storage);
}

// Hold one ordinary poll on every worker so that the queue contains exactly
// the records of the batch under test. No scheduling order is assumed.
template<unsigned Width>
void queued(sample& s, bool request = false) {
    std::array<gate, Width> polls;
    std::array<result, Width> done;
    for (unsigned i = 0; i != Width; ++i) {
        auto* work = new job{done[i]};
        work->destroy = true;
        work->poll_gate = &polls[i];
        submit(*work);
    }
    for (auto& p : polls) p.wait();
    const auto publications = inspect().publications;
    submit_bulk(s);
    require(inspect().publications == publications + 1 && queued_records() == s.records,
            "wrong batch or record count");
    if (request) s.stop->request_stop();
    for (auto& p : polls) p.release();
    for (auto& r : done) r.wait_for(channel::value);
}

void coverage() {
    constexpr unsigned width = 5;
    configure({.hc = workers<width>});
    const std::size_t counts[] = {0, 1, 2, 5, width - 1, width + 1, large};
    for (bool ranges : {false, true}) {
        for (auto n : counts) {
            sample s{n, ranges, width};
            queued<width>(s);
            s.check(channel::value, n);
        }
    }
}

void two_agents() {
    configure({.hc = workers<2>});
    for (bool ranges : {false, true}) {
        for (int first : {0, 1}) {
            gate held[2];
            std::thread::id agent[2];
            sample s{2, ranges, 2};
            s.after_item = [&](std::size_t b) {
                agent[b] = std::this_thread::get_id();
                held[b].hold();
            };
            submit_bulk(s);
            for (auto& h : held) h.wait();
            require(agent[0] != agent[1], "two records ran on one agent");
            held[first].release();
            await([&] { return s.exits.load(relaxed) == 1; });
            require(s.out.get() == channel::pending, "terminal before last item release");
            held[1 - first].release();
            s.check(channel::value, 2);
        }
    }
}

void stop_rows() {
    one_worker();
    for (bool ranges : {false, true}) {
        for (unsigned n : {0, 1, 17}) {
            for (bool requested : {false, true}) {
                std::inplace_stop_source stop;
                if (requested) stop.request_stop();
                sample live{n, ranges, 1};
                live.stop = &stop;
                submit_bulk(live);
                live.check(requested ? channel::stopped : channel::value, requested ? 0 : n);

                sample absent{n, ranges, 1};
                absent.present = requested; // nullopt and a disengaged token
                submit_bulk(absent);
                absent.check(channel::value, n);
            }
            std::inplace_stop_source stop;
            sample waiting{n, ranges, 1};
            waiting.stop = &stop;
            queued<1>(waiting, true);
            waiting.check(channel::stopped, 0);
        }
        // Stop with unclaimed work, during the final item, or in the poll
        // after it has returned. Only the first request can win cancellation.
        for (unsigned when : {0, 1, 2}) {
            std::inplace_stop_source stop;
            sample s{17, ranges, 1};
            s.stop = &stop;
            gate at_stop;
            s.after_item = [&](std::size_t b) {
                if ((when == 0 && b == 0) || (when == 1 && b + s.chunk >= s.n)) at_stop.hold();
            };
            s.on_poll = [&](unsigned) {
                if (when == 2 && s.exits.load(relaxed) == (s.n - 1) / s.chunk + 1) at_stop.hold();
            };
            submit_bulk(s);
            at_stop.wait();
            stop.request_stop();
            at_stop.release();
            s.check(when == 0 ? channel::stopped : channel::value, when == 0 ? s.chunk : s.n);
        }
    }
}

constexpr unsigned failure = 71;

void fail_before_publication(bool ranges, bool spill) {
    std::inplace_stop_source stop;
    stop.request_stop();
    sample s{5, ranges, 2};
    s.stop = &stop;
    auto* work = new operation{s};
    const auto publications = inspect().publications;
    if (spill) {
        allocation::probe probe{0, failure};
        work->start({});
        require(probe.calls() == 1, "missing spill attempt");
    } else {
        work->start(work->storage);
    }
    require(s.out.get() == channel::error && s.out.agent == std::this_thread::get_id() &&
            s.out.worker == on_worker() && inspect().publications == publications,
            "failure was published or deferred");
    s.check(channel::error, 0);
    try {
        std::rethrow_exception(s.out.error);
    } catch (const allocation_fault& e) {
        require(e.payload == failure, "failure payload was lost");
    }
}

void launch_failure() {
    configure({.hc = workers<2>, .launch = [](std::size_t, std::size_t) { throw allocation_fault{failure}; }});
    for (bool ranges : {false, true}) fail_before_publication(ranges, false);
}

enum class span_kind { fit, adjusted, short_one, empty, null };

void allocation_row(std::size_t n, bool ranges, span_kind kind, bool control) {
    sample s{n, ranges, 2};
    const auto size = bulk_block_size(s.records);
    const auto align = block_alignment();
    alignas(std::max_align_t) std::array<std::byte, 512> bytes{};
    require(align > 1 && size + align <= bytes.size(), "invalid fixture block dimensions");
    bytes.fill(std::byte{0xa5});
    const bool spill = kind != span_kind::fit && kind != span_kind::adjusted;
    std::span<std::byte> storage{bytes};
    if (kind == span_kind::fit) storage = storage.first(size);
    else if (kind == span_kind::adjusted) storage = storage.subspan(1, size + align - 1);
    else if (kind == span_kind::short_one) storage = storage.subspan(1, size + align - 2);
    else if (kind == span_kind::empty) storage = storage.first(0);
    else storage = {};
    if (control && n > 1) {
        // An extra aligned allocation per item on a worker must be caught
        // independently of the submitting thread's probe.
        s.after_item = [](std::size_t) {
            constexpr auto alignment = std::align_val_t{alignof(std::max_align_t)};
            ::operator delete(::operator new(1, alignment), alignment);
        };
    }
    auto* work = new operation{s};
    const auto calls = allocation::aligned_calls.load(relaxed);
    const auto frees = allocation::aligned_frees.load(relaxed);
    {
        allocation::probe probe;
        work->start(storage);
        require(probe.calls() == std::size_t(spill), "wrong number of publisher allocations");
    }
    s.check(channel::value, n);
    require(allocation::aligned_calls.load(relaxed) == calls + spill,
            "bulk allocation count changed with work size");
    require(s.out.freed_at_entry == frees + spill && allocation::aligned_frees.load(relaxed) == frees + spill,
            "wrong spill release count at terminal entry");
    const auto untouched = [](std::byte b) { return b == std::byte{0xa5}; };
    if (spill) require(std::all_of(bytes.begin(), bytes.end(), untouched), "spill touched scratch");
    if (kind == span_kind::adjusted) {
        require(std::all_of(bytes.begin(), bytes.begin() + align, untouched), "alignment padding overwritten");
    }
}

void allocations(bool control) {
    configure({.hc = workers<2>});
    sample warm{2, true, 2};
    submit_bulk(warm);
    warm.check(channel::value, 2);
    for (bool ranges : {false, true}) {
        for (auto kind : {span_kind::fit, span_kind::adjusted, span_kind::short_one,
                          span_kind::empty, span_kind::null}) {
            const std::size_t sizes[] = {0, 1, 2, large};
            for (auto n : sizes) allocation_row(n, ranges, kind, control);
        }
        fail_before_publication(ranges, true);
        sample outer{1, ranges, 2};
        outer.after_item = [=](std::size_t) { fail_before_publication(!ranges, true); };
        submit_bulk(outer);
        outer.check(channel::value, 1);
    }
}

template<unsigned Width>
void nested() {
    if constexpr (Width == 1) one_worker();
    else configure({.hc = workers<Width>});
    for (bool ranges : {false, true}) {
        gate inside[Width], submitted;
        sample inner{5, !ranges, Width}, outer{Width, ranges, Width};
        outer.after_item = [&](std::size_t i) {
            inside[i].hold();
            if (i == 0) {
                submit_bulk(inner);
                submitted.hold();
            }
        };
        submit_bulk(outer);
        for (auto& g : inside) g.wait();
        inside[0].release();
        submitted.wait();
        require(inner.out.get() == channel::pending && inner.out.polls == 0 && queued_records() == inner.records,
                "saturated submission did not queue the whole batch");
        for (unsigned i = 1; i < Width; ++i) inside[i].release();
        submitted.release();
        outer.check(channel::value, Width);
        inner.check(channel::value, inner.n);
        if constexpr (Width == 1) require(outer.out.agent == inner.out.agent, "nested work changed worker");
    }
}

} // namespace
} // namespace bulk

int bulk_case(std::string_view row) {
    using namespace bulk;
    if (row == "bulk-coverage") coverage();
    else if (row == "bulk-two-agents") two_agents();
    else if (row == "bulk-stop") stop_rows();
    else if (row == "bulk-launch") launch_failure();
    else if (row == "bulk-allocations" || row == "bulk-allocation-control") {
        if (!FORGE_I1A_TEST_REPLACE_NEW) return allocation::skip();
        allocations(row == "bulk-allocation-control");
    } else if (row == "bulk-nested-one") nested<1>();
    else if (row == "bulk-nested-two") nested<2>();
    else return frontend_case(row);
    return 0;
}

} // namespace parallel_backend_test
