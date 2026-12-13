// Compile only. The MSVC STL can emit system_error's message machinery
// from its thread support even when the program never names a string.
#include <condition_variable>
#include <mutex>
#include <thread>

extern "C" void sdk_thread(std::mutex& lock, std::condition_variable& ready,
                            void (*start)(), bool& done) {
    std::thread worker(start);
    worker.detach();
    std::unique_lock guard(lock);
    ready.wait(guard, [&] { return done; });
    ready.notify_all();
}
