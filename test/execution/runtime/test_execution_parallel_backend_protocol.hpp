// Included only by the fixture provider, after the private pool definitions.
#include <array>
#include <limits>

namespace parallel_backend_test {
namespace {
namespace protocol {

using namespace std::execution::__forge_parallel_default;
using point = __point;
using index = std::size_t;

enum class scenario { race, held_poll, late_report, early_worker, last_range, wake, sizing };

struct latch {
    std::atomic<bool> ready{false};
    void signal() noexcept { ready.store(true, std::memory_order_release); }
    void wait() const noexcept {
        while (!ready.load(std::memory_order_acquire)) std::this_thread::yield();
    }
};

// A before/after pair brackets the actual operation, not the time at which
// the observer submits its report. Each actor owns a separate fixed log.
struct event {
    const char* name;
    index a, b, lo, hi;
};

struct actor {
    std::array<event, 32> events{};
    index used = 0;
    index lo = 0;
    index expected = 0;
    index desired = 0;
    index old_credit = 0;
    index polls = 0;
    bool winner = false;
};

struct permit {
    latch waiting, released, done;
    void arrive() noexcept {
        waiting.signal();
        released.wait();
    }
    void step() noexcept {
        waiting.wait();
        released.signal();
        done.wait();
    }
};

struct run;
inline thread_local run* current = nullptr;
inline thread_local index agent = 0;

struct run final : spi::bulk_item_receiver_proxy {
    scenario mode;
    unsigned seed;
    std::inplace_stop_source source;
    alignas(__op_block) std::byte scratch[sizeof(__op_block) + sizeof(__record)]{};
    std::atomic<index> clock{0};
    actor log[4]{};
    index sequence = 0; // queue mutex
    std::atomic<index> entries{0}, terminals{0};
    std::atomic<index> parked{0};
    latch first_taken, second_taken, allow_second, poll_open, reports[2];
    latch first_retired, nonfinal_park, after_terminal, late_submitted, finished, unlock;
    permit claim, cancel, mark, retire[2];
    index channel = 3;
    bool cancel_first;
    bool saw_bad_alloc = false;
    bool all = false;
    event election{};
    index launched = 0;

    run(scenario which, unsigned value) : mode(which), seed(value), cancel_first((value & 1) != 0) {}
    index tick() noexcept { return clock.fetch_add(1, std::memory_order_relaxed) + 1; }

    // The completion clock is taken separately from the log write. The
    // delayed-report control holds only the returned, locally saved count.
    void append(index who, const char* name, index a = 0, index b = 0,
                index lo = 0, index hi = 0) noexcept {
        auto& data = log[who];
        if (!hi) hi = tick();
        require(data.used < data.events.size(), "transition log full");
        data.events[data.used++] = {name, a, b, lo ? lo : hi, hi};
    }

    void print() const {
        std::printf("I1B_BEGIN %u %s\n", seed, cancel_first ? "cancel" : "claim");
        for (index i = 0; i != 4; ++i) {
            const auto& data = log[i];
            for (index j = 0; j != data.used; ++j) {
                const auto& e = data.events[j];
                std::printf("I1B_EVENT %zu %zu %s %zu %zu %zu %zu\n", i, j, e.name, e.a, e.b, e.lo, e.hi);
            }
        }
        std::puts("I1B_END");
    }

    bool __query_env(std::inplace_stop_token& token) const noexcept override {
        if (agent == 2 && mode == scenario::held_poll) {
            current->poll_open.signal();
            first_retired.wait();
            require(terminals.load() == 0, "terminal while a poll was active");
        }
        token = source.get_token();
        return true;
    }

    void execute(index b, index e) noexcept override {
        require(agent == 1 || agent == 2, "item outside the pool");
        append(agent, "exec", b, e);
        if (mode == scenario::last_range) {
            require(b == (std::numeric_limits<index>::max)() - 2 && e == b + 2, "last range wrapped");
        }
        if (mode == scenario::wake && b == 0) second_taken.wait();
        ++entries;
    }

