#pragma once

#include <string_view>

namespace Suevite {

	// The licenses of everything the engine's binaries contain (THIRD_PARTY_NOTICES.txt, UTF-8, embedded at build time by
	// cmake/ThirdPartyNotices.cmake). Embedded so that an export needs no file beside the editor or CLI to carry them.
	class ThirdPartyNotices
	{
	public:
		static constexpr const char* FileName = "THIRD_PARTY_NOTICES.txt";

		static std::string_view GetText();
	};

}
