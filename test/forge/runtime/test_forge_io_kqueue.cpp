#include <forge/any_stop_token.hpp>
#include <forge/execution_extensions.hpp>
#include <forge/io/context_await.hpp>
#include <forge/scope_exit.hpp>
#include <forge/wait_result.hpp>
#include <gtest/gtest.h>

#include "../../stop_completion_probe.hpp"
#include "forge_counting_resource.hpp"
#include "forge_io_composition.hpp"
#include "forge_io_posix_fd.hpp"
#include "operation_destroy.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <execution>
#include <functional>
#include <future>
#include <latch>
#include <memory>
#include <span>
#include <stop_token>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <pthread.h>
#include <signal.h>
#include <sys/un.h>

namespace {

using forge::io::context;
using forge::io::context_options;
using forge::io::error_kind;
using forge_test::make_socketpair;
using forge_test::unique_fd;
using std::execution::connect;
using std::execution::start;

using byte_buffer = std::array<std::byte, 1>;

enum class outcome { value, error, stopped };

struct completion {
    std::atomic<int> calls{0};
    std::latch done{1};
    std::thread::id thread;
    outcome channel{};
    std::size_t count{};
    std::exception_ptr exception;

    void expect(outcome expected, std::size_t bytes = 0) {
        done.wait();
        EXPECT_EQ(calls.load(), 1);
        EXPECT_EQ(channel, expected);
        EXPECT_EQ(count, bytes);
    }
};

struct receiver {
    using receiver_concept = std::execution::receiver_tag;

    completion& result;
    forge::any_stop_token token{};
    std::function<void()> callback{};

    auto get_env() const noexcept { return std::execution::prop(std::get_stop_token, token); }
    void set_value(std::size_t n) && noexcept { finish(outcome::value, n); }
    void set_stopped() && noexcept { finish(outcome::stopped); }
    void set_error(std::exception_ptr error) && noexcept {
        finish(outcome::error, 0, std::move(error));
    }

    void finish(outcome channel, std::size_t count = 0, std::exception_ptr error = {}) noexcept {
        auto& state = result;
        if (state.calls.fetch_add(1) != 0) {
            ADD_FAILURE() << "Repeated terminal completion";
            return;
        }
        state.thread = std::this_thread::get_id();
        state.channel = channel;
        state.count = count;
        state.exception = std::move(error);
        // A callback can destroy the connected operation, including this receiver.
        if (auto run = std::move(callback)) run();
        state.done.count_down();
    }
};

void expect_error(auto sender, std::errc expected, error_kind kind = error_kind::system) {
    auto result = forge::wait_result(std::move(sender));
    const auto* error = result.template error_if<forge::io::error>();
    ASSERT_NE(error, nullptr);
    EXPECT_EQ(error->code, std::make_error_code(expected));
    EXPECT_EQ(error->kind, kind);
}

void fill(int fd) {
    std::array<char, 4096> bytes{};
    for (;;) {
        const auto n = ::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL);
        if (n > 0 || (n < 0 && errno == EINTR)) continue;
        ASSERT_LT(n, 0);
        ASSERT_TRUE(errno == EAGAIN || errno == EWOULDBLOCK);
        return;
    }
}

void drain_fill(int fd) {
    std::array<char, 4096> bytes{};
    for (;;) {
        const auto n = ::recv(fd, bytes.data(), bytes.size(), 0);
        if (n > 0 || (n < 0 && errno == EINTR)) continue;
        ASSERT_LT(n, 0);
        ASSERT_TRUE(errno == EAGAIN || errno == EWOULDBLOCK);
        return;
    }
}

TEST(IoKqueueTest, ComposesWithThreadPoolAndChannel) {
    auto pair = forge_test::make_socketpair();
    forge_test::check_io_composition(pair.first.get(), pair.second.get());
}

TEST(IoKqueueTest, StopPrecedesEmptyBufferAndEmptyPrecedesClosed) {
    context ctx;
    ctx.close();
    std::inplace_stop_source stop;
    stop.request_stop();
    completion stopped;
    auto op = connect(ctx.async_read_some(-1, {}), receiver{stopped, forge::any_stop_token{stop.get_token()}});
    start(op);
    stopped.expect(outcome::stopped);
    EXPECT_EQ(stopped.thread, std::this_thread::get_id());

    const auto [empty] = forge::sync_wait(
        forge::io::as_sender(forge::io::async_read_some(ctx, -1, {}))).value();
    EXPECT_FALSE(empty.eof());
    auto [err, count] = empty;
    EXPECT_FALSE(err);
    EXPECT_EQ(count, 0u);
    EXPECT_EQ(std::get<0>(forge::sync_wait(ctx.async_write_some(-1, {})).value()), 0u);
    byte_buffer input{};
    EXPECT_TRUE(forge::wait_result(ctx.async_read_some(-1, input)).stopped());
    ctx.wait();
}