    void terminal(index result) noexcept {
        require(terminals.fetch_add(1) == 0, "more than one terminal");
        require(channel == result, "terminal observation disagrees with receiver");
        after_terminal.signal();
        finished.signal();
    }
    void set_value() noexcept override { terminal(0); }
    void set_stopped() noexcept override { terminal(1); }
    void set_error(std::exception_ptr error) noexcept override {
        try {
            std::rethrow_exception(error);
        } catch (const std::bad_alloc&) {
            saw_bad_alloc = true;
        } catch (...) {}
        terminal(2);
    }
};

struct condition : std::condition_variable {
    void notify_one() noexcept {
        require(current->mode != scenario::wake, "multi-record publication must wake all waiters");
        std::condition_variable::notify_one();
    }
    void notify_all() noexcept {
        current->all = true;
        std::condition_variable::notify_all();
    }
};

struct policy : __thread_policy<policy> {
    using __condition = condition;
    using pool = __core<policy>;
    unsigned int __hc() noexcept { return 2; }
    static void __observe_park(index, bool parked) noexcept {
        if (parked) {
            ++current->parked;
            if (current->mode == scenario::race && current->log[agent].old_credit == 2)
                current->nonfinal_park.signal();
        } else {
            --current->parked;
        }
    }

    void __launch(__slot& slot, pool& core, index id, void (*entry)(pool&, index) noexcept) {
        ::new (slot.__storage_) std::thread([state = current, &core, id, entry] {
            current = state;
            agent = id + 1;
            if (state->mode != scenario::wake) {
                state->unlock.wait();
                if (id == 1) state->first_taken.wait();
            }
            entry(core, id);
        });
        ++current->launched;
    }

    void __detach(__slot& slot) {
        require(current->launched, "detach without launch");
        --current->launched;
        __thread_policy<policy>::__detach(slot);
    }

