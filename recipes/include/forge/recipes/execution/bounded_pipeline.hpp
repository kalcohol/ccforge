// MIT License
//
// Copyright (c) 2026 CC Forge Project
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <forge/channel.hpp>
#include <forge/strand.hpp>
#include <forge/task.hpp>

#include <cstddef>
#include <execution>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>

namespace forge::recipes {

namespace pipeline_detail {

// Use an in-band end marker. Channel cancellation and rejected scheduling
// still propagate as stopped, distinct from successfully finishing the input.
template<class T, class Next>
auto produce(forge::bounded_channel<std::optional<T>>& queue, Next& next)
    -> forge::task<void> {
    while (auto value = std::invoke(next)) {
        co_await queue.async_send(std::move(value));
    }
    co_await queue.async_send(std::nullopt);
}

template<class T, class Sink>
auto consume(forge::bounded_channel<std::optional<T>>& queue,
             forge::strand& serial, Sink& sink) -> forge::task<std::size_t> {
    std::size_t count = 0;
    while (auto value = co_await queue.async_recv()) {
        // A channel handoff may resume on the producer's thread.
        co_await std::execution::schedule(serial.get_scheduler());
        std::invoke(sink, std::move(*value));
        ++count;
    }
    co_return count;
}

} // namespace pipeline_detail

// next() returns std::optional<T> by value. It may run on the starting thread
// or a worker. Both callbacks are synchronous. When the strand's scheduler
// completes asynchronously (e.g. static_thread_pool), sink(T) runs inside the
// strand's turn. For synchronous completion, see recipes/README.md.
// Keep the strand, its scheduler and all borrowed data alive through completion.
// Capacity limits queued items, excluding a pending send and the active item.
template<class Next, class Sink>
[[nodiscard]] auto bounded_pipeline(forge::strand& serial, std::size_t capacity,
                                    Next next, Sink sink) -> forge::task<std::size_t> {
    forge::bounded_channel<std::invoke_result_t<Next&>> queue{capacity};
    // The outer frame owns the channel and callbacks until both tasks finish.
    // If one fails, when_all requests stop on the other, including a full send.
    co_return co_await std::execution::when_all(
        pipeline_detail::produce(queue, next),
        pipeline_detail::consume(queue, serial, sink));
}

} // namespace forge::recipes
