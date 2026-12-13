// Compile only. The MSVC STL can emit system_error's message machinery
// from unique_lock::unlock even when the program never names a string.
#include <condition_variable>
#include <mutex>

extern "C" void sdk_thread(std::mutex& lock, std::condition_variable& ready) {
    std::unique_lock guard(lock);
    ready.wait(guard);
    ready.notify_one();
    guard.unlock();
}