    static void __observe(point p, index a = 0, index b = 0) noexcept {
        auto& r = *current;
        auto& data = r.log[agent];
        const bool race = r.mode == scenario::race;
        switch (p) {
        case point::__election:
            data.lo = r.tick();
            break;
        case point::__elected:
            require(agent == 0 && data.lo && a == 0 && b == 1, "unexpected bootstrap election");
            r.election = {"election", a, static_cast<index>(__phase_t::__attempting), data.lo, r.tick()};
            break;
        case point::__published:
            require(r.sequence++ == 0, "batch was split");
            r.append(agent, "link");
            break;
        case point::__unlocked:
            r.unlock.signal();
            if (r.mode == scenario::early_worker) r.after_terminal.wait();
            break;
        case point::__taken: {
            const auto ordinal = r.sequence++;
            require(ordinal <= 2 && a + 1 == agent, "queue assignment");
            if (r.mode != scenario::wake) require(ordinal == agent, "dequeue replay");
            r.append(agent, "take", ordinal, ordinal - 1);
            (ordinal == 1 ? r.first_taken : r.second_taken).signal();
            break;
        }
        case point::__polling:
            if (r.mode == scenario::wake || agent == 1) r.second_taken.wait();
            if (agent == 2 && !data.polls && race) r.allow_second.wait();
            if (agent == 1 && !data.polls && r.mode == scenario::held_poll) r.poll_open.wait();
            if (agent == 2 && !data.polls && r.mode == scenario::late_report) r.first_retired.wait();
            data.lo = r.tick();
            break;
        case point::__polled:
            r.append(agent, "poll", a, 0, data.lo);
            ++data.polls;
            break;
        case point::__read_cursor:
            r.append(agent, "rdcur", a);
            break;
        case point::__read_cancel:
            r.append(agent, "cancel", a);
            break;
        case point::__claim:
        case point::__cancel: {
            const bool is_claim = p == point::__claim;
            data.expected = a;
            data.desired = b;
            if (race && a == 1) {
                require(is_claim == (agent == 1) && b == 2, "final contenders did not read one");
                (is_claim ? r.claim : r.cancel).arrive();
            } else if (r.mode == scenario::last_range) {
                (agent == 1 ? r.claim : r.cancel).arrive();
            }
            data.lo = r.tick();
            break;
        }
        case point::__claimed:
        case point::__cancelled: {
            const bool is_claim = p == point::__claimed;
            require((data.expected == a) == bool(b), "strong exchange result");
            r.append(agent, is_claim ? "claim" : "cancel_cas", a, data.desired, data.lo);
            if (race && data.expected == 1) {
                data.winner = b;
                (is_claim ? r.claim : r.cancel).done.signal();
            } else if (r.mode == scenario::last_range) {
                (agent == 1 ? r.claim : r.cancel).done.signal();
            }
            break;
        }
        case point::__mark:
            if (race) r.mark.arrive();
            data.lo = r.tick();
            break;
        case point::__marked:
            r.append(agent, "mark", 0, 0, data.lo);
            r.mark.done.signal();
            break;
        case point::__release_credit:
            if (race) r.retire[agent - 1].arrive();
            data.lo = r.tick();
            break;
        case point::__released: {
            const auto end = r.tick();
            data.old_credit = a;
            if (a == 2) r.first_retired.signal();
            if (a == 2 && r.mode == scenario::late_report) {
                r.after_terminal.wait();
                r.append(agent, "retire", a, 0, data.lo, end);
                r.late_submitted.signal();
            } else {
                r.append(agent, "retire", a, 0, data.lo, end);
            }
            r.reports[agent - 1].signal();
            if (race) r.retire[agent - 1].done.signal();
            break;
        }
        case point::__final:
            require(data.old_credit == 1, "non-final credit attempted cleanup");
            break;
        case point::__value:
        case point::__stopped:
        case point::__error:
            r.channel = p == point::__value ? 0 : p == point::__stopped ? 1 : 2;
            require((agent == 0) == (r.channel == 2), "wrong terminal agent");
            r.append(agent, "terminal", r.channel);
            break;
        }
    }
};

using machine = __backend<policy>;

void check_fit() {
    constexpr index n = sizeof(__op_block);
    constexpr index align = alignof(__op_block);
    static_assert(align > 1);
    alignas(align) std::byte storage[n + align]{};
    const auto s = std::span{storage}.subspan(1);
    // Evaluate the actual fit calculation before starting any lifetime.
    require(__fit(s, n) == storage + align, "adjusted fit did not return aligned address");
    require(!__fit(s.first(s.size() - 1), n), "short adjusted fit was accepted");
    require(!__fit({}, n), "empty fit was accepted");
    require(__fit({storage, n}, n) == storage, "exact fit was rejected");
    constexpr auto max = (std::numeric_limits<index>::max)();
    constexpr auto last = (max - sizeof(__header)) / sizeof(__record);
    require(__op_block::__size(last) == max - (max - sizeof(__header)) % sizeof(__record),
            "representable block size");
    try {
        (void)__op_block::__size(last + 1);
    } catch (const std::bad_alloc&) {
        return;
    }
    require(false, "padded block size overflow not rejected");
}

// The controller, distinct from the recorder, grants one contested transition
// per step. The first run saves the choices. The second enforces the tape
// including the order of the two credit releases.
struct tape {
    unsigned delay[5]{};
    bool cancel_first = false;
    unsigned first_retire = 0;

