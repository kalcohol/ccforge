// Standalone replacement controls for every linker and optimization mode.
#include "fixture.hpp"

#include <cstdlib>
#include <optional>
#include <utility>

namespace {
namespace spi = fixture::spi;
namespace ex = fixture::ex;
using handle = std::shared_ptr<spi::parallel_scheduler_backend>;
handle next_provider;

struct queue {
    spi::receiver_proxy* pending{};
    unsigned destroyed{};
};

struct backend final : spi::parallel_scheduler_backend {
    queue* log;
    explicit backend(queue& q) : log(&q) {}
    ~backend() override { ++log->destroyed; }

    void schedule(spi::receiver_proxy& receiver, std::span<std::byte>) noexcept override {
        log->pending = &receiver;
    }
    void schedule_bulk_chunked(std::size_t, spi::bulk_item_receiver_proxy&, std::span<std::byte>) noexcept override {
        std::abort();
    }
    void schedule_bulk_unchunked(std::size_t, spi::bulk_item_receiver_proxy&, std::span<std::byte>) noexcept override {
        std::abort();
    }
};

struct pair_owner {
    backend left;
    backend right;
    explicit pair_owner(queue& q) : left(q), right(q) {}
};

struct receiver {
    using receiver_concept = ex::receiver_tag;
    unsigned& calls;
    void set_value() && noexcept { ++calls; }
    void set_error(std::exception_ptr) && noexcept { std::abort(); }
    void set_stopped() && noexcept { std::abort(); }
};

ex::parallel_scheduler select_backend(handle value) {
    next_provider = std::move(value);
    return ex::get_parallel_scheduler();
}
} // namespace

handle std::execution::parallel_scheduler_replacement::query_parallel_scheduler_backend() {
    return std::exchange(next_provider, handle{});
}

int main(int argc, char**) {
    if (argc > 1) {
        std::set_terminate(+[] { std::_Exit(83); });
        (void)ex::get_parallel_scheduler();
        return 84;
    }

    queue q;
    unsigned calls = 0;
    std::optional sender{[&] {
        auto owner = std::make_shared<pair_owner>(q);
        handle a{owner, &owner->left}, b{owner, &owner->right};
        auto first = select_backend(a);
        auto second = select_backend(b);
        if (a.owner_before(b) || b.owner_before(a) || first == second || first != select_backend(a))
            std::abort();
        return ex::schedule(second);
    }()};
    {
        auto op = ex::connect(std::move(*sender), receiver{calls});
        sender.reset();
        ex::start(op);
        if (q.destroyed || !q.pending || calls) return 1;
        q.pending->set_value();
        if (calls != 1) return 2;
    }
    return q.destroyed == 2 ? 0 : 3;
}