TEST(IoKqueueTest, RejectsInvalidBlockingUnconnectedAndUnsupportedHandles) {
    auto pair = make_socketpair();
    context ctx;
    byte_buffer input{};
    expect_error(ctx.async_read_some_typed(-1, input),
        std::errc::bad_file_descriptor, error_kind::invalid_handle);
    const auto [failure] = forge::sync_wait(
        forge::io::as_sender(forge::io::async_write_some(ctx, -1, input))).value();
    auto [err, count] = failure;
    EXPECT_EQ(err, std::make_error_code(std::errc::bad_file_descriptor));
    EXPECT_EQ(count, 0u);

    const int fd = pair.first.get();
    ASSERT_EQ(::fcntl(fd, F_SETFL, 0), 0);
    expect_error(ctx.async_read_some_typed(fd, input), std::errc::invalid_argument);
    EXPECT_EQ(::fcntl(fd, F_GETFL) & O_NONBLOCK, 0);

    unique_fd fresh{::socket(AF_UNIX, SOCK_STREAM, 0)};
    unique_fd datagram{::socket(AF_UNIX, SOCK_DGRAM, 0)};
    unique_fd tcp{::socket(AF_INET, SOCK_STREAM, 0)};
    for (int sock : {fresh.get(), datagram.get(), tcp.get()}) {
        ASSERT_GE(sock, 0);
        forge_test::set_nonblocking(sock);
    }
    expect_error(ctx.async_read_some_typed(fresh.get(), input), std::errc::not_connected);
    for (int sock : {datagram.get(), tcp.get()}) {
        expect_error(ctx.async_write_some_typed(sock, input), std::errc::operation_not_supported);
    }
}

TEST(IoKqueueTest, NamedConnectionAndAnonymousPairDeliverTailBeforeEof) {
    char directory[] = "/tmp/forge-io-XXXXXX";
    ASSERT_NE(::mkdtemp(directory), nullptr);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::snprintf(address.sun_path, sizeof(address.sun_path), "%s/socket", directory);
    forge::scope_exit cleanup{[&]() noexcept {
        ::unlink(address.sun_path);
        ::rmdir(directory);
    }};
    unique_fd listener{::socket(AF_UNIX, SOCK_STREAM, 0)};
    unique_fd client{::socket(AF_UNIX, SOCK_STREAM, 0)};
    auto* name = reinterpret_cast<const sockaddr*>(&address);
    ASSERT_EQ(::bind(listener.get(), name, sizeof(address)), 0);
    ASSERT_EQ(::listen(listener.get(), 1), 0);
    forge_test::set_nonblocking(listener.get());
    context ctx;
    std::array<std::byte, 16> buffer{};
    expect_error(ctx.async_read_some_typed(listener.get(), buffer), std::errc::not_connected);
    ASSERT_EQ(::connect(client.get(), name, sizeof(address)), 0);
    unique_fd server{::accept(listener.get(), nullptr, nullptr)};
    ASSERT_GE(server.get(), 0);
    forge_test::set_nonblocking(client.get());
    forge_test::set_nonblocking(server.get());
    auto anonymous = make_socketpair();

    auto exchange = [&](unique_fd& peer, int fd) {
        const std::array<char, 4> tail{'t', 'a', 'i', 'l'};
        const auto sent = forge::wait_result(ctx.async_write_some_typed(
            peer.get(), std::as_bytes(std::span{tail})));
        ASSERT_TRUE(sent.has_value());
        ASSERT_EQ(std::get<0>(sent.value()), tail.size());
        ASSERT_EQ(::shutdown(peer.get(), SHUT_WR), 0);
        peer.reset();

        auto read = forge::wait_result(ctx.async_read_some_typed(fd, buffer));
        ASSERT_TRUE(read.has_value());
        EXPECT_EQ(std::get<0>(read.value()), tail.size());
        EXPECT_TRUE(std::ranges::equal(
            std::span{buffer}.first(tail.size()), std::as_bytes(std::span{tail})));
        auto [last] = forge::sync_wait(
            forge::io::as_sender(forge::io::async_read_some(ctx, fd, buffer))).value();
        auto [err, count] = last;
        EXPECT_FALSE(err);
        EXPECT_EQ(count, 0u);
        EXPECT_TRUE(last.eof());
    };
    exchange(client, server.get());
    exchange(anonymous.first, anonymous.second.get());
}

