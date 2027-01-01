// MIT License
//
// Copyright (c) 2026 Forge Project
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

// Demonstrates: streaming a binary log under separate queue and payload limits
// Key APIs: forge::task, forge::bounded_channel, forge::async_semaphore
// Requires: Forge runtime, senders and C++23 coroutines
// See also: docs/examples.md

#include <forge/async_semaphore.hpp>
#include <forge/channel.hpp>
#include <forge/single_thread_context.hpp>
#include <forge/task.hpp>

#include "../example_support.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <execution>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace ex = std::execution;
using forge_example::require;

// Each block starts with a one-byte sample count (1..255). Each sample
// is a one-byte percentage. A clean EOF is valid only between blocks.
struct block {
    forge::async_semaphore::permit bytes;
    std::vector<char> samples; // Destroy the payload before returning its credit.
};
using message = std::optional<block>;
using channel = forge::bounded_channel<message>;
using histogram = std::array<std::uint64_t, 101>;
struct log_error : std::runtime_error { using std::runtime_error::runtime_error; };

auto read_blocks(std::istream& input, forge::single_thread_context& reader,
                 forge::async_semaphore& budget, channel& output) -> forge::task<void> {
    auto here = reader.get_scheduler();
    for (;;) {
        // A send can resume on the consumer. Keep blocking reads off that thread.
        co_await ex::schedule(here);
        const int count = input.get();
        if (count == std::char_traits<char>::eof() && input.eof() && !input.bad()) break;
        if (count <= 0) throw log_error("invalid block header");

        auto credit = co_await ex::continues_on(budget.acquire(static_cast<std::size_t>(count)), here);
        block next{std::move(credit), std::vector<char>(static_cast<std::size_t>(count))};
        if (!input.read(next.samples.data(), count)) throw log_error("short block");
        co_await output.async_send(std::move(next));
    }
    co_await output.async_send(std::nullopt);
}

auto accumulate(channel& input, forge::single_thread_context& worker,
                histogram& bins) -> forge::task<void> {
    while (auto current = co_await input.async_recv()) {
        co_await ex::schedule(worker.get_scheduler());
        for (unsigned char sample : current->samples) {
            if (sample >= bins.size()) throw log_error("invalid percentage");
            ++bins[sample];
        }
    }
}

auto analyze(std::istream& input, forge::async_semaphore& budget) -> histogram {
    forge::single_thread_context reader, worker;
    channel pending{2};
    histogram bins{};
    // An error requests stop on the other stage. Publish only a complete result.
    auto done = std::this_thread::sync_wait(ex::when_all(
        read_blocks(input, reader, budget, pending), accumulate(pending, worker, bins)));
    if (!done) throw std::runtime_error("processing stopped");
    return bins;
}

void self_test() {
    forge::async_semaphore budget{255};
    const std::string full = std::string(1, static_cast<char>(255)) + std::string(255, 25);
    const std::string tail{3, 0, 25, 100};
    std::istringstream valid{full + tail + full};
    histogram expected{};
    expected[0] = 1;
    expected[25] = 511;
    expected[100] = 1;
    require(analyze(valid, budget) == expected);
    std::istringstream empty;
    require(analyze(empty, budget) == histogram{});

    // Exercise failure on both sides, including work behind a bad sample.
    for (const auto& bytes : {full + std::string{3, 4}, std::string{1, 101} + full, std::string{0}}) {
        std::istringstream broken{bytes};
        try {
            (void)analyze(broken, budget);
            require(false);
        } catch (const log_error&) {
            // All queued and in-flight payloads must have relinquished their permits.
            require(std::this_thread::sync_wait(budget.acquire(255)));
        }
    }
}
} // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        self_test();
        return 0;
    }
    if (argc != 2) {
        std::cerr << "Usage: forge_sample_log [binary-file]\n";
        return 2;
    }
    try {
        std::ifstream input(argv[1], std::ios::binary);
        if (!input) throw std::runtime_error("cannot open input");
        forge::async_semaphore budget{255};
        const auto bins = analyze(input, budget);
        for (std::size_t i = 0; i < bins.size(); ++i)
            if (bins[i]) std::cout << i << ' ' << bins[i] << '\n';
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
