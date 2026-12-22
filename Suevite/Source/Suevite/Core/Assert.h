#pragma once

#include "Suevite/Core/Base.h"
#include "Suevite/Core/Log.h"

// SV_CORE_ASSERT / SV_ASSERT: programmer errors. Compiled out in Dist builds.
// SV_CORE_VERIFY / SV_VERIFY: always evaluated; break only when asserts are enabled.

#if !defined(SV_DIST)
	#define SV_ENABLE_ASSERTS 1
#endif

#define SV_INTERNAL_ASSERT_IMPL(logMacro, check, ...)                               \
	do                                                                              \
	{                                                                               \
		if (!(check))                                                               \
		{                                                                           \
			logMacro("Assertion '{}' failed at {}:{}", #check, __FILE__, __LINE__); \
			__VA_OPT__(logMacro(__VA_ARGS__);)                                      \
			SV_DEBUGBREAK();                                                        \
		}                                                                           \
	} while (0)

#define SV_INTERNAL_VERIFY_IMPL(logMacro, check, ...)                            \
	do                                                                           \
	{                                                                            \
		if (!(check))                                                            \
		{                                                                        \
			logMacro("Verify '{}' failed at {}:{}", #check, __FILE__, __LINE__); \
			__VA_OPT__(logMacro(__VA_ARGS__);)                                   \
			SV_INTERNAL_VERIFY_BREAK();                                          \
		}                                                                        \
	} while (0)

#if SV_ENABLE_ASSERTS
	#define SV_INTERNAL_VERIFY_BREAK() SV_DEBUGBREAK()
	#define SV_CORE_ASSERT(check, ...) SV_INTERNAL_ASSERT_IMPL(SV_CORE_CRITICAL, check __VA_OPT__(, ) __VA_ARGS__)
	#define SV_ASSERT(check, ...) SV_INTERNAL_ASSERT_IMPL(SV_CRITICAL, check __VA_OPT__(, ) __VA_ARGS__)
#else
	#define SV_INTERNAL_VERIFY_BREAK() ((void)0)
	#define SV_CORE_ASSERT(check, ...) ((void)0)
	#define SV_ASSERT(check, ...) ((void)0)
#endif

#define SV_CORE_VERIFY(check, ...) SV_INTERNAL_VERIFY_IMPL(SV_CORE_CRITICAL, check __VA_OPT__(, ) __VA_ARGS__)
#define SV_VERIFY(check, ...) SV_INTERNAL_VERIFY_IMPL(SV_CRITICAL, check __VA_OPT__(, ) __VA_ARGS__)