TEST(IoKqueueTest, ShortWriteReturnsOnlyTheBytesAccepted) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    int capacity = 0;
    socklen_t len = sizeof(capacity);
    ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &capacity, &len), 0);
    ASSERT_GT(capacity, 0);
    std::vector<std::byte> payload(4u * static_cast<std::size_t>(capacity), std::byte{'x'});
    context ctx;
    const auto [n] = forge::sync_wait(ctx.async_write_some(fd, payload)).value();
    ASSERT_GT(n, 0u);
    ASSERT_LT(n, payload.size());
    std::vector<std::byte> data(payload.size());
    const auto [count] = forge::sync_wait(ctx.async_read_some(pair.second.get(), data)).value();
    ASSERT_EQ(count, n);
    EXPECT_TRUE(std::equal(data.begin(), data.begin() + n, payload.begin()));
}

void check_sigpipe(int fd) {
    struct sigaction action{};
    sigset_t mask{};
    ASSERT_EQ(::sigaction(SIGPIPE, nullptr, &action), 0);
    EXPECT_TRUE(action.sa_handler == SIG_DFL);
    ASSERT_EQ(::pthread_sigmask(SIG_SETMASK, nullptr, &mask), 0);
    EXPECT_EQ(sigismember(&mask, SIGPIPE), 0);
    int flag = -1;
    socklen_t len = sizeof(flag);
    ASSERT_EQ(::getsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &flag, &len), 0);
    EXPECT_EQ(flag, 0);
}

TEST(IoKqueueTest, PeerClosedBeforeOrAfterWriteRegistration) {
    for (bool pressure : {false, true}) {
        auto pair = make_socketpair();
        const int fd = pair.first.get();
        check_sigpipe(fd);
        if (pressure) fill(fd);
        else pair.second.reset();

        context ctx;
        completion write;
        byte_buffer data{};
        auto op = connect(ctx.async_write_some(fd, data),
            receiver{write, {}, [=] { check_sigpipe(fd); }});
        start(op);
        if (pressure) pair.second.reset();
        write.expect(outcome::error);
        EXPECT_NE(write.thread, std::this_thread::get_id());
        ASSERT_TRUE(write.exception);
        try {
            std::rethrow_exception(write.exception);
        } catch (const std::system_error& error) {
            EXPECT_EQ(error.code(), std::make_error_code(std::errc::broken_pipe));
        }
        check_sigpipe(fd);
    }
}

TEST(IoKqueueTest, DuplicateRejectionAndIndividualStopPreserveOtherDirection) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    fill(fd);
    context ctx;
    byte_buffer input{}, output{std::byte{'w'}}, extra{};
    std::inplace_stop_source stop;
    completion read, write;
    auto r = connect(ctx.async_read_some(fd, input), receiver{read, forge::any_stop_token{stop.get_token()}});
    auto w = connect(ctx.async_write_some(fd, output), receiver{write});
    start(r);
    start(w);
    expect_error(ctx.async_read_some_typed(fd, extra),
        std::errc::operation_in_progress, error_kind::operation_in_progress);
    expect_error(ctx.async_write_some_typed(fd, extra),
        std::errc::operation_in_progress, error_kind::operation_in_progress);
    stop.request_stop();
    read.expect(outcome::stopped);
    EXPECT_EQ(write.calls.load(), 0);
    drain_fill(pair.second.get());
    write.expect(outcome::value, 1);
    EXPECT_EQ(read.thread, write.thread);

    ASSERT_EQ(::send(pair.second.get(), "r", 1, MSG_NOSIGNAL), 1);
    const auto [n] = forge::sync_wait(ctx.async_read_some(fd, input)).value();
    EXPECT_EQ(n, 1u);
    EXPECT_EQ(input.front(), std::byte{'r'});
}

