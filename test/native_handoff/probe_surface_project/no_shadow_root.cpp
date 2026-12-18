#if __has_include(<forge_native_execution.hpp>)
#error The Forge backport include root must be absent when no backport is needed.
#endif

#ifndef FORGE_HAS_NATIVE_SATURATION_ARITHMETIC
#error The partial saturation arithmetic decision must reach the standard consumer.
#endif

#if defined(FORGE_TEST_EXPECT_NO_BASE_MDSPAN)
#if !defined(FORGE_NO_BASE_MDSPAN)
#error The unavailable base mdspan decision must reach the standard consumer.
#endif
#if !__has_include(<linalg>) || !__has_include(<mdspan>)
#error The unavailable-header fixtures must be on the consumer's include path.
#endif
#endif

#ifndef FORGE_HAS_NATIVE_RANGES_AS_INPUT
#error Partial as_input declarations must suppress injection even without the shadow root.
#endif

#ifndef FORGE_HAS_NATIVE_RANGES_CACHE_LATEST
#error Partial cache_latest declarations must suppress injection even without the shadow root.
#endif

#ifndef FORGE_HAS_NATIVE_RANGES_INDICES
#error Partial indices declarations must suppress injection even without the shadow root.
#endif

int main() {}
