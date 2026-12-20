#include <forge/io/context.hpp>
#include <forge/wait_result.hpp>
#include <gtest/gtest.h>

#include "forge_counting_resource.hpp"
#include "forge_io_posix_fd.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <exception>
#include <execution>
#include <latch>
#include <memory>
#include <optional>
#include <stop_token>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>

namespace {

namespace kq = forge::io::kqueue_detail;
using forge_test::make_socketpair;
using std::execution::connect;
using std::execution::start;
using buffer = std::array<std::byte, 1>;

struct completion {
    int calls = 0;
    std::optional<std::size_t> value;
    std::exception_ptr error;
    bool stopped = false;
    std::latch ready{1};

    void expect_error(int expected) {
        ready.wait();
        EXPECT_EQ(calls, 1);
        ASSERT_TRUE(error);
        try {
            std::rethrow_exception(error);
        } catch (const std::system_error& e) {
            EXPECT_EQ(e.code(), std::error_code(expected, std::generic_category()));
        }
    }
};

struct receiver {
    using receiver_concept = std::execution::receiver_tag;
    completion& out;
    std::inplace_stop_token token{};
    auto get_env() const noexcept { return std::execution::prop(std::get_stop_token, token); }
    void done() noexcept {
        if (++out.calls == 1) out.ready.count_down();
    }
    void set_stopped() && noexcept { out.stopped = true; done(); }
    void set_value(std::size_t n) && noexcept { out.value = n; done(); }
    void set_error(std::exception_ptr e) && noexcept { out.error = std::move(e); done(); }
};

// Connect real byte senders to an isolated worker, substituting only the
// relevant syscall. Tests may publish several registrations before launch.
struct worker {
    explicit worker(kq::system_calls calls, forge::io::context_options options = {})
        : owner(std::make_shared<kq::state>(options, calls)) {}
    std::shared_ptr<kq::state> owner;
    std::thread thread;
    std::latch reached{1}, resume{1};
    bool paused = false;
    bool read_once = false;
    bool wrote_once = false;
    static inline thread_local worker* current = nullptr;

    void launch() {
        thread = std::thread([this] {
            current = this;
            owner->run();
            current = nullptr;
        });
    }
    ~worker() {
        owner->close(true);
        if (thread.joinable()) thread.join();
    }
    kq::sender read(int fd, buffer& bytes) {
        return {owner, {fd, EVFILT_READ, bytes, {}}};
    }
    kq::sender write(int fd, const buffer& bytes) {
        return {owner, {fd, EVFILT_WRITE, {}, bytes}};
    }

    static void pause_once() {
        if (!std::exchange(current->paused, true)) {
            current->reached.count_down();
            current->resume.wait();
        }
    }
};

using event = kevent64_s;
using flags = unsigned int;

TEST(IoKqueueFault, ConstructionRollsBackStorage) {
    forge_test::fail_next_resource resource;
    forge::io::context_options options{.memory = &resource};
    kq::system_calls create;
    create.create = [] { errno = EMFILE; return -1; };
    EXPECT_THROW((kq::state{options, create}), std::system_error);
    EXPECT_EQ(resource.outstanding(), 0u);
    kq::system_calls setup;
    setup.events = [](int, const event*, int, event*, int, flags, const timespec*) {
        errno = ENOMEM;
        return -1;
    };
    EXPECT_THROW((kq::state{options, setup}), std::system_error);
    EXPECT_EQ(resource.outstanding(), 0u);
    resource.fail_next_allocation();
    EXPECT_THROW((forge::io::context{options}), std::bad_alloc);
    EXPECT_EQ(resource.outstanding(), 0u);
}

TEST(IoKqueueFault, AllocationAndRegistrationFailuresLeaveSiblingLive) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    kq::system_calls calls;
    calls.events = [](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
        if (in && in->filter == EVFILT_WRITE && (in->flags & EV_ADD)) {
            errno = ENOMEM;
            return -1;
        }
        return ::kevent64(q, in, n, out, cap, f, t);
    };
    forge_test::fail_next_resource memory;
    {
        worker w{calls, {.memory = &memory}};
        buffer bytes{}, other{};
        completion live, alloc, registration;
        auto r = connect(w.read(fd, bytes), receiver{live});
        start(r);
        auto a = connect(w.write(fd, other), receiver{alloc});
        memory.fail_next_allocation();
        start(a);
        ASSERT_TRUE(alloc.error);
        EXPECT_THROW(std::rethrow_exception(alloc.error), std::bad_alloc);
        auto b = connect(w.write(fd, other), receiver{registration});
        start(b);
        registration.expect_error(ENOMEM);
        EXPECT_FALSE(w.owner->closed());
        ASSERT_EQ(::send(pair.second.get(), "a", 1, MSG_NOSIGNAL), 1);
        w.launch();
        live.ready.wait();
        EXPECT_EQ(live.value, 1u);
        EXPECT_EQ(bytes[0], std::byte{'a'});
    }
    EXPECT_EQ(memory.outstanding(), 0u);
}

