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

#include <execution>
#include <utility>

namespace forge::recipes {

// Call from the owner thread. The producer and its children must be able to
// finish without that thread. Keep their borrowed resources alive until return.
// make_producer(token) builds a sender with one value signature. Use the token
// for child submissions only, never join the producer's scope from within it.
template<class MakeProducer>
[[nodiscard]] auto run_with_async_drain(MakeProducer make_producer) {
    std::execution::simple_counting_scope scope;
    try {
        // The producer itself holds an association while it submits children.
        auto token = scope.get_token();
        auto result = std::execution::spawn_future(make_producer(token), token);

        // Error or stop on the result must not cancel the drain. Preserve
        // sync_wait's tuple, empty optional on stop, and exceptions on error.
        return std::this_thread::sync_wait(std::execution::when_all(
            std::move(result), std::execution::unstoppable(scope.join())));
    } catch (...) {
        // Even constructing or connecting the consumer can throw after start.
        (void)std::this_thread::sync_wait(scope.join());
        throw;
    }
}

} // namespace forge::recipes
