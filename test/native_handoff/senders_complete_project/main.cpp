#include <version>
#include <execution>
#include <stop_token>

#ifndef FORGE_HAS_NATIVE_SENDERS
#error The senders fixture must select native stand-aside.
#endif
#ifndef FORGE_NATIVE_SENDERS_COMPLETE
#error The senders fixture must report the native completeness result.
#endif

#ifdef FORGE_TEST_PARTIAL_SENDERS
static_assert(FORGE_NATIVE_SENDERS_COMPLETE == 0);
#else
static_assert(FORGE_NATIVE_SENDERS_COMPLETE == 1);
struct plain_sender {
    using sender_concept = std::execution::sender_tag;
};
static_assert(std::same_as<decltype(std::execution::get_env(plain_sender{})),
                           std::execution::env<>>);
static_assert(std::same_as<decltype(std::execution::get_completion_signatures<
                               decltype(std::execution::just(1))>()),
                           std::execution::completion_signatures<std::execution::set_value_t(int)>>);
#endif
#ifndef FORGE_TEST_OMIT_SCHEDULER_ALLOCATOR
static_assert(std::same_as<decltype(std::get_scheduler_allocator), const std::get_scheduler_allocator_t>);
#endif

int main() {
#if defined(__cpp_lib_jthread) && __cpp_lib_jthread >= 201911L
    std::stop_source native_source;
    std::stop_token native_token = native_source.get_token();
    std::stop_callback native_callback(native_token, []() noexcept {});
    if (!native_token.stop_possible()) {
        return 2;
    }
#endif

    auto result = std::this_thread::sync_wait(std::execution::just(42));
    return result && std::get<0>(*result) == 42 ? 0 : 1;
}