TEST(IoKqueueFault, PollAndDeleteFailureDrainAndCloseAdmission) {
    for (bool fail_poll : {true, false}) {
        auto pair = make_socketpair();
        kq::system_calls calls;
        calls.events = fail_poll
            ? +[](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
                if (!in) { errno = EIO; return -1; }
                return ::kevent64(q, in, n, out, cap, f, t);
            }
            : +[](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
                if (in && (in->flags & EV_DELETE)) { errno = EIO; return -1; }
                return ::kevent64(q, in, n, out, cap, f, t);
            };
        worker w{calls};
        buffer bytes{}, other{};
        completion first, second;
        auto a = connect(w.read(pair.first.get(), bytes), receiver{first});
        auto b = connect(w.read(pair.second.get(), other), receiver{second});
        start(a);
        start(b);
        ASSERT_EQ(::send(pair.second.get(), "b", 1, MSG_NOSIGNAL), 1);
        w.launch();
        first.expect_error(EIO);
        second.expect_error(EIO);
        EXPECT_TRUE(forge::wait_result(w.read(pair.first.get(), bytes)).stopped());
        EXPECT_EQ(bytes[0], std::byte{});
    }
}

TEST(IoKqueueFault, DeletionFailurePreservesBothSelectedStops) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    kq::system_calls calls;
    calls.events = [](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
        if (in && (in->flags & EV_DELETE) && in->filter == EVFILT_READ) {
            errno = EIO;
            return -1;
        }
        return ::kevent64(q, in, n, out, cap, f, t);
    };
    worker w{calls};
    buffer bytes{}, other{}, output{};
    completion read, write, sibling;
    auto a = connect(w.read(fd, bytes), receiver{read});
    auto b = connect(w.write(fd, output), receiver{write});
    auto c = connect(w.read(pair.second.get(), other), receiver{sibling});
    start(a);
    start(b);
    start(c);
    w.owner->cancel(fd);
    EXPECT_TRUE(w.owner->closed());
    w.launch();
    sibling.expect_error(EIO);
    read.ready.wait();
    write.ready.wait();
    EXPECT_TRUE(read.stopped);
    EXPECT_TRUE(write.stopped);
}

TEST(IoKqueueFault, StopWakesAnInfiniteWaitAndSurvivesFailedNotification) {
    for (bool drop : {false, true}) {
        auto pair = make_socketpair();
        kq::system_calls calls;
        if (!drop) calls.fallback.reset();
        calls.events = [](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
            if (!in) worker::pause_once();
            return ::kevent64(q, in, n, out, cap, f, t);
        };
        if (drop) {
            calls.events = [](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
                if (!in) worker::pause_once();
                if (in && in->filter == EVFILT_USER && in->fflags == NOTE_TRIGGER) {
                    errno = EIO;
                    return -1;
                }
                return ::kevent64(q, in, n, out, cap, f, t);
            };
        }
        worker w{calls};
        buffer bytes{};
        completion done;
        std::inplace_stop_source source;
        auto op = connect(w.read(pair.first.get(), bytes), receiver{done, source.get_token()});
        start(op);
        w.launch();
        w.reached.wait();
        source.request_stop();
        w.resume.count_down();
        done.ready.wait();
        EXPECT_TRUE(done.stopped);
        EXPECT_EQ(done.calls, 1);
    }
}

TEST(IoKqueueFault, StaleEventCannotClaimANewRequest) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    kq::system_calls calls;
    calls.events = [](int q, const event* in, int n, event* out, int cap, flags f, const timespec* t) {
        const int count = ::kevent64(q, in, n, out, cap, f, t);
        if (!in && count > 0 && out->filter == EVFILT_READ) worker::pause_once();
        return count;
    };
    worker w{calls};
    buffer a{}, b{};
    completion old, replacement;
    auto first = connect(w.read(fd, a), receiver{old});
    auto second = connect(w.read(fd, b), receiver{replacement});
    start(first);
    ASSERT_EQ(::send(pair.second.get(), "c", 1, MSG_NOSIGNAL), 1);
    w.launch();
    w.reached.wait();
    w.owner->cancel(fd);
    // Withdraw the original readiness before a new registration.
    char ch{};
    EXPECT_EQ(::recv(fd, &ch, 1, MSG_DONTWAIT), 1);
    start(second);
    w.resume.count_down();
    old.ready.wait();
    EXPECT_TRUE(old.stopped);
    ASSERT_EQ(::send(pair.second.get(), "d", 1, MSG_NOSIGNAL), 1);
    replacement.ready.wait();
    EXPECT_EQ(replacement.value, 1u);
    EXPECT_EQ(b[0], std::byte{'d'});
    EXPECT_EQ(a[0], std::byte{});
}