TEST(IoKqueueTest, CancelVacatesBothSlotsBeforeThePollerCanDeliver) {
    for (bool external : {false, true}) {
        auto pair = make_socketpair();
        auto other = make_socketpair();
        const int fd = pair.first.get();
        fill(fd);
        context ctx{context_options{.max_events = 1}};
        byte_buffer first{}, second{}, input{}, old_data{std::byte{'a'}}, new_data{std::byte{'b'}};
        completion old_read, old_write, new_read, new_write, trigger;
        auto r1 = connect(ctx.async_read_some(fd, first), receiver{old_read});
        auto w1 = connect(ctx.async_write_some(fd, old_data), receiver{old_write});
        auto r2 = connect(ctx.async_read_some(fd, second), receiver{new_read});
        auto w2 = connect(ctx.async_write_some(fd, new_data), receiver{new_write});
        std::latch entered{1}, resume{1};
        auto replace = [&] {
            ctx.cancel(fd);
            start(r2);
            start(w2);
            for (auto* result : {&old_read, &old_write, &new_read, &new_write}) {
                EXPECT_EQ(result->calls.load(), 0);
            }
            EXPECT_EQ(::send(pair.second.get(), "d", 1, MSG_NOSIGNAL), 1);
            drain_fill(pair.second.get());
        };
        auto gate = connect(ctx.async_read_some(other.first.get(), input),
            receiver{trigger, {}, [&] {
                if (!external) return replace();
                entered.count_down();
                resume.wait();
            }});
        start(r1);
        start(w1);
        start(gate);
        ASSERT_EQ(::send(other.second.get(), "g", 1, MSG_NOSIGNAL), 1);
        if (external) {
            entered.wait();
            replace();
            resume.count_down();
        }
        trigger.expect(outcome::value, 1);
        old_read.expect(outcome::stopped);
        old_write.expect(outcome::stopped);
        new_read.expect(outcome::value, 1);
        new_write.expect(outcome::value, 1);
        EXPECT_NE(trigger.thread, std::this_thread::get_id());
        for (auto* result : {&old_read, &old_write, &new_read, &new_write}) {
            EXPECT_EQ(result->thread, trigger.thread);
        }
        EXPECT_EQ(first.front(), std::byte{});
        EXPECT_EQ(second.front(), std::byte{'d'});
        byte_buffer received{};
        ASSERT_EQ(::recv(pair.second.get(), received.data(), 1, 0), 1);
        EXPECT_EQ(received, new_data);
    }
}

TEST(IoKqueueTest, OtherEndpointProgressesDuringContinuousCancellation) {
    auto pair = make_socketpair();
    auto other = make_socketpair();
    context ctx{context_options{.max_events = 1}};
    const int fd = pair.first.get();
    using sender = decltype(ctx.async_read_some(fd, {}));
    using operation = std::execution::connect_result_t<sender, receiver>;
    constexpr std::size_t rounds = 64;
    std::array<byte_buffer, rounds> buffers{};
    std::array<completion, rounds> cancelled;
    std::array<std::unique_ptr<operation>, rounds> pending;
    std::size_t stops = 0, observed = 0;
    byte_buffer input{};
    completion side;
    auto read = connect(ctx.async_read_some(other.first.get(), input),
        receiver{side, {}, [&] { observed = stops; }});
    // Keep one more cancellation queued every time the worker finishes one.
    auto replenish = [&] {
        ++stops;
        if (stops == 1) {
            start(read);
            EXPECT_EQ(::send(other.second.get(), "r", 1, MSG_NOSIGNAL), 1);
        }
        if (stops < rounds) {
            start(*pending[stops]);
            ctx.cancel(fd);
        }
    };
    for (std::size_t i = 0; i < rounds; ++i) {
        pending[i].reset(new operation(connect(
            ctx.async_read_some(fd, buffers[i]), receiver{cancelled[i], {}, replenish})));
    }
    start(*pending.front());
    ctx.cancel(fd);
    cancelled.back().expect(outcome::stopped);
    side.expect(outcome::value, 1);
    ctx.shutdown();
    ctx.wait();
    EXPECT_LT(observed, rounds);
    EXPECT_EQ(input.front(), std::byte{'r'});
    for (auto& result : cancelled) result.expect(outcome::stopped);
}

TEST(IoKqueueTest, AbandonThenReuseDescriptor) {
    auto pair = make_socketpair();
    auto next = make_socketpair();
    const int fd = pair.first.get();
    context ctx;
    byte_buffer input{};
    completion abandoned;
    {
        auto op = connect(ctx.async_read_some(fd, input), receiver{abandoned});
        start(op);
    }
    ASSERT_EQ(::dup2(next.first.get(), fd), fd);
    next.first.reset();
    ASSERT_EQ(::send(next.second.get(), "z", 1, MSG_NOSIGNAL), 1);
    const auto [n] = forge::sync_wait(ctx.async_read_some(fd, input)).value();
    ctx.shutdown();
    ctx.wait();
    EXPECT_EQ(abandoned.calls.load(), 0);
    EXPECT_EQ(n, 1u);
    EXPECT_EQ(input.front(), std::byte{'z'});
}

