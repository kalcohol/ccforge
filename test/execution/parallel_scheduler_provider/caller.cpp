#include "fixture.hpp"

#include <gtest/gtest.h>
#include <cstdlib>
#include <cstring>

namespace i2a {
namespace {

static_assert(ex::scheduler<ex::parallel_scheduler>);
static_assert(ex::scheduler<const ex::parallel_scheduler&>);
static_assert(std::same_as<decltype(spi::query_parallel_scheduler_backend),
    std::shared_ptr<spi::parallel_scheduler_backend>()>);
using domain = decltype(ex::get_domain(std::declval<ex::parallel_scheduler>()));
using schedule = ex::schedule_result_t<ex::parallel_scheduler>;
using attrs = ex::env_of_t<schedule>;
static_assert(std::same_as<decltype(ex::get_completion_scheduler<ex::set_value_t>(std::declval<attrs>())),
    ex::parallel_scheduler>);
static_assert(std::same_as<decltype(ex::get_completion_domain<ex::set_value_t>(std::declval<attrs>())),
    domain>);

struct stop_env {
    std::inplace_stop_token token;
    std::inplace_stop_token query(std::get_stop_token_t) const noexcept { return token; }
};

using w4 = ex::completion_signatures<ex::set_value_t(), ex::set_error_t(std::exception_ptr), ex::set_stopped_t()>;
static_assert(std::same_as<ex::completion_signatures_of_t<schedule, ex::env<>>, w4>);
static_assert(std::same_as<ex::completion_signatures_of_t<schedule, stop_env>, w4>);

struct observation {
    channel result;
    int terminals = 0;
    int error_id = -1;
    std::thread::id thread;
};

struct deleting_receiver {
    using receiver_concept = ex::receiver_tag;
    observation* output;
    std::inplace_stop_token token;
    void* storage = nullptr;
    dispose destroy = nullptr;

    stop_env get_env() const noexcept { return {token}; }

    void finish(channel selected, int error_id = -1) noexcept {
        auto& out = *output;
        ++out.terminals;
        out.result = selected;
        out.error_id = error_id;
        out.thread = std::this_thread::get_id();
        destroy(storage);
    }

    void set_value() && noexcept { finish(channel::value); }
    void set_error(std::exception_ptr&& error) && noexcept { finish(channel::error, payload_id(error)); }
    void set_stopped() && noexcept { finish(channel::stopped); }
};

TEST(ParallelSchedulerProvider, TwoCallersAndAliasedIdentity) {
    const auto count = query_count();
    EXPECT_EQ(before_main_query_delta(), 1);
    const auto first = before_main();
    const auto second = other_caller();
    EXPECT_EQ(query_count(), count + 1);
    const auto first_again = ex::get_parallel_scheduler();
    EXPECT_EQ(query_count(), count + 2);
    auto [a, b] = default_aliases();
    EXPECT_FALSE(a.owner_before(b));
    EXPECT_FALSE(b.owner_before(a));
    EXPECT_NE(a.get(), b.get());
    EXPECT_NE(first, second);
    EXPECT_EQ(first, first_again);
    EXPECT_EQ(ex::get_forward_progress_guarantee(first), ex::forward_progress_guarantee::parallel);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(second))), second);
    EXPECT_EQ(ex::get_completion_scheduler<ex::set_value_t>(second, ex::env<>{}),
        ex::get_completion_scheduler<ex::set_value_t>(ex::get_env(ex::schedule(second)), ex::env<>{}));

    supply_once(a);
    EXPECT_EQ(other_caller(), first);
    EXPECT_EQ(query_count(), count + 3);

    trace log;
    auto backend = make_backend(log);
    auto* identity = backend.owner.get();
    supply_once(std::move(backend.owner));
    EXPECT_TRUE(other_schedule());
    EXPECT_EQ(log.last_backend, identity);
    EXPECT_EQ(log.ordinary, 1);
    EXPECT_EQ(query_count(), count + 4);
}

TEST(ParallelSchedulerProvider, ScheduleChannelsInlineAndParkedWithSelfDestruction) {
    for (bool queued : {false, true}) {
        for (auto selected : {channel::value, channel::error, channel::stopped}) {
            trace log;
            log.ordinary_result = selected;
            log.error = std::make_exception_ptr(payload{17});
            log.queue_ordinary = queued;
            auto backend = make_backend(log);
            auto* identity = backend.owner.get();
            supply_once(std::move(backend.owner));
            std::optional sender{ex::schedule(ex::get_parallel_scheduler())};
            observation seen{};
            std::inplace_stop_source stop;
            const auto caller = std::this_thread::get_id();
            using op = ex::connect_result_t<schedule, deleting_receiver>;
            op* state = nullptr;
            deleting_receiver receiver{&seen, stop.get_token(), &state,
                +[](void* storage) noexcept {
                    auto& pointer = *static_cast<op**>(storage);
                    delete std::exchange(pointer, nullptr);
                }};
            state = new op(ex::connect(std::move(*sender), receiver));
            sender.reset();
            EXPECT_FALSE(backend.lifetime.expired());
            ex::start(*state);
            if (queued) {
                ASSERT_TRUE(log.pending);
                EXPECT_FALSE(backend.lifetime.expired());
                EXPECT_EQ(seen.terminals, 0);
                log.release();
            }
            EXPECT_EQ(state, nullptr);
            EXPECT_EQ(log.ordinary, 1);
            EXPECT_EQ(log.last_backend, identity);
            EXPECT_EQ(log.written, 1);
            EXPECT_TRUE(log.token_stable);
            EXPECT_EQ(log.observed_token, stop.get_token());
            EXPECT_EQ(seen.terminals, 1);
            EXPECT_EQ(seen.result, selected);
            EXPECT_EQ(seen.thread, log.terminal_thread);
            EXPECT_EQ(seen.thread == caller, !queued);
            if (selected == channel::error) EXPECT_EQ(seen.error_id, 17);
            EXPECT_TRUE(backend.lifetime.expired());
            EXPECT_EQ(log.destructors, 1);
        }
    }
}

} // namespace
} // namespace i2a

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--null-provider") == 0) {
        std::set_terminate(+[] { std::_Exit(83); });
        i2a::supply_once({});
        (void)i2a::ex::get_parallel_scheduler();
        return 84;
    }
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
