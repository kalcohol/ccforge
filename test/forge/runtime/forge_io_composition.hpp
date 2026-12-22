#pragma once

#include <forge/channel.hpp>
#include <forge/execution_extensions.hpp>
#include <forge/io/context.hpp>
#include <forge/static_thread_pool.hpp>
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <execution>
#include <tuple>
#include <utility>

namespace forge_test {

template<class Handle>
void check_io_composition(Handle input, Handle output) {
    forge::static_thread_pool pool{1};
    auto scheduler = pool.get_scheduler();
    forge::io::context context;
    const std::array payload{std::byte{42}};
    std::array<std::byte, 1> buffer{};
    auto read = [&] { return context.async_read_some(input, buffer); };
    auto transfer = [&](auto sender, auto expected) {
        auto written = forge::sync_wait(context.async_write_some(output, payload));
        ASSERT_TRUE(written);
        ASSERT_EQ(std::get<0>(*written), payload.size());
        buffer.fill(std::byte{});
        auto result = forge::sync_wait(std::move(sender));
        ASSERT_TRUE(result);
        EXPECT_EQ(*result, expected);
        EXPECT_EQ(buffer, payload);
    };

    auto bytes = std::tuple{payload.size()};
    transfer(std::execution::starts_on(scheduler, read()), bytes);
    transfer(std::execution::continues_on(read(), scheduler), bytes);
    transfer(std::execution::when_all(std::execution::schedule(scheduler), read()), bytes);

    // The receive only connects as an rvalue. Check both child orders.
    forge::bounded_channel<int> channel{1};
    ASSERT_TRUE(channel.try_send(7));
    transfer(std::execution::when_all(read(), channel.async_recv()), std::tuple{payload.size(), 7});
    ASSERT_TRUE(channel.try_send(8));
    transfer(std::execution::when_all(channel.async_recv(), read()), std::tuple{8, payload.size()});
}

} // namespace forge_test