TEST(IoKqueueTest, ReceiverDestroysItsOwnOperationAndAQueuedSibling) {
    auto pair = make_socketpair();
    auto other = make_socketpair();
    context ctx;
    byte_buffer input{}, sibling_input{};
    completion trigger, sibling;
    using sender = decltype(ctx.async_read_some(0, input));
    using operation = std::execution::connect_result_t<sender, receiver>;
    bool self_destroyed = false;
    bool sibling_destroyed = false;
    forge_test::operation_destroy_context<operation> self{&self_destroyed};
    forge_test::operation_destroy_context<operation> queued{&sibling_destroyed};
    start(queued.emplace_from([&] {
        return connect(ctx.async_read_some(other.first.get(), sibling_input), receiver{sibling});
    }));
    start(self.emplace_from([&] {
        return connect(ctx.async_read_some(pair.first.get(), input), receiver{trigger, {}, [&] {
            ctx.cancel(other.first.get());
            queued.destroy();
            self.destroy();
        }});
    }));
    ASSERT_EQ(::send(pair.second.get(), "g", 1, MSG_NOSIGNAL), 1);
    trigger.expect(outcome::value, 1);
    ctx.shutdown();
    ctx.wait();
    EXPECT_TRUE(self_destroyed);
    EXPECT_TRUE(sibling_destroyed);
    EXPECT_EQ(sibling.calls.load(), 0);
}

TEST(IoKqueueTest, CloseDrainsExistingWorkAndStopObservationEndsBeforeDelivery) {
    auto pair = make_socketpair();
    context ctx;
    forge_test::stop_completion_probe probe;
    byte_buffer input{};
    auto op = connect(ctx.async_read_some(pair.first.get(), input), probe.get_receiver());
    start(op);
    ctx.close();
    byte_buffer output{};
    EXPECT_TRUE(forge::wait_result(ctx.async_write_some(pair.first.get(), output)).stopped());
    ASSERT_EQ(::send(pair.second.get(), "d", 1, MSG_NOSIGNAL), 1);
    probe.wait();
    ctx.wait();
    EXPECT_FALSE(probe.source);
    EXPECT_EQ(input.front(), std::byte{'d'});
}

TEST(IoKqueueTest, StopAndExternalJoinDrainWithoutFurtherAllocation) {
    auto pair = make_socketpair();
    forge_test::fail_next_resource memory;
    {
        context ctx{context_options{.memory = &memory, .max_events = 0}};
        ASSERT_GT(memory.allocations(), 0u);
        byte_buffer input{}, other{};
        completion read, sibling;
        auto r = connect(ctx.async_read_some(pair.first.get(), input), receiver{read});
        auto s = connect(ctx.async_read_some(pair.second.get(), other), receiver{sibling});
        start(r);
        start(s);
        const auto before = memory.allocations();
        memory.fail_next_allocation();
        ctx.request_stop();
        ctx.shutdown();
        ctx.wait();
        EXPECT_EQ(memory.allocations(), before);
        EXPECT_EQ(read.calls.load(), 1);
        EXPECT_EQ(sibling.calls.load(), 1);
        read.expect(outcome::stopped);
        sibling.expect(outcome::stopped);
    }
    EXPECT_EQ(memory.outstanding(), 0u);
}

TEST(IoKqueueTest, WorkerCanDestroyContextAndDrainPendingSibling) {
    auto pair = make_socketpair();
    auto other = make_socketpair();
    forge_test::counting_resource memory;
    std::promise<void> exited;
    auto exit_signal = exited.get_future();
    auto ctx = std::make_unique<context>(context_options{.memory = &memory});
    EXPECT_GT(memory.outstanding(), 0u);
    {
        byte_buffer a{}, b{};
        completion trigger, sibling;
        auto pending = connect(ctx->async_read_some(other.first.get(), a), receiver{sibling});
        auto op = connect(ctx->async_read_some(pair.first.get(), b), receiver{trigger, {}, [&] {
            exited.set_value_at_thread_exit();
            ctx.reset();
        }});
        start(pending);
        start(op);
        ASSERT_EQ(::send(pair.second.get(), "x", 1, MSG_NOSIGNAL), 1);
        trigger.expect(outcome::value, 1);
        ASSERT_NE(trigger.thread, std::this_thread::get_id());
        EXPECT_FALSE(ctx);
        exit_signal.get();
        sibling.expect(outcome::stopped);
        EXPECT_EQ(sibling.thread, trigger.thread);
    }
    EXPECT_EQ(memory.outstanding(), 0u);
}

} // namespace
