#pragma once

// No Tracy dependency, data collection or argument evaluation in ordinary builds.
#if defined(SUEVITE_PROFILE) && !defined(SV_DIST)
	#include <tracy/Tracy.hpp>
	#define SV_PROFILE_SCOPE(name) ZoneScopedN(name)
	#define SV_PROFILE_FRAME() FrameMark
	#define SV_PROFILE_THREAD(name) tracy::SetThreadName(name)
#else
	#define SV_PROFILE_SCOPE(name) static_cast<void>(0)
	#define SV_PROFILE_FRAME() static_cast<void>(0)
	#define SV_PROFILE_THREAD(name) static_cast<void>(0)
#endif