    explicit tape(unsigned seed) : cancel_first((seed & 1) != 0), first_retire((seed >> 1) & 1) {
        if (cancel_first) first_retire = 0; // the marker remains held
        for (auto& count : delay) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            count = seed % 31;
        }
    }
    void drive(run& r) const {
        auto step = [&](permit& gate, index i) {
            for (unsigned j = 0; j < delay[i]; ++j) std::this_thread::yield();
            gate.step();
        };
        r.claim.waiting.wait();
        const auto lo = r.tick();
        require(r.source.request_stop(), "first stop request");
        r.append(3, "stop", 0, 0, lo);
        r.allow_second.signal();
        r.cancel.waiting.wait();
        step(cancel_first ? r.cancel : r.claim, 0);
        step(cancel_first ? r.claim : r.cancel, 1);
        require(r.log[1].winner == !cancel_first && r.log[2].winner == cancel_first,
                "controller lost the final cursor order");
        if (cancel_first) r.mark.waiting.wait();
        step(r.retire[first_retire], 2);
        // The first activation must actually return to the idle loop before
        // the other can retire. This makes unconditional cleanup observable.
        r.nonfinal_park.wait();
        require(r.log[first_retire + 1].old_credit == 2 && r.terminals.load() == 0,
                "non-final activation entered the terminal");
        if (cancel_first) step(r.mark, 3);
        step(r.retire[1 - first_retire], 4);
    }
};

void exercise(scenario mode, unsigned seed = 0, const tape* order = nullptr) {
    // Test engines have the same process lifetime as the real engine. Each
    // process runs only its selected finite set of schedules.
    struct trial { machine pool; run receiver; };
    static trial* roots[12]{};
    static unsigned used = 0;
    require(used < 12, "trial bound");
    roots[used] = new trial{{}, {mode, seed}};
    auto* const t = roots[used++];
    auto& r = t->receiver;
    current = &r;
    agent = 0;
    auto& engine = t->pool.engine;
    constexpr index max = (std::numeric_limits<index>::max)();
    if (mode == scenario::sizing) {
        // Seed the admitted size, before sizing and with no live workers.
        engine.__workers_ = max;
        engine.__phase_.store(__phase_t::__ready, std::memory_order_release);
        r.source.request_stop();
        t->pool.schedule_bulk_unchunked(max, r, {});
        require(r.saw_bad_alloc && r.terminals == 1 && r.sequence == 0 && !r.log[0].polls,
                "sizing error must precede polling and publication");
        return;
    }

    require(engine.__admit() == 2 && r.election.hi > r.election.lo, "two workers not admitted");
    if (mode == scenario::wake) {
        for (;;) {
            std::lock_guard guard(engine.__core_->__mtx_);
            if (r.parked == 2) break;
        }
    }
    if (mode == scenario::last_range) {
        index k = 0;
        auto* h = engine.__prepare(r, r.scratch, 2, k, max, &r, true);
        require(k == 2 && h->__chunk_ == (max / 2) / 4, "large chunk calculation");
        h->__cursor_.store(max - 2);
        engine.__publish(*engine.__core_, h->__records_, h->__records_ + 1);
        r.claim.waiting.wait();
        r.cancel.waiting.wait();
        r.claim.step();
        r.cancel.step();
    } else {
        t->pool.schedule_bulk_unchunked(2, r, r.scratch);
        if (order) order->drive(r);
    }
    r.finished.wait();
    for (auto& report : r.reports) report.wait();
    if (mode == scenario::late_report) r.late_submitted.wait();
    require(r.sequence == 3 && r.terminals == 1, "incomplete two-record batch");
    const bool stopped = mode == scenario::race && r.cancel_first;
    require(r.channel == index(stopped), "wrong channel for claim/cancel order");
    require(r.entries == (stopped || mode == scenario::last_range ? 1u : 2u), "unexpected item count");
    if (mode == scenario::wake) require(r.all, "missing multi-record wake");
    if (mode == scenario::last_range) {
        for (const auto i : {1, 2}) {
            const auto& log = r.log[i];
            bool exhausted = false;
            for (index j = 0; j < log.used; ++j)
                if (std::string_view(log.events[j].name) == "rdcur" && log.events[j].a == max)
                    exhausted = true;
            require(exhausted, "claimer skipped exhausted cursor");
        }
    }
    if (order) r.print();
}

} // namespace protocol
} // namespace

int protocol_case(std::string_view row) {
    using namespace protocol;
    if (row == "protocol-fit") check_fit();
    else if (row == "protocol-sizing") exercise(scenario::sizing);
    else if (row == "protocol-wake") exercise(scenario::wake);
    else if (row == "protocol-held-poll") exercise(scenario::held_poll);
    else if (row == "protocol-after-unlock") exercise(scenario::early_worker);
    else if (row == "protocol-late-report") exercise(scenario::late_report);
    else if (row == "protocol-range") exercise(scenario::last_range);
    else if (row == "protocol-orders") {
        for (unsigned seed : {40u, 41u, 42u, 43u}) {
            const tape order{seed};
            exercise(scenario::race, seed, &order);
            exercise(scenario::race, seed, &order);
        }
        std::puts("I1b 4 seeds, 4 enforced replays, 2 claim-first and 2 cancel-first seeds");
    } else {
        require(false, "unknown transition test");
    }
    return 0;
}
} // namespace parallel_backend_test
