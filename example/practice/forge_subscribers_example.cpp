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

// Demonstrates: bounded per-subscriber queues and a deadline for draining a feed
// Key APIs: forge::task, forge::bounded_channel, forge::strand, forge::async_scope, forge::timer_context
// Requires: Forge runtime and senders
// See also: docs/forge-utilities.md

#include <forge/async_scope.hpp>
#include <forge/channel.hpp>
#include <forge/static_thread_pool.hpp>
#include <forge/strand.hpp>
#include <forge/task.hpp>
#include <forge/timer_context.hpp>
#include "../example_support.hpp"

#include <chrono>
#include <execution>
#include <iostream>
#include <utility>
#include <vector>

namespace {

namespace ex = std::execution;
using forge_example::require;
using receipt = std::pair<char, int>;

struct subscriber {
    char name;
    forge::bounded_channel<int> outbox{2};
    // A rendezvous models a write that succeeds only when the peer reads.
    forge::bounded_channel<int> wire{0};
};

struct journal {
    forge::strand serial;
    std::vector<receipt> sent;
};

forge::task<void> write_feed(subscriber& peer, journal& log) {
    for (;;) {
        int sequence = co_await peer.outbox.async_recv();
        co_await peer.wire.async_send(sequence);
        // The peer has the update. Record it even if shutdown has started.
        co_await ex::unstoppable(ex::schedule(log.serial.get_scheduler()));
        log.sent.emplace_back(peer.name, sequence);
    }
}

void run(bool stalled) {
    using clock = std::chrono::steady_clock;
    forge::static_thread_pool pool{2};
    journal log{forge::strand{pool.get_scheduler()}, {}};
    subscriber fast{'A'}, slow{'B'};
    forge::async_scope writers;
    require(writers.spawn(write_feed(fast, log)));
    require(writers.spawn(write_feed(slow, log)));

    // One write in flight and two updates queued per subscriber.
    for (int update : {1, 2, 3}) {
        require(fast.outbox.try_send(update));
        require(slow.outbox.try_send(update));
    }

    // Only the driver waits between rounds. By the time the strand drains,
    // the writers have recorded the deliveries and posted their next writes.
    require(fast.wire.try_recv() == 1);
    log.serial.wait();
    require(fast.outbox.try_send(4));
    require(!slow.outbox.try_send(4));
    require(slow.wire.try_recv() == 1);
    for (int update : {2, 3}) {
        require(fast.wire.try_recv() == update);
        log.serial.wait();
    }
    require(fast.wire.try_recv() == 4);

    // B has update 2 in flight and update 3 queued. A's receipt for 4 may
    // still be on the strand. Close admission before the grace period.
    writers.close();
    fast.outbox.close();
    slow.outbox.close();
    require(!fast.outbox.try_send(5));

    // Exercise both outcomes without depending on the speed of the host.
    forge::timer_context timers;
    // Keep the alarm outside the group it must be able to stop.
    forge::async_scope alarm;
    auto cutoff = stalled ? clock::now() : clock::time_point::max();
    require(alarm.spawn(timers.schedule_at(cutoff)
                        | ex::then([&] noexcept { writers.request_stop(); })));
    if (stalled) {
        alarm.wait();
        require(writers.stop_requested());
    } else {
        require(slow.wire.try_recv() == 2);
        log.serial.wait();
        require(slow.wire.try_recv() == 3);
    }

    writers.wait();
    alarm.shutdown();
    alarm.wait();
    log.serial.wait();
    writers.rethrow_if_error();
    alarm.rethrow_if_error();

    std::vector<receipt> expected{{'A', 1}, {'B', 1}, {'A', 2}, {'A', 3}, {'A', 4}};
    if (stalled) {
        // The deadline withdrew B's pending write. Discard its backlog.
        require(slow.outbox.try_recv() == 3);
    } else {
        expected.emplace_back('B', 2);
        expected.emplace_back('B', 3);
    }
    require(!fast.wire.try_recv() && !slow.wire.try_recv());
    require(!fast.outbox.try_recv() && !slow.outbox.try_recv());
    require(log.sent == expected);
    require(writers.stop_requested() == stalled);
    std::cout << (stalled ? "Deadline reached" : "Drained")
              << ", delivered " << log.sent.size() << " of 7 accepted updates\n";
}

} // namespace

int main() {
    run(false);
    run(true);
}
