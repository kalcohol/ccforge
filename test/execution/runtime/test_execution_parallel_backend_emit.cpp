// Object inspection only. Never linked to a runtime fixture or a shipped target.
#include "default_pool.cpp"

namespace {
using namespace std::execution::__forge_parallel_default;
using engine = __engine<__production_policy>;
#if !defined(FORGE_I1A_ONLY_PATH) || FORGE_I1A_ONLY_PATH == 1 || FORGE_I1A_ONLY_PATH == 4
engine& emission_engine() noexcept {
    alignas(engine) static unsigned char storage[sizeof(engine)];
    static auto* const instance = ::new (storage) engine{};
    return *instance;
}
#endif
}

#if !defined(FORGE_I1A_ONLY_PATH) || FORGE_I1A_ONLY_PATH == 1
extern "C" std::size_t i1a_emit_start() {
#ifdef FORGE_I1A_OMIT_CALL
    return 0;
#else
    return emission_engine().__admit();
#endif
}
#endif

#if !defined(FORGE_I1A_ONLY_PATH) || FORGE_I1A_ONLY_PATH == 2
extern "C" void i1a_emit_publish(engine& pool, void* core, void* first, void* last) {
#ifndef FORGE_I1A_OMIT_CALL
    pool.__publish(*static_cast<__core<__production_policy>*>(core),
                   static_cast<__record*>(first), static_cast<__record*>(last));
#endif
}
#endif

#if !defined(FORGE_I1A_ONLY_PATH) || FORGE_I1A_ONLY_PATH == 3
extern "C" void i1a_emit_dequeue(void* core) noexcept {
#ifndef FORGE_I1A_OMIT_CALL
    engine::__worker_main(*static_cast<__core<__production_policy>*>(core), 0);
#endif
}
#endif

#if !defined(FORGE_I1A_ONLY_PATH) || FORGE_I1A_ONLY_PATH == 4
extern "C" void i1a_emit_ordinary(__proxy& receiver, std::byte* bytes, std::size_t n) noexcept {
#if !defined(FORGE_I1A_OMIT_CALL) && !defined(FORGE_I1A_OMIT_ORDINARY)
    emission_engine().__submit(receiver, std::span{bytes, n});
#endif
}
#endif