TEST(IoKqueueFault, CancelAfterTransferPreservesProgress) {
    auto pair = make_socketpair();
    kq::system_calls calls;
    calls.receive = [](int fd, void* p, std::size_t n, int f) {
        auto count = ::recv(fd, p, n, f);
        worker::pause_once();
        return count;
    };
    worker w{calls};
    buffer a{}, b{};
    completion done, duplicate;
    const int fd = pair.first.get();
    auto first = connect(w.read(fd, a), receiver{done});
    auto second = connect(w.read(fd, b), receiver{duplicate});
    start(first);
    ASSERT_EQ(::send(pair.second.get(), "x", 1, MSG_NOSIGNAL), 1);
    w.launch();
    w.reached.wait();
    w.owner->cancel(fd);
    start(second);
    w.resume.count_down();
    duplicate.expect_error(EINPROGRESS);
    done.ready.wait();
    EXPECT_EQ(done.value, 1u);
    EXPECT_EQ(a[0], std::byte{'x'});
}

TEST(IoKqueueFault, InterruptedTransferChecksCancellationBeforeRetry) {
    for (bool cancel : {false, true}) {
        auto pair = make_socketpair();
        kq::system_calls calls;
        calls.receive = [](int fd, void* p, std::size_t n, int f) -> ssize_t {
            if (!worker::current->paused) {
                worker::pause_once();
                errno = EINTR;
                return -1;
            }
            return ::recv(fd, p, n, f);
        };
        worker w{calls};
        buffer bytes{};
        completion done;
        const int fd = pair.first.get();
        auto op = connect(w.read(fd, bytes), receiver{done});
        start(op);
        ASSERT_EQ(::send(pair.second.get(), "r", 1, MSG_NOSIGNAL), 1);
        w.launch();
        w.reached.wait();
        if (cancel) w.owner->cancel(fd);
        w.resume.count_down();
        done.ready.wait();
        EXPECT_EQ(done.stopped, cancel);
        if (cancel) {
            EXPECT_EQ(bytes.front(), std::byte{});
            EXPECT_EQ(std::get<0>(forge::sync_wait(w.read(fd, bytes)).value()), 1u);
        } else {
            EXPECT_EQ(done.value, 1u);
        }
        EXPECT_EQ(bytes.front(), std::byte{'r'});
    }
}

TEST(IoKqueueFault, WouldBlockIsTerminalAndNextRequestTransfersOnce) {
    auto pair = make_socketpair();
    const int fd = pair.first.get();
    int peer = pair.second.get();
    kq::system_calls calls;
    calls.receive = [](int socket, void* p, std::size_t n, int f) -> ssize_t {
        if (!std::exchange(worker::current->read_once, true)) {
            errno = EAGAIN;
            return -1;
        }
        return ::recv(socket, p, n, f);
    };
    calls.send = [](int socket, const void* p, std::size_t n, int f) -> ssize_t {
        if (!std::exchange(worker::current->wrote_once, true)) {
            errno = EWOULDBLOCK;
            return -1;
        }
        return ::send(socket, p, n, f);
    };
    worker w{calls};
    w.launch();
    buffer bytes{};
    ASSERT_EQ(::send(peer, "q", 1, MSG_NOSIGNAL), 1);
    for (auto sender : {w.read(fd, bytes), w.write(fd, bytes)}) {
        auto result = forge::wait_result(forge::io::typed_detail::size_sender(sender));
        const auto* error = result.error_if<forge::io::error>();
        ASSERT_TRUE(error);
        EXPECT_EQ(error->kind, forge::io::error_kind::would_block);
        EXPECT_EQ(error->code, std::make_error_code(std::errc::operation_would_block));
        EXPECT_EQ(std::get<0>(forge::sync_wait(sender).value()), 1u);
        EXPECT_EQ(bytes[0], std::byte{'q'});
    }
    char ch{};
    EXPECT_EQ(::recv(peer, &ch, 1, MSG_DONTWAIT), 1);
    EXPECT_EQ(ch, 'q');
    EXPECT_EQ(::recv(peer, &ch, 1, MSG_DONTWAIT), -1);
    EXPECT_EQ(errno, EAGAIN);
}

} // namespace
