#include "fixture.hpp"

#include <cstdlib>

namespace q2i {

void journal::add(std::string text, const void* object) {
    std::lock_guard lock(mutex_);
    entries_.push_back({std::move(text), std::this_thread::get_id(), object});
}

std::vector<entry> journal::entries() const {
    std::lock_guard lock(mutex_);
    return entries_;
}

std::vector<std::string> journal::texts() const {
    std::lock_guard lock(mutex_);
    std::vector<std::string> out;
    for (const auto& item : entries_) out.push_back(item.text);
    return out;
}

long journal::find(const std::string& text) const {
    std::lock_guard lock(mutex_);
    for (std::size_t i = 0; i != entries_.size(); ++i) {
        if (entries_[i].text == text) return static_cast<long>(i);
    }
    return -1;
}

long journal::count_prefix(const std::string& prefix) const {
    std::lock_guard lock(mutex_);
    long n = 0;
    for (const auto& item : entries_) {
        if (item.text.compare(0, prefix.size(), prefix) == 0) ++n;
    }
    return n;
}

void journal::clear() {
    std::lock_guard lock(mutex_);
    entries_.clear();
}

agent::agent() : thread_([this] {
    for (;;) {
        std::function<void()> work;
        {
            std::unique_lock lock(mutex_);
            ready_.wait(lock, [this] { return done_ || !queue_.empty(); });
            if (queue_.empty()) return;
            work = std::move(queue_.front());
            queue_.pop_front();
        }
        work();
    }
}) {}

agent::~agent() {
    {
        std::lock_guard lock(mutex_);
        done_ = true;
    }
    ready_.notify_all();
    thread_.join();
}

agent::ticket agent::post(std::function<void()> work) {
    auto state = std::make_shared<completion>();
    {
        std::lock_guard lock(mutex_);
        queue_.emplace_back([work = std::move(work), state] {
            try {
                work();
            } catch (...) {
                state->error = std::current_exception();
            }
            state->ready.count_down();
        });
    }
    ready_.notify_all();
    return {std::move(state)};
}

void run_interval(journal& log, const parked& job, std::size_t begin, std::size_t end) {
    if (!job.bulk || begin >= end || end > job.count) std::abort();
    log.add("E+" + std::to_string(begin) + "-" + std::to_string(end));
    job.bulk->execute(begin, end);
    log.add("E-" + std::to_string(begin) + "-" + std::to_string(end));
}

void run_terminal(journal& log, parked job, term result, std::exception_ptr error) {
    auto* target = job.receiver;
    if (result == term::value) {
        log.add("T:value");
        target->set_value();
    } else if (result == term::stopped) {
        log.add("T:stopped");
        target->set_stopped();
    } else {
        log.add("T:error");
        target->set_error(std::move(error));
    }
}

RB::RB(journal* log, std::string name) : log_(log), name_(std::move(name)) {}

RB::~RB() {
    if (log_) log_->add("~RB:" + name_);
}

void RB::submit(parked work) noexcept {
    journal scratch;
    journal& log = log_ ? *log_ : scratch;
    const char* label = work.which == vcall::schedule ? "V:schedule"
        : work.which == vcall::chunked ? "V:chunked:" : "V:unchunked:";
    log.add(work.which == vcall::schedule ? std::string(label) : label + std::to_string(work.count), this);
    if (inside) inside(work);
    if (work.bulk ? park_bulk : park_schedule) {
        if (job) std::abort();
        job = work;
        return;
    }
    // Inline mode. Capture everything first: the terminal may destroy this.
    const auto result = inline_result;
    const auto error = inline_error;
    if (work.bulk) {
        const auto n = work.count;
        if (work.which == vcall::chunked) {
            if (n > 2) {
                run_interval(log, work, 0, 2);
                run_interval(log, work, 2, n);
            } else if (n > 0) {
                run_interval(log, work, 0, n);
            }
        } else {
            for (std::size_t i = 0; i != n; ++i) run_interval(log, work, i, i + 1);
        }
    }
    if (log_) {
        run_terminal(*log_, work, result, error);
    } else {
        // The default backend has no journal that outlives the terminal.
        static journal sink;
        run_terminal(sink, work, result, error);
    }
}

void RB::schedule(spi::receiver_proxy& receiver, std::span<std::byte> bytes) noexcept {
    submit({&receiver, nullptr, bytes, 0, vcall::schedule});
}

void RB::schedule_bulk_chunked(std::size_t count, spi::bulk_item_receiver_proxy& receiver,
                               std::span<std::byte> bytes) noexcept {
    submit({&receiver, &receiver, bytes, count, vcall::chunked});
}

void RB::schedule_bulk_unchunked(std::size_t count, spi::bulk_item_receiver_proxy& receiver,
                                 std::span<std::byte> bytes) noexcept {
    submit({&receiver, &receiver, bytes, count, vcall::unchunked});
}

void RB::run(std::size_t begin, std::size_t end) {
    if (!job || !log_) std::abort();
    run_interval(*log_, *job, begin, end);
}

parked RB::take() {
    if (!job) std::abort();
    auto work = *job;
    job.reset();
    return work;
}

void RB::finish(term result, std::exception_ptr error) {
    if (!log_) std::abort();
    // Copy out of this object: the terminal may release the backend.
    auto* log = log_;
    auto work = take();
    run_terminal(*log, work, result, std::move(error));
}

namespace {

auto& slot() {
    static std::shared_ptr<spi::parallel_scheduler_backend> installed;
    return installed;
}

const auto& default_backend() {
    static const std::shared_ptr<spi::parallel_scheduler_backend> backend = std::make_shared<RB>();
    return backend;
}

constinit int calls = 0;
constinit bool null_mode = false;

} // namespace

void install(std::shared_ptr<spi::parallel_scheduler_backend> backend) { slot() = std::move(backend); }
void clear_slot() { slot().reset(); }
void return_null_from_provider() { null_mode = true; }
int provider_calls() noexcept { return calls; }

} // namespace q2i

// The ordinary, non-inline provider that the program supplies.
std::shared_ptr<q2i::spi::parallel_scheduler_backend>
std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    ++q2i::calls;
    if (q2i::null_mode) return {};
    if (q2i::slot()) return q2i::slot();
    return q2i::default_backend();
}
